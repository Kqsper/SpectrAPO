// NoiseSupDsp.h - suppression de bruit par réseau de neurones (RNNoise, Xiph.Org / Mozilla, licence BSD-3).
//
// Pas d'API Windows ici : ce fichier est utilisé par noisesuppression.dll (dans audiodg.exe) et peut être testé seul.
//
// RNNoise travaille en mono, à 48 kHz, par trames de 480 échantillons (10 ms), avec des valeurs « int16 » (±32768).
// Cette enveloppe ajoute ce qu'il faut pour un APO :
//   - un état RNNoise par canal (les canaux sont traités séparément) ;
//   - un ré-échantillonnage (sinc fenêtré, phase nulle) quand le micro n'est pas à 48 kHz ;
//   - des files d'attente : l'hôte donne N échantillons, on en rend N (la latence est de 10 ms, plus une trame
//     de réserve si la taille des blocs de l'hôte n'est pas un multiple de 480 ou si le micro n'est pas à 48 kHz) ;
//   - les 3 réglages de RNNoise :
//       « Seuil de voix » (VAD) : RNNoise estime à chaque trame la probabilité que ce soit de la voix ; sous le seuil
//         (canaux liés) le son est coupé (0 = désactivé) ;
//       « Délai de grâce » : le son reste ouvert ce temps après la dernière trame de voix (pour ne pas couper les fins de mot) ;
//       « Grâce rétroactive » : quand de la voix est détectée, les trames qui la précèdent (jusqu'à 50 ms) sont aussi rouvertes
//         (le début des mots n'est pas mangé) ; cela retarde la sortie d'autant, seulement si le seuil de voix est actif.
//
// Préservation de la voix : RNNoise est appelé via rnnoise_process_frame_ex() avec les réglages NS_* de NoiseSupParams.h (filtre de
// hauteur dosé, gains relevés et plancher de gain adaptés à la voix, relâchement plus lent). NS_VOICE_PRESERVE = 0 : RNNoise d'origine.
//
// NsProcess tourne dans audiodg.exe (temps réel) : aucune allocation, aucun verrou, aucune E/S.
// NsInit / NsFree (hors temps réel) allouent.
#pragma once
#include <stdint.h>
#include <string.h>
#include <math.h>
#include <new>
#include <mutex>

extern "C" {
#include "../third_party/rnnoise/include/rnnoise.h"
}

#include "NoiseSupParams.h"   // bornes des réglages (partagées avec l'application)

namespace ns_detail {

const int   kFrame    = 480;                 // trame RNNoise (48 kHz)
const int   kChunk    = 256;                 // échantillons de l'hôte traités à la fois (borne les tableaux temporaires)
const int   kSegment  = 4096;                // échantillons de l'hôte par segment (un bloc plus grand est découpé)
const int   kRing     = 16384;               // taille des files (puissance de 2)
const int   kMaxCh    = 8;
const int   kQueue    = 12;                  // trames terminées en attente (par canal) au sein d'un chunk
const int   kRetroMax = 5;                   // grâce rétroactive maximale : 5 trames = 50 ms
const int   kRetroQ   = kRetroMax + 1;       // trames retenues par canal (taille de la file de retard)
const int   kGraceMax = 100;                 // délai de grâce maximal : 100 trames = 1000 ms
const int   kTmp      = 4096;                // taille des tableaux temporaires de ré-échantillonnage
const int   kTable    = 128;                 // points de la table du noyau, par échantillon
const int   kZeroX    = 16;                  // passages par zéro de chaque côté du noyau

// Réglages de préservation de la voix transmis à RNNoise (voir NoiseSupParams.h) ; nullptr = RNNoise d'origine
#if NS_VOICE_PRESERVE
static const RNNoiseVoiceOpts kVoiceOpts = { NS_PITCH_AMT, NS_RELEASE, NS_GAMMA_VOICE, NS_FLOOR_NOISE, NS_FLOOR_VOICE, NS_VAD_RELEASE, NS_HI_PROTECT, NS_HI_THRESH_DB };
static const RNNoiseVoiceOpts* const kVoice = &kVoiceOpts;
#else
static const RNNoiseVoiceOpts* const kVoice = nullptr;
#endif

// --- File circulaire de float ---
struct Ring {
    float*   d = nullptr;
    uint32_t rd = 0, wr = 0;
    bool  init() { d = new (std::nothrow) float[kRing](); rd = wr = 0; return d != nullptr; }
    void  free_() { delete[] d; d = nullptr; }
    int   count() const { return (int)(wr - rd); }
    void  push(const float* x, int n) { for (int i = 0; i < n; ++i) d[(wr + i) & (kRing - 1)] = x[i]; wr += n; }
    void  pushZeros(int n)  { for (int i = 0; i < n; ++i) d[(wr + i) & (kRing - 1)] = 0.0f; wr += n; }
    void  pop(float* x, int n) { for (int i = 0; i < n; ++i) x[i] = d[(rd + i) & (kRing - 1)]; rd += n; }
    void  pushFrontZeros(int n) { for (int i = 1; i <= n; ++i) d[(rd - i) & (kRing - 1)] = 0.0f; rd -= n; }
};

// --- Ré-échantillonneur en continu (sinc fenêtré de Hann, phase nulle : aucun retard de contenu) ---
struct Resampler {
    double step = 1.0, pos = 0.0;      // pas (échantillons d'entrée par échantillon de sortie) ; position de la prochaine sortie
    double fc = 1.0;                   // coupure relative à Nyquist de l'entrée (min(1, fsOut / fsIn))
    int    H = 0;                      // demi-largeur du noyau, en échantillons d'entrée
    int    len = 0, cap = 0;
    float* buf = nullptr;
    float* tbl = nullptr;
    int    tblN = 0;

    bool init(double fsIn, double fsOut)
    {
        step = fsIn / fsOut;
        fc   = fsOut < fsIn ? fsOut / fsIn : 1.0;
        H    = (int)ceil((double)kZeroX / fc);
        tblN = 2 * H * kTable + 2;
        tbl  = new (std::nothrow) float[tblN];
        cap  = 2 * H + kTmp + 8;
        buf  = new (std::nothrow) float[cap]();
        if (!tbl || !buf) return false;
        const double PI = 3.14159265358979323846;
        for (int k = 0; k < tblN; ++k) {
            const double t = (double)k / kTable - H;                 // -H ... +H
            const double a = PI * fc * t;
            const double s = fabs(a) < 1e-9 ? 1.0 : sin(a) / a;
            const double w = fabs(t) >= H ? 0.0 : 0.5 + 0.5 * cos(PI * t / H);
            tbl[k] = (float)(fc * s * w);
        }
        len = H; pos = H;               // H zéros d'historique : la première sortie = l'échantillon d'entrée 0
        return true;
    }
    void free_() { delete[] buf; delete[] tbl; buf = nullptr; tbl = nullptr; }

    // n <= kTmp échantillons en entrée ; rend le nombre d'échantillons écrits dans out (taille >= n / step + 2)
    int process(const float* in, int n, float* out)
    {
        if (len + n > cap) return 0;    // ne devrait pas arriver (n <= kTmp)
        memcpy(buf + len, in, sizeof(float) * n);
        len += n;
        int m = 0;
        for (;;) {
            const int i0 = (int)pos;
            if (i0 + H > len - 1) break;
            double acc = 0.0, wsum = 0.0;
            for (int i = i0 - H + 1; i <= i0 + H; ++i) {
                const double t = (double)(i - pos) + H;              // 0 ... 2H
                const double f = t * kTable;
                const int    k = (int)f;
                const double fr = f - k;
                const double h = tbl[k] + (tbl[k + 1] - tbl[k]) * fr;
                acc += h * buf[i]; wsum += h;
            }
            out[m++] = (float)(wsum > 1e-6 ? acc / wsum : acc);
            pos += step;
        }
        int drop = (int)pos - H;        // ce qui ne servira plus
        if (drop > 0) { memmove(buf, buf + drop, sizeof(float) * (len - drop)); len -= drop; pos -= drop; }
        return m;
    }
};

struct Channel {
    DenoiseState* st = nullptr;
    Resampler up, down;
    float acc[kFrame];               // échantillons à 48 kHz en attente d'une trame complète
    int   nAcc = 0;
    float wet[kQueue][kFrame];       // trames traitées (48 kHz, ±1) en attente du filtre de voix
    float vad[kQueue];
    float hq[kRetroQ][kFrame];       // trames retenues avant le filtre de voix (file circulaire, grâce rétroactive)
    Ring  out;                       // sortie à la fréquence de l'hôte
};

} // namespace ns_detail

struct NsDsp {
    float sr = 48000.0f;
    int   ch = 0;
    bool  bypass = true;             // fréquence ou nombre de canaux non pris en charge : le son passe tel quel
    bool  resample = false;
    bool  primed = false;
    int   prime = 0;                 // zéros de réserve au départ (échantillons de l'hôte)
    int   cushion = 0;               // réserve ajoutée en cas de manque (une trame RNNoise)
    float gateOut = 1.0f;            // gain à la fin de la dernière trame émise (le gain varie linéairement dans la trame suivante)
    int   hold = 0;                  // trames de grâce restantes
    int   hh = 0, hn = 0;            // file de retard : index de la plus ancienne trame retenue, nombre de trames retenues
    float hg[ns_detail::kRetroQ] = {};   // gain visé de chaque trame retenue (1 = ouverte, 0 = fermée)
    ns_detail::Channel* c = nullptr;
};

static inline void NsFree(NsDsp* d)
{
    if (!d) return;
    if (d->c) {
        for (int i = 0; i < d->ch; ++i) {
            ns_detail::Channel& k = d->c[i];
            if (k.st) rnnoise_destroy(k.st);
            k.up.free_(); k.down.free_(); k.out.free_();
        }
        delete[] d->c;
        d->c = nullptr;
    }
}

static inline bool NsInit(NsDsp* d, float sampleRate, uint32_t channels)
{
    using namespace ns_detail;
    d->sr = sampleRate; d->ch = (int)channels; d->bypass = true; d->c = nullptr;
    d->gateOut = 1.0f; d->hold = 0; d->hh = d->hn = 0;
    if (channels < 1 || channels > (uint32_t)kMaxCh || !(sampleRate >= 8000.0f && sampleRate <= 192000.0f)) return true;   // bypass
    d->resample = fabsf(sampleRate - 48000.0f) > 0.5f;
    d->c = new (std::nothrow) Channel[channels];
    if (!d->c) return false;
    static std::mutex lock;          // rnnoise_create initialise des tables globales : une seule instance à la fois
    {
        std::lock_guard<std::mutex> g(lock);
        for (int i = 0; i < d->ch; ++i) {
            Channel& k = d->c[i];
            k.st = rnnoise_create(nullptr);
            if (!k.st || !k.out.init()) { NsFree(d); return false; }
            if (d->resample && (!k.up.init(sampleRate, 48000.0) || !k.down.init(48000.0, sampleRate))) { NsFree(d); return false; }
        }
    }
    d->cushion = (int)ceil(kFrame * (double)sampleRate / 48000.0);
    d->bypass = false;
    return true;
}

// buf : échantillons float entrelacés ; vadThr : 0..1 (seuil de voix, 0 = pas de filtre de voix) ;
// graceFrames : trames (10 ms) pendant lesquelles le son reste ouvert après la voix ; retroFrames : trames rouvertes avant la voix
static inline void NsProcess(NsDsp* d, float* buf, uint32_t frames, float vadThr, int graceFrames, int retroFrames)
{
    using namespace ns_detail;
    if (!d || !buf || d->bypass || !d->c) return;
    if (!(vadThr >= 0.0f)) vadThr = 0.0f;
    if (graceFrames < 0) graceFrames = 0;
    if (graceFrames > kGraceMax) graceFrames = kGraceMax;
    if (retroFrames < 0) retroFrames = 0;
    if (retroFrames > kRetroMax) retroFrames = kRetroMax;
    if (vadThr <= 0.0f) retroFrames = 0;      // filtre de voix désactivé : pas de retard supplémentaire
    const int ch = d->ch;

    if (!d->primed) {   // premier appel : réserve de départ selon la taille des blocs de l'hôte
        d->primed = true;
        int P = 0;
        if (d->resample || (frames % kFrame) != 0) {
            P = d->cushion;
            if (d->resample) {
                const Resampler& u = d->c[0].up; const Resampler& w = d->c[0].down;
                P += u.H + (int)ceil(w.H * (double)d->sr / 48000.0) + 4;
            }
        }
        d->prime = P;
        for (int i = 0; i < ch; ++i) d->c[i].out.pushZeros(P);
    }

    float lin[kChunk], l48[kTmp], lout[kTmp];   // sur la pile : plusieurs instances (plusieurs micros) tournent en parallèle

    // Émet la plus ancienne trame retenue : le gain passe linéairement de celui de la trame précédente au sien (10 ms de fondu)
    auto emit = [&]() {
        const float g0 = d->gateOut, g1 = d->hg[d->hh];
        for (int i = 0; i < ch; ++i) {
            Channel& k = d->c[i];
            float* w = k.hq[d->hh];
            if (g0 != 1.0f || g1 != 1.0f) {
                for (int t = 0; t < kFrame; ++t) w[t] *= g0 + (g1 - g0) * ((float)(t + 1) / (float)kFrame);
            }
            if (d->resample) { const int m = k.down.process(w, kFrame, lout); k.out.push(lout, m); }
            else k.out.push(w, kFrame);
        }
        d->gateOut = g1;
        d->hh = (d->hh + 1) % kRetroQ;
        --d->hn;
    };

    uint32_t done = 0;
    while (done < frames) {
        const int seg = (int)((frames - done) < (uint32_t)kSegment ? (frames - done) : (uint32_t)kSegment);
        float* sb = buf + (size_t)done * ch;

        // ---- 1) entrée : chunks de kChunk échantillons ----
        for (int off = 0; off < seg; off += kChunk) {
            const int n = (seg - off) < kChunk ? (seg - off) : kChunk;
            int nQ = 0;                                         // trames terminées dans ce chunk (identique pour tous les canaux)
            for (int i = 0; i < ch; ++i) {
                Channel& k = d->c[i];
                for (int j = 0; j < n; ++j) lin[j] = sb[(size_t)(off + j) * ch + i];
                const float* src = lin; int m = n;
                if (d->resample) { m = k.up.process(lin, n, l48); src = l48; }
                int q = 0;
                for (int j = 0; j < m; ++j) {
                    float v = src[j];
                    if (!(v == v)) v = 0.0f;                    // NaN -> 0 (RNNoise ne s'en remettrait pas)
                    k.acc[k.nAcc++] = v * 32768.0f;
                    if (k.nAcc == kFrame) {
                        float o[kFrame];
                        const float p = rnnoise_process_frame_ex(k.st, o, k.acc, kVoice);
                        k.nAcc = 0;
                        if (q < kQueue) {
                            for (int t = 0; t < kFrame; ++t) k.wet[q][t] = o[t] * (1.0f / 32768.0f);
                            k.vad[q] = p;
                            ++q;
                        }
                    }
                }
                if (i == 0) nQ = q;
            }

            // ---- 2) filtre de voix (canaux liés, grâce, grâce rétroactive) puis sortie à la fréquence de l'hôte ----
            for (int f = 0; f < nQ; ++f) {
                float gNew = 1.0f;
                bool voice = false;
                if (vadThr > 0.0f) {
                    float p = 0.0f;
                    for (int i = 0; i < ch; ++i) if (d->c[i].vad[f] > p) p = d->c[i].vad[f];
                    if (p >= vadThr)      { d->hold = graceFrames; voice = true; }      // voix : le son s'ouvre, la grâce repart
                    else if (d->hold > 0) { --d->hold; }                               // grâce : le son reste ouvert
                    else                  { gNew = 0.0f; }                             // pas de voix : le son est coupé
                } else {
                    d->hold = 0;
                }
                if (voice)   // grâce rétroactive : les trames déjà retenues (jusqu'à 50 ms avant) s'ouvrent aussi
                    for (int j = 0; j < d->hn; ++j) d->hg[(d->hh + j) % kRetroQ] = 1.0f;
                const int slot = (d->hh + d->hn) % kRetroQ;
                for (int i = 0; i < ch; ++i) memcpy(d->c[i].hq[slot], d->c[i].wet[f], sizeof(float) * kFrame);
                d->hg[slot] = gNew;
                ++d->hn;
                while (d->hn > retroFrames) emit();             // la file garde retroFrames trames ; si ce réglage baisse, elle se vide
            }
        }

        // ---- 3) sortie : on rend exactement seg échantillons ----
        for (int i = 0; i < ch; ++i) {
            Channel& k = d->c[i];
            if (k.out.count() < seg) {                          // manque : on recule d'un cran (une trame de réserve de plus)
                const int add = seg - k.out.count() + d->cushion;
                k.out.pushFrontZeros(add);
            }
        }
        for (int i = 0; i < ch; ++i) {
            Channel& k = d->c[i];
            for (int j = 0; j < seg; ) {
                const int n = (seg - j) < kTmp ? (seg - j) : kTmp;
                k.out.pop(l48, n);
                for (int t = 0; t < n; ++t) sb[(size_t)(j + t) * ch + i] = l48[t];
                j += n;
            }
        }
        done += seg;
    }
}
