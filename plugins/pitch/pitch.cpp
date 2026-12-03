// pitch.dll - plugin SpectrAPO : changement de voix (hauteur ET timbre / formants).
//
// Le son est relu à une vitesse différente de celle où il est écrit (ligne à retard à deux têtes de lecture
// qui se fondent l'une dans l'autre) : la hauteur de la voix change, et avec elle les formants, donc le timbre
// (voix de géant / voix de souris), sans changer la durée du son.
//
// Paramètres :
//   0 Voix grave : 0..100   0 = voix très grave (-12 demi-tons), 100 = voix normale
//   1 Voix aiguë : 0..100   0 = voix normale, 100 = voix très aiguë (+12 demi-tons)
//   2 Mode       : 0 = c'est le réglage « grave » qui est appliqué, 1 = c'est le réglage « aigu »
//                  (changé en glissant un des deux curseurs, ou par les raccourcis clavier de l'application)
//
// SpectrAPO_Process tourne dans audiodg.exe (temps réel) : toute la mémoire est allouée dans SpectrAPO_Create.
// Pas de fenêtre de réglage dans le .dll : les curseurs sont dans l'application (SpectrAPO.exe).
#include "../../common/SpectrAPOPlugin.h"
#include <math.h>
#include <new>
#include <string.h>
#include <strsafe.h>

#define SPECTRAPO_EXPORT extern "C" __declspec(dllexport)

enum { P_LOW = 0, P_HIGH, P_MODE, P_COUNT };
static const float kDefault[P_COUNT] = { 50.0f, 50.0f, 0.0f };
static const float kMaxSemitones = 12.0f;                 // une octave vers le grave, une octave vers l'aigu

namespace {

float ClampF(float v, float lo, float hi) { return v != v ? lo : (v < lo ? lo : (v > hi ? hi : v)); }

// Demi-tons correspondant aux réglages (négatif = plus grave)
float SemitonesOf(const float* p)
{
    const float lo = ClampF(p[P_LOW], 0.0f, 100.0f), hi = ClampF(p[P_HIGH], 0.0f, 100.0f);
    const bool high = p[P_MODE] >= 0.5f;
    return high ? kMaxSemitones * hi / 100.0f : -kMaxSemitones * (1.0f - lo / 100.0f);
}

// ---------------------------------------------------------------------------
// Traitement audio
// ---------------------------------------------------------------------------
struct Chan {
    float* buf;      // mémoire circulaire
    int    idx;      // position d'écriture
};

struct PitState {
    uint32_t channels;
    float    fs;
    int      size;       // taille de la mémoire circulaire, en échantillons
    float    win;        // longueur de la fenêtre de fondu, en échantillons
    Chan*    ch;
    float    ratio;      // rapport de hauteur actuel (lissé)
    float    wet;        // part du son modifié (0 quand le réglage est « normal » : pas de filtre en peigne)
    float    d;          // retard de la première tête de lecture (0..win)
    bool     init;
};

} // namespace

SPECTRAPO_EXPORT void SpectrAPO_GetInfo(SpectrAPOInfo* info)
{
    ZeroMemory(info, sizeof(*info));
    info->apiVersion = SPECTRAPO_API_VERSION;
    StringCchCopyW(info->name, 64, L"Pitch");
    info->numParams = P_COUNT;
    for (int i = 0; i < P_COUNT; ++i) info->defaults[i] = kDefault[i];
}

SPECTRAPO_EXPORT void* SpectrAPO_Create(float sampleRate, uint32_t channels)
{
    PitState* s = new (std::nothrow) PitState();
    if (!s) return nullptr;
    s->channels = channels ? channels : 1;
    s->fs = sampleRate < 8000.0f ? 48000.0f : sampleRate;
    s->win = 0.040f * s->fs;                            // fenêtre de 40 ms (bon compromis pour la voix)
    s->size = (int)s->win + 16;
    s->ratio = 1.0f;
    s->ch = new (std::nothrow) Chan[s->channels]();
    if (!s->ch) { delete s; return nullptr; }
    for (uint32_t c = 0; c < s->channels; ++c) {
        s->ch[c].buf = new (std::nothrow) float[(size_t)s->size]();
        if (!s->ch[c].buf) {
            for (uint32_t j = 0; j < c; ++j) delete[] s->ch[j].buf;
            delete[] s->ch; delete s;
            return nullptr;
        }
    }
    return s;
}

SPECTRAPO_EXPORT void SpectrAPO_Destroy(void* inst)
{
    PitState* s = static_cast<PitState*>(inst);
    if (!s) return;
    for (uint32_t c = 0; c < s->channels; ++c) delete[] s->ch[c].buf;
    delete[] s->ch;
    delete s;
}

SPECTRAPO_EXPORT void SpectrAPO_Process(void* inst, float* buf, uint32_t frames, const float* params)
{
    PitState* s = static_cast<PitState*>(inst);
    if (!s || !buf || !params) return;

    const float st = SemitonesOf(params);
    const float ratioT = exp2f(st / 12.0f);
    const float wetT = fabsf(ratioT - 1.0f) > 0.004f ? 1.0f : 0.0f;
    if (!s->init) { s->ratio = ratioT; s->wet = wetT; s->d = 0.0f; s->init = true; }

    const uint32_t nch = s->channels;
    const int size = s->size;
    const float W = s->win;
    const float twoPi = 6.2831853f;

    for (uint32_t f = 0; f < frames; ++f) {
        s->ratio += (ratioT - s->ratio) * 0.002f;       // lissé : pas de « clic » quand on bouge un curseur
        s->wet   += (wetT   - s->wet)   * 0.002f;

        // le retard de lecture évolue de (1 - rapport) par échantillon => la lecture va plus vite / moins vite que l'écriture
        s->d += 1.0f - s->ratio;
        if (s->d >= W) s->d -= W; else if (s->d < 0.0f) s->d += W;
        float d2 = s->d + 0.5f * W;
        if (d2 >= W) d2 -= W;
        const float g1 = 0.5f * (1.0f - cosf(twoPi * s->d / W));   // 0 quand la tête saute : le fondu cache le saut
        const float g2 = 1.0f - g1;

        float* px = buf + (size_t)f * nch;
        for (uint32_t c = 0; c < nch; ++c) {
            Chan& h = s->ch[c];
            const float x = px[c];
            h.buf[h.idx] = x;

            float rp1 = (float)h.idx - s->d - 2.0f; if (rp1 < 0.0f) rp1 += (float)size;
            int a0 = (int)rp1; if (a0 >= size) a0 -= size;
            const float fa = rp1 - (float)a0;
            int a1 = a0 + 1; if (a1 >= size) a1 = 0;
            const float t1 = h.buf[a0] + (h.buf[a1] - h.buf[a0]) * fa;

            float rp2 = (float)h.idx - d2 - 2.0f; if (rp2 < 0.0f) rp2 += (float)size;
            int b0 = (int)rp2; if (b0 >= size) b0 -= size;
            const float fb = rp2 - (float)b0;
            int b1 = b0 + 1; if (b1 >= size) b1 = 0;
            const float t2 = h.buf[b0] + (h.buf[b1] - h.buf[b0]) * fb;

            if (++h.idx >= size) h.idx = 0;

            const float shifted = t1 * g1 + t2 * g2;
            float y = x + (shifted - x) * s->wet;
            if (!(y == y)) y = 0.0f;
            if (y > 1.0f) y = 1.0f; else if (y < -1.0f) y = -1.0f;
            px[c] = y;
        }
    }
}
