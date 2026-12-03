// equalizer.dll - plugin SpectrAPO : égaliseur 20 bandes (±12 dB) + analyse en direct de la voix.
// Voir common/EqDsp.h pour le filtre et l'analyse.
//
//  * SpectrAPO_Process (audiodg.exe, temps réel) : copie le son d'entrée dans un tampon circulaire (pour l'analyse),
//    puis le convolue avec un filtre FIR à phase linéaire de EQ_NT coefficients (latence EQ_NT/2 échantillons,
//    ~10,7 ms à 48 kHz, comme dans le logiciel d'origine). Aucune allocation, aucun verrou, aucune E/S.
//  * Un thread de fond (créé dans SpectrAPO_Create) :
//      - recalcule le filtre FIR quand un des 20 gains change (double tampon : le thread audio ne calcule jamais),
//      - fait une FFT de 8192 points toutes les 50 ms (seulement si l'interface a le panneau de l'égaliseur ouvert),
//        calcule la puissance par tiers d'octave, détecte la voix (> -45 dBFS), met à jour la « voix moyenne »
//        (moyenne exponentielle) et écrit le tout dans C:\ProgramData\SpectrAPO\eqspec.bin.
#include "../../common/SpectrAPO.h"
#include "../../common/SpectrAPOPlugin.h"
#include "../../common/EqDsp.h"
#include <process.h>
#include <emmintrin.h>
#include <new>
#include <string.h>
#include <math.h>

#define SPECTRAPO_EXPORT extern "C" __declspec(dllexport)

namespace {

const uint32_t kRing = 16384, kMask = kRing - 1, kN = EQ_NFFT;
const uint32_t kChunk = 1024;                    // taille maximale d'un bloc traité d'un coup par le FIR
const uint32_t kHistStride = EQ_NT - 1 + kChunk; // par canal : [historique EQ_NT-1 | bloc courant]

struct EqState {
    uint32_t channels;
    float    fs;
    // égaliseur FIR
    float*        fir;                 // 3 tampons de EQ_NT coefficients (inversés, pour un produit scalaire direct)
    volatile LONG firCur;              // tampon actuellement utilisé par le thread audio
    int           firPeak[3];          // >= 0 : le filtre est un simple retard (égaliseur à plat), position du seul coefficient non nul
    float*        hist;                // historique + bloc, par canal
    bool          gainInit;
    float         lastGain[EQ_BANDS];  // derniers gains vus par le thread audio
    float         reqGain[EQ_BANDS];   // gains demandés au thread de fond
    // analyse
    float*        ring;
    volatile LONG wpos;
    volatile LONG analyzing;           // 1 seulement quand l'interface a le panneau de l'égaliseur ouvert
    HANDLE        thread;
    HANDLE        stop;
    HANDLE        wake;                // « les gains ont changé : recalcule le filtre »
};

float ClampGain(float g)
{
    if (g != g) return 0.0f;                       // NaN
    if (g > EQ_GAIN_MAX) return EQ_GAIN_MAX;
    if (g < -EQ_GAIN_MAX) return -EQ_GAIN_MAX;
    return g;
}

// Calcule le filtre pour ces gains dans un tampon libre, puis le publie (le thread audio ne voit jamais un filtre à moitié écrit).
void BuildFir(EqState* s, const float* gains)
{
    float h[EQ_NT];
    EqMakeFir(gains, s->fs, h);
    LONG next = (s->firCur + 1) % 3;
    float* dst = s->fir + (size_t)next * EQ_NT;
    for (int j = 0; j < EQ_NT; ++j) dst[j] = h[EQ_NT - 1 - j];
    // Égaliseur à plat : le filtre n'est qu'un retard, inutile de faire 1024 multiplications par échantillon
    int pk = 0; float mx = 0.0f;
    for (int j = 0; j < EQ_NT; ++j) { const float a = dst[j] < 0.0f ? -dst[j] : dst[j]; if (a > mx) { mx = a; pk = j; } }
    bool flat = mx > 0.0f;
    for (int j = 0; j < EQ_NT && flat; ++j) {
        const float a = dst[j] < 0.0f ? -dst[j] : dst[j];
        if (j != pk && a > 1e-8f) flat = false;
    }
    s->firPeak[next] = flat ? pk : -1;
    InterlockedExchange(&s->firCur, next);
}

// Produit scalaire (SSE2, disponible sur tout x64)
inline float Dot(const float* a, const float* b, int n)
{
    __m128 s0 = _mm_setzero_ps(), s1 = _mm_setzero_ps();
    for (int i = 0; i < n; i += 8) {
        s0 = _mm_add_ps(s0, _mm_mul_ps(_mm_loadu_ps(a + i),     _mm_loadu_ps(b + i)));
        s1 = _mm_add_ps(s1, _mm_mul_ps(_mm_loadu_ps(a + i + 4), _mm_loadu_ps(b + i + 4)));
    }
    s0 = _mm_add_ps(s0, s1);
    float t[4];
    _mm_storeu_ps(t, s0);
    return (t[0] + t[1]) + (t[2] + t[3]);
}

// ---------------------------------------------------------------------------
// Thread de fond : filtre + analyse
// ---------------------------------------------------------------------------
bool OpenSpectrum(HANDLE* hf, HANDLE* hm, EqSpectrum** sp)
{
    wchar_t path[MAX_PATH];
    EqSpectrumPath(path, MAX_PATH);
    HANDLE f = CreateFileW(path, GENERIC_READ | GENERIC_WRITE, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE,
                           nullptr, OPEN_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (f == INVALID_HANDLE_VALUE) return false;
    LARGE_INTEGER sz = {};
    GetFileSizeEx(f, &sz);
    if (sz.QuadPart < (LONGLONG)sizeof(EqSpectrum)) {
        LARGE_INTEGER n; n.QuadPart = sizeof(EqSpectrum);
        SetFilePointerEx(f, n, nullptr, FILE_BEGIN);
        SetEndOfFile(f);
    }
    HANDLE m = CreateFileMappingW(f, nullptr, PAGE_READWRITE, 0, sizeof(EqSpectrum), nullptr);
    if (!m) { CloseHandle(f); return false; }
    EqSpectrum* p = (EqSpectrum*)MapViewOfFile(m, FILE_MAP_READ | FILE_MAP_WRITE, 0, 0, sizeof(EqSpectrum));
    if (!p) { CloseHandle(m); CloseHandle(f); return false; }
    if (p->magic != EQ_SPEC_MAGIC) {
        ZeroMemory(p, sizeof(EqSpectrum));
        p->magic = EQ_SPEC_MAGIC;
    }
    *hf = f; *hm = m; *sp = p;
    SpectrAPOLog(L"EQ", L"analyse de la voix : mémoire partagée ouverte");
    return true;
}

unsigned __stdcall Worker(void* arg)
{
    EqState* s = (EqState*)arg;
    const double pi = 3.14159265358979323846;

    float*    win  = new (std::nothrow) float[kN];
    float*    re   = new (std::nothrow) float[kN];
    float*    im   = new (std::nothrow) float[kN];
    float*    cosT = new (std::nothrow) float[kN / 2];
    float*    sinT = new (std::nothrow) float[kN / 2];
    float*    pw   = new (std::nothrow) float[kN / 2 + 1];
    uint32_t* rev  = new (std::nothrow) uint32_t[kN];
    bool ok = win && re && im && cosT && sinT && pw && rev;

    int k0[EQ_NPTS], k1[EQ_NPTS];
    if (ok) {
        for (uint32_t i = 0; i < kN; ++i) win[i] = (float)(0.5 - 0.5 * cos(2.0 * pi * i / (kN - 1)));   // fenêtre de Hann
        for (uint32_t i = 0; i < kN / 2; ++i) { cosT[i] = (float)cos(2.0 * pi * i / kN); sinT[i] = (float)sin(2.0 * pi * i / kN); }
        uint32_t bits = 0; while ((1u << bits) < kN) ++bits;
        for (uint32_t i = 0; i < kN; ++i) {
            uint32_t r = 0;
            for (uint32_t b = 0; b < bits; ++b) if (i & (1u << b)) r |= 1u << (bits - 1 - b);
            rev[i] = r;
        }
        for (int p = 0; p < EQ_NPTS; ++p) EqBandBins(p, s->fs, &k0[p], &k1[p]);
    }

    HANDLE hf = INVALID_HANDLE_VALUE, hm = nullptr;
    EqSpectrum* sp = nullptr;
    uint32_t lastW = 0;
    int tries = 0;
    DWORD waitMs = 250;
    HANDLE hs[2] = { s->stop, s->wake };

    for (;;) {
        const DWORD r = WaitForMultipleObjects(2, hs, FALSE, waitMs);
        if (r == WAIT_OBJECT_0) break;                       // arrêt
        if (r == WAIT_OBJECT_0 + 1) {                        // les gains ont changé : nouveau filtre
            float g[EQ_BANDS];
            memcpy(g, s->reqGain, sizeof(g));
            BuildFir(s, g);
            continue;
        }
        if (r != WAIT_TIMEOUT) break;
        if (!ok) continue;

        if (!sp) {
            if ((tries++ % 4) == 0) OpenSpectrum(&hf, &hm, &sp);   // nouvel essai chaque seconde (l'application n'est peut-être pas lancée)
            if (!sp) continue;
            sp->sampleRate = s->fs;
        }
        if (sp->magic != EQ_SPEC_MAGIC) continue;

        if (InterlockedCompareExchange(&sp->cmd, 0, 1) == 1) {       // « oublier ma voix »
            ZeroMemory((void*)sp->avgPow, sizeof(sp->avgPow));
            sp->speechFrames = 0;
        }

        // Pas d'analyse (ni FFT, ni copie du son) tant que l'interface n'a pas le panneau de l'égaliseur ouvert.
        const LONG tick = sp->appTick;
        const bool appOn = tick != 0 && (DWORD)(GetTickCount() - (DWORD)tick) < 1500;
        s->analyzing = appOn ? 1 : 0;
        waitMs = appOn ? 50 : 250;
        if (!appOn) continue;

        uint32_t w = (uint32_t)s->wpos;
        if (w < kN || (uint32_t)(w - lastW) < 1024) continue;        // pas assez de son neuf (ou micro à l'arrêt)
        lastW = w;

        // --- fenêtre de 8192 échantillons (Hann) ---
        double ms = 0.0;
        for (uint32_t i = 0; i < kN; ++i) {
            float x = s->ring[(w - kN + i) & kMask];
            ms += (double)x * x;
            re[i] = x * win[i];
            im[i] = 0.0f;
        }
        const float levelDb = (float)(20.0 * log10(sqrt(ms / kN) + 1e-12));

        // --- FFT radix-2 ---
        for (uint32_t i = 0; i < kN; ++i) {
            uint32_t j = rev[i];
            if (j > i) { float t = re[i]; re[i] = re[j]; re[j] = t; t = im[i]; im[i] = im[j]; im[j] = t; }
        }
        for (uint32_t len = 2; len <= kN; len <<= 1) {
            uint32_t half = len >> 1, step = kN / len;
            for (uint32_t i = 0; i < kN; i += len) {
                for (uint32_t k = 0; k < half; ++k) {
                    float wr = cosT[k * step], wi = -sinT[k * step];
                    uint32_t a = i + k, b = a + half;
                    float tr = re[b] * wr - im[b] * wi;
                    float ti = re[b] * wi + im[b] * wr;
                    re[b] = re[a] - tr; im[b] = im[a] - ti;
                    re[a] += tr;        im[a] += ti;
                }
            }
        }
        for (uint32_t k = 0; k <= kN / 2; ++k) pw[k] = (re[k] * re[k] + im[k] * im[k]) / (float)kN;   // |X|^2 / N_FFT

        // --- puissance par tiers d'octave (somme des cases FFT de [fc/2^(1/6), fc*2^(1/6)[ ) ---
        float p[EQ_NPTS];
        for (int b = 0; b < EQ_NPTS; ++b) {
            double sum = 0.0;
            for (int k = k0[b]; k <= k1[b]; ++k) sum += pw[k];
            p[b] = (float)(sum + 1e-18);
        }

        // --- détection de voix : niveau > -45 dBFS ---
        const bool speaking = levelDb > EQ_GATE_DBFS;
        for (int b = 0; b < EQ_NPTS; ++b) sp->live[b] = 10.0f * log10f(p[b]);
        sp->levelDb = levelDb;
        sp->speaking = speaking ? 1 : 0;

        if (speaking) {                                  // voix moyenne : première trame, puis moyenne exponentielle
            LONG n = sp->speechFrames;
            if (n <= 0) { for (int b = 0; b < EQ_NPTS; ++b) sp->avgPow[b] = p[b]; }
            else        { for (int b = 0; b < EQ_NPTS; ++b) sp->avgPow[b] = sp->avgPow[b] * (1.0f - EQ_AVG_ALPHA) + p[b] * EQ_AVG_ALPHA; }
            if (n < 2000000) InterlockedIncrement(&sp->speechFrames);
        }
        InterlockedIncrement(&sp->seq);
        sp->heartbeat = (LONG)GetTickCount();
    }

    if (sp) { UnmapViewOfFile(sp); }
    if (hm) CloseHandle(hm);
    if (hf != INVALID_HANDLE_VALUE) CloseHandle(hf);
    delete[] win; delete[] re; delete[] im; delete[] cosT; delete[] sinT; delete[] pw; delete[] rev;
    return 0;
}

} // namespace

// ---------------------------------------------------------------------------
// Interface plugin SpectrAPO
// ---------------------------------------------------------------------------
SPECTRAPO_EXPORT void SpectrAPO_GetInfo(SpectrAPOInfo* info)
{
    ZeroMemory(info, sizeof(*info));
    info->apiVersion = SPECTRAPO_API_VERSION;
    StringCchCopyW(info->name, 64, L"Égaliseur");
    info->numParams = EQ_BANDS;               // 20 gains (dB), tous à 0 par défaut
}

SPECTRAPO_EXPORT void* SpectrAPO_Create(float sampleRate, uint32_t channels)
{
    EqState* s = new (std::nothrow) EqState();
    if (!s) return nullptr;
    s->channels = channels ? channels : 1;
    s->fs = sampleRate < 8000.0f ? 48000.0f : sampleRate;
    s->fir  = new (std::nothrow) float[(size_t)3 * EQ_NT]();
    s->hist = new (std::nothrow) float[(size_t)s->channels * kHistStride]();
    s->ring = new (std::nothrow) float[kRing]();
    if (!s->fir || !s->hist || !s->ring) { delete[] s->fir; delete[] s->hist; delete[] s->ring; delete s; return nullptr; }

    s->firCur = 2;                            // BuildFir écrit dans le tampon 0
    float zero[EQ_BANDS] = {};
    BuildFir(s, zero);                        // filtre neutre (simple retard) tant que les vrais gains ne sont pas arrivés

    s->stop = CreateEvent(nullptr, TRUE, FALSE, nullptr);
    s->wake = CreateEvent(nullptr, FALSE, FALSE, nullptr);     // à réarmement automatique
    if (s->stop && s->wake) s->thread = (HANDLE)_beginthreadex(nullptr, 0, Worker, s, 0, nullptr);
    return s;
}

SPECTRAPO_EXPORT void SpectrAPO_Destroy(void* inst)
{
    EqState* s = static_cast<EqState*>(inst);
    if (!s) return;
    if (s->thread) {
        SetEvent(s->stop);
        WaitForSingleObject(s->thread, 3000);
        CloseHandle(s->thread);
    }
    if (s->stop) CloseHandle(s->stop);
    if (s->wake) CloseHandle(s->wake);
    delete[] s->fir;
    delete[] s->hist;
    delete[] s->ring;
    delete s;
}

SPECTRAPO_EXPORT void SpectrAPO_Process(void* inst, float* buf, uint32_t frames, const float* params)
{
    EqState* s = static_cast<EqState*>(inst);
    if (!s || !buf || !params) return;
    const uint32_t ch = s->channels;

    // 1) son d'entrée (avant égalisation) -> tampon d'analyse (moyenne des canaux), seulement si l'analyse est demandée
    if (s->analyzing) {
        uint32_t w = (uint32_t)s->wpos;
        const float inv = 1.0f / (float)ch;
        for (uint32_t f = 0; f < frames; ++f) {
            const float* p = buf + (size_t)f * ch;
            float m = 0.0f;
            for (uint32_t c = 0; c < ch; ++c) m += p[c];
            s->ring[(w + f) & kMask] = m * inv;
        }
        InterlockedExchange(&s->wpos, (LONG)(w + frames));
    }

    // 2) gains modifiés ? -> le thread de fond recalcule le filtre FIR (jamais ici : pas de gros calcul dans le thread audio)
    float g[EQ_BANDS];
    bool changed = !s->gainInit;
    for (int b = 0; b < EQ_BANDS; ++b) {
        g[b] = ClampGain(params[b]);
        if (g[b] != s->lastGain[b]) changed = true;
    }
    if (changed) {
        memcpy(s->lastGain, g, sizeof(g));
        s->gainInit = true;
        if (s->thread) { memcpy(s->reqGain, g, sizeof(g)); SetEvent(s->wake); }
        else           BuildFir(s, g);        // pas de thread de fond (échec de création) : calcul sur place
    }

    // 3) convolution avec le filtre FIR : y[i] = somme_j h[j] * x[i-j]
    const LONG cur = s->firCur;
    const float* h = s->fir + (size_t)cur * EQ_NT;
    const int pk = s->firPeak[cur];
    uint32_t done = 0;
    while (done < frames) {
        const uint32_t n = (frames - done < kChunk) ? (frames - done) : kChunk;
        for (uint32_t c = 0; c < ch; ++c) {
            float* t = s->hist + (size_t)c * kHistStride;           // t[0 .. NT-2] = historique, puis le bloc
            for (uint32_t i = 0; i < n; ++i) t[EQ_NT - 1 + i] = buf[(size_t)(done + i) * ch + c];
            if (pk >= 0) {   // à plat : simple retard
                const float k = h[pk];
                for (uint32_t i = 0; i < n; ++i) {
                    float y = k * t[i + pk];
                    if (y > 1.0f) y = 1.0f; else if (y < -1.0f) y = -1.0f;
                    buf[(size_t)(done + i) * ch + c] = y;
                }
            } else {
                for (uint32_t i = 0; i < n; ++i) {
                    float y = Dot(h, t + i, EQ_NT);
                    if (y > 1.0f) y = 1.0f; else if (y < -1.0f) y = -1.0f;
                    buf[(size_t)(done + i) * ch + c] = y;
                }
            }
            memmove(t, t + n, (size_t)(EQ_NT - 1) * sizeof(float));  // nouvel historique = les EQ_NT-1 derniers échantillons
        }
        done += n;
    }
}
