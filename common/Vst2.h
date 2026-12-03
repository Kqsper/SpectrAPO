// Vst2.h - hôte VST2 minimal (utilisé par l'APO dans audiodg.exe ET par l'application pour l'éditeur).
// Les structures ci-dessous décrivent l'ABI binaire VST 2.x (déclarations écrites pour SpectrAPO).
//
// Limites volontaires : pas de MIDI, pas d'instruments, pas de VstTimeInfo ; effets audio en float32 uniquement.
#pragma once
#include <windows.h>
#include <strsafe.h>
#include <stdint.h>
#include <string.h>
#include <vector>

#define VST_CALL __cdecl

struct VstEffect;
typedef intptr_t (VST_CALL *VstHostCb)(VstEffect*, int32_t opcode, int32_t index, intptr_t value, void* ptr, float opt);
typedef intptr_t (VST_CALL *VstDispatchFn)(VstEffect*, int32_t opcode, int32_t index, intptr_t value, void* ptr, float opt);
typedef void     (VST_CALL *VstProcessFn)(VstEffect*, float** in, float** out, int32_t frames);
typedef void     (VST_CALL *VstSetParamFn)(VstEffect*, int32_t index, float value);
typedef float    (VST_CALL *VstGetParamFn)(VstEffect*, int32_t index);

struct VstEffect {                     // "AEffect"
    int32_t       magic;               // 'VstP' = 0x56737450
    VstDispatchFn dispatcher;
    VstProcessFn  process;             // obsolète
    VstSetParamFn setParameter;
    VstGetParamFn getParameter;
    int32_t numPrograms, numParams, numInputs, numOutputs, flags;
    intptr_t resvd1, resvd2;
    int32_t initialDelay, realQualities, offQualities;
    float   ioRatio;
    void*   object;
    void*   user;                      // utilisé par l'hôte : pointeur vers VstPlugin
    int32_t uniqueID, version;
    VstProcessFn processReplacing;
    void*   processReplacingDouble;
    char    future[56];
};
struct VstRect { int16_t top, left, bottom, right; };   // "ERect"

enum {
    kVstMagic = 0x56737450,
    kFlagHasEditor = 1 << 0,
    kFlagCanReplacing = 1 << 4,
    // opcodes plugin (dispatcher)
    kEffOpen = 0, kEffClose = 1, kEffGetParamName = 8, kEffSetSampleRate = 10, kEffSetBlockSize = 11,
    kEffMainsChanged = 12, kEffEditGetRect = 13, kEffEditOpen = 14, kEffEditClose = 15, kEffEditIdle = 19,
    kEffGetEffectName = 45, kEffStartProcess = 71, kEffStopProcess = 72
};

typedef VstEffect* (VST_CALL *VstEntryFn)(VstHostCb);
inline intptr_t VST_CALL VstHostCallback(VstEffect*, int32_t, int32_t, intptr_t, void*, float);

// Appels protégés : un plugin qui plante ne doit pas faire tomber audiodg.exe
static inline bool VstSafeEntry(VstEntryFn entry, VstEffect** out)
{
    __try { *out = entry(&VstHostCallback); return true; }
    __except (EXCEPTION_EXECUTE_HANDLER) { *out = nullptr; return false; }
}
static inline bool VstSafeInit(VstEffect* fx, float sr, int blockSize)
{
    __try {
        fx->dispatcher(fx, kEffOpen, 0, 0, nullptr, 0.0f);
        fx->dispatcher(fx, kEffSetSampleRate, 0, 0, nullptr, sr);
        fx->dispatcher(fx, kEffSetBlockSize, 0, (intptr_t)blockSize, nullptr, 0.0f);
        fx->dispatcher(fx, kEffMainsChanged, 0, 1, nullptr, 0.0f);
        fx->dispatcher(fx, kEffStartProcess, 0, 0, nullptr, 0.0f);
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) { return false; }
}
static inline bool VstSafeProcess(VstEffect* fx, float** in, float** out, int frames)
{
    __try { fx->processReplacing(fx, in, out, frames); return true; }
    __except (EXCEPTION_EXECUTE_HANDLER) { return false; }
}
static inline bool VstSafeClose(VstEffect* fx)
{
    __try {
        fx->dispatcher(fx, kEffStopProcess, 0, 0, nullptr, 0.0f);
        fx->dispatcher(fx, kEffMainsChanged, 0, 0, nullptr, 0.0f);
        fx->dispatcher(fx, kEffClose, 0, 0, nullptr, 0.0f);
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) { return false; }
}

class VstPlugin
{
public:
    VstEffect*   fx = nullptr;
    HMODULE      mod = nullptr;
    float        sampleRate = 48000.0f;
    int          maxFrames = 512;
    volatile bool failed = false;
    bool         failLogged = false;

    // Rappels pour l'éditeur (application) : le plugin modifie un paramètre / demande une taille de fenêtre.
    void* cbCtx = nullptr;
    void (*onAutomate)(void* ctx, int index, float value) = nullptr;
    void (*onSize)(void* ctx, int w, int h) = nullptr;

    ~VstPlugin() { Close(); }

    bool Load(const wchar_t* path, float sr, int maxFr, wchar_t* err, size_t errCch)
    {
        sampleRate = sr; maxFrames = maxFr;
        mod = LoadLibraryExW(path, nullptr, LOAD_WITH_ALTERED_SEARCH_PATH);   // trouve les .dll voisines du plugin
        if (!mod) { StringCchPrintfW(err, errCch, L"chargement impossible (erreur %lu) - plugin 32 bits ou dépendance manquante ?", GetLastError()); return false; }
        VstEntryFn entry = (VstEntryFn)GetProcAddress(mod, "VSTPluginMain");
        if (!entry) entry = (VstEntryFn)GetProcAddress(mod, "main");
        if (!entry) { StringCchCopyW(err, errCch, L"ce n'est pas un plugin VST2 (VSTPluginMain absent)"); Close(); return false; }
        VstEffect* e = nullptr;
        if (!VstSafeEntry(entry, &e) || !e || e->magic != kVstMagic) {
            StringCchCopyW(err, errCch, L"le plugin ne répond pas comme un VST2 valide");
            Close(); return false;
        }
        fx = e;
        fx->user = this;
        if (!(fx->flags & kFlagCanReplacing) || !fx->processReplacing) {
            StringCchCopyW(err, errCch, L"plugin VST trop ancien (processReplacing absent)"); Close(); return false;
        }
        if (fx->numInputs < 1 || fx->numOutputs < 1) {
            StringCchCopyW(err, errCch, L"ce VST n'est pas un effet audio (instrument ?)"); Close(); return false;
        }
        if (!VstSafeInit(fx, sr, maxFr)) {
            StringCchCopyW(err, errCch, L"le plugin a planté à l'initialisation"); fx = nullptr; Close(); return false;
        }
        const int nIn = fx->numInputs, nOut = fx->numOutputs;
        m_buf.assign((size_t)(nIn + nOut) * maxFr, 0.0f);
        m_in.resize(nIn); m_out.resize(nOut);
        for (int i = 0; i < nIn; ++i)  m_in[i]  = m_buf.data() + (size_t)i * maxFr;
        for (int i = 0; i < nOut; ++i) m_out[i] = m_buf.data() + (size_t)(nIn + i) * maxFr;
        m_last.assign(fx->numParams > 0 ? fx->numParams : 0, std_nan());
        return true;
    }

    void Close()
    {
        if (fx) { VstSafeClose(fx); fx = nullptr; }
        if (mod) { FreeLibrary(mod); mod = nullptr; }
    }

    int  NumParams() const { return fx ? fx->numParams : 0; }
    bool HasEditor() const { return fx && (fx->flags & kFlagHasEditor); }
    float GetParam(int i) { return (fx && i >= 0 && i < fx->numParams) ? fx->getParameter(fx, i) : 0.0f; }
    void  SetParam(int i, float v) { if (fx && i >= 0 && i < fx->numParams) fx->setParameter(fx, i, v); }

    intptr_t Dispatch(int op, int idx = 0, intptr_t val = 0, void* ptr = nullptr, float opt = 0.0f)
    {
        return fx ? fx->dispatcher(fx, op, idx, val, ptr, opt) : 0;
    }

    void GetName(wchar_t* out, size_t cch, const wchar_t* fallback)
    {
        char buf[256] = {};
        if (fx) Dispatch(kEffGetEffectName, 0, 0, buf);
        buf[255] = 0;
        if (buf[0]) MultiByteToWideChar(CP_ACP, 0, buf, -1, out, (int)cch);
        else StringCchCopyW(out, cch, fallback);
        out[cch - 1] = 0;
    }

    // Traitement temps réel : float32 entrelacé, `channels` canaux. params = tableau 0..1 partagé (indexé comme le plugin).
    void Process(float* inter, uint32_t frames, uint32_t channels, const float* params, int maxParams)
    {
        if (!fx || failed || channels == 0 || !params) return;
        int np = fx->numParams < maxParams ? fx->numParams : maxParams;
        for (int i = 0; i < np; ++i) {
            float v = params[i];
            if (!(v >= 0.0f)) v = 0.0f; else if (v > 1.0f) v = 1.0f;
            if (!(m_last[i] == v)) { fx->setParameter(fx, i, v); m_last[i] = v; }
        }
        const uint32_t nIn = (uint32_t)m_in.size(), nOut = (uint32_t)m_out.size();
        uint32_t done = 0;
        while (done < frames) {
            uint32_t n = frames - done;
            if (n > (uint32_t)maxFrames) n = (uint32_t)maxFrames;
            float* base = inter + (size_t)done * channels;
            for (uint32_t c = 0; c < nIn; ++c) {
                const uint32_t src = c < channels ? c : channels - 1;      // mono -> dupliqué sur les entrées
                float* d = m_in[c];
                for (uint32_t f = 0; f < n; ++f) d[f] = base[(size_t)f * channels + src];
            }
            if (!VstSafeProcess(fx, m_in.data(), m_out.data(), (int)n)) { failed = true; return; }   // buffer d'origine conservé
            for (uint32_t c = 0; c < channels; ++c) {
                const float* s = m_out[c < nOut ? c : nOut - 1];
                for (uint32_t f = 0; f < n; ++f) {
                    float x = s[f];
                    if (!(x == x)) x = 0.0f;                                // NaN -> silence
                    base[(size_t)f * channels + c] = x;
                }
            }
            done += n;
        }
    }

private:
    static float std_nan() { uint32_t b = 0x7FC00000u; float f; memcpy(&f, &b, 4); return f; }
    std::vector<float>  m_buf;
    std::vector<float*> m_in, m_out;
    std::vector<float>  m_last;
};

// Fonction hôte (rappels du plugin vers SpectrAPO)
inline intptr_t VST_CALL VstHostCallback(VstEffect* e, int32_t op, int32_t idx, intptr_t val, void* ptr, float opt)
{
    VstPlugin* p = e ? (VstPlugin*)e->user : nullptr;
    switch (op) {
    case 0:  // audioMasterAutomate
        if (p && p->onAutomate) p->onAutomate(p->cbCtx, idx, opt);
        return 0;
    case 1:  return 2400;                                   // audioMasterVersion
    case 13: return 1;                                      // audioMasterIOChanged
    case 15:                                                // audioMasterSizeWindow
        if (p && p->onSize) p->onSize(p->cbCtx, idx, (int)val);
        return 1;
    case 16: return (intptr_t)(p ? p->sampleRate : 48000.0f);   // audioMasterGetSampleRate
    case 17: return p ? p->maxFrames : 512;                     // audioMasterGetBlockSize
    case 22: return 1;                                      // audioMasterWillReplaceOrAccumulate : replace
    case 32: case 33:                                       // vendor / product string
        if (ptr) StringCchCopyA((char*)ptr, 64, "SpectrAPO");
        return 1;
    case 34: return 1000;                                   // vendor version
    case 37:                                                // audioMasterCanDo
        return (ptr && strcmp((const char*)ptr, "sizeWindow") == 0) ? 1 : 0;
    case 38: return 1;                                      // language : English
    case 42: case 43: case 44: return 1;                    // updateDisplay, beginEdit, endEdit
    default: return 0;                                      // idle, getTime (NULL), etc.
    }
}
