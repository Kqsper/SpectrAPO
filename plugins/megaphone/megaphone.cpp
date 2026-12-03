// megaphone.dll - plugin SpectrAPO : mégaphone (voix de porte-voix : bande étroite, nasillarde, saturée).
//
// Paramètres :
//   0 Mix          : part de la voix « mégaphone » mélangée à la voix d'origine (0..100 %, 100 = mégaphone seul)
//   1 Distorsion   : saturation du porte-voix (0..100 %, 80 par défaut)
//   2 Coupe-graves : fréquence en dessous de laquelle les graves sont coupés (200..1200 Hz, 500 par défaut)
//   3 Coupe-aigus  : fréquence au-dessus de laquelle les aigus sont coupés (1500..6000 Hz, 3500 par défaut)
//
// Chaîne : passe-haut (4e ordre) -> bosse nasillarde au milieu de la bande -> saturation (tanh) -> passe-bas (4e ordre).
// SpectrAPO_Process tourne dans audiodg.exe (temps réel) : aucune allocation hors SpectrAPO_Create, pas de latence.
// Pas de fenêtre de réglage dans le .dll : les curseurs sont dans l'application (SpectrAPO.exe).
#include "../../common/SpectrAPOPlugin.h"
#include <math.h>
#include <new>
#include <string.h>
#include <strsafe.h>

#define SPECTRAPO_EXPORT extern "C" __declspec(dllexport)

enum { P_MIX = 0, P_DIST, P_LO, P_HI, P_COUNT };
static const float kDefault[P_COUNT] = { 100.0f, 80.0f,  500.0f, 3500.0f };
static const float kMin[P_COUNT]     = {   0.0f,  0.0f,  200.0f, 1500.0f };
static const float kMax[P_COUNT]     = { 100.0f, 100.0f, 1200.0f, 6000.0f };

namespace {

float Clamp01(float v) { return v != v ? 0.0f : (v < 0.0f ? 0.0f : (v > 1.0f ? 1.0f : v)); }
inline float Flush(float v) { return fabsf(v) < 1e-15f ? 0.0f : v; }   // pas de nombres dénormalisés (CPU)

// Filtre biquad (forme transposée directe II)
struct Bq  { float b0, b1, b2, a1, a2; };
struct BqS { float z1, z2; };

inline float Run(const Bq& q, BqS& s, float x)
{
    const float y = q.b0 * x + s.z1;
    s.z1 = Flush(q.b1 * x - q.a1 * y + s.z2);
    s.z2 = Flush(q.b2 * x - q.a2 * y);
    return y;
}

Bq MakeLP(float fs, float fc, float q)
{
    const float w = 6.2831853f * fc / fs, c = cosf(w), a = sinf(w) / (2.0f * q), a0 = 1.0f + a;
    Bq r;
    r.b0 = (1.0f - c) * 0.5f / a0; r.b1 = (1.0f - c) / a0; r.b2 = r.b0;
    r.a1 = -2.0f * c / a0;         r.a2 = (1.0f - a) / a0;
    return r;
}

Bq MakeHP(float fs, float fc, float q)
{
    const float w = 6.2831853f * fc / fs, c = cosf(w), a = sinf(w) / (2.0f * q), a0 = 1.0f + a;
    Bq r;
    r.b0 = (1.0f + c) * 0.5f / a0; r.b1 = -(1.0f + c) / a0; r.b2 = r.b0;
    r.a1 = -2.0f * c / a0;         r.a2 = (1.0f - a) / a0;
    return r;
}

Bq MakePeak(float fs, float fc, float q, float gainDb)
{
    const float A = powf(10.0f, gainDb / 40.0f), w = 6.2831853f * fc / fs, c = cosf(w), a = sinf(w) / (2.0f * q), a0 = 1.0f + a / A;
    Bq r;
    r.b0 = (1.0f + a * A) / a0; r.b1 = -2.0f * c / a0; r.b2 = (1.0f - a * A) / a0;
    r.a1 = -2.0f * c / a0;      r.a2 = (1.0f - a / A) / a0;
    return r;
}

struct Chan { BqS hp1, hp2, pk, lp1, lp2; };

struct MegaState {
    uint32_t channels;
    float    fs;
    Chan*    ch;
    float    mix, dist;   // valeurs lissées par échantillon (pas de « clics » quand on bouge un curseur)
    float    lo, hi;      // fréquences lissées par bloc
    bool     init;
};

} // namespace

SPECTRAPO_EXPORT void SpectrAPO_GetInfo(SpectrAPOInfo* info)
{
    ZeroMemory(info, sizeof(*info));
    info->apiVersion = SPECTRAPO_API_VERSION;
    StringCchCopyW(info->name, 64, L"Mégaphone");
    info->numParams = P_COUNT;
    for (int i = 0; i < P_COUNT; ++i) info->defaults[i] = kDefault[i];
}

SPECTRAPO_EXPORT void* SpectrAPO_Create(float sampleRate, uint32_t channels)
{
    MegaState* s = new (std::nothrow) MegaState();
    if (!s) return nullptr;
    s->channels = channels ? channels : 1;
    s->fs = sampleRate < 8000.0f ? 48000.0f : sampleRate;
    s->ch = new (std::nothrow) Chan[s->channels]();
    if (!s->ch) { delete s; return nullptr; }
    return s;
}

SPECTRAPO_EXPORT void SpectrAPO_Destroy(void* inst)
{
    MegaState* s = static_cast<MegaState*>(inst);
    if (!s) return;
    delete[] s->ch;
    delete s;
}

SPECTRAPO_EXPORT void SpectrAPO_Process(void* inst, float* buf, uint32_t frames, const float* params)
{
    MegaState* s = static_cast<MegaState*>(inst);
    if (!s || !buf || !params) return;

    const float mixT  = Clamp01(params[P_MIX] / 100.0f);
    const float distT = Clamp01(params[P_DIST] / 100.0f);
    float loT = params[P_LO]; if (!(loT >= kMin[P_LO])) loT = kMin[P_LO]; if (loT > kMax[P_LO]) loT = kMax[P_LO];
    float hiT = params[P_HI]; if (!(hiT >= kMin[P_HI])) hiT = kMin[P_HI]; if (hiT > kMax[P_HI]) hiT = kMax[P_HI];
    if (!s->init) { s->mix = mixT; s->dist = distT; s->lo = loT; s->hi = hiT; s->init = true; }
    s->lo += (loT - s->lo) * 0.25f;     // lissage par bloc
    s->hi += (hiT - s->hi) * 0.25f;

    const float fmax = 0.45f * s->fs;
    const float lo = s->lo < fmax ? s->lo : fmax;
    float hi = s->hi < fmax ? s->hi : fmax;
    if (hi < lo * 1.5f) hi = lo * 1.5f < fmax ? lo * 1.5f : fmax;
    const Bq hpA = MakeHP(s->fs, lo, 0.5412f), hpB = MakeHP(s->fs, lo, 1.3066f);      // Butterworth 4e ordre
    const Bq lpA = MakeLP(s->fs, hi, 0.5412f), lpB = MakeLP(s->fs, hi, 1.3066f);
    const Bq pk  = MakePeak(s->fs, sqrtf(lo * hi), 1.2f, 6.0f);                        // bosse nasillarde au milieu de la bande

    const uint32_t nch = s->channels;
    for (uint32_t f = 0; f < frames; ++f) {
        s->mix  += (mixT  - s->mix)  * 0.002f;
        s->dist += (distT - s->dist) * 0.002f;
        const float g = 1.0f + 24.0f * s->dist * s->dist;     // gain avant saturation : 1 (propre) .. 25 (très saturé)

        float* px = buf + (size_t)f * nch;
        for (uint32_t c = 0; c < nch; ++c) {
            Chan& h = s->ch[c];
            const float x = px[c];

            float w = Run(hpB, h.hp2, Run(hpA, h.hp1, x));   // coupe les graves
            w = Run(pk, h.pk, w);                             // nasillard
            w = tanhf(w * g);                                 // saturation du porte-voix
            w = Run(lpB, h.lp2, Run(lpA, h.lp1, w));         // coupe les aigus (après la saturation : adoucit aussi les harmoniques)
            w *= 0.5f;

            float y = x + (w - x) * s->mix;
            if (!(y == y)) y = 0.0f;
            if (y > 1.0f) y = 1.0f; else if (y < -1.0f) y = -1.0f;
            px[c] = y;
        }
    }
}
