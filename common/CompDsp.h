// CompDsp.h - traitement du compresseur (C++ pur, sans dépendance Windows : testable à part).
//
// Compresseur « feed-forward » à détection crête, canaux liés (la même réduction sur tous les canaux : l'image stéréo
// ne bouge pas), coude doux de 6 dB, lissage attaque / relâchement de la réduction de gain, puis gain de sortie.
// Aucune allocation ni verrou : utilisable dans le thread audio temps réel.
#pragma once
#include <math.h>
#include <stdint.h>

#define COMP_THR_MIN    (-60.0f)   // seuil (dBFS)
#define COMP_THR_MAX      0.0f
#define COMP_RATIO_MIN    1.0f     // taux (X : 1)
#define COMP_RATIO_MAX   20.0f
#define COMP_ATT_MIN      1.0f     // attaque (ms)
#define COMP_ATT_MAX    100.0f
#define COMP_REL_MIN     20.0f     // relâchement (ms)
#define COMP_REL_MAX   1000.0f
#define COMP_MK_MIN       0.0f     // gain de sortie (dB)
#define COMP_MK_MAX      24.0f
#define COMP_KNEE_DB      6.0f     // largeur du coude (dB)
// Valeurs par défaut (première installation) : seuil, ratio, attaque, relâchement, gain de sortie
#define COMP_DEF_THR    (-22.0f)
#define COMP_DEF_RATIO    3.0f
#define COMP_DEF_ATT      5.0f
#define COMP_DEF_REL    120.0f
#define COMP_DEF_MK       3.0f

struct CompDsp {
    float fs;
    float env;       // enveloppe crête du détecteur (linéaire)
    float gr;        // réduction de gain actuelle, lissée (dB, <= 0)
    float makeup;    // gain de sortie lissé (linéaire)
    bool  init;
};

static inline float CompClamp(float v, float lo, float hi)
{
    if (!(v >= lo)) return lo;     // NaN -> lo
    return v > hi ? hi : v;
}

// Courbe statique : réduction de gain (dB, <= 0) pour un niveau d'entrée (dBFS), avec coude doux.
static inline float CompStaticGain(float levelDb, float thr, float ratio)
{
    const float over = levelDb - thr;
    const float slope = 1.0f / ratio - 1.0f;                 // <= 0
    if (2.0f * over <= -COMP_KNEE_DB) return 0.0f;
    if (2.0f * fabsf(over) < COMP_KNEE_DB) {
        const float t = over + COMP_KNEE_DB * 0.5f;
        return slope * t * t / (2.0f * COMP_KNEE_DB);
    }
    return slope * over;
}

static inline void CompInit(CompDsp* s, float sampleRate)
{
    s->fs = sampleRate < 8000.0f ? 48000.0f : sampleRate;
    s->env = 0.0f;
    s->gr = 0.0f;
    s->makeup = 1.0f;
    s->init = false;
}

static inline void CompProcess(CompDsp* s, float* buf, uint32_t frames, uint32_t nch,
                               float thr, float ratio, float attMs, float relMs, float makeupDb)
{
    thr      = CompClamp(thr,      COMP_THR_MIN,   COMP_THR_MAX);
    ratio    = CompClamp(ratio,    COMP_RATIO_MIN, COMP_RATIO_MAX);
    attMs    = CompClamp(attMs,    COMP_ATT_MIN,   COMP_ATT_MAX);
    relMs    = CompClamp(relMs,    COMP_REL_MIN,   COMP_REL_MAX);
    makeupDb = CompClamp(makeupDb, COMP_MK_MIN,    COMP_MK_MAX);

    const float aAtt = 1.0f - expf(-1.0f / (attMs * 0.001f * s->fs));
    const float aRel = 1.0f - expf(-1.0f / (relMs * 0.001f * s->fs));
    const float aDet = 1.0f - expf(-1.0f / (0.005f * s->fs));  // le détecteur retombe en ~5 ms entre deux crêtes
    const float mkT  = expf(makeupDb * 0.11512925f);          // 10^(dB/20)
    if (!s->init) { s->makeup = mkT; s->gr = 0.0f; s->init = true; }

    for (uint32_t f = 0; f < frames; ++f) {
        float* p = buf + (size_t)f * nch;
        float peak = 0.0f;
        for (uint32_t c = 0; c < nch; ++c) { const float a = fabsf(p[c]); if (a > peak) peak = a; }

        // enveloppe crête : monte tout de suite, retombe doucement (sinon la réduction « respire » à chaque alternance)
        s->env = peak > s->env ? peak : s->env + (peak - s->env) * aDet;
        if (s->env < 1e-9f) s->env = 0.0f;

        float target = 0.0f;                                   // en dessous de -100 dBFS : silence, rien à réduire
        if (s->env > 1e-5f) target = CompStaticGain(20.0f * log10f(s->env), thr, ratio);

        // attaque quand il faut réduire davantage, relâchement sinon
        s->gr += (target - s->gr) * (target < s->gr ? aAtt : aRel);
        if (fabsf(s->gr) < 1e-6f) s->gr = 0.0f;               // pas de nombres dénormalisés (CPU)
        s->makeup += (mkT - s->makeup) * 0.002f;              // pas de « clic » quand on bouge le curseur

        const float g = expf(s->gr * 0.11512925f) * s->makeup;
        for (uint32_t c = 0; c < nch; ++c) {
            float y = p[c] * g;
            if (!(y == y)) y = 0.0f;
            if (y > 1.0f) y = 1.0f; else if (y < -1.0f) y = -1.0f;
            p[c] = y;
        }
    }
}
