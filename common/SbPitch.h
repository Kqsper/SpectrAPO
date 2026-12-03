// SbPitch.h - changement de hauteur (et de timbre) d'un son de la soundboard (mono). Même algorithme que plugins/pitch/pitch.cpp :
// ligne à retard à deux têtes de lecture qui se fondent l'une dans l'autre (fenêtre de 40 ms).
// Utilisé par l'application (sortie audio) ET par l'APO (envoi dans le micro) : aucune allocation, aucun appel système.
#pragma once
#include <math.h>
#include <string.h>

#define SBP_SIZE 16384   // mémoire circulaire : assez pour 40 ms jusqu'à 400 kHz

struct SbPitch {
    float buf[SBP_SIZE];
    int   idx;
    float ratio, wet, d;
    bool  init;

    void Reset() { memset(buf, 0, sizeof(buf)); idx = 0; ratio = 1.0f; wet = 0.0f; d = 0.0f; init = false; }

    // x : échantillon entrant ; semitones : -12..+12 ; fs : fréquence d'échantillonnage ; on : effet actif.
    // La ligne à retard est toujours alimentée (pas de vieux son quand on active l'effet en cours de lecture).
    float Process(float x, float semitones, float fs, bool on)
    {
        if (!(x == x)) x = 0.0f;
        float W = 0.040f * fs;
        int size = (int)W + 16;
        if (size > SBP_SIZE) { size = SBP_SIZE; W = (float)(size - 16); }
        if (idx >= size) idx = 0;
        if (!on) { buf[idx] = x; if (++idx >= size) idx = 0; init = false; return x; }
        if (!(semitones == semitones)) semitones = 0.0f;
        if (semitones > 12.0f) semitones = 12.0f; else if (semitones < -12.0f) semitones = -12.0f;
        const float ratioT = exp2f(semitones / 12.0f);
        const float wetT = fabsf(ratioT - 1.0f) > 0.004f ? 1.0f : 0.0f;
        if (!init) { ratio = ratioT; wet = wetT; d = 0.0f; init = true; }
        ratio += (ratioT - ratio) * 0.002f;
        wet   += (wetT   - wet)   * 0.002f;
        d += 1.0f - ratio;
        if (d >= W) d -= W; else if (d < 0.0f) d += W;
        float d2 = d + 0.5f * W;
        if (d2 >= W) d2 -= W;
        const float g1 = 0.5f * (1.0f - cosf(6.2831853f * d / W));
        const float g2 = 1.0f - g1;
        buf[idx] = x;
        float rp1 = (float)idx - d - 2.0f; if (rp1 < 0.0f) rp1 += (float)size;
        int a0 = (int)rp1; if (a0 >= size) a0 -= size;
        const float fa = rp1 - (float)a0;
        int a1 = a0 + 1; if (a1 >= size) a1 = 0;
        const float t1 = buf[a0] + (buf[a1] - buf[a0]) * fa;
        float rp2 = (float)idx - d2 - 2.0f; if (rp2 < 0.0f) rp2 += (float)size;
        int b0 = (int)rp2; if (b0 >= size) b0 -= size;
        const float fb = rp2 - (float)b0;
        int b1 = b0 + 1; if (b1 >= size) b1 = 0;
        const float t2 = buf[b0] + (buf[b1] - buf[b0]) * fb;
        if (++idx >= size) idx = 0;
        const float shifted = t1 * g1 + t2 * g2;
        float y = x + (shifted - x) * wet;
        if (!(y == y)) y = 0.0f;
        if (y > 1.0f) y = 1.0f; else if (y < -1.0f) y = -1.0f;
        return y;
    }
};
