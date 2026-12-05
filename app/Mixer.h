// Mixer.h - mixeur de volume par application (onglet « Mixeur » de SpectrAPO.exe).
//
// * Une session audio WASAPI = un flux sonore d'une application sur UNE sortie audio. Le mixeur liste les sessions de la sortie choisie
//   (par défaut : la sortie par défaut de Windows, qu'il suit si elle change), regroupées par application (même .exe).
// * Volume / muet : ISimpleAudioVolume de chaque session (même réglage que le mélangeur de volume de Windows).
// * Niveau en direct : IAudioMeterInformation de la session (valeur crête 0..1, lue par le minuteur de l'interface).
// * Liste à jour automatiquement : IAudioSessionNotification (nouvelle session), IAudioSessionEvents (session inactive / fermée)
//   et IMMNotificationClient (sortie branchée / débranchée / par défaut modifiée). Ces rappels arrivent sur des threads de Windows :
//   ils ne font QUE poster le message WM_MIXCHANGED à la fenêtre ; la liste est reconstruite par le thread de l'interface.
// * Tout le reste (g_mixApps, MixRefresh, MixSetVolume...) n'est appelé que par le thread de l'interface.
// * Le mixeur n'est actif (COM, notifications) que tant que son panneau est ouvert : MixStart() à l'ouverture, MixStop() à la fermeture.
#pragma once
#include <windows.h>
#include <winver.h>
#include <mmdeviceapi.h>
#include <audioclient.h>      // ISimpleAudioVolume
#include <audiopolicy.h>       // IAudioSessionManager2, IAudioSessionControl2, IAudioSessionEvents
#include <endpointvolume.h>    // IAudioMeterInformation
#include <propsys.h>
#include <functiondiscoverykeys_devpkey.h>
#include <strsafe.h>
#include <string>
#include <vector>
#include <map>
#include <set>
#include <atomic>
#include <algorithm>
#include <cmath>
#include <initializer_list>

#pragma comment(lib, "version.lib")
#pragma comment(lib, "advapi32.lib")

#define WM_MIXCHANGED (WM_APP + 44)   // posté par les rappels de Windows : la liste des sessions ou des sorties a changé

struct MixSess {
    IAudioSessionControl*   ctrl  = nullptr;
    ISimpleAudioVolume*     vol   = nullptr;
    IAudioMeterInformation* meter = nullptr;
    DWORD        pid = 0;        // (journal de diagnostic uniquement)
    std::wstring tag;            // nom court de l'application (journal de diagnostic uniquement)
};

struct MixApp {
    std::wstring key;            // exécutable en minuscules (ou « *system* » pour les sons système) : sert à regrouper les sessions
    std::wstring name;           // nom affiché (description du fichier .exe)
    bool  system = false;        // sons système de Windows (nom traduit par l'interface)
    bool  master = false;        // carte « Volume Windows » : volume général de la sortie (IAudioEndpointVolume), pas une application
    bool  active = false;        // au moins une session en cours de lecture (sinon : application ouverte mais silencieuse)
    float volume = 1.0f;         // 0..1
    bool  muted  = false;
    float level  = 0.0f;         // niveau affiché 0..1 (échelle en dB, retombée progressive)
    float trail  = 0.0f;         // traînée 0..1 : ancien niveau, maintenu un court instant puis qui retombe jusqu'au niveau en direct
    float rawTmp = 0.0f, pkTmp = 0.0f;   // mesures de l'image en cours (niveau brut des sessions / niveau après volume)
    int   trailHold = 0;         // nombre d'images pendant lesquelles la traînée est maintenue avant de retomber
    std::vector<MixSess> sess;
};

struct MixDev { std::wstring id, name; };

static std::vector<MixApp> g_mixApps;       // applications de la sortie choisie, triées par nom (sons système en dernier)
static std::vector<MixDev> g_mixDevs;       // sorties audio actives
static std::wstring        g_mixDevId;      // sortie choisie ; vide = sortie par défaut de Windows (suivie)
static std::wstring        g_mixDevName;    // nom de la sortie réellement utilisée
static std::wstring        g_mixDefName;    // nom de la sortie par défaut de Windows
static HWND                g_mixHwnd = nullptr;
static IAudioEndpointVolume*   g_mixEpv = nullptr;   // volume général de la sortie choisie (carte « Volume Windows »)
static IAudioMeterInformation* g_mixEpm = nullptr;   // niveau de la sortie (après le volume général)
static std::set<std::wstring>  g_mixHidden;          // applications masquées (clé = .exe en minuscules), mémorisées dans le registre
static bool                g_mixDebug = true;        // diagnostic TEMPORAIRE (actif par défaut, limité à 80 lignes à chaque ouverture de l'onglet) -> C:\ProgramData\SpectrAPO\spectrapo.log ; HKLM\SOFTWARE\SpectrAPO, valeur DWORD « MixerDebug » = 0 le coupe
static int                 g_mixDbgBudget = 0;       // lignes de journal restantes
static std::atomic<bool>   g_mixPending{ false };   // un WM_MIXCHANGED est déjà en attente (évite d'inonder la fenêtre)

static IMMDeviceEnumerator*  g_mixEnum = nullptr;
static IAudioSessionManager2* g_mixMgr = nullptr;

static void MixPost()
{
    if (g_mixHwnd && !g_mixPending.exchange(true)) PostMessageW(g_mixHwnd, WM_MIXCHANGED, 0, 0);
}

// Un seul objet reçoit tous les rappels (sessions créées, sessions modifiées, sorties modifiées).
class MixNotifier : public IAudioSessionNotification, public IAudioSessionEvents, public IMMNotificationClient
{
    LONG m_ref = 1;
public:
    // IUnknown
    STDMETHODIMP QueryInterface(REFIID riid, void** ppv) override
    {
        if (!ppv) return E_POINTER;
        if (riid == __uuidof(IUnknown) || riid == __uuidof(IAudioSessionNotification)) *ppv = static_cast<IAudioSessionNotification*>(this);
        else if (riid == __uuidof(IAudioSessionEvents))  *ppv = static_cast<IAudioSessionEvents*>(this);
        else if (riid == __uuidof(IMMNotificationClient)) *ppv = static_cast<IMMNotificationClient*>(this);
        else { *ppv = nullptr; return E_NOINTERFACE; }
        AddRef();
        return S_OK;
    }
    STDMETHODIMP_(ULONG) AddRef() override { return (ULONG)InterlockedIncrement(&m_ref); }
    STDMETHODIMP_(ULONG) Release() override
    {
        const LONG r = InterlockedDecrement(&m_ref);
        if (r == 0) delete this;
        return (ULONG)r;
    }
    // IAudioSessionNotification : une application ouvre un nouveau flux sonore
    STDMETHODIMP OnSessionCreated(IAudioSessionControl*) override { MixPost(); return S_OK; }
    // IAudioSessionEvents : le volume est relu en continu par le minuteur, seuls l'état et la fermeture changent la liste
    STDMETHODIMP OnDisplayNameChanged(LPCWSTR, LPCGUID) override { return S_OK; }
    STDMETHODIMP OnIconPathChanged(LPCWSTR, LPCGUID) override { return S_OK; }
    STDMETHODIMP OnSimpleVolumeChanged(float, BOOL, LPCGUID) override { return S_OK; }
    STDMETHODIMP OnChannelVolumeChanged(DWORD, float[], DWORD, LPCGUID) override { return S_OK; }
    STDMETHODIMP OnGroupingParamChanged(LPCGUID, LPCGUID) override { return S_OK; }
    STDMETHODIMP OnStateChanged(AudioSessionState) override { MixPost(); return S_OK; }
    STDMETHODIMP OnSessionDisconnected(AudioSessionDisconnectReason) override { MixPost(); return S_OK; }
    // IMMNotificationClient : sortie branchée / débranchée / désactivée, ou sortie par défaut de Windows modifiée
    STDMETHODIMP OnDeviceStateChanged(LPCWSTR, DWORD) override { MixPost(); return S_OK; }
    STDMETHODIMP OnDeviceAdded(LPCWSTR) override { MixPost(); return S_OK; }
    STDMETHODIMP OnDeviceRemoved(LPCWSTR) override { MixPost(); return S_OK; }
    STDMETHODIMP OnDefaultDeviceChanged(EDataFlow flow, ERole role, LPCWSTR) override { if (flow == eRender && role == eConsole) MixPost(); return S_OK; }
    STDMETHODIMP OnPropertyValueChanged(LPCWSTR, const PROPERTYKEY) override { return S_OK; }
};

static MixNotifier* g_mixNotif = nullptr;
static IAudioSessionEvents*   MixEv() { return g_mixNotif ? static_cast<IAudioSessionEvents*>(g_mixNotif) : nullptr; }
static IAudioSessionNotification* MixSn() { return g_mixNotif ? static_cast<IAudioSessionNotification*>(g_mixNotif) : nullptr; }
static IMMNotificationClient* MixNc() { return g_mixNotif ? static_cast<IMMNotificationClient*>(g_mixNotif) : nullptr; }

// ---------------------------------------------------------------------------
// Sorties audio
// ---------------------------------------------------------------------------
static std::wstring MixDevName(IMMDevice* d)
{
    std::wstring r;
    IPropertyStore* ps = nullptr;
    if (d && SUCCEEDED(d->OpenPropertyStore(STGM_READ, &ps)) && ps) {
        PROPVARIANT v;
        PropVariantInit(&v);
        if (SUCCEEDED(ps->GetValue(PKEY_Device_FriendlyName, &v)) && v.vt == VT_LPWSTR && v.pwszVal) r = v.pwszVal;
        PropVariantClear(&v);
        ps->Release();
    }
    return r;
}

// Liste des sorties actives + nom de la sortie par défaut de Windows
static void MixEnumDevices()
{
    g_mixDevs.clear();
    g_mixDefName.clear();
    if (!g_mixEnum) return;
    IMMDevice* def = nullptr;
    if (SUCCEEDED(g_mixEnum->GetDefaultAudioEndpoint(eRender, eConsole, &def)) && def) {
        g_mixDefName = MixDevName(def);
        def->Release();
    }
    IMMDeviceCollection* col = nullptr;
    if (FAILED(g_mixEnum->EnumAudioEndpoints(eRender, DEVICE_STATE_ACTIVE, &col)) || !col) return;
    UINT n = 0;
    col->GetCount(&n);
    for (UINT i = 0; i < n; ++i) {
        IMMDevice* d = nullptr;
        if (FAILED(col->Item(i, &d)) || !d) continue;
        LPWSTR id = nullptr;
        if (SUCCEEDED(d->GetId(&id)) && id) {
            MixDev md;
            md.id = id;
            md.name = MixDevName(d);
            g_mixDevs.push_back(md);
            CoTaskMemFree(id);
        }
        d->Release();
    }
    col->Release();
}

// Sortie à utiliser : celle qui est choisie si elle est branchée, sinon la sortie par défaut de Windows
static IMMDevice* MixOpenDevice()
{
    if (!g_mixEnum) return nullptr;
    IMMDevice* d = nullptr;
    if (!g_mixDevId.empty()) {
        if (SUCCEEDED(g_mixEnum->GetDevice(g_mixDevId.c_str(), &d)) && d) {
            DWORD st = 0;
            if (SUCCEEDED(d->GetState(&st)) && st == DEVICE_STATE_ACTIVE) return d;
            d->Release();
            d = nullptr;
        }
    }
    if (FAILED(g_mixEnum->GetDefaultAudioEndpoint(eRender, eConsole, &d))) return nullptr;
    return d;
}

// Choix mémorisé : HKLM\SOFTWARE\SpectrAPO, valeur « MixerOutput » (identifiant de la sortie ; absente = sortie par défaut de Windows)
static void MixLoadPrefs()
{
    wchar_t buf[512];
    DWORD cb = sizeof(buf);
    g_mixDevId.clear();
    { DWORD dv = 0, dcb = sizeof(dv); if (RegGetValueW(HKEY_LOCAL_MACHINE, L"SOFTWARE\\SpectrAPO", L"MixerDebug", RRF_RT_REG_DWORD, nullptr, &dv, &dcb) == ERROR_SUCCESS) g_mixDebug = dv != 0; }
    if (RegGetValueW(HKEY_LOCAL_MACHINE, L"SOFTWARE\\SpectrAPO", L"MixerOutput", RRF_RT_REG_SZ, nullptr, buf, &cb) == ERROR_SUCCESS) g_mixDevId = buf;
    g_mixHidden.clear();
    static wchar_t hb[8192];   // applications masquées : clés séparées par « | »
    DWORD hcb = sizeof(hb);
    if (RegGetValueW(HKEY_LOCAL_MACHINE, L"SOFTWARE\\SpectrAPO", L"MixerHidden", RRF_RT_REG_SZ, nullptr, hb, &hcb) == ERROR_SUCCESS) {
        std::wstring all = hb, cur;
        for (wchar_t ch : all) { if (ch == L'|') { if (!cur.empty()) g_mixHidden.insert(cur); cur.clear(); } else cur += ch; }
        if (!cur.empty()) g_mixHidden.insert(cur);
    }
}
static void MixSavePrefs()
{
    HKEY k;
    if (RegCreateKeyExW(HKEY_LOCAL_MACHINE, L"SOFTWARE\\SpectrAPO", 0, nullptr, 0, KEY_ALL_ACCESS, nullptr, &k, nullptr) == ERROR_SUCCESS) {
        if (g_mixDevId.empty()) RegDeleteValueW(k, L"MixerOutput");
        else RegSetValueExW(k, L"MixerOutput", 0, REG_SZ, (const BYTE*)g_mixDevId.c_str(), (DWORD)((g_mixDevId.size() + 1) * sizeof(wchar_t)));
        if (g_mixHidden.empty()) RegDeleteValueW(k, L"MixerHidden");
        else {
            std::wstring all;
            for (const std::wstring& h : g_mixHidden) { all += h; all += L'|'; }
            if (all.size() < 8000) RegSetValueExW(k, L"MixerHidden", 0, REG_SZ, (const BYTE*)all.c_str(), (DWORD)((all.size() + 1) * sizeof(wchar_t)));
        }
        RegCloseKey(k);
    }
}

// ---------------------------------------------------------------------------
// Applications
// ---------------------------------------------------------------------------
static bool MixProcPath(DWORD pid, std::wstring& out)
{
    if (!pid) return false;
    HANDLE h = OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION, FALSE, pid);
    if (!h) return false;
    wchar_t buf[2 * MAX_PATH];
    DWORD n = (DWORD)(sizeof(buf) / sizeof(buf[0]));
    const BOOL ok = QueryFullProcessImageNameW(h, 0, buf, &n);
    CloseHandle(h);
    if (!ok || n == 0) return false;
    out.assign(buf, n);
    return true;
}

static std::wstring MixTrim(std::wstring s)
{
    while (!s.empty() && (s.back() == L' ' || s.back() == L'\t' || s.back() == L'\r' || s.back() == L'\n')) s.pop_back();
    size_t b = 0;
    while (b < s.size() && (s[b] == L' ' || s[b] == L'\t')) ++b;
    return s.substr(b);
}

// Nom affiché : « Description du fichier » du .exe (Discord, Firefox, Spotify...), puis « Nom du produit » ; à défaut : nom du fichier sans « .exe »
static std::wstring MixAppName(const std::wstring& path)
{
    DWORD dummy = 0;
    const DWORD sz = GetFileVersionInfoSizeW(path.c_str(), &dummy);
    if (sz) {
        std::vector<BYTE> data(sz);
        if (GetFileVersionInfoW(path.c_str(), 0, sz, data.data())) {
            struct LangCp { WORD lang, cp; };
            LangCp* tr = nullptr;
            UINT trLen = 0;
            if (VerQueryValueW(data.data(), L"\\VarFileInfo\\Translation", (LPVOID*)&tr, &trLen) && tr && trLen >= sizeof(LangCp)) {
                for (const wchar_t* field : { L"FileDescription", L"ProductName" }) {
                    wchar_t q[96];
                    StringCchPrintfW(q, 96, L"\\StringFileInfo\\%04x%04x\\%s", (unsigned)tr[0].lang, (unsigned)tr[0].cp, field);
                    wchar_t* val = nullptr;
                    UINT vl = 0;
                    if (VerQueryValueW(data.data(), q, (LPVOID*)&val, &vl) && val && vl > 1) {
                        const std::wstring s = MixTrim(std::wstring(val));
                        if (!s.empty()) return s;
                    }
                }
            }
        }
    }
    const size_t slash = path.find_last_of(L"\\/");
    std::wstring f = slash == std::wstring::npos ? path : path.substr(slash + 1);
    if (f.size() > 4 && _wcsicmp(f.c_str() + f.size() - 4, L".exe") == 0) f.resize(f.size() - 4);
    return f;
}

// Libère toutes les sessions suivies
static void MixClear()
{
    IAudioSessionEvents* ev = MixEv();
    for (MixApp& a : g_mixApps) {
        for (MixSess& s : a.sess) {
            if (s.ctrl && ev) s.ctrl->UnregisterAudioSessionNotification(ev);
            if (s.meter) s.meter->Release();
            if (s.vol)   s.vol->Release();
            if (s.ctrl)  s.ctrl->Release();
        }
        a.sess.clear();
    }
    g_mixApps.clear();
    if (g_mixEpm) { g_mixEpm->Release(); g_mixEpm = nullptr; }
    if (g_mixEpv) { g_mixEpv->Release(); g_mixEpv = nullptr; }
}

// Certaines applications (Discord, OBS...) ouvrent une session « miroir » : son compteur reproduit le niveau de TOUTE la sortie au lieu du leur.
// On les reconnaît ainsi : une application dont le niveau brut reste nettement sous celui de la sortie alors que du son sort (< 30 %) est
// « prouvée » réelle (3 fois ; une session miroir est toujours égale à la sortie). Une application non prouvée dont le niveau est égal à celui de la sortie
// en même temps qu'une application prouvée (au moins 3 fois) est une session miroir : son niveau est alors estimé (sortie moins les autres applications).
struct MixLearn { bool proven = false; bool mirror = false; int ties = 0; int low = 0; };
static std::map<std::wstring, MixLearn> g_mixLearn;   // mémorisé tant que SpectrAPO tourne

// Relit le volume, le muet et le niveau de chaque application (minuteur de l'interface). 'keepVol' : application dont le curseur est en
// cours de glissement (sa valeur affichée n'est pas écrasée), -1 si aucune.
static void MixReadState(int keepVol)
{
    static unsigned dbgTick = 0;
    const bool dbgNow = g_mixDebug && g_mixDbgBudget > 0 && (++dbgTick % 30) == 0;   // une fois par seconde environ
    float epRaw = 0.0f;
    if (dbgNow && g_mixEpm) g_mixEpm->GetPeakValue(&epRaw);
    for (size_t i = 0; i < g_mixApps.size(); ++i) {
        MixApp& a = g_mixApps[i];
        float peak = 0.0f, vmax = 0.0f, rawMax = 0.0f;
        bool allMuted = !a.sess.empty();
        if (a.master) {   // volume général de la sortie : volume, muet et niveau (mesuré avant le volume : le gain est appliqué ci-dessous)
            BOOL mm = FALSE; float pv = 0.0f, pp = 0.0f, gdb = 0.0f;
            if (g_mixEpv) { g_mixEpv->GetMasterVolumeLevelScalar(&pv); g_mixEpv->GetMute(&mm); }
            if (g_mixEpm) g_mixEpm->GetPeakValue(&pp);
            // le niveau mesuré sur la sortie est celui AVANT le volume général de Windows (il ne bouge pas avec le curseur) :
            // on applique le gain du volume (en dB, comme l'oreille l'entend ; à défaut la valeur du curseur) pour que la barre et les dB baissent avec lui
            float gain = pv;
            if (g_mixEpv && SUCCEEDED(g_mixEpv->GetMasterVolumeLevel(&gdb))) gain = powf(10.0f, gdb / 20.0f);
            vmax = pv; peak = pp * std::max(0.0f, std::min(1.0f, gain)); allMuted = mm != FALSE;
        }
        for (MixSess& s : a.sess) {
            float p = 0.0f;
            float v = 0.0f;
            if (s.vol && SUCCEEDED(s.vol->GetMasterVolume(&v)) && v > vmax) vmax = v;
            // le niveau de la session est mesuré AVANT le volume de la session : on applique le volume pour que la barre baisse avec le curseur
            if (s.meter && SUCCEEDED(s.meter->GetPeakValue(&p))) {
                if (dbgNow && g_mixDbgBudget > 0 && p > 0.00001f) {
                    --g_mixDbgBudget;
                    AudioSessionState dst = AudioSessionStateInactive;
                    if (s.ctrl) s.ctrl->GetState(&dst);
                    SpectrAPOLog(L"mixer", L"peak %.150s pid=%lu state=%d raw=%.5f vol=%.2f sortie=%.5f", s.tag.c_str(), (unsigned long)s.pid, (int)dst, p, v, epRaw);
                }
                if (p > rawMax) rawMax = p;
                p *= (s.vol ? v : 1.0f); if (p > peak) peak = p;
            }
            BOOL m = FALSE;
            if (!(s.vol && SUCCEEDED(s.vol->GetMute(&m)) && m)) allMuted = false;
        }
        if ((int)i != keepVol) { a.volume = std::min(1.0f, vmax); a.muted = allMuted; }
        a.pkTmp = peak;
        a.rawTmp = rawMax;
    }

    // détection des sessions « miroir » (voir plus haut)
    float ep = 0.0f;
    if (g_mixEpm) g_mixEpm->GetPeakValue(&ep);
    if (ep > 0.002f) {
        const float tol = 0.08f * ep;
        for (const MixApp& a : g_mixApps) {
            if (a.master || a.sess.empty()) continue;
            MixLearn& L = g_mixLearn[a.key];
            if (a.rawTmp < 0.3f * ep && ++L.low >= 3) { L.proven = true; L.mirror = false; L.ties = 0; }   // 3 mesures : insensible à un accident de lecture
        }
        for (const MixApp& a : g_mixApps) {
            if (a.master || a.sess.empty()) continue;
            MixLearn& L = g_mixLearn[a.key];
            if (L.proven || L.mirror || fabsf(a.rawTmp - ep) > tol) continue;
            bool partner = false;   // une application prouvée réelle est, en même temps, égale à la sortie
            for (const MixApp& b : g_mixApps) {
                if (&b == &a || b.master || b.sess.empty()) continue;
                if (g_mixLearn[b.key].proven && fabsf(b.rawTmp - ep) <= tol) { partner = true; break; }
            }
            if (partner && ++L.ties >= 3) {
                L.mirror = true;
                if (g_mixDebug) SpectrAPOLog(L"mixer", L"session miroir detectee : %.80s (niveau = niveau de la sortie)", a.name.c_str());
            }
        }
    }

    // Niveau propre d'une session miroir : son compteur reproduit toute la sortie, donc on ne le lit pas ; on l'estime par différence.
    // Les sons de plusieurs applications s'additionnent en puissance : propre² ~ sortie² - somme(niveaux des autres applications, après leur volume)².
    // 'sortie' est mesurée après les volumes de session, comme pkTmp : les deux sont comparables. En dessous de 35 % de la sortie, la différence
    // n'est que du bruit de mesure (les compteurs ne sont pas lus au même instant) : niveau 0.
    // Limite : une application masquée dans le mixeur n'a pas de compteur suivi, son son est alors compté avec celui du miroir.
    float othersSq = 0.0f;
    for (const MixApp& a : g_mixApps) {
        if (a.master || a.sess.empty()) continue;
        auto it = g_mixLearn.find(a.key);
        if (it != g_mixLearn.end() && it->second.mirror) continue;
        othersSq += a.pkTmp * a.pkTmp;
    }
    const float ownPk = (ep > 0.0f) ? sqrtf(std::max(0.0f, ep * ep - othersSq)) : 0.0f;

    for (MixApp& a : g_mixApps) {
        float peak = a.pkTmp;
        if (!a.master) {
            auto it = g_mixLearn.find(a.key);
            if (it != g_mixLearn.end() && it->second.mirror) peak = (ownPk >= 0.35f * ep) ? ownPk : 0.0f;   // session miroir : niveau estimé (voir plus haut)
        }
        // échelle en dB : -60 dB = barre vide, 0 dB = barre pleine ; la barre monte tout de suite et retombe doucement
        float target = 0.0f;
        if (peak > 0.00001f && !a.muted) target = std::max(0.0f, std::min(1.0f, 1.0f + 20.0f * log10f(peak) / 60.0f));
        a.level = target > a.level ? target : a.level * 0.72f + target * 0.28f;   // retombée assez rapide : la traînée montre la baisse
        if (a.level < 0.005f) a.level = 0.0f;
        // traînée : suit le niveau quand il monte ; quand il baisse, elle reste ~0,6 s (18 images de 33 ms) puis retombe doucement jusqu'au niveau en direct
        if (a.level >= a.trail) { a.trail = a.level; a.trailHold = 0; }
        else if (a.trailHold < 18) ++a.trailHold;
        else a.trail = std::max(a.level, a.trail - 0.010f);
    }
}

// Reconstruit la liste des applications de la sortie choisie, et se réabonne aux notifications
static void MixRefresh()
{
    std::map<std::wstring, float> oldLevel, oldTrail;   // les barres ne retombent pas à zéro à chaque reconstruction
    for (const MixApp& a : g_mixApps) { oldLevel[a.key] = a.level; oldTrail[a.key] = a.trail; }
    MixClear();
    if (g_mixMgr) {
        if (MixSn()) g_mixMgr->UnregisterSessionNotification(MixSn());
        g_mixMgr->Release();
        g_mixMgr = nullptr;
    }
    MixEnumDevices();
    g_mixDevName.clear();
    IMMDevice* dev = MixOpenDevice();
    if (!dev) return;
    g_mixDevName = MixDevName(dev);
    if (!g_mixHidden.count(L"*master*"))   // carte « Volume Windows » masquée : on n'ouvre pas le volume général
        dev->Activate(__uuidof(IAudioEndpointVolume), CLSCTX_ALL, nullptr, (void**)&g_mixEpv);        // volume général (carte « Volume Windows »)
    dev->Activate(__uuidof(IAudioMeterInformation), CLSCTX_ALL, nullptr, (void**)&g_mixEpm);          // compteur de la sortie : sert aussi à repérer les sessions « miroir »
    IAudioSessionManager2* mgr = nullptr;
    const HRESULT hr = dev->Activate(__uuidof(IAudioSessionManager2), CLSCTX_ALL, nullptr, (void**)&mgr);
    dev->Release();
    if (FAILED(hr) || !mgr) return;
    g_mixMgr = mgr;
    if (MixSn()) mgr->RegisterSessionNotification(MixSn());

    IAudioSessionEnumerator* en = nullptr;
    if (FAILED(mgr->GetSessionEnumerator(&en)) || !en) return;
    int n = 0;
    en->GetCount(&n);
    for (int i = 0; i < n; ++i) {
        IAudioSessionControl* c = nullptr;
        if (FAILED(en->GetSession(i, &c)) || !c) continue;
        AudioSessionState st = AudioSessionStateInactive;
        c->GetState(&st);
        if (st == AudioSessionStateExpired) { c->Release(); continue; }

        IAudioSessionControl2* c2 = nullptr;
        c->QueryInterface(__uuidof(IAudioSessionControl2), (void**)&c2);
        DWORD pid = 0;
        bool sys = false;
        std::wstring dbgIds;
        if (c2) {
            const HRESULT hrPid = c2->GetProcessId(&pid);   // 0x0889000D = AUDCLNT_S_NO_SINGLE_PROCESS : la session regroupe plusieurs processus
            sys = c2->IsSystemSoundsSession() == S_OK;
            if (g_mixDebug) {
                LPWSTR sid = nullptr, iid = nullptr;
                GUID gp = {};
                c->GetGroupingParam(&gp);
                c2->GetSessionIdentifier(&sid);
                c2->GetSessionInstanceIdentifier(&iid);
                wchar_t gb[48];
                StringCchPrintfW(gb, 48, L"{%08lX-%04X-%04X}", (unsigned long)gp.Data1, (unsigned)gp.Data2, (unsigned)gp.Data3);
                dbgIds = std::wstring(L"single=") + (hrPid == (HRESULT)0x0889000D ? L"0" : L"1") + L" group=" + gb + L" id=" + (sid ? sid : L"?") + L" inst=" + (iid ? iid : L"?");
                if (sid) CoTaskMemFree(sid);
                if (iid) CoTaskMemFree(iid);
            }
            c2->Release();
        }
        std::wstring key, name, path;
        if (sys) {
            key = L"*system*";
        } else if (MixProcPath(pid, path)) {
            key = path;
            CharLowerBuffW(&key[0], (DWORD)key.size());
            if (!g_mixHidden.count(key)) name = MixAppName(path);   // application masquée : ni nom, ni icône, ni suivi
        } else {   // processus inaccessible : on garde un groupe par processus, avec le nom donné par la session
            wchar_t kb[32];
            StringCchPrintfW(kb, 32, L"pid:%lu", (unsigned long)pid);
            key = kb;
            LPWSTR dn = nullptr;
            if (SUCCEEDED(c->GetDisplayName(&dn)) && dn) { name = MixTrim(dn); CoTaskMemFree(dn); }
            if (name.empty() || name[0] == L'@') name = key;
        }

        if (g_mixHidden.count(key)) { c->Release(); continue; }
        if (g_mixDebug && g_mixDbgBudget > 0) {   // diagnostic : une ligne par session
            --g_mixDbgBudget;   // à chaque reconstruction de la liste
            std::wstring tg = key;
            const size_t sl = tg.find_last_of(L"\\/");
            if (sl != std::wstring::npos) tg = tg.substr(sl + 1);
            SpectrAPOLog(L"mixer", L"session %.60s pid=%lu state=%d %.380s", tg.c_str(), (unsigned long)pid, (int)st, dbgIds.c_str());
        }   // application masquée : aucune session suivie (pas de compteur, pas de notification, pas de lecture périodique)

        MixSess ms;
        ms.pid = pid;
        { std::wstring tg = key; const size_t sl = tg.find_last_of(L"\\/"); ms.tag = sl == std::wstring::npos ? tg : tg.substr(sl + 1); }
        ms.ctrl = c;   // la référence obtenue par GetSession est gardée jusqu'à MixClear
        c->QueryInterface(__uuidof(ISimpleAudioVolume), (void**)&ms.vol);
        c->QueryInterface(__uuidof(IAudioMeterInformation), (void**)&ms.meter);
        if (!ms.vol && !ms.meter) { c->Release(); continue; }
        if (MixEv()) c->RegisterAudioSessionNotification(MixEv());

        MixApp* app = nullptr;
        for (MixApp& a : g_mixApps) if (a.key == key) { app = &a; break; }
        if (!app) {
            g_mixApps.push_back(MixApp());
            app = &g_mixApps.back();
            app->key = key;
            app->name = name;
            app->system = sys;
            auto it = oldLevel.find(key);
            if (it != oldLevel.end()) app->level = it->second;
            auto it2 = oldTrail.find(key);
            if (it2 != oldTrail.end()) app->trail = it2->second;
        }
        if (st == AudioSessionStateActive) app->active = true;
        app->sess.push_back(ms);
    }
    en->Release();

    std::sort(g_mixApps.begin(), g_mixApps.end(), [](const MixApp& a, const MixApp& b) {
        if (a.system != b.system) return !a.system;   // sons système en dernier
        return _wcsicmp(a.name.c_str(), b.name.c_str()) < 0;
    });
    if (g_mixEpv) {   // carte « Volume Windows » : toujours en dernier, juste après « Sons système »
        g_mixApps.push_back(MixApp());
        MixApp& m = g_mixApps.back();
        m.key = L"*master*";
        m.master = true;
        m.active = true;
        auto it = oldLevel.find(m.key);
        if (it != oldLevel.end()) m.level = it->second;
        auto it2 = oldTrail.find(m.key);
        if (it2 != oldTrail.end()) m.trail = it2->second;
    }
    MixReadState(-1);
}

// ---------------------------------------------------------------------------
// Réglages
// ---------------------------------------------------------------------------
static void MixSetMute(int i, bool mute)
{
    if (i < 0 || i >= (int)g_mixApps.size()) return;
    MixApp& a = g_mixApps[i];
    if (a.master && g_mixEpv) g_mixEpv->SetMute(mute ? TRUE : FALSE, nullptr);
    for (MixSess& s : a.sess) if (s.vol) s.vol->SetMute(mute ? TRUE : FALSE, nullptr);
    a.muted = mute;
    if (mute) a.level = 0.0f;
}

static void MixToggleMute(int i)
{
    if (i < 0 || i >= (int)g_mixApps.size()) return;
    MixSetMute(i, !g_mixApps[i].muted);
}

// Applications masquées (carte cachée par le « ^ » ; le bouton « Applications masquées » les réaffiche)
// Masquer = ne plus rien suivre pour cette application : la liste est reconstruite, ses sessions sont libérées (plus aucune ressource utilisée).
// Réafficher = la liste est reconstruite et l'application est de nouveau suivie.
static std::map<std::wstring, std::wstring> g_mixHiddenNames;   // noms des applications masquées (pour le bouton « Applications masquées »)
static void MixHideApp(int i)
{
    if (i < 0 || i >= (int)g_mixApps.size()) return;
    g_mixHidden.insert(g_mixApps[i].key);
    if (!g_mixApps[i].name.empty()) g_mixHiddenNames[g_mixApps[i].key] = g_mixApps[i].name;
    MixSavePrefs();
    MixRefresh();
}
static void MixUnhideKey(const std::wstring& k) { g_mixHidden.erase(k); MixSavePrefs(); MixRefresh(); }
static void MixUnhideAll() { g_mixHidden.clear(); MixSavePrefs(); MixRefresh(); }
static std::vector<int> MixVisible()   // indices (dans g_mixApps) des cartes affichées
{
    std::vector<int> v;
    for (int i = 0; i < (int)g_mixApps.size(); ++i) if (!g_mixHidden.count(g_mixApps[i].key)) v.push_back(i);
    return v;
}

// Volume 0..1 (arrondi au pour cent) pour toutes les sessions de l'application ; un volume > 0 réactive le son (comme Windows)
static void MixSetVolume(int i, float v)
{
    if (i < 0 || i >= (int)g_mixApps.size()) return;
    v = std::max(0.0f, std::min(1.0f, floorf(v * 100.0f + 0.5f) / 100.0f));
    MixApp& a = g_mixApps[i];
    if (a.master && g_mixEpv) g_mixEpv->SetMasterVolumeLevelScalar(v, nullptr);
    for (MixSess& s : a.sess) if (s.vol) s.vol->SetMasterVolume(v, nullptr);
    a.volume = v;
    if (v > 0.0f && a.muted) MixSetMute(i, false);
}

// ---------------------------------------------------------------------------
// Démarrage / arrêt (ouverture / fermeture du panneau)
// ---------------------------------------------------------------------------
static void MixStart(HWND hwnd)
{
    g_mixHwnd = hwnd;
    static bool prefsLoaded = false;
    if (!prefsLoaded) { prefsLoaded = true; MixLoadPrefs(); }
    if (!g_mixEnum) {
        if (FAILED(CoCreateInstance(__uuidof(MMDeviceEnumerator), nullptr, CLSCTX_ALL, __uuidof(IMMDeviceEnumerator), (void**)&g_mixEnum)) || !g_mixEnum) {
            g_mixEnum = nullptr;
            return;
        }
        g_mixNotif = new MixNotifier();
        g_mixEnum->RegisterEndpointNotificationCallback(MixNc());
    }
    g_mixPending = false;
    g_mixDbgBudget = 80;
    MixRefresh();
}

static void MixStop()
{
    MixClear();
    if (g_mixMgr) {
        if (MixSn()) g_mixMgr->UnregisterSessionNotification(MixSn());
        g_mixMgr->Release();
        g_mixMgr = nullptr;
    }
    if (g_mixEnum) {
        if (MixNc()) g_mixEnum->UnregisterEndpointNotificationCallback(MixNc());
        g_mixEnum->Release();
        g_mixEnum = nullptr;
    }
    if (g_mixNotif) { g_mixNotif->Release(); g_mixNotif = nullptr; }
    g_mixPending = false;
}
