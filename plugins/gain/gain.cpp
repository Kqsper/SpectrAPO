// gain.dll - plugin SpectrAPO : gain du micro, de -20 dB à +20 dB (les blocs empilés sont dans l'application).
#include "../../common/SpectrAPOPlugin.h"
#include <math.h>
#include <new>
#include <strsafe.h>

#define SPECTRAPO_EXPORT extern "C" __declspec(dllexport)

static const float kMinDb = -20.0f;
static const float kMaxDb = 20.0f;

// ---------------------------------------------------------------------------
// Traitement audio (appelé dans audiodg.exe, temps réel)
// ---------------------------------------------------------------------------
struct GainState {
    uint32_t channels;
    float    current;   // gain linéaire lissé
    float    coef;      // coefficient de lissage (~20 ms) pour éviter les "clics"
    bool     first;
};

SPECTRAPO_EXPORT void SpectrAPO_GetInfo(SpectrAPOInfo* info)
{
    ZeroMemory(info, sizeof(*info));
    info->apiVersion = SPECTRAPO_API_VERSION;
    StringCchCopyW(info->name, 64, L"Gain");
    info->numParams = 1;
    info->defaults[0] = 0.0f;   // 0 dB
}

SPECTRAPO_EXPORT void* SpectrAPO_Create(float sampleRate, uint32_t channels)
{
    GainState* s = new (std::nothrow) GainState();
    if (!s) return nullptr;
    s->channels = channels ? channels : 1;
    s->current = 1.0f;
    s->first = true;
    if (sampleRate < 8000.0f) sampleRate = 48000.0f;
    s->coef = 1.0f - expf(-1.0f / (0.02f * sampleRate));
    return s;
}

SPECTRAPO_EXPORT void SpectrAPO_Destroy(void* inst)
{
    delete static_cast<GainState*>(inst);
}

SPECTRAPO_EXPORT void SpectrAPO_Process(void* inst, float* buf, uint32_t frames, const float* params)
{
    GainState* s = static_cast<GainState*>(inst);
    if (!s || !buf || !params) return;

    float db = params[0];
    if (!(db >= kMinDb)) db = kMinDb;       // gère aussi NaN
    if (db > kMaxDb) db = kMaxDb;
    const float target = powf(10.0f, db / 20.0f);
    if (s->first) { s->current = target; s->first = false; }

    const uint32_t ch = s->channels;
    float g = s->current;
    for (uint32_t f = 0; f < frames; ++f) {
        g += (target - g) * s->coef;
        float* p = buf + (size_t)f * ch;
        for (uint32_t c = 0; c < ch; ++c) {
            float x = p[c] * g;
            if (x > 1.0f) x = 1.0f; else if (x < -1.0f) x = -1.0f;   // évite la saturation dure en aval
            p[c] = x;
        }
    }
    s->current = g;
}
