// GateDsp.h - traitement du Noise Gate (C++ pur, sans dépendance Windows : testable à part).
//
// Gate « downward » à détection crête, canaux liés (la même ouverture sur tous les canaux : l'image stéréo ne bouge pas).
//  - Le gate s'OUVRE quand le niveau dépasse le Seuil ; il se REFERME quand le niveau repasse sous (Seuil - 4 dB)
//    (hystérésis : pas de « battement » autour du seuil), après le temps de Maintien.
//  - Fermé, le son est baissé de « Réduction » dB (pas coupé net : plus naturel). Ouverture : Attaque ; fermeture : Relâchement.
//  - Anticipation de 3 ms (le son est retardé de 3 ms) : le gate est déjà ouvert quand le début d'un mot arrive,
//    la première consonne n'est pas mangée.
// Aucune allocation ni verrou dans NgProcess : utilisable dans le thread audio temps réel (NgInit / NgFree allouent).
#pragma once
#include <math.h>
#include <stdint.h>
#include <new>

#define NG_THR_MIN    (-80.0f)   // seuil (dBFS)
#define NG_THR_MAX    (-10.0f)
#define NG_ATT_MIN      0.5f     // attaque (ms)
#define NG_ATT_MAX     50.0f
#define NG_HOLD_MIN     0.0f     // maintien (ms)
#define NG_HOLD_MAX   500.0f
#define NG_REL_MIN     10.0f     // relâchement (ms)
#define NG_REL_MAX   1000.0f
#define NG_RED_MIN      0.0f     // réduction quand le gate est fermé (dB)
#define NG_RED_MAX     80.0f
#define NG_HYST_DB      4.0f     // hystérésis : fermeture à (seuil - 4 dB)
#define NG_LOOKAHEAD_SEC 0.003f  // anticipation (3 ms)
// Valeurs par défaut (première installation) : seuil, attaque, maintien, relâchement, réduction
#define NG_DEF_THR    (-45.0f)
#define NG_DEF_ATT      2.0f
#define NG_DEF_HOLD   150.0f
#define NG_DEF_REL    500.0f
#define NG_DEF_RED     30.0f

struct GateDsp {
    float    fs;
    uint32_t nch;
    float    env;        // enveloppe crête du détecteur (linéaire)
    float    gain;       // gain actuel, lissé (linéaire, entre le plancher et 1)
    bool     open;
    uint32_t holdLeft;   // échantillons de maintien restants
    float*   dl;         // ligne à retard (anticipation), entrelacée
    uint32_t dlFrames;   // longueur du retard en trames
    uint32_t pos;
};

static inline float NgClamp(float v, float lo, float hi)
{
    if (!(v >= lo)) return lo;     // NaN -> lo
    return v > hi ? hi : v;
}

// Niveau de sortie (dBFS) pour un niveau d'entrée donné, gate ouvert ou fermé (courbe affichée dans l'interface)
static inline float NgStaticOut(float inDb, float thr, float reductionDb)
{
    return inDb >= thr ? inDb : inDb - reductionDb;
}

static inline bool NgInit(GateDsp* s, float sampleRate, uint32_t channels)
{
    s->fs = sampleRate < 8000.0f ? 48000.0f : sampleRate;
    s->nch = channels ? channels : 1;
    s->env = 0.0f;
    s->gain = 0.0f;           // fixé au premier bloc (plancher)
    s->open = false;
    s->holdLeft = 0;
    s->pos = 0;
    s->dlFrames = (uint32_t)(NG_LOOKAHEAD_SEC * s->fs + 0.5f);
    if (s->dlFrames < 1) s->dlFrames = 1;
    s->dl = new (std::nothrow) float[(size_t)s->dlFrames * s->nch];
    if (!s->dl) return false;
    for (size_t i = 0; i < (size_t)s->dlFrames * s->nch; ++i) s->dl[i] = 0.0f;
    return true;
}

static inline void NgFree(GateDsp* s)
{
    delete[] s->dl;
    s->dl = nullptr;
}

static inline void NgProcess(GateDsp* s, float* buf, uint32_t frames,
                             float thr, float attMs, float holdMs, float relMs, float reductionDb)
{
    if (!s->dl) return;
    thr         = NgClamp(thr,         NG_THR_MIN,  NG_THR_MAX);
    attMs       = NgClamp(attMs,       NG_ATT_MIN,  NG_ATT_MAX);
    holdMs      = NgClamp(holdMs,      NG_HOLD_MIN, NG_HOLD_MAX);
    relMs       = NgClamp(relMs,       NG_REL_MIN,  NG_REL_MAX);
    reductionDb = NgClamp(reductionDb, NG_RED_MIN,  NG_RED_MAX);

    // « Attaque » = durée d'ouverture (10 % -> 90 %), « Relâchement » = durée pour perdre 40 dB (lissage exponentiel du gain linéaire)
    const float aAtt   = 1.0f - expf(-1.0f / ((attMs / 2.2f) * 0.001f * s->fs));
    const float aRel   = 1.0f - expf(-1.0f / ((relMs / 4.6f) * 0.001f * s->fs));
    const float aDet   = 1.0f - expf(-1.0f / (0.010f * s->fs));   // le détecteur retombe en ~10 ms entre deux crêtes
    const float floorG = expf(-reductionDb * 0.11512925f);        // 10^(-dB/20)
    const uint32_t holdN = (uint32_t)(holdMs * 0.001f * s->fs);
    const float openLin  = expf(thr * 0.11512925f);                    // seuils comparés en linéaire : pas de log10f par échantillon
    const float closeLin = expf((thr - NG_HYST_DB) * 0.11512925f);
    if (s->gain <= 0.0f) s->gain = floorG;                        // premier bloc : démarre fermé

    const uint32_t nch = s->nch;
    for (uint32_t f = 0; f < frames; ++f) {
        float* p = buf + (size_t)f * nch;
        float peak = 0.0f;
        for (uint32_t c = 0; c < nch; ++c) { const float a = fabsf(p[c]); if (a > peak) peak = a; }

        s->env = peak > s->env ? peak : s->env + (peak - s->env) * aDet;
        if (s->env < 1e-9f) s->env = 0.0f;
        if (!s->open) {
            if (s->env >= openLin) { s->open = true; s->holdLeft = holdN; }
        } else {
            if (s->env >= closeLin)   s->holdLeft = holdN;   // le niveau est encore au-dessus de la fermeture : on recharge le maintien
            else if (s->holdLeft > 0) --s->holdLeft;
            else                      s->open = false;
        }

        const float target = s->open ? 1.0f : floorG;
        s->gain += (target - s->gain) * (target > s->gain ? aAtt : aRel);
        if (s->gain < floorG) s->gain = floorG;                // le plancher peut monter si on baisse la réduction
        if (s->gain > 1.0f) s->gain = 1.0f;

        // anticipation : on joue le son d'il y a 3 ms avec le gain décidé maintenant
        float* d = s->dl + (size_t)s->pos * nch;
        for (uint32_t c = 0; c < nch; ++c) {
            float y = d[c] * s->gain;
            d[c] = p[c];
            if (!(y == y)) y = 0.0f;
            if (y > 1.0f) y = 1.0f; else if (y < -1.0f) y = -1.0f;
            p[c] = y;
        }
        if (++s->pos >= s->dlFrames) s->pos = 0;
    }
}
