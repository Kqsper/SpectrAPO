// reverb.dll - plugin SpectrAPO : réverbération (algorithme de type Freeverb : 8 filtres en peigne + 4 passe-tout par canal).
//
// Paramètres (0..100) :
//   0 Mix          : quantité de réverbération (0 = son sec, 100 = réverbération seule)
//   1 Taille       : longueur de la queue de réverbération
//   2 Amortissement: adoucit les aigus de la queue (plus haut = plus sourd)
//   3 Pré-délai    : retard avant la réverbération, en millisecondes (0..100 ms)
//
// SpectrAPO_Process tourne dans audiodg.exe (temps réel) : toute la mémoire est allouée dans SpectrAPO_Create.
// Pas de fenêtre de réglage dans le .dll : les curseurs sont dans l'application (SpectrAPO.exe).
#include "../../common/SpectrAPOPlugin.h"
#include <math.h>
#include <new>
#include <string.h>
#include <strsafe.h>

#define SPECTRAPO_EXPORT extern "C" __declspec(dllexport)

enum { P_MIX = 0, P_SIZE, P_DAMP, P_PRE, P_COUNT };
static const float kDefault[P_COUNT] = { 35.0f, 50.0f, 10.0f, 0.0f };

namespace {

float Clamp01(float v) { return v != v ? 0.0f : (v < 0.0f ? 0.0f : (v > 1.0f ? 1.0f : v)); }

// ---------------------------------------------------------------------------
// Traitement audio
// ---------------------------------------------------------------------------
const int kNComb = 8, kNAll = 4, kSpread = 23;
const int kCombLen[kNComb] = { 1116, 1188, 1277, 1356, 1422, 1491, 1557, 1617 };   // réglages Freeverb à 44,1 kHz
const int kAllLen[kNAll]   = { 556, 441, 341, 225 };

struct Chan {
    float* mem;
    float* comb[kNComb]; int combSize[kNComb], combIdx[kNComb]; float combStore[kNComb];
    float* ap[kNAll];    int apSize[kNAll],    apIdx[kNAll];
    float* pre;          int preSize,          preIdx;
};

struct RevState {
    uint32_t channels;
    float    fs;
    Chan*    ch;
    float    mix;      // mix lissé (évite les « clics » quand on bouge le curseur)
    float    fb;       // contre-réaction des peignes (lissée)
    float    damp;     // amortissement (lissé)
    bool     init;
};

inline float Flush(float v) { return fabsf(v) < 1e-15f ? 0.0f : v; }   // pas de nombres dénormalisés (CPU)

} // namespace

SPECTRAPO_EXPORT void SpectrAPO_GetInfo(SpectrAPOInfo* info)
{
    ZeroMemory(info, sizeof(*info));
    info->apiVersion = SPECTRAPO_API_VERSION;
    StringCchCopyW(info->name, 64, L"Reverb");
    info->numParams = P_COUNT;
    for (int i = 0; i < P_COUNT; ++i) info->defaults[i] = kDefault[i];
}

SPECTRAPO_EXPORT void* SpectrAPO_Create(float sampleRate, uint32_t channels)
{
    RevState* s = new (std::nothrow) RevState();
    if (!s) return nullptr;
    s->channels = channels ? channels : 1;
    s->fs = sampleRate < 8000.0f ? 48000.0f : sampleRate;
    s->ch = new (std::nothrow) Chan[s->channels]();
    if (!s->ch) { delete s; return nullptr; }

    const float k = s->fs / 44100.0f;
    const int preSize = (int)(0.1f * s->fs) + 4;
    for (uint32_t c = 0; c < s->channels; ++c) {
        Chan& h = s->ch[c];
        const int spread = kSpread * (int)(c & 1);
        size_t total = (size_t)preSize;
        for (int i = 0; i < kNComb; ++i) { h.combSize[i] = (int)(kCombLen[i] * k + 0.5f) + spread; total += (size_t)h.combSize[i]; }
        for (int i = 0; i < kNAll;  ++i) { h.apSize[i]   = (int)(kAllLen[i] * k + 0.5f) + spread;  total += (size_t)h.apSize[i]; }
        h.mem = new (std::nothrow) float[total]();
        if (!h.mem) {
            for (uint32_t j = 0; j < c; ++j) delete[] s->ch[j].mem;
            delete[] s->ch; delete s;
            return nullptr;
        }
        float* p = h.mem;
        for (int i = 0; i < kNComb; ++i) { h.comb[i] = p; p += h.combSize[i]; }
        for (int i = 0; i < kNAll;  ++i) { h.ap[i] = p;   p += h.apSize[i]; }
        h.pre = p; h.preSize = preSize;
    }
    return s;
}

SPECTRAPO_EXPORT void SpectrAPO_Destroy(void* inst)
{
    RevState* s = static_cast<RevState*>(inst);
    if (!s) return;
    for (uint32_t c = 0; c < s->channels; ++c) delete[] s->ch[c].mem;
    delete[] s->ch;
    delete s;
}

SPECTRAPO_EXPORT void SpectrAPO_Process(void* inst, float* buf, uint32_t frames, const float* params)
{
    RevState* s = static_cast<RevState*>(inst);
    if (!s || !buf || !params) return;

    const float mixT  = Clamp01(params[P_MIX] / 100.0f);
    const float fbT   = 0.70f + 0.26f * Clamp01(params[P_SIZE] / 100.0f);
    const float dampT = 0.40f * Clamp01(params[P_DAMP] / 100.0f);
    float preMs = params[P_PRE]; if (!(preMs >= 0.0f)) preMs = 0.0f; if (preMs > 100.0f) preMs = 100.0f;
    int preSamples = (int)(preMs * 0.001f * s->fs);
    if (preSamples > s->ch[0].preSize - 1) preSamples = s->ch[0].preSize - 1;

    if (!s->init) { s->mix = mixT; s->fb = fbT; s->damp = dampT; s->init = true; }

    const uint32_t nch = s->channels;
    for (uint32_t f = 0; f < frames; ++f) {
        s->mix  += (mixT  - s->mix)  * 0.002f;
        s->fb   += (fbT   - s->fb)   * 0.002f;
        s->damp += (dampT - s->damp) * 0.002f;
        const float dry = 1.0f - s->mix, wetG = s->mix * 1.5f;
        const float d1 = 1.0f - s->damp;

        float* px = buf + (size_t)f * nch;
        for (uint32_t c = 0; c < nch; ++c) {
            Chan& h = s->ch[c];
            const float x = px[c];

            // pré-délai
            float in = x;
            if (preSamples > 0) {
                h.pre[h.preIdx] = x;
                int rd = h.preIdx - preSamples; if (rd < 0) rd += h.preSize;
                in = h.pre[rd];
            }
            if (++h.preIdx >= h.preSize) h.preIdx = 0;

            // 8 peignes en parallèle
            const float input = in * 0.015f;
            float sum = 0.0f;
            for (int i = 0; i < kNComb; ++i) {
                float* b = h.comb[i];
                const int ix = h.combIdx[i];
                const float out = b[ix];
                h.combStore[i] = Flush(out * d1 + h.combStore[i] * s->damp);
                b[ix] = Flush(input + h.combStore[i] * s->fb);
                if (++h.combIdx[i] >= h.combSize[i]) h.combIdx[i] = 0;
                sum += out;
            }
            // 4 passe-tout en série
            for (int i = 0; i < kNAll; ++i) {
                float* b = h.ap[i];
                const int ix = h.apIdx[i];
                const float bo = b[ix];
                const float out = -sum + bo;
                b[ix] = Flush(sum + bo * 0.5f);
                if (++h.apIdx[i] >= h.apSize[i]) h.apIdx[i] = 0;
                sum = out;
            }

            float y = x * dry + sum * wetG;
            if (!(y == y)) y = 0.0f;
            if (y > 1.0f) y = 1.0f; else if (y < -1.0f) y = -1.0f;
            px[c] = y;
        }
    }
}
