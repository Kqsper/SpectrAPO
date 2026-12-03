// EqDsp.h - égaliseur de SpectrAPO : définitions partagées par le plugin (equalizer.dll, tourne dans audiodg.exe)
// et par l'application (graphique + Auto-EQ).
//
// Égaliseur à 20 bandes :
//   * égaliseur   = filtre FIR à phase linéaire (EQ_NT coefficients) construit depuis les gains des bandes,
//                   interpolés en échelle log des fréquences
//   * analyse     = FFT 8192 points (fenêtre de Hann), puissance par tiers d'octave, détection de voix à -45 dBFS,
//                   moyenne exponentielle de la voix
//   * cible       = spectre moyen de la parole (LTASS, Byrne et al. 1994) x réponse du « micro cible », normalisée à 0 dB
//   * Auto-EQ     = correction incrémentale (part des gains actuels, n'ajoute que l'écart qui reste), zone morte, plafonds
#pragma once
#include <windows.h>
#include <strsafe.h>
#include <math.h>
#include <stdint.h>

#define EQ_BANDS      20          // bandes de l'égaliseur (params[0..19] = gain en dB)
#define EQ_NPTS       25          // points d'analyse / de la courbe cible (tiers d'octave 63 Hz .. 16 kHz)
#define EQ_GAIN_MAX   12.0f       // chaque bande : -12 dB .. +12 dB (EQ_RANGE)
#define EQ_NT         1024        // longueur du filtre FIR
#define EQ_NFFT       8192        // taille de la FFT d'analyse (N_FFT)
#define EQ_GATE_DBFS  (-45.0f)    // seuil de détection de la voix (GATE_DBFS)
#define EQ_AVG_ALPHA  0.03f       // vitesse de la moyenne de la voix
#define EQ_AUTO_MAX_CUT      6.0f // l'Auto-EQ ne corrige jamais plus que ça (AUTO_MAX_CUT)
#define EQ_AUTO_MAX_BOOST    6.0f // (AUTO_MAX_BOOST)
#define EQ_AUTO_MAX_BOOST_HF 3.0f // au-dessus de 8 kHz on booste peu (AUTO_MAX_BOOST_HF)
#define EQ_AUTO_DEADZONE     0.5f // l'Auto-EQ ignore les écarts restants plus petits que ça (AUTO_DEADZONE)
#define EQ_AUTO_DEFAULT      50   // force par défaut de l'Auto-EQ (% affiché)
#define EQ_AUTO_SCALE        0.375f // le curseur 100 % était trop rude : 80 % affiché = l'ancien 30 % (30/80)
#define EQ_CURVE_DEFAULT     1    // courbe de la voix : 1 = affichée par défaut, 0 = masquée (aucune analyse)
#define EQ_SPEC_MAGIC 0x32505345  // 'ESP2' (la mesure est maintenant en dB absolus : l'ancien eqspec.bin est réinitialisé)
#define EQ_FRAME_SEC  0.05f       // une analyse toutes les 50 ms

// Fréquences centrales des 20 bandes (espacement ~0,45 octave, 40 Hz .. 16 kHz)
static const float kEqBandFreq[EQ_BANDS] = {
    40, 55, 75, 100, 140, 190, 265, 360, 500, 680, 940, 1300, 1750, 2400, 3300, 4500, 6200, 8500, 11700, 16000 };
static const wchar_t* const kEqBandLabel[EQ_BANDS] = {
    L"40", L"55", L"75", L"100", L"140", L"190", L"265", L"360", L"500", L"680",
    L"940", L"1.3k", L"1.8k", L"2.4k", L"3.3k", L"4.5k", L"6.2k", L"8.5k", L"12k", L"16k" };

// Points d'analyse : tiers d'octave normalisés (FCS)
static const float kEqPtFreq[EQ_NPTS] = {
    63, 80, 100, 125, 160, 200, 250, 315, 400, 500, 630, 800, 1000,
    1250, 1600, 2000, 2500, 3150, 4000, 5000, 6300, 8000, 10000, 12500, 16000 };

// ---------------------------------------------------------------------------
// Cible : spectre moyen de la parole (dB SPL, tiers d'octave) - Byrne et al., J. Acoust. Soc. Am. 96(4), 1994, Table II
// ---------------------------------------------------------------------------
#define EQ_NVOICES 3
static const wchar_t* const kEqVoiceName[EQ_NVOICES] = { L"Moyenne", L"Homme", L"Femme" };
static const float kEqLtass[EQ_NVOICES][EQ_NPTS] = {
    { 38.6f, 43.5f, 54.4f, 57.7f, 56.8f, 60.2f, 60.3f, 59.0f, 62.1f, 62.1f, 60.5f, 56.8f, 53.7f,
      53.0f, 52.0f, 48.7f, 48.1f, 46.8f, 45.6f, 44.5f, 44.3f, 43.7f, 43.4f, 41.3f, 40.7f },
    { 38.6f, 43.5f, 54.4f, 57.7f, 56.8f, 58.2f, 59.7f, 60.0f, 62.4f, 62.6f, 60.6f, 55.7f, 53.1f,
      53.7f, 52.3f, 48.7f, 48.9f, 47.0f, 46.0f, 44.4f, 43.3f, 42.4f, 41.9f, 39.8f, 40.4f },
    { 37.0f, 36.0f, 37.5f, 40.1f, 53.4f, 62.2f, 60.9f, 58.1f, 61.7f, 61.7f, 60.4f, 58.0f, 54.3f,
      52.3f, 51.7f, 48.8f, 47.3f, 46.7f, 45.3f, 44.6f, 45.2f, 44.9f, 45.0f, 42.8f, 41.1f },
};

// Réponses approximatives de micros (Hz, dB), d'après les courbes constructeur (valeurs indicatives)
#define EQ_NPROFILES 4
#define EQ_PROF_MAXPTS 18
struct EqMicProfile { const wchar_t* name; int n; float f[EQ_PROF_MAXPTS]; float d[EQ_PROF_MAXPTS]; };
static const EqMicProfile kEqProfile[EQ_NPROFILES] = {
    { L"Plat (voix naturelle)", 2,
      { 20, 20000 }, { 0, 0 } },
    { L"Dynamique (plat)", 15,
      { 40, 50, 63, 80, 100, 4000, 5000, 6000, 7000, 8000, 9000, 10000, 12500, 16000, 20000 },
      { -6, -4, -3, -1.5f, 0, -1, 2, 2, 0, -2, -2, -3, -6, -10, -16 } },
    { L"Dynamique (présence)", 18,
      { 40, 50, 63, 80, 100, 800, 1000, 2000, 4000, 5000, 6000, 7000, 8000, 9000, 10000, 12500, 16000, 20000 },
      { -6, -4, -3, -1.5f, 0, 0, 2, 3, 3, 5, 5, 2, 0, -1, -2, -5, -9, -15 } },
    { L"Dynamique (live)", 18,
      { 40, 50, 63, 80, 100, 150, 1000, 2000, 3000, 4000, 5000, 6000, 7000, 8000, 10000, 12500, 15000, 20000 },
      { -14, -10, -7, -4, -2, 0, -0.5f, 2, 4, 5, 5.5f, 5, 3.5f, 1, -2, -5, -9, -18 } },
};
#define EQ_DEFAULT_VOICE 0   // « Moyenne »
#define EQ_DEFAULT_PROFILE 1 // « Dynamique (plat) »

// Groupes du rapport « écart vs cible »
#define EQ_NGROUPS 5
static const wchar_t* const kEqGroupName[EQ_NGROUPS] = { L"Graves", L"Bas-médiums", L"Médiums", L"Présence", L"Air" };
static const float kEqGroupLo[EQ_NGROUPS] = { 60, 200, 800, 2500, 6000 };
static const float kEqGroupHi[EQ_NGROUPS] = { 200, 800, 2500, 6000, 16000 };

// ---------------------------------------------------------------------------
// Utilitaires
// ---------------------------------------------------------------------------
// Interpolation sur l'échelle log des x (hors de la plage : valeur de l'extrémité)
static inline float EqLogInterp(const float* xs, const float* ys, int n, float x)
{
    if (x <= xs[0]) return ys[0];
    if (x >= xs[n - 1]) return ys[n - 1];
    for (int i = 0; i < n - 1; ++i) {
        if (x <= xs[i + 1]) {
            float k = logf(x / xs[i]) / logf(xs[i + 1] / xs[i]);
            return ys[i] + (ys[i + 1] - ys[i]) * k;
        }
    }
    return ys[n - 1];
}

// Courbe cible : LTASS de la voix + réponse du micro cible, ramené à 0 dB au maximum
static inline void EqComputeRef(int voice, int profile, float* out)
{
    if (voice < 0 || voice >= EQ_NVOICES) voice = EQ_DEFAULT_VOICE;
    if (profile < 0 || profile >= EQ_NPROFILES) profile = EQ_DEFAULT_PROFILE;
    const EqMicProfile& m = kEqProfile[profile];
    float mx = -1e30f;
    for (int p = 0; p < EQ_NPTS; ++p) {
        out[p] = kEqLtass[voice][p] + EqLogInterp(m.f, m.d, m.n, kEqPtFreq[p]);
        if (out[p] > mx) mx = out[p];
    }
    for (int p = 0; p < EQ_NPTS; ++p) out[p] -= mx;
}

// Réponse (dB) de l'égaliseur à la fréquence f : gains des bandes interpolés en échelle log
static inline float EqInterpGains(const float* gains, float f)
{
    return EqLogInterp(kEqBandFreq, gains, EQ_BANDS, f);
}

// ---------------------------------------------------------------------------
// Filtre FIR : spectre voulu -> FFT inverse -> décalage de NT/2 -> fenêtre de Hann
// h[m] est le coefficient de retard m (convolution : y[i] = somme_j h[j] * x[i-j]).
// ---------------------------------------------------------------------------
static inline void EqMakeFir(const float* gains, float fs, float* h)
{
    const int N = EQ_NT, K = EQ_NT / 2;
    const double pi = 3.14159265358979323846;
    double ct[EQ_NT];
    for (int i = 0; i < N; ++i) ct[i] = cos(2.0 * pi * i / N);
    double H[K + 1];
    for (int k = 0; k <= K; ++k) {
        float f = (float)((double)k * fs / N);
        if (f < 1.0f) f = 1.0f;
        float g = EqLogInterp(kEqBandFreq, gains, EQ_BANDS, f);
        H[k] = pow(10.0, (double)g / 20.0);
    }
    double raw[EQ_NT];
    for (int n = 0; n < N; ++n) {
        double s = H[0] + ((n & 1) ? -H[K] : H[K]);
        for (int k = 1; k < K; ++k) s += 2.0 * H[k] * ct[(k * n) & (N - 1)];
        raw[n] = s / N;
    }
    for (int m = 0; m < N; ++m) {
        double w = 0.5 - 0.5 * ct[m];
        h[m] = (float)(raw[(m - K) & (N - 1)] * w);
    }
}

// ---------------------------------------------------------------------------
// Analyse
// ---------------------------------------------------------------------------
// Cases FFT (k0..k1 inclus) du tiers d'octave p : fréquences dans [fc / 2^(1/6), fc * 2^(1/6)[, sinon la case la plus proche
static inline void EqBandBins(int p, float fs, int* k0, int* k1)
{
    const float fc = kEqPtFreq[p], sixth = powf(2.0f, 1.0f / 6.0f);
    const double bw = (double)fs / EQ_NFFT;
    const double lo = fc / sixth, hi = fc * sixth;
    int a = (int)ceil(lo / bw), b = (int)ceil(hi / bw) - 1;
    if (a < 0) a = 0;
    if (b > EQ_NFFT / 2) b = EQ_NFFT / 2;
    if (b < a) { int c = (int)floor(fc / bw + 0.5); if (c > EQ_NFFT / 2) c = EQ_NFFT / 2; a = b = c; }
    *k0 = a; *k1 = b;
}

// Décalage (dB) qui aligne la voix moyenne sur la cible : moyenne de l'écart entre 250 Hz et 2,5 kHz (mid_mask)
static inline float EqOffset(const float* avgDb, const float* ref)
{
    float sum = 0; int n = 0;
    for (int p = 0; p < EQ_NPTS; ++p)
        if (kEqPtFreq[p] >= 250.0f && kEqPtFreq[p] <= 2500.0f) { sum += ref[p] - avgDb[p]; ++n; }
    return n ? sum / n : 0.0f;
}

// Écart moyen (dB) entre une courbe et la cible, dans le groupe g du rapport
static inline float EqGroupDev(const float* curve, const float* ref, int g)
{
    float sum = 0; int n = 0;
    for (int p = 0; p < EQ_NPTS; ++p)
        if (kEqPtFreq[p] >= kEqGroupLo[g] && kEqPtFreq[p] < kEqGroupHi[g]) { sum += curve[p] - ref[p]; ++n; }
    return n ? sum / n : 0.0f;
}

// ---------------------------------------------------------------------------
// Auto-EQ : part des gains actuels et n'ajoute que la correction qui reste.
//   avgDb    : voix moyenne mesurée (dB absolus, avant égaliseur)
//   ref      : courbe cible
//   cur      : gains actuels des 20 bandes
//   strength : force 0..1 (curseur « Auto »)
// Chaque bande corrige l'écart moyen de sa zone (de part et d'autre, jusqu'à mi-chemin des bandes voisines : pour des
// bandes espacées d'une octave, c'est le ±1/2 octave de l'original).
// ---------------------------------------------------------------------------
static inline void EqAutoStep(const float* avgDb, const float* ref, const float* cur, float strength, float* out)
{
    const float off = EqOffset(avgDb, ref);
    float diff[EQ_NPTS];
    for (int p = 0; p < EQ_NPTS; ++p)
        diff[p] = ref[p] - (avgDb[p] + off + EqInterpGains(cur, kEqPtFreq[p]));   // l'égaliseur actuel est déjà dans la voix entendue

    for (int b = 0; b < EQ_BANDS; ++b) {
        const float fc = kEqBandFreq[b];
        const float lo = b > 0 ? sqrtf(kEqBandFreq[b - 1] * fc) : fc / sqrtf(kEqBandFreq[1] / fc);
        const float hi = b < EQ_BANDS - 1 ? sqrtf(fc * kEqBandFreq[b + 1]) : fc * sqrtf(fc / kEqBandFreq[EQ_BANDS - 2]);
        float sum = 0; int n = 0, nearest = 0; float nd = 1e30f;
        for (int p = 0; p < EQ_NPTS; ++p) {
            if (kEqPtFreq[p] >= lo && kEqPtFreq[p] <= hi) { sum += diff[p]; ++n; }
            float d = fabsf(kEqPtFreq[p] - fc);
            if (d < nd) { nd = d; nearest = p; }
        }
        float step = n ? sum / n : diff[nearest];
        step *= strength;
        if (fc < 100.0f && step > 0.0f) step = 0.0f;           // graves extrêmes : on coupe seulement
        float g0 = cur[b], g = g0;
        if (fabsf(step) >= EQ_AUTO_DEADZONE) {                 // assez proche : on garde le réglage actuel
            const float top = fc >= 8000.0f ? EQ_AUTO_MAX_BOOST_HF : EQ_AUTO_MAX_BOOST;
            g = g0 + step;
            // jamais au-delà des limites de l'Auto-EQ, mais on ne touche pas à un réglage manuel déjà au-delà
            if (step > 0.0f) { float lim = top > g0 ? top : g0;            if (g > lim) g = lim; }
            else             { float lim = -EQ_AUTO_MAX_CUT < g0 ? -EQ_AUTO_MAX_CUT : g0; if (g < lim) g = lim; }
            g = roundf(g * 2.0f) / 2.0f;
            if (g > EQ_GAIN_MAX) g = EQ_GAIN_MAX;
            if (g < -EQ_GAIN_MAX) g = -EQ_GAIN_MAX;
        }
        out[b] = g;
    }
}

// ---------------------------------------------------------------------------
// Mémoire partagée du spectre : C:\ProgramData\SpectrAPO\eqspec.bin
// Le plugin (dans audiodg.exe) analyse la voix et écrit ; l'application lit.
// live[] = 10*log10(puissance par tiers d'octave) de la dernière trame, avgPow[] = puissance moyenne de la voix
// (moyenne exponentielle). Niveaux absolus : l'application les aligne sur la cible avec EqOffset().
// ---------------------------------------------------------------------------
struct EqSpectrum {
    LONG          magic;
    volatile LONG seq;            // +1 à chaque analyse
    volatile LONG cmd;            // application -> plugin : 1 = oublier la voix moyenne
    volatile LONG speaking;       // 1 si la dernière trame contenait de la voix (> -45 dBFS)
    volatile LONG heartbeat;      // GetTickCount() de la dernière analyse (le plugin est vivant)
    volatile LONG speechFrames;   // nombre de trames de voix déjà moyennées (x 50 ms)
    float         sampleRate;
    float         levelDb;        // niveau de la trame (dBFS)
    float         live[EQ_NPTS];  // voix « directe » (dB)
    float         avgPow[EQ_NPTS];// voix moyenne (puissance)
    volatile LONG appTick;        // application -> plugin : GetTickCount() tant que le panneau de l'égaliseur est ouvert (0 = ne rien analyser)
};

static inline void EqSpectrumPath(wchar_t* out, size_t cch)
{
    wchar_t base[MAX_PATH];
    DWORD n = GetEnvironmentVariableW(L"ProgramData", base, MAX_PATH);
    if (n == 0 || n >= MAX_PATH) StringCchCopyW(base, MAX_PATH, L"C:\\ProgramData");
    StringCchPrintfW(out, cch, L"%s\\SpectrAPO\\eqspec.bin", base);   // (wsprintfW aurait chargé user32.dll dans audiodg.exe)
}
