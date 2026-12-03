// SbVibrato.h - vibrato d'un son de la soundboard (mono). Même algorithme que plugins/vibrato/vibrato.cpp :
// ligne à retard dont la longueur oscille (sinus lent), relue avec une interpolation cubique.
// Utilisé par l'application (sortie audio) ET par l'APO (envoi dans le micro) : aucune allocation, aucun appel système.
#pragma once
#include <math.h>
#include <string.h>

#define SBV_SIZE 32768            // mémoire circulaire (puissance de 2) : assez pour 55 ms * 2 jusqu'à 288 kHz
#define SBV_DEFAULT_SPEED 3.5f    // Hz : valeurs par défaut du plugin Vibrato
#define SBV_DEFAULT_DEPTH 100.0f  // %

struct SbVib {
    float buf[SBV_SIZE];
    int   w;
    float phase, speed, depth;
    bool  init;

    void Reset() { memset(buf, 0, sizeof(buf)); w = 0; phase = 0.0f; speed = 0.0f; depth = 0.0f; init = false; }

    static float Hermite(float x0, float x1, float x2, float x3, float f)
    {
        const float c1 = 0.5f * (x2 - x0);
        const float c2 = x0 - 2.5f * x1 + 2.0f * x2 - 0.5f * x3;
        const float c3 = 0.5f * (x3 - x0) + 1.5f * (x1 - x2);
        return ((c3 * f + c2) * f + c1) * f + x1;
    }

    // x : échantillon entrant ; speedHz 0.5..15 ; depthPct 0..100 ; fs : fréquence d'échantillonnage ; on : effet actif.
    // La ligne à retard est toujours alimentée (pas de vieux son quand on active l'effet en cours de lecture).
    float Process(float x, float speedHz, float depthPct, float fs, bool on)
    {
        const int mask = SBV_SIZE - 1;
        if (!(x == x)) x = 0.0f;
        if (!on) { buf[w] = x; w = (w + 1) & mask; init = false; return x; }
        if (speedHz < 0.5f) speedHz = 0.5f; else if (speedHz > 15.0f) speedHz = 15.0f;
        float dT = depthPct / 100.0f; if (dT < 0.0f) dT = 0.0f; else if (dT > 1.0f) dT = 1.0f;
        if (!init) { speed = speedHz; depth = dT; init = true; }
        const float twoPi = 6.2831853f;
        speed += (speedHz - speed) * 0.002f;
        depth += (dT - depth) * 0.002f;
        phase += twoPi * speed / fs;
        if (phase >= twoPi) phase -= twoPi;
        const float cents = depth * 300.0f;
        const float amp = cents * 0.000577623f / (twoPi * speed) * fs;
        const float d = 2.0f + amp * (1.0f + sinf(phase));
        buf[w] = x;
        const float t = (float)w - d;
        const int i1 = (int)floorf(t);
        const float fr = t - (float)i1;
        float y = Hermite(buf[(i1 - 1) & mask], buf[i1 & mask], buf[(i1 + 1) & mask], buf[(i1 + 2) & mask], fr);
        if (!(y == y)) y = 0.0f;
        if (y > 1.0f) y = 1.0f; else if (y < -1.0f) y = -1.0f;
        w = (w + 1) & mask;
        return y;
    }
};
