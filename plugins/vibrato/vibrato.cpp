// vibrato.dll - plugin SpectrAPO : vibrato de la voix (la hauteur de la voix monte et descend en cadence).
//
// Paramètres :
//   0 Vitesse             : vitesse du vibrato (0.5..15 Hz, 3.5 Hz par défaut)
//   1 Puissance du formant : force du vibrato sur la voix (0..100 %, 100 par défaut ; 100 % = la hauteur oscille de ±300 centièmes de ton)
//
// Principe : la voix est relue dans une ligne à retard dont la longueur oscille (oscillateur sinusoïdal lent). Relire le son plus vite
// puis plus lentement fait monter puis descendre la hauteur ; comme pour le plugin Pitch, les formants (le timbre de la voix) suivent la
// hauteur : plus la puissance est forte, plus la voix « tremble » en hauteur ET en timbre. Le vibrato est toujours à 100 % de voix traitée.
// Le retard moyen est de ~8 ms à 100 % / 3.5 Hz (jusqu'à ~55 ms aux réglages extrêmes : 100 % et 0.5 Hz) ; aucun retard à 0 %.
//
// SpectrAPO_Process tourne dans audiodg.exe (temps réel) : toute la mémoire est allouée dans SpectrAPO_Create.
// Pas de fenêtre de réglage dans le .dll : les curseurs sont dans l'application (SpectrAPO.exe).
#include "../../common/SpectrAPOPlugin.h"
#include <math.h>
#include <new>
#include <string.h>
#include <strsafe.h>

#define SPECTRAPO_EXPORT extern "C" __declspec(dllexport)

enum { P_SPEED = 0, P_DEPTH, P_COUNT };
static const float kDefault[P_COUNT] = {  3.5f, 100.0f };
static const float kMin[P_COUNT]     = {  0.5f,   0.0f };
static const float kMax[P_COUNT]     = { 15.0f, 100.0f };
static const float kMaxCents         = 300.0f;              // oscillation de la hauteur à 100 % : ±300 centièmes de ton (±3 demi-tons)
static const float kMaxDelayMs       = 128.0f;               // taille de la ligne à retard (largement au-dessus du retard maximal)

namespace {

float Clamp(float v, float lo, float hi) { return v != v ? lo : (v < lo ? lo : (v > hi ? hi : v)); }
inline float Flush(float v) { return fabsf(v) < 1e-15f ? 0.0f : v; }   // pas de nombres dénormalisés (CPU)

struct VibState {
    uint32_t channels;
    float    fs;
    int      size, mask;   // taille (puissance de 2) de la mémoire circulaire de chaque canal
    float*   buf;          // channels * size échantillons
    int      w;            // position d'écriture (commune à tous les canaux)
    float    phase;        // phase de l'oscillateur (0..2π)
    float    speed, depth; // valeurs lissées par échantillon (pas de « clics » quand on bouge un curseur)
    bool     init;
};

// Interpolation cubique (Catmull-Rom) entre x1 et x2
inline float Hermite(float x0, float x1, float x2, float x3, float f)
{
    const float c1 = 0.5f * (x2 - x0);
    const float c2 = x0 - 2.5f * x1 + 2.0f * x2 - 0.5f * x3;
    const float c3 = 0.5f * (x3 - x0) + 1.5f * (x1 - x2);
    return ((c3 * f + c2) * f + c1) * f + x1;
}

} // namespace

SPECTRAPO_EXPORT void SpectrAPO_GetInfo(SpectrAPOInfo* info)
{
    ZeroMemory(info, sizeof(*info));
    info->apiVersion = SPECTRAPO_API_VERSION;
    StringCchCopyW(info->name, 64, L"Vibrato");
    info->numParams = P_COUNT;
    for (int i = 0; i < P_COUNT; ++i) info->defaults[i] = kDefault[i];
}

SPECTRAPO_EXPORT void* SpectrAPO_Create(float sampleRate, uint32_t channels)
{
    VibState* s = new (std::nothrow) VibState();
    if (!s) return nullptr;
    s->channels = channels ? channels : 1;
    s->fs = sampleRate < 8000.0f ? 48000.0f : sampleRate;
    int size = 256;
    while (size < (int)(s->fs * kMaxDelayMs * 0.001f) + 8) size <<= 1;
    s->size = size; s->mask = size - 1;
    s->buf = new (std::nothrow) float[(size_t)size * s->channels]();
    if (!s->buf) { delete s; return nullptr; }
    return s;
}

SPECTRAPO_EXPORT void SpectrAPO_Destroy(void* inst)
{
    VibState* s = static_cast<VibState*>(inst);
    if (!s) return;
    delete[] s->buf;
    delete s;
}

SPECTRAPO_EXPORT void SpectrAPO_Process(void* inst, float* buf, uint32_t frames, const float* params)
{
    VibState* s = static_cast<VibState*>(inst);
    if (!s || !buf || !params) return;

    const float speedT = Clamp(params[P_SPEED], kMin[P_SPEED], kMax[P_SPEED]);
    const float depthT = Clamp(params[P_DEPTH] / 100.0f, 0.0f, 1.0f);
    if (!s->init) { s->speed = speedT; s->depth = depthT; s->init = true; }

    const uint32_t nch = s->channels;
    const int mask = s->mask, size = s->size;
    const float twoPi = 6.2831853f;
    for (uint32_t f = 0; f < frames; ++f) {
        s->speed += (speedT - s->speed) * 0.002f;
        s->depth += (depthT - s->depth) * 0.002f;
        s->phase += twoPi * s->speed / s->fs;
        if (s->phase >= twoPi) s->phase -= twoPi;

        // Oscillation du retard : d(t) = 2 + A (1 + sin) échantillons. La hauteur varie de -d'(t) : pour une oscillation de c centièmes
        // de ton à la vitesse v, A = c * ln2/1200 / (2π v) secondes (le « 2 » garde de la place pour l'interpolation cubique).
        const float cents = s->depth * kMaxCents;
        const float amp   = cents * 0.000577623f / (twoPi * s->speed) * s->fs;   // en échantillons
        const float d     = 2.0f + amp * (1.0f + sinf(s->phase));

        const int   w  = s->w;
        const float t  = (float)w - d;
        const int   i1 = (int)floorf(t);
        const float fr = t - (float)i1;

        float* px = buf + (size_t)f * nch;
        for (uint32_t c = 0; c < nch; ++c) {
            float* b = s->buf + (size_t)c * size;
            const float x = px[c];
            b[w] = Flush(x == x ? x : 0.0f);
            float y = Hermite(b[(i1 - 1) & mask], b[i1 & mask], b[(i1 + 1) & mask], b[(i1 + 2) & mask], fr);
            if (!(y == y)) y = 0.0f;
            if (y > 1.0f) y = 1.0f; else if (y < -1.0f) y = -1.0f;
            px[c] = y;
        }
        s->w = (w + 1) & mask;
    }
}
