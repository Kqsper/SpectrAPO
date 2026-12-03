// delay.dll - plugin SpectrAPO : écho / delay (retard avec répétitions).
//
// Paramètres :
//   0 Mix           : niveau des échos ajoutés au son d'origine (0..100 %, 100 = écho aussi fort que la voix)
//   1 Temps         : durée entre deux échos, en millisecondes (20..1000 ms)
//   2 Répétitions   : nombre d'échos qui se suivent (contre-réaction, 0..90 %)
//   3 Amortissement : adoucit les aigus à chaque répétition (0..100 %, plus haut = échos plus sourds)
//
// SpectrAPO_Process tourne dans audiodg.exe (temps réel) : toute la mémoire est allouée dans SpectrAPO_Create.
// Pas de fenêtre de réglage dans le .dll : les curseurs sont dans l'application (SpectrAPO.exe).
#include "../../common/SpectrAPOPlugin.h"
#include <math.h>
#include <new>
#include <string.h>
#include <strsafe.h>

#define SPECTRAPO_EXPORT extern "C" __declspec(dllexport)

enum { P_MIX = 0, P_TIME, P_FB, P_DAMP, P_COUNT };
static const float kDefault[P_COUNT] = { 25.0f, 230.0f, 35.0f, 40.0f };

namespace {

float Clamp01(float v) { return v != v ? 0.0f : (v < 0.0f ? 0.0f : (v > 1.0f ? 1.0f : v)); }

// ---------------------------------------------------------------------------
// Traitement audio
// ---------------------------------------------------------------------------
struct Chan {
    float* buf;      // ligne à retard (mémoire circulaire)
    int    idx;      // position d'écriture
    float  lp;       // état du filtre passe-bas de la boucle (amortissement)
};

struct DelState {
    uint32_t channels;
    float    fs;
    int      size;       // taille de la ligne à retard, en échantillons
    Chan*    ch;
    float    mix;        // valeurs lissées (évite les « clics » quand on bouge un curseur)
    float    fb;
    float    damp;
    float    time;       // retard actuel en échantillons (lissé : l'écho glisse au lieu de sauter)
    bool     init;
};

inline float Flush(float v) { return fabsf(v) < 1e-15f ? 0.0f : v; }   // pas de nombres dénormalisés (CPU)

} // namespace

SPECTRAPO_EXPORT void SpectrAPO_GetInfo(SpectrAPOInfo* info)
{
    ZeroMemory(info, sizeof(*info));
    info->apiVersion = SPECTRAPO_API_VERSION;
    StringCchCopyW(info->name, 64, L"Delay");
    info->numParams = P_COUNT;
    for (int i = 0; i < P_COUNT; ++i) info->defaults[i] = kDefault[i];
}

SPECTRAPO_EXPORT void* SpectrAPO_Create(float sampleRate, uint32_t channels)
{
    DelState* s = new (std::nothrow) DelState();
    if (!s) return nullptr;
    s->channels = channels ? channels : 1;
    s->fs = sampleRate < 8000.0f ? 48000.0f : sampleRate;
    s->size = (int)(1.0f * s->fs) + 8;                 // 1 s maximum + marge pour l'interpolation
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
    DelState* s = static_cast<DelState*>(inst);
    if (!s) return;
    for (uint32_t c = 0; c < s->channels; ++c) delete[] s->ch[c].buf;
    delete[] s->ch;
    delete s;
}

SPECTRAPO_EXPORT void SpectrAPO_Process(void* inst, float* buf, uint32_t frames, const float* params)
{
    DelState* s = static_cast<DelState*>(inst);
    if (!s || !buf || !params) return;

    const float mixT  = Clamp01(params[P_MIX] / 100.0f);
    float fbT = Clamp01(params[P_FB] / 100.0f); if (fbT > 0.90f) fbT = 0.90f;   // jamais >= 1 : les échos finissent toujours par s'éteindre
    const float dampT = 0.85f * Clamp01(params[P_DAMP] / 100.0f);
    float ms = params[P_TIME]; if (!(ms >= 20.0f)) ms = 20.0f; if (ms > 1000.0f) ms = 1000.0f;
    float timeT = ms * 0.001f * s->fs;
    const float maxT = (float)(s->size - 4);
    if (timeT > maxT) timeT = maxT;

    if (!s->init) { s->mix = mixT; s->fb = fbT; s->damp = dampT; s->time = timeT; s->init = true; }

    const uint32_t nch = s->channels;
    const int size = s->size;
    for (uint32_t f = 0; f < frames; ++f) {
        s->mix  += (mixT  - s->mix)  * 0.002f;
        s->fb   += (fbT   - s->fb)   * 0.002f;
        s->damp += (dampT - s->damp) * 0.002f;
        s->time += (timeT - s->time) * 0.0006f;

        float* px = buf + (size_t)f * nch;
        for (uint32_t c = 0; c < nch; ++c) {
            Chan& h = s->ch[c];
            const float x = px[c];

            // lecture avec interpolation linéaire (le retard n'est pas un nombre entier d'échantillons)
            float rp = (float)h.idx - s->time;
            if (rp < 0.0f) rp += (float)size;
            int i0 = (int)rp; if (i0 >= size) i0 -= size;
            const float fr = rp - (float)i0;
            int i1 = i0 + 1; if (i1 >= size) i1 = 0;
            const float d = h.buf[i0] + (h.buf[i1] - h.buf[i0]) * fr;

            // filtre passe-bas dans la boucle : chaque répétition est un peu plus sourde
            h.lp = Flush(h.lp + (d - h.lp) * (1.0f - s->damp));
            const float echo = h.lp;

            h.buf[h.idx] = Flush(x + echo * s->fb);
            if (++h.idx >= size) h.idx = 0;

            float y = x + echo * s->mix;
            if (!(y == y)) y = 0.0f;
            if (y > 1.0f) y = 1.0f; else if (y < -1.0f) y = -1.0f;
            px[c] = y;
        }
    }
}
