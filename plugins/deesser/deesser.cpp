// deesser.dll - plugin SpectrAPO : De-esser (réduit les « sssss » trop forts de la voix).
//
// Principe (SPLIT-BAND) : un filtre de séparation (crossover Linkwitz-Riley 4e ordre, 24 dB/octave) coupe le son en deux :
// les graves/médiums (sous la fréquence de coupure) et les aigus (au-dessus, là où sont les « s »). Seule la bande aiguë est
// compressée quand son niveau dépasse le seuil, puis les deux bandes sont rassemblées : le corps de la voix n'est jamais touché.
// (Les deux bandes recollées donnent exactement le son d'origine quand il n'y a pas de réduction.)
//
// Paramètres :
//   0 Seuil          : niveau (dBFS) de la bande aiguë au-dessus duquel on réduit (-70..-10 dB)
//   1 Fréquence      : fréquence de coupure entre les deux bandes (4000..10000 Hz) ; la bande aiguë est celle au-dessus
//   2 Réduction max  : réduction maximale appliquée (0..24 dB)
//
// SpectrAPO_Process tourne dans audiodg.exe (temps réel) : aucune allocation, aucun verrou, aucune E/S, aucun thread.
// Pas de fenêtre de réglage dans le .dll : les curseurs sont dans l'application (SpectrAPO.exe).
#include "../../common/SpectrAPOPlugin.h"
#include <math.h>
#include <new>
#include <string.h>
#include <strsafe.h>

#define SPECTRAPO_EXPORT extern "C" __declspec(dllexport)

enum { P_THR = 0, P_FREQ, P_RED, P_COUNT };
static const float kDefault[P_COUNT] = { -40.0f, 5000.0f, 16.0f };

namespace {

inline float Flush(float v) { return fabsf(v) < 1e-15f ? 0.0f : v; }   // pas de nombres dénormalisés (CPU)

// ---------------------------------------------------------------------------
// Traitement audio
// ---------------------------------------------------------------------------
const int   kMaxCh = 16;
const float kQ = 0.70710678f;     // Butterworth (2 filtres en série = Linkwitz-Riley 4e ordre)
const float kRatio = 6.0f;         // taux de compression de la bande
const float kKnee = 3.0f;          // demi-largeur du coude (dB)

struct Bq { float z1, z2; };

struct DsState {
    uint32_t channels;
    float    fs;
    Bq*      bq;                   // 4 filtres par canal : passe-haut x2 (bande aiguë) et passe-bas x2 (bande grave)
    Bq*      lp;                   // un filtre passe-bas par canal (le corps de la voix : sert à reconnaître un vrai « s »)
    float    lb0, lb1, la1, la2;   // passe-bas : b2 = b0
    float    lowEnv, aLowRel;
    float    xh0, xl0, xa1, xa2;   // crossover : passe-haut b0 (b1 = -2 b0), passe-bas b0 (b1 = 2 b0), dénominateur commun
    float    lastFreq;
    float    env;                  // enveloppe du détecteur (linéaire)
    float    grDb;                 // réduction lissée (dB)
    float    aEnvAtt, aEnvRel, aGrAtt, aGrRel;
};

void SetBand(DsState* s, float f)
{
    const float maxF = 0.45f * s->fs;
    if (f > maxF) f = maxF;
    if (f < 1000.0f) f = 1000.0f;
    const float w0 = 6.2831853f * f / s->fs;
    const float alpha = sinf(w0) / (2.0f * kQ);
    const float cw = cosf(w0);
    const float a0 = 1.0f + alpha;
    s->xh0 = (1.0f + cw) * 0.5f / a0;
    s->xl0 = (1.0f - cw) * 0.5f / a0;
    s->xa1 = -2.0f * cw / a0;
    s->xa2 = (1.0f - alpha) / a0;
    s->lastFreq = f;
    // passe-bas à ~40 % de la fréquence de la bande (2,6 kHz pour 6,5 kHz)
    float lf = 0.4f * f; if (lf < 1500.0f) lf = 1500.0f;
    const float wl = 6.2831853f * lf / s->fs;
    const float al = sinf(wl) / (2.0f * 0.7071f), cl = cosf(wl), a0l = 1.0f + al;
    s->lb0 = (1.0f - cl) * 0.5f / a0l;
    s->lb1 = (1.0f - cl) / a0l;
    s->la1 = -2.0f * cl / a0l;
    s->la2 = (1.0f - al) / a0l;
}

} // namespace

SPECTRAPO_EXPORT void SpectrAPO_GetInfo(SpectrAPOInfo* info)
{
    ZeroMemory(info, sizeof(*info));
    info->apiVersion = SPECTRAPO_API_VERSION;
    StringCchCopyW(info->name, 64, L"De-esser");
    info->numParams = P_COUNT;
    for (int i = 0; i < P_COUNT; ++i) info->defaults[i] = kDefault[i];
}

SPECTRAPO_EXPORT void* SpectrAPO_Create(float sampleRate, uint32_t channels)
{
    DsState* s = new (std::nothrow) DsState();
    if (!s) return nullptr;
    s->channels = channels ? channels : 1;
    s->fs = sampleRate < 8000.0f ? 48000.0f : sampleRate;
    s->bq = new (std::nothrow) Bq[(size_t)s->channels * 4]();
    s->lp = new (std::nothrow) Bq[s->channels]();
    if (!s->bq || !s->lp) { delete[] s->bq; delete[] s->lp; delete s; return nullptr; }
    s->aLowRel = 1.0f - expf(-1.0f / (s->fs * 0.040f));
    s->aEnvAtt = 1.0f - expf(-1.0f / (s->fs * 0.0003f));   // détecteur : attaque 0,3 ms
    s->aEnvRel = 1.0f - expf(-1.0f / (s->fs * 0.020f));    //              relâchement 20 ms
    s->aGrAtt  = 1.0f - expf(-1.0f / (s->fs * 0.0010f));   // réduction : attaque 1 ms
    s->aGrRel  = 1.0f - expf(-1.0f / (s->fs * 0.030f));    //             relâchement 30 ms
    SetBand(s, kDefault[P_FREQ]);
    return s;
}

SPECTRAPO_EXPORT void SpectrAPO_Destroy(void* inst)
{
    DsState* s = static_cast<DsState*>(inst);
    if (!s) return;
    delete[] s->bq;
    delete[] s->lp;
    delete s;
}

SPECTRAPO_EXPORT void SpectrAPO_Process(void* inst, float* buf, uint32_t frames, const float* params)
{
    DsState* s = static_cast<DsState*>(inst);
    if (!s || !buf || !params) return;

    float thr = params[P_THR];  if (!(thr >= -80.0f)) thr = -80.0f; if (thr > 0.0f) thr = 0.0f;
    float fq  = params[P_FREQ]; if (!(fq >= 1000.0f)) fq = 1000.0f; if (fq > 20000.0f) fq = 20000.0f;
    float mr  = params[P_RED];  if (!(mr >= 0.0f)) mr = 0.0f;       if (mr > 30.0f) mr = 30.0f;
    if (fq != s->lastFreq) SetBand(s, fq);

    const uint32_t nch = s->channels;
    const uint32_t pc = nch < (uint32_t)kMaxCh ? nch : (uint32_t)kMaxCh;
    const float xh0 = s->xh0, xl0 = s->xl0, xa1 = s->xa1, xa2 = s->xa2;
    auto biq = [](Bq& q, float b0, float b1, float a1, float a2, float x) {
        const float y = b0 * x + q.z1;
        q.z1 = Flush(b1 * x - a1 * y + q.z2);
        q.z2 = Flush(b0 * x - a2 * y);
        return y;
    };
    const float kslope = 1.0f - 1.0f / kRatio;
    const float kneeLin = expf((thr - kKnee) * 0.11512925f);   // en dessous : aucune réduction, inutile de calculer les dB

    for (uint32_t f = 0; f < frames; ++f) {
        float* px = buf + (size_t)f * nch;
        float hi[kMaxCh], lo[kMaxCh];
        float lvl = 0.0f, low = 0.0f;
        for (uint32_t c = 0; c < pc; ++c) {                      // bande des « s » de chaque canal
            Bq* q = s->bq + (size_t)c * 4;
            const float x = px[c];
            const float y = biq(q[1], xh0, -2.0f * xh0, xa1, xa2, biq(q[0], xh0, -2.0f * xh0, xa1, xa2, x));   // bande aiguë (passe-haut LR4)
            lo[c] = biq(q[3], xl0, 2.0f * xl0, xa1, xa2, biq(q[2], xl0, 2.0f * xl0, xa1, xa2, x));            // bande grave (passe-bas LR4)
            hi[c] = y;
            const float a = fabsf(y);
            if (a > lvl) lvl = a;                                // détection liée : le canal le plus fort décide
            Bq& ql = s->lp[c];                                   // corps de la voix (graves / médiums)
            const float yl = s->lb0 * x + ql.z1;
            ql.z1 = Flush(s->lb1 * x - s->la1 * yl + ql.z2);
            ql.z2 = Flush(s->lb0 * x - s->la2 * yl);
            const float al = fabsf(yl);
            if (al > low) low = al;
        }
        s->lowEnv += (low - s->lowEnv) * (low > s->lowEnv ? s->aEnvAtt : s->aLowRel);
        s->lowEnv = Flush(s->lowEnv);
        s->env += (lvl - s->env) * (lvl > s->env ? s->aEnvAtt : s->aEnvRel);
        s->env = Flush(s->env);
        const bool quiet = (s->env + 1e-7f) < kneeLin;           // bande aiguë sous le seuil (moins le coude) : réduction nulle
        const float lvlDb = quiet ? -140.0f : 20.0f * log10f(s->env + 1e-7f);   // sous le seuil : pas de calcul en dB
        // Un vrai « s » a une bande aiguë forte par rapport au corps de la voix. Une voyelle (graves / médiums forts) n'est pas touchée :
        // poids 0 quand la bande est 10 dB (ou plus) sous le corps de la voix, 1 quand elle l'égale ou le dépasse.
        float wsib = 0.0f;
        if (!quiet) {
            const float lowDb = 20.0f * log10f(s->lowEnv + 1e-7f);
            wsib = (lvlDb - lowDb + 10.0f) * 0.1f;
            wsib = wsib < 0.0f ? 0.0f : (wsib > 1.0f ? 1.0f : wsib);
        }

        // réduction voulue (compression avec un petit coude), limitée à « Réduction max »
        const float over = lvlDb - thr;
        float target = 0.0f;
        if (!quiet) {
            if (over >= kKnee)       target = kslope * over;
            else if (over > -kKnee)  target = kslope * (over + kKnee) * (over + kKnee) / (4.0f * kKnee);
        }
        target *= wsib;
        if (target > mr) target = mr;
        s->grDb += (target - s->grDb) * (target > s->grDb ? s->aGrAtt : s->aGrRel);
        s->grDb = Flush(s->grDb);

        const float g = s->grDb > 0.01f ? expf(-s->grDb * 0.11512925f) : 1.0f;   // 10^(-gr/20)
        for (uint32_t c = 0; c < pc; ++c) {
            float y = lo[c] + hi[c] * g;   // les deux bandes sont rassemblées : seule la bande aiguë est baissée
            if (!(y == y)) y = 0.0f;
            if (y > 1.0f) y = 1.0f; else if (y < -1.0f) y = -1.0f;
            px[c] = y;
        }
    }
}
