// SpectrAPO_APO.cpp - Audio Processing Object (APO) COM, chargé par le moteur audio de Windows (audiodg.exe).
// Principe identique à Equalizer APO : le micro est traité AVANT d'être remis à Discord & co.
// L'APO charge les plugins .dll (liste lue dans la mémoire partagée) et leur passe le son.
#include "../common/SpectrAPO.h"
#include "../common/SpectrAPOPlugin.h"
#include "../common/Vst2.h"
#include "../common/SoundboardShared.h"
#include "../common/SbVibrato.h"
#include "../common/SbPitch.h"
#include "../common/MicLevelShared.h"
#include <math.h>
#include <unknwn.h>
#include <mmreg.h>
#include <audioenginebaseapo.h>
#include <audiomediatype.h>
#include <new>
#include <vector>

#ifndef APOERR_ALREADY_INITIALIZED
#define APOERR_ALREADY_INITIALIZED ((HRESULT)0x88890002L)
#endif
#ifndef APOERR_FORMAT_NOT_SUPPORTED
#define APOERR_FORMAT_NOT_SUPPORTED ((HRESULT)0x88890008L)
#endif

static HMODULE       g_hModule  = nullptr;
static volatile LONG g_objCount = 0;
static volatile LONG g_lockCount = 0;

// IID de IAudioSystemEffects (interface "marqueur" vide)
static const GUID kIidSystemEffects = { 0x5fa00f27, 0xadd6, 0x499a, { 0x8a, 0x9d, 0x6b, 0x98, 0x52, 0x1f, 0xa7, 0x5b } };
// KSDATAFORMAT_SUBTYPE_IEEE_FLOAT
static const GUID kSubtypeFloat = { 0x00000003, 0x0000, 0x0010, { 0x80, 0x00, 0x00, 0xaa, 0x00, 0x38, 0x9b, 0x71 } };

static const APO_FLAG kApoFlags = (APO_FLAG)(APO_FLAG_INPLACE | APO_FLAG_SAMPLESPERFRAME_MUST_MATCH |
                                             APO_FLAG_FRAMESPERSECOND_MUST_MATCH | APO_FLAG_BITSPERSAMPLE_MUST_MATCH);

// ---------------------------------------------------------------------------
// Chaîne de plugins
// ---------------------------------------------------------------------------
struct PluginInst {
    HMODULE         mod;
    int             slot;
    void*           inst;
    SpectrAPO_Process_t process;
    SpectrAPO_Destroy_t destroy;
    VstPlugin*      vst;        // non nul : slot VST2 (les autres champs sont alors inutilisés)
    bool            failLogged;
};
struct Chain { std::vector<PluginInst> items; };

static void DestroyChain(Chain* c)
{
    if (!c) return;
    for (auto& p : c->items) {
        if (p.vst) { delete p.vst; continue; }
        if (p.inst && p.destroy) p.destroy(p.inst);
        if (p.mod) FreeLibrary(p.mod);
    }
    delete c;
}

// Description du format lue depuis WAVEFORMATEX (on n'utilise pas UNCOMPRESSED_AUDIO_FORMAT : absent de certains SDK).
struct FmtInfo {
    GUID   guidFormatType;
    DWORD  dwSamplesPerFrame;
    DWORD  dwBytesPerSampleContainer;
    float  fFramesPerSecond;
};

static bool GetFmt(IAudioMediaType* t, FmtInfo* f)
{
    if (!t) return false;
    const WAVEFORMATEX* w = t->GetAudioFormat();
    if (!w) return false;
    ZeroMemory(f, sizeof(*f));
    if (w->wFormatTag == WAVE_FORMAT_EXTENSIBLE && w->cbSize >= 22)
        f->guidFormatType = reinterpret_cast<const WAVEFORMATEXTENSIBLE*>(w)->SubFormat;
    else if (w->wFormatTag == WAVE_FORMAT_IEEE_FLOAT)
        f->guidFormatType = kSubtypeFloat;
    f->dwSamplesPerFrame = w->nChannels;
    f->dwBytesPerSampleContainer = w->wBitsPerSample / 8;
    f->fFramesPerSecond = (float)w->nSamplesPerSec;
    return true;
}
static bool IsFloat32(const FmtInfo& f)
{
    return IsEqualGUID(f.guidFormatType, kSubtypeFloat) && f.dwBytesPerSampleContainer == 4;
}

// ---------------------------------------------------------------------------
// L'APO
// ---------------------------------------------------------------------------
class SpectrAPO_APO;
// IUnknown "interne" (non délégant) de l'agrégation COM : Windows crée l'APO avec un pUnkOuter non nul.
struct InnerUnknown : public IUnknown {
    SpectrAPO_APO* o = nullptr;
    STDMETHODIMP QueryInterface(REFIID riid, void** ppv) override;
    STDMETHODIMP_(ULONG) AddRef() override;
    STDMETHODIMP_(ULONG) Release() override;
};

class SpectrAPO_APO : public IAudioProcessingObject,
               public IAudioProcessingObjectRT,
               public IAudioProcessingObjectConfiguration
{
public:
    explicit SpectrAPO_APO(IUnknown* outer) : m_outer(outer), m_ref(1), m_chain(nullptr), m_shared(nullptr), m_map(nullptr), m_channels(0), m_rate(48000.0f),
               m_thread(nullptr), m_stop(nullptr), m_builtGen(-1), m_initialized(false), m_sb(nullptr), m_sbMap(nullptr)
    {
        for (int i = 0; i < SB_MAX_SOUNDS; ++i) { m_sbSerial[i] = 0; m_sbStop[i] = 0; m_sbPos[i] = 0.0; m_sbAct[i] = false; m_sbGain[i] = 0.0f; }
        m_sbVib = new (std::nothrow) SbVib[SB_MAX_SOUNDS]();
        m_sbPit = new (std::nothrow) SbPitch[SB_MAX_SOUNDS]();
        if (m_sbVib && m_sbPit) for (int i = 0; i < SB_MAX_SOUNDS; ++i) { m_sbVib[i].Reset(); m_sbPit[i].Reset(); }
        m_inner.o = this;
        InitializeCriticalSection(&m_cs);
        InterlockedIncrement(&g_objCount);
    }
    ~SpectrAPO_APO()
    {
        StopWorker();
        DestroyChain(m_chain);
        if (m_shared) UnmapViewOfFile(m_shared);
        if (m_map) CloseHandle(m_map);
        if (m_sb) UnmapViewOfFile(m_sb);
        if (m_sbMap) CloseHandle(m_sbMap);
        if (m_lv) UnmapViewOfFile((void*)m_lv);
        if (m_lvMap) CloseHandle(m_lvMap);
        if (m_lvFile) CloseHandle(m_lvFile);
        delete[] m_sbVib;
        delete[] m_sbPit;
        DeleteCriticalSection(&m_cs);
        InterlockedDecrement(&g_objCount);
    }

    // ---- IUnknown (délègue à l'objet externe si agrégé) ----
    STDMETHODIMP QueryInterface(REFIID riid, void** ppv) override
    {
        return m_outer ? m_outer->QueryInterface(riid, ppv) : InnerQI(riid, ppv);
    }
    STDMETHODIMP_(ULONG) AddRef() override { return m_outer ? m_outer->AddRef() : InnerAddRef(); }
    STDMETHODIMP_(ULONG) Release() override { return m_outer ? m_outer->Release() : InnerRelease(); }

    // ---- IUnknown non délégant ----
    HRESULT InnerQI(REFIID riid, void** ppv)
    {
        if (!ppv) return E_POINTER;
        if (IsEqualIID(riid, __uuidof(IUnknown))) {
            *ppv = static_cast<IUnknown*>(&m_inner);
            InnerAddRef();
            return S_OK;
        }
        if (IsEqualIID(riid, __uuidof(IAudioProcessingObject)))
            *ppv = static_cast<IAudioProcessingObject*>(this);
        else if (IsEqualIID(riid, __uuidof(IAudioProcessingObjectRT)))
            *ppv = static_cast<IAudioProcessingObjectRT*>(this);
        else if (IsEqualIID(riid, __uuidof(IAudioProcessingObjectConfiguration)))
            *ppv = static_cast<IAudioProcessingObjectConfiguration*>(this);
        else if (IsEqualGUID(riid, kIidSystemEffects))
            *ppv = static_cast<IAudioProcessingObject*>(this);
        else {
            *ppv = nullptr;
            wchar_t gi[64] = L"?";
            StringFromGUID2(riid, gi, 64);
            SpectrAPOLog(L"APO", L"QueryInterface refusé : %s", gi);
            return E_NOINTERFACE;
        }
        static_cast<IUnknown*>(static_cast<IAudioProcessingObject*>(this))->AddRef();   // délégant
        return S_OK;
    }
    ULONG InnerAddRef() { return (ULONG)InterlockedIncrement(&m_ref); }
    ULONG InnerRelease()
    {
        LONG r = InterlockedDecrement(&m_ref);
        if (r == 0) delete this;
        return (ULONG)r;
    }

    // ---- IAudioProcessingObject ----
    STDMETHODIMP Reset() override { return S_OK; }
    STDMETHODIMP GetLatency(HNSTIME* pTime) override
    {
        if (!pTime) return E_POINTER;
        *pTime = 0;
        return S_OK;
    }
    STDMETHODIMP GetRegistrationProperties(APO_REG_PROPERTIES** ppRegProps) override
    {
        if (!ppRegProps) return E_POINTER;
        const UINT32 nIf = 3;
        size_t size = sizeof(APO_REG_PROPERTIES) + (nIf - 1) * sizeof(IID);
        APO_REG_PROPERTIES* p = (APO_REG_PROPERTIES*)CoTaskMemAlloc(size);
        if (!p) return E_OUTOFMEMORY;
        ZeroMemory(p, size);
        p->clsid = CLSID_SpectrAPO_APO;
        p->Flags = kApoFlags;
        StringCchCopyW(p->szFriendlyName, 256, L"SpectrAPO");
        StringCchCopyW(p->szCopyrightInfo, 256, L"SpectrAPO");
        p->u32MajorVersion = 1;
        p->u32MinorVersion = 0;
        p->u32MinInputConnections = 1;
        p->u32MaxInputConnections = 1;
        p->u32MinOutputConnections = 1;
        p->u32MaxOutputConnections = 1;
        p->u32MaxInstances = 0xFFFFFFFF;
        p->u32NumAPOInterfaces = nIf;
        p->iidAPOInterfaceList[0] = __uuidof(IAudioProcessingObject);
        p->iidAPOInterfaceList[1] = __uuidof(IAudioProcessingObjectRT);
        p->iidAPOInterfaceList[2] = __uuidof(IAudioProcessingObjectConfiguration);
        *ppRegProps = p;
        SpectrAPOLog(L"APO", L"GetRegistrationProperties");
        return S_OK;
    }
    STDMETHODIMP Initialize(UINT32 cbDataSize, BYTE* pbyData) override
    {
        (void)cbDataSize; (void)pbyData;
        if (m_initialized) return APOERR_ALREADY_INITIALIZED;
        m_initialized = true;
        SpectrAPOLog(L"APO", L"Initialize (cbDataSize=%u)", cbDataSize);
        return S_OK;
    }
    STDMETHODIMP IsInputFormatSupported(IAudioMediaType* pOutputFormat, IAudioMediaType* pRequestedInputFormat,
                                        IAudioMediaType** ppSupportedInputFormat) override
    {
        HRESULT hr = CheckFormat(pOutputFormat, pRequestedInputFormat, ppSupportedInputFormat);
        SpectrAPOLog(L"APO", L"IsInputFormatSupported -> 0x%08lX", (unsigned long)hr);
        return hr;
    }
    STDMETHODIMP IsOutputFormatSupported(IAudioMediaType* pInputFormat, IAudioMediaType* pRequestedOutputFormat,
                                         IAudioMediaType** ppSupportedOutputFormat) override
    {
        HRESULT hr = CheckFormat(pInputFormat, pRequestedOutputFormat, ppSupportedOutputFormat);
        SpectrAPOLog(L"APO", L"IsOutputFormatSupported -> 0x%08lX", (unsigned long)hr);
        return hr;
    }
    STDMETHODIMP GetInputChannelCount(UINT32* pu32ChannelCount) override
    {
        (void)pu32ChannelCount;
        return E_NOTIMPL;
    }

    // ---- IAudioProcessingObjectRT (thread audio temps réel) ----
    void STDMETHODCALLTYPE APOProcess(UINT32 nIn, APO_CONNECTION_PROPERTY** ppIn,
                                      UINT32 nOut, APO_CONNECTION_PROPERTY** ppOut) override
    {
        if (nIn < 1 || nOut < 1 || !ppIn || !ppOut) return;
        APO_CONNECTION_PROPERTY* in  = ppIn[0];
        APO_CONNECTION_PROPERTY* out = ppOut[0];
        const UINT32 frames = in->u32ValidFrameCount;

        if (in->u32BufferFlags == BUFFER_SILENT) {
            // micro silencieux : si un son de la soundboard joue, on envoie quand même le son (sur du silence)
            ReportLevel(nullptr, 0);   // niveau 0, mais l'application sait que l'APO traite ce micro (micro coupé, silence)
            if (SbWantsMix()) {
                float* sd = reinterpret_cast<float*>(out->pBuffer);
                ZeroMemory(sd, (size_t)frames * m_channels * sizeof(float));
                MixSounds(sd, frames, m_channels);
                out->u32ValidFrameCount = frames;
                out->u32BufferFlags = BUFFER_VALID;
                return;
            }
            out->u32ValidFrameCount = frames;
            out->u32BufferFlags = BUFFER_SILENT;
            return;
        }

        float* src = reinterpret_cast<float*>(in->pBuffer);
        float* dst = reinterpret_cast<float*>(out->pBuffer);
        const UINT32 ch = m_channels;
        if (src != dst) CopyMemory(dst, src, (size_t)frames * ch * sizeof(float));

        SpectrAPOShared* sh = m_shared;
        if (sh && sh->magic == SPECTRAPO_SHARED_MAGIC && !sh->bypass && TryEnterCriticalSection(&m_cs)) {
            if (m_chain) {
                for (auto& p : m_chain->items) {
                    SpectrAPOSlot& slot = sh->slots[p.slot];
                    if (!slot.enabled) continue;
                    if (p.vst) p.vst->Process(dst, frames, ch, slot.params, SPECTRAPO_MAX_PARAMS);
                    else       p.process(p.inst, dst, frames, slot.params);
                }
            }
            LeaveCriticalSection(&m_cs);
        }
        ReportLevel(dst, frames);     // niveau de la VOIX après tous les plugins (avant la soundboard) : affiché par la carte « Micro » du mixeur
        MixSounds(dst, frames, ch);   // soundboard : après tous les plugins (les effets de voix ne touchent pas les sons)
        out->u32ValidFrameCount = frames;
        out->u32BufferFlags = BUFFER_VALID;
    }
    UINT32 STDMETHODCALLTYPE CalcInputFrames(UINT32 u32OutputFrameCount) override { return u32OutputFrameCount; }
    UINT32 STDMETHODCALLTYPE CalcOutputFrames(UINT32 u32InputFrameCount) override { return u32InputFrameCount; }

    // ---- IAudioProcessingObjectConfiguration ----
    STDMETHODIMP LockForProcess(UINT32 nIn, APO_CONNECTION_DESCRIPTOR** ppIn,
                                UINT32 nOut, APO_CONNECTION_DESCRIPTOR** ppOut) override
    {
        if (nIn < 1 || nOut < 1 || !ppIn || !ppOut || !ppIn[0]) return E_INVALIDARG;
        FmtInfo f;
        if (!GetFmt(ppIn[0]->pFormat, &f)) { SpectrAPOLog(L"APO", L"LockForProcess: format illisible"); return E_FAIL; }
        if (!IsFloat32(f)) { SpectrAPOLog(L"APO", L"LockForProcess: format non float32"); return APOERR_FORMAT_NOT_SUPPORTED; }
        m_channels = f.dwSamplesPerFrame;
        m_rate = f.fFramesPerSecond;
        SpectrAPOLog(L"APO", L"LockForProcess: %u canaux, %.0f Hz", m_channels, m_rate);

        OpenShared();
        OpenSounds();
        if (!m_lv) m_lv = MicLevelOpen(&m_lvFile, &m_lvMap);   // niveau du micro après traitement, pour le mixeur de l'application
        LONG gen = -1;
        Chain* c = BuildChain(&gen);
        EnterCriticalSection(&m_cs);
        Chain* old = m_chain;
        m_chain = c;
        m_builtGen = gen;
        LeaveCriticalSection(&m_cs);
        DestroyChain(old);

        StartWorker();
        return S_OK;
    }
    STDMETHODIMP UnlockForProcess() override
    {
        StopWorker();
        EnterCriticalSection(&m_cs);
        Chain* old = m_chain;
        m_chain = nullptr;
        LeaveCriticalSection(&m_cs);
        DestroyChain(old);
        return S_OK;
    }

private:
    // Crête de la voix traitée -> level.bin (maximum depuis la dernière lecture par l'application). Appelé depuis le thread audio : aucune allocation.
    void ReportLevel(const float* buf, UINT32 frames)
    {
        MicLevel* lv = m_lv;
        if (!lv) return;
        float pk = 0.0f;
        if (buf) {
            const UINT32 n = frames * m_channels;
            for (UINT32 k = 0; k < n; ++k) { const float a = fabsf(buf[k]); if (a > pk) pk = a; }
        }
        if (pk > lv->peak) lv->peak = pk;
        lv->tick = (LONG)GetTickCount();
    }
    HRESULT CheckFormat(IAudioMediaType* other, IAudioMediaType* requested, IAudioMediaType** ppSupported)
    {
        if (!requested || !ppSupported) return E_POINTER;
        *ppSupported = nullptr;
        FmtInfo fr;
        if (!GetFmt(requested, &fr) || !IsFloat32(fr)) {
            if (requested && requested->GetAudioFormat())
                SpectrAPOLog(L"APO", L"format refusé : tag=0x%X bits=%u canaux=%u", requested->GetAudioFormat()->wFormatTag,
                         requested->GetAudioFormat()->wBitsPerSample, requested->GetAudioFormat()->nChannels);
            return APOERR_FORMAT_NOT_SUPPORTED;
        }
        if (other) {
            FmtInfo fo;
            if (GetFmt(other, &fo) &&
                (fo.dwSamplesPerFrame != fr.dwSamplesPerFrame || fo.fFramesPerSecond != fr.fFramesPerSecond))
                return APOERR_FORMAT_NOT_SUPPORTED;
        }
        requested->AddRef();
        *ppSupported = requested;
        return S_OK;
    }

    bool OpenShared()
    {
        if (m_shared) return true;
        wchar_t dir[MAX_PATH], path[MAX_PATH];
        SpectrAPODataDir(dir, MAX_PATH);
        StringCchPrintfW(path, MAX_PATH, L"%s\\shared.bin", dir);
        HANDLE f = CreateFileW(path, GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE,
                               nullptr, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
        if (f == INVALID_HANDLE_VALUE) {
            static volatile LONG once = 0;
            if (InterlockedExchange(&once, 1) == 0)
                SpectrAPOLog(L"APO", L"shared.bin introuvable/inaccessible (erreur %lu) : %s", GetLastError(), path);
            return false;
        }
        m_map = CreateFileMappingW(f, nullptr, PAGE_READONLY, 0, sizeof(SpectrAPOShared), nullptr);
        CloseHandle(f);
        if (!m_map) { SpectrAPOLog(L"APO", L"CreateFileMapping a échoué (%lu)", GetLastError()); return false; }
        m_shared = (SpectrAPOShared*)MapViewOfFile(m_map, FILE_MAP_READ, 0, 0, sizeof(SpectrAPOShared));
        if (!m_shared) {
            SpectrAPOLog(L"APO", L"MapViewOfFile a échoué (%lu)", GetLastError());
            CloseHandle(m_map); m_map = nullptr;
            return false;
        }
        SpectrAPOLog(L"APO", L"mémoire partagée ouverte");
        return true;
    }

    // ---- Soundboard : sounds.bin (écrit par l'application) ----
    bool OpenSounds()
    {
        if (m_sb) return true;
        wchar_t dir[MAX_PATH], path[MAX_PATH];
        SpectrAPODataDir(dir, MAX_PATH);
        SbSharedPath(path, MAX_PATH, dir);
        HANDLE f = CreateFileW(path, GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE,
                               nullptr, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
        if (f == INVALID_HANDLE_VALUE) return false;   // l'application ne l'a pas encore créé : on réessaiera
        LARGE_INTEGER sz = {};
        if (!GetFileSizeEx(f, &sz) || sz.QuadPart < (LONGLONG)sizeof(SbShared)) { CloseHandle(f); return false; }
        HANDLE map = CreateFileMappingW(f, nullptr, PAGE_READONLY, 0, (DWORD)sizeof(SbShared), nullptr);
        CloseHandle(f);
        if (!map) return false;
        SbShared* sb = (SbShared*)MapViewOfFile(map, FILE_MAP_READ, 0, 0, sizeof(SbShared));
        if (!sb) { CloseHandle(map); return false; }
        if (sb->magic != SB_MAGIC) { UnmapViewOfFile(sb); CloseHandle(map); return false; }
        for (int i = 0; i < SB_MAX_SOUNDS; ++i) { m_sbSerial[i] = sb->slot[i].serial; m_sbStop[i] = sb->slot[i].stop; m_sbAct[i] = false; m_sbPos[i] = 0.0; }   // les anciens déclenchements ne sont pas rejoués
        m_sbMap = map;
        MemoryBarrier();
        m_sb = sb;
        SpectrAPOLog(L"APO", L"soundboard : sounds.bin ouvert");
        return true;
    }

    bool SbWantsMix()
    {
        SbShared* sb = m_sb;
        if (!sb || sb->magic != SB_MAGIC) return false;
        for (int s = 0; s < SB_MAX_SOUNDS; ++s)
            if (m_sbAct[s] || sb->slot[s].serial != m_sbSerial[s]) return true;
        return false;
    }

    // Mélange les sons en cours dans le micro (mono -> tous les canaux, ré-échantillonnage linéaire 48 kHz -> fréquence du micro)
    void MixSounds(float* dst, UINT32 frames, UINT32 ch)
    {
        SbShared* sb = m_sb;
        if (!sb || sb->magic != SB_MAGIC || !ch || m_rate < 1000.0f || !m_sbVib || !m_sbPit) return;
        const double step = (double)SB_RATE / (double)m_rate;
        bool any = false;
        for (int s = 0; s < SB_MAX_SOUNDS; ++s) {
            SbSlot& sl = sb->slot[s];
            LONG vol = sl.volume; if (vol < 0) vol = 0; if (vol > 100) vol = 100;
            const float target = (float)vol * 0.013f;   // 100 % = 1,3 x le niveau d'origine
            const LONG ser = sl.serial;
            { const LONG stp = sl.stop; if (stp != m_sbStop[s]) { m_sbStop[s] = stp; m_sbAct[s] = false; } }   // arrêt demandé par le bouton Pause
            bool restart = false;
            if (ser != m_sbSerial[s]) { m_sbSerial[s] = ser; m_sbPos[s] = 0.0; m_sbAct[s] = true; m_sbGain[s] = target; restart = true; }
            if (!m_sbAct[s]) continue;
            LONG n = sl.frames;
            if (n < 2) { m_sbAct[s] = false; continue; }
            if (n > SB_MAX_FRAMES) n = SB_MAX_FRAMES;
            const int16_t* pcm = sb->pcm[s];
            float g = m_sbGain[s];
            double pos = m_sbPos[s];
            const bool vibOn = sl.vib != 0 && m_rate <= 280000.0f;
            const float vSpeed = sb->vibSpeed100 > 0 ? (float)sb->vibSpeed100 * 0.01f : SBV_DEFAULT_SPEED;
            const float vDepth = (float)sb->vibDepth;
            SbVib& vb = m_sbVib[s];
            const bool pitOn = sl.pit != 0 && m_rate <= 400000.0f;
            const float pSemi = (float)sb->pitSemi100 * 0.01f;
            SbPitch& pb = m_sbPit[s];
            if (restart) { vb.Reset(); pb.Reset(); }
            for (UINT32 i = 0; i < frames; ++i) {
                const LONG i0 = (LONG)pos;
                if (i0 >= n - 1) { m_sbAct[s] = false; break; }
                const float fr = (float)(pos - (double)i0);
                const float a = (float)pcm[i0], b = (float)pcm[i0 + 1];
                g += (target - g) * 0.004f;   // le curseur de volume ne fait pas de « clic »
                float o = (a + (b - a) * fr) * (1.0f / 32768.0f);
                o = pb.Process(o, pSemi, m_rate, pitOn);
                o = vb.Process(o, vSpeed, vDepth, m_rate, vibOn) * g;
                float* d = dst + (size_t)i * ch;
                for (UINT32 c = 0; c < ch; ++c) d[c] += o;
                pos += step;
            }
            m_sbGain[s] = g;
            m_sbPos[s] = pos;
            any = true;
        }
        if (any) {   // pas de dépassement au-delà de la pleine échelle
            const size_t total = (size_t)frames * ch;
            for (size_t k = 0; k < total; ++k) { if (dst[k] > 1.0f) dst[k] = 1.0f; else if (dst[k] < -1.0f) dst[k] = -1.0f; }
        }
    }

    Chain* BuildChain(LONG* genOut)
    {
        *genOut = -1;
        if (!m_shared || m_shared->magic != SPECTRAPO_SHARED_MAGIC) return nullptr;
        Chain* c = new (std::nothrow) Chain();
        if (!c) return nullptr;
        LONG gen = m_shared->chainGeneration;
        LONG count = m_shared->slotCount;
        if (count > SPECTRAPO_MAX_SLOTS) count = SPECTRAPO_MAX_SLOTS;
        if (count < 0) count = 0;
        for (int i = 0; i < count; ++i) {
            wchar_t path[MAX_PATH];
            CopyMemory(path, m_shared->slots[i].path, sizeof(path));
            path[MAX_PATH - 1] = 0;
            if (!path[0]) continue;
            if (m_shared->slots[i].type == SPECTRAPO_SLOT_VST2) {
                VstPlugin* v = new (std::nothrow) VstPlugin();
                wchar_t err[200] = L"";
                if (!v || !v->Load(path, m_rate, 8192, err, 200)) {
                    SpectrAPOLog(L"APO", L"VST non chargé (%s) : %s", err, path);
                    delete v;
                    continue;
                }
                PluginInst vi = {};
                vi.slot = i; vi.vst = v;
                c->items.push_back(vi);
                SpectrAPOLog(L"APO", L"VST chargé (slot %d, %d entrées, %d sorties, %d paramètres) : %s",
                         i, v->fx->numInputs, v->fx->numOutputs, v->fx->numParams, path);
                continue;
            }
            HMODULE m = LoadLibraryW(path);
            if (!m) { SpectrAPOLog(L"APO", L"LoadLibrary a échoué (%lu) : %s", GetLastError(), path); continue; }
            auto proc    = (SpectrAPO_Process_t)GetProcAddress(m, "SpectrAPO_Process");
            auto create  = (SpectrAPO_Create_t)GetProcAddress(m, "SpectrAPO_Create");
            auto destroy = (SpectrAPO_Destroy_t)GetProcAddress(m, "SpectrAPO_Destroy");
            if (!proc || !create || !destroy) {
                SpectrAPOLog(L"APO", L"plugin invalide (exports manquants) : %s", path);
                FreeLibrary(m);
                continue;
            }
            void* inst = create(m_rate, m_channels);
            if (!inst) { SpectrAPOLog(L"APO", L"SpectrAPO_Create a échoué : %s", path); FreeLibrary(m); continue; }
            PluginInst pi = {};
            pi.mod = m; pi.slot = i; pi.inst = inst; pi.process = proc; pi.destroy = destroy;
            c->items.push_back(pi);
            SpectrAPOLog(L"APO", L"plugin chargé (slot %d) : %s", i, path);
        }
        SpectrAPOLog(L"APO", L"chaîne construite : %d slot(s) dans shared.bin, %d chargé(s), limite de cette DLL = %d", (int)count, (int)c->items.size(), (int)SPECTRAPO_MAX_SLOTS);
        *genOut = gen;
        return c;
    }

    // Thread de fond : recharge la chaîne quand l'application ajoute/retire un plugin.
    void StartWorker()
    {
        if (m_thread) return;
        m_stop = CreateEventW(nullptr, TRUE, FALSE, nullptr);
        if (!m_stop) return;
        m_thread = CreateThread(nullptr, 0, &SpectrAPO_APO::WorkerThunk, this, 0, nullptr);
        if (!m_thread) { CloseHandle(m_stop); m_stop = nullptr; }
    }
    void StopWorker()
    {
        if (m_thread) {
            SetEvent(m_stop);
            WaitForSingleObject(m_thread, 5000);
            CloseHandle(m_thread);
            m_thread = nullptr;
        }
        if (m_stop) { CloseHandle(m_stop); m_stop = nullptr; }
    }
    static DWORD WINAPI WorkerThunk(LPVOID p) { static_cast<SpectrAPO_APO*>(p)->WorkerLoop(); return 0; }
    void WorkerLoop()
    {
        while (WaitForSingleObject(m_stop, 500) == WAIT_TIMEOUT) {
            EnterCriticalSection(&m_cs);
            if (m_chain)
                for (auto& p : m_chain->items)
                    if (p.vst && p.vst->failed && !p.failLogged) {
                        p.failLogged = true;
                        SpectrAPOLog(L"APO", L"VST désactivé : le plugin a planté (slot %d)", p.slot);
                    }
            LeaveCriticalSection(&m_cs);
            if (!m_sb) OpenSounds();   // la soundboard peut être créée après l'APO
            if (!m_shared && !OpenShared()) continue;
            if (m_shared->magic != SPECTRAPO_SHARED_MAGIC) continue;
            if (m_shared->chainGeneration == m_builtGen && m_chain) continue;
            LONG gen = -1;
            Chain* c = BuildChain(&gen);
            EnterCriticalSection(&m_cs);
            Chain* old = m_chain;
            m_chain = c;
            m_builtGen = gen;
            LeaveCriticalSection(&m_cs);
            DestroyChain(old);
        }
    }

    InnerUnknown     m_inner;
    IUnknown*        m_outer;     // non compté (règle de l'agrégation COM)
    LONG             m_ref;
    CRITICAL_SECTION m_cs;
    Chain*           m_chain;
    SpectrAPOShared*     m_shared;
    HANDLE           m_map;
    UINT32           m_channels;
    float            m_rate;
    HANDLE           m_thread;
    HANDLE           m_stop;
    LONG             m_builtGen;
    bool             m_initialized;
    SbShared*        m_sb;        // soundboard (lecture seule)
    HANDLE           m_sbMap;
    MicLevel*        m_lv = nullptr;       // level.bin : niveau du micro après traitement (écrit par l'APO)
    HANDLE           m_lvFile = nullptr;
    HANDLE           m_lvMap = nullptr;
    LONG             m_sbSerial[SB_MAX_SOUNDS];
    LONG             m_sbStop[SB_MAX_SOUNDS];
    double           m_sbPos[SB_MAX_SOUNDS];
    bool             m_sbAct[SB_MAX_SOUNDS];
    float            m_sbGain[SB_MAX_SOUNDS];
    SbPitch*         m_sbPit;
    SbVib*           m_sbVib;     // un vibrato par son (alloué une fois, ~1,3 Mo)
};

// ---------------------------------------------------------------------------
// Fabrique de classe COM + exports de la DLL
// ---------------------------------------------------------------------------
STDMETHODIMP InnerUnknown::QueryInterface(REFIID riid, void** ppv) { return o->InnerQI(riid, ppv); }
STDMETHODIMP_(ULONG) InnerUnknown::AddRef() { return o->InnerAddRef(); }
STDMETHODIMP_(ULONG) InnerUnknown::Release() { return o->InnerRelease(); }

class Factory : public IClassFactory
{
public:
    Factory() : m_ref(1) {}
    STDMETHODIMP QueryInterface(REFIID riid, void** ppv) override
    {
        if (!ppv) return E_POINTER;
        if (IsEqualIID(riid, __uuidof(IUnknown)) || IsEqualIID(riid, __uuidof(IClassFactory))) {
            *ppv = static_cast<IClassFactory*>(this);
            AddRef();
            return S_OK;
        }
        *ppv = nullptr;
        return E_NOINTERFACE;
    }
    STDMETHODIMP_(ULONG) AddRef() override { return (ULONG)InterlockedIncrement(&m_ref); }
    STDMETHODIMP_(ULONG) Release() override
    {
        LONG r = InterlockedDecrement(&m_ref);
        if (r == 0) delete this;
        return (ULONG)r;
    }
    STDMETHODIMP CreateInstance(IUnknown* outer, REFIID riid, void** ppv) override
    {
        DWORD code = 0;
        HRESULT hr = E_FAIL;
        __try {
            hr = DoCreate(outer, riid, ppv);
        } __except (code = GetExceptionCode(), EXCEPTION_EXECUTE_HANDLER) {
            SpectrAPOLog(L"APO", L"CreateInstance : EXCEPTION 0x%08lX", (unsigned long)code);
            return E_FAIL;
        }
        return hr;
    }
    static HRESULT DoCreate(IUnknown* outer, REFIID riid, void** ppv)
    {
        wchar_t gi[64] = L"?";
        StringFromGUID2(riid, gi, 64);
        SpectrAPOLog(L"APO", L"CreateInstance appelé riid=%s outer=%p ppv=%p", gi, (void*)outer, (void*)ppv);
        if (!ppv) return E_POINTER;
        // Agrégation COM : seul IID_IUnknown est permis quand pUnkOuter n'est pas nul.
        if (outer && !IsEqualIID(riid, __uuidof(IUnknown))) return CLASS_E_NOAGGREGATION;
        SpectrAPO_APO* o = new (std::nothrow) SpectrAPO_APO(outer);
        if (!o) return E_OUTOFMEMORY;
        HRESULT hr = o->InnerQI(riid, ppv);   // toujours non délégant à la création
        SpectrAPOLog(L"APO", L"CreateInstance -> 0x%08lX (agrégé=%d)", (unsigned long)hr, outer ? 1 : 0);
        o->InnerRelease();
        return hr;
    }
    STDMETHODIMP LockServer(BOOL lock) override
    {
        if (lock) InterlockedIncrement(&g_lockCount); else InterlockedDecrement(&g_lockCount);
        return S_OK;
    }
private:
    LONG m_ref;
};

BOOL APIENTRY DllMain(HMODULE h, DWORD reason, LPVOID)
{
    if (reason == DLL_PROCESS_ATTACH) {
        g_hModule = h;
        DisableThreadLibraryCalls(h);
    }
    return TRUE;
}

STDAPI DllGetClassObject(REFCLSID rclsid, REFIID riid, LPVOID* ppv)
{
    if (!ppv) return E_POINTER;
    *ppv = nullptr;
    {
        wchar_t exe[MAX_PATH] = L"?";
        GetModuleFileNameW(nullptr, exe, MAX_PATH);
        wchar_t g[64] = L"?";
        StringFromGUID2(rclsid, g, 64);
        SpectrAPOLog(L"APO", L"DllGetClassObject clsid=%s hôte=%s", g, exe);
    }
    if (!IsEqualCLSID(rclsid, CLSID_SpectrAPO_APO)) return CLASS_E_CLASSNOTAVAILABLE;
    Factory* f = new (std::nothrow) Factory();
    if (!f) return E_OUTOFMEMORY;
    HRESULT hr = f->QueryInterface(riid, ppv);
    f->Release();
    wchar_t gi[64] = L"?";
    StringFromGUID2(riid, gi, 64);
    SpectrAPOLog(L"APO", L"DllGetClassObject riid=%s -> 0x%08lX", gi, (unsigned long)hr);
    return hr;
}

STDAPI DllCanUnloadNow()
{
    return (g_objCount == 0 && g_lockCount == 0) ? S_OK : S_FALSE;
}

// --- Enregistrement dans le registre (regsvr32 ou appelé par l'application) ---
static LONG SetStr(HKEY k, const wchar_t* name, const wchar_t* v)
{
    return RegSetValueExW(k, name, 0, REG_SZ, (const BYTE*)v, (DWORD)((lstrlenW(v) + 1) * sizeof(wchar_t)));
}
static LONG SetDw(HKEY k, const wchar_t* name, DWORD v)
{
    return RegSetValueExW(k, name, 0, REG_DWORD, (const BYTE*)&v, sizeof(v));
}
static LONG CreateKey(const wchar_t* path, HKEY* out)
{
    return RegCreateKeyExW(HKEY_LOCAL_MACHINE, path, 0, nullptr, 0, KEY_WRITE | KEY_WOW64_64KEY, nullptr, out, nullptr);
}

STDAPI DllRegisterServer()
{
    wchar_t dll[MAX_PATH];
    GetModuleFileNameW(g_hModule, dll, MAX_PATH);
    HKEY k = nullptr;
    LONG r;

    r = CreateKey(L"SOFTWARE\\Classes\\CLSID\\" SPECTRAPO_CLSID_STRING, &k);
    if (r) return HRESULT_FROM_WIN32(r);
    SetStr(k, nullptr, L"SpectrAPO APO");
    RegCloseKey(k);

    r = CreateKey(L"SOFTWARE\\Classes\\CLSID\\" SPECTRAPO_CLSID_STRING L"\\InprocServer32", &k);
    if (r) return HRESULT_FROM_WIN32(r);
    SetStr(k, nullptr, dll);
    SetStr(k, L"ThreadingModel", L"Both");
    RegCloseKey(k);

    r = CreateKey(L"SOFTWARE\\Classes\\AudioEngine\\AudioProcessingObjects\\" SPECTRAPO_CLSID_STRING, &k);
    if (r) return HRESULT_FROM_WIN32(r);
    SetStr(k, L"FriendlyName", L"SpectrAPO");
    SetStr(k, L"Copyright", L"SpectrAPO");
    SetDw(k, L"MajorVersion", 1);
    SetDw(k, L"MinorVersion", 0);
    SetDw(k, L"Flags", (DWORD)kApoFlags);
    SetDw(k, L"MinInputConnections", 1);
    SetDw(k, L"MaxInputConnections", 1);
    SetDw(k, L"MinOutputConnections", 1);
    SetDw(k, L"MaxOutputConnections", 1);
    SetDw(k, L"MaxInstances", 0xFFFFFFFF);
    SetDw(k, L"NumAPOInterfaces", 3);
    wchar_t g[64];
    StringFromGUID2(__uuidof(IAudioProcessingObject), g, 64);              SetStr(k, L"APOInterface0", g);
    StringFromGUID2(__uuidof(IAudioProcessingObjectRT), g, 64);            SetStr(k, L"APOInterface1", g);
    StringFromGUID2(__uuidof(IAudioProcessingObjectConfiguration), g, 64); SetStr(k, L"APOInterface2", g);
    RegCloseKey(k);

    SpectrAPOLog(L"APO", L"DllRegisterServer OK : %s", dll);
    return S_OK;
}

STDAPI DllUnregisterServer()
{
    HKEY root = nullptr;
    if (RegOpenKeyExW(HKEY_LOCAL_MACHINE, L"SOFTWARE\\Classes", 0, KEY_ALL_ACCESS | KEY_WOW64_64KEY, &root) == ERROR_SUCCESS) {
        RegDeleteTreeW(root, L"CLSID\\" SPECTRAPO_CLSID_STRING);
        RegDeleteTreeW(root, L"AudioEngine\\AudioProcessingObjects\\" SPECTRAPO_CLSID_STRING);
        RegCloseKey(root);
    }
    return S_OK;
}
