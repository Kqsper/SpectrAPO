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

#include "../common/MicLevelShared.h"   // niveau du micro après traitement (écrit par l'APO)

#pragma comment(lib, "version.lib")
#pragma comment(lib, "advapi32.lib")

#define WM_MIXCHANGED (WM_APP + 44)   // posté par les rappels de Windows : la liste des sessions ou des sorties a changé

struct MixSess {
    IAudioSessionControl*   ctrl  = nullptr;
    ISimpleAudioVolume*     vol   = nullptr;
    IAudioMeterInformation* meter = nullptr;
    float v     = 1.0f;          // volume de la session (copie : relu ~8 fois par seconde, pas à chaque image)
    bool  muted = false;         // muet de la session (même copie)
};

// Sessions « miroir » : voir MixReadState. Mémorisé par application tant que SpectrAPO tourne.
struct MixLearn { bool proven = false; bool mirror = false; int ties = 0; int low = 0; };
static std::map<std::wstring, MixLearn> g_mixLearn;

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
    bool  mic = false;           // carte « Micro » (toujours la première, à gauche) : volume / muet / niveau du micro choisi dans SpectrAPO
    int   zone = 0;              // couleur du niveau en direct d'après la crête : 0 = normal (< -6 dB), 1 = orange (-6 à 0 dB), 2 = rouge (0 dB et plus)
    int   zoneHold = 0;          // images depuis la dernière montée de zone (la couleur ne retombe qu'après ce court maintien)
    float pkHold = 0.0f;         // crête de l'application maintenue (retombe de 15 % par image) : sert au calcul du niveau d'une session miroir
    float gain = 1.0f;           // carte « Volume Windows » : gain linéaire du volume général (relu avec le volume)
    MixLearn* learn = nullptr;   // entrée de g_mixLearn de cette application (nullptr pour la carte « Volume Windows »)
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
static std::wstring            g_mixMicGuid;         // micro choisi dans SpectrAPO ("{GUID}", renseigné par l'interface avant MixStart) ; vide = pas de carte Micro
static IAudioEndpointVolume*   g_mixMicEpv = nullptr;   // volume / muet du micro
static IAudioMeterInformation* g_mixMicEpm = nullptr;    // niveau du micro
static MicLevel*               g_mixLv = nullptr;        // level.bin : crête de la voix APRÈS le traitement SpectrAPO (écrite par l'APO)
static HANDLE                  g_mixLvFile = nullptr, g_mixLvMap = nullptr;
// Crête du micro TELLE QUE LA REÇOIVENT LES APPLICATIONS (Discord...) : le flux de capture « maintenu ouvert » par SpectrAPO (KeepAliveProc, main.cpp) reçoit
// le son après tout le traitement (APO compris) et y publie le maximum de chaque bloc. Le mixeur lit et remet à 0.
static std::atomic<float>      g_mixMicPeak{ 0.0f };
static std::atomic<unsigned>   g_mixMicTick{ 0 };     // GetTickCount() de la dernière publication (0 = aucune)
static std::atomic<bool>       g_mixMicFast{ false };  // mixeur affiché : le flux de capture est lu plus souvent
static std::set<std::wstring>  g_mixHidden;          // applications masquées (clé = .exe en minuscules), mémorisées dans le registre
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

// Noms d'application mis en cache (clé = .exe en minuscules) : lire les informations de version d'un .exe coûte un accès disque, et la liste est
// reconstruite à chaque changement d'état d'une session. Vidé à la fermeture du mixeur.
static std::map<std::wstring, std::wstring> g_mixNames;
static std::wstring MixAppNameCached(const std::wstring& key, const std::wstring& path)
{
    auto it = g_mixNames.find(key);
    if (it != g_mixNames.end()) return it->second;
    return g_mixNames[key] = MixAppName(path);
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
    if (g_mixMicEpm) { g_mixMicEpm->Release(); g_mixMicEpm = nullptr; }
    if (g_mixMicEpv) { g_mixMicEpv->Release(); g_mixMicEpv = nullptr; }
}
static void MixLvOpen() { if (!g_mixLv) g_mixLv = MicLevelOpen(&g_mixLvFile, &g_mixLvMap); }
static void MixLvClose()
{
    if (g_mixLv) { UnmapViewOfFile((void*)g_mixLv); g_mixLv = nullptr; }
    if (g_mixLvMap) { CloseHandle(g_mixLvMap); g_mixLvMap = nullptr; }
    if (g_mixLvFile) { CloseHandle(g_mixLvFile); g_mixLvFile = nullptr; }
}

// Certaines applications (Discord, OBS...) ouvrent une session « miroir » : son compteur reproduit le niveau de TOUTE la sortie au lieu du leur.
// On les reconnaît ainsi : une application dont le niveau brut reste nettement sous celui de la sortie alors que du son sort (< 30 %) est
// « prouvée » réelle (3 fois ; une session miroir est toujours égale à la sortie). Une application non prouvée dont le niveau est égal à celui de la sortie
// en même temps qu'une application prouvée (au moins 3 fois) est une session miroir : son niveau est alors estimé (sortie moins les autres applications).

// Couleur du niveau en direct d'après la CRÊTE (valeur de crête 0..1, 1 = 0 dB) : 0 = normal (< -6 dB), 1 = orange (-6 dB à 0 dB), 2 = rouge (0 dB et plus)
static int MixZoneOf(float peak) { return peak >= 1.0f ? 2 : peak >= 0.50119f ? 1 : 0; }   // 0.50119 = 10^(-6/20)

// Relit le volume, le muet et le niveau de chaque application (minuteur de l'interface, 30 images par seconde). 'keepVol' : application dont le
// curseur est en cours de glissement (sa valeur affichée n'est pas écrasée), -1 si aucune. 'full' : relit aussi le volume et le muet maintenant.
// Chaque lecture est un appel COM vers le service audio : le niveau est lu à chaque image, le volume et le muet une image sur 4 seulement.
static void MixReadState(int keepVol, bool full = false)
{
    static unsigned volTick = 0;
    const bool readVol = full || (++volTick & 3u) == 0;
    for (size_t i = 0; i < g_mixApps.size(); ++i) {
        MixApp& a = g_mixApps[i];
        float peak = 0.0f, rawMax = 0.0f;
        if (a.master) {   // volume général de la sortie (son niveau est calculé plus bas, avec la lecture de la sortie)
            if (readVol && g_mixEpv) {
                BOOL mm = FALSE; float pv = 0.0f, gdb = 0.0f;
                g_mixEpv->GetMasterVolumeLevelScalar(&pv); g_mixEpv->GetMute(&mm);
                // le niveau mesuré sur la sortie est celui AVANT le volume général de Windows (il ne bouge pas avec le curseur) :
                // on applique le gain du volume (en dB, comme l'oreille l'entend ; à défaut la valeur du curseur) pour que la barre et les dB baissent avec lui
                float gain = pv;
                if (SUCCEEDED(g_mixEpv->GetMasterVolumeLevel(&gdb))) gain = powf(10.0f, gdb / 20.0f);
                a.gain = std::max(0.0f, std::min(1.0f, gain));
                if ((int)i != keepVol) { a.volume = std::min(1.0f, pv); a.muted = mm != FALSE; }
            }
        } else if (a.mic) {   // micro : volume / muet / niveau du micro (mesuré par Windows après le gain du micro)
            if (readVol && g_mixMicEpv) {
                BOOL mm = FALSE; float pv = 0.0f;
                g_mixMicEpv->GetMasterVolumeLevelScalar(&pv); g_mixMicEpv->GetMute(&mm);
                if ((int)i != keepVol) { a.volume = std::min(1.0f, pv); a.muted = mm != FALSE; }
            }
            // Niveau de la voix APRÈS le traitement SpectrAPO (réducteur de bruit, noise gate, égaliseur, compresseur, effets...) : l'APO écrit la crête
            // de chaque bloc dans level.bin. Tant qu'il écrit (moins de 0,4 s), c'est ce niveau qui est montré ; sinon (APO non installé sur ce micro, ou
            // micro pas encore capturé), on retombe sur le compteur de Windows, qui mesure le micro AVANT le traitement.
            float raw = 0.0f;
            if (g_mixMicEpm) g_mixMicEpm->GetPeakValue(&raw);
            peak = raw;
            const unsigned kt = g_mixMicTick.load();
            if (kt != 0 && (DWORD)(GetTickCount() - (DWORD)kt) < 400) {
                peak = g_mixMicPeak.exchange(0.0f);   // 1re source : le flux de capture, c'est-à-dire ce que reçoit Discord (après noise gate et tous les plugins)
            } else if (g_mixLv && g_mixLv->magic == MICLEVEL_MAGIC) {
                const LONG tk = g_mixLv->tick;
                if (tk != 0 && (DWORD)(GetTickCount() - (DWORD)tk) < 400) { peak = g_mixLv->peak; g_mixLv->peak = 0.0f; }
            }
        } else {
            float vmax = 0.0f;
            bool allMuted = !a.sess.empty();
            for (MixSess& s : a.sess) {
                if (readVol) {
                    float v = 0.0f; BOOL m = FALSE;
                    if (s.vol) { s.vol->GetMasterVolume(&v); if (FAILED(s.vol->GetMute(&m))) m = FALSE; }
                    s.v = v; s.muted = m != FALSE;
                }
                if (s.v > vmax) vmax = s.v;
                if (!s.muted) allMuted = false;
                // le niveau de la session est mesuré AVANT le volume de la session : on applique le volume pour que la barre baisse avec le curseur
                float p = 0.0f;
                if (s.meter && SUCCEEDED(s.meter->GetPeakValue(&p))) {
                    if (p > rawMax) rawMax = p;
                    p *= (s.vol ? s.v : 1.0f); if (p > peak) peak = p;
                }
            }
            if (readVol && (int)i != keepVol) { a.volume = std::min(1.0f, vmax); a.muted = allMuted; }
        }
        a.pkTmp = peak;
        a.rawTmp = rawMax;
    }

    // niveau de la sortie : lu APRÈS les compteurs des applications (le plus près possible dans le temps, ils sont comparés entre eux)
    float ep = 0.0f;
    if (g_mixEpm) g_mixEpm->GetPeakValue(&ep);
    for (MixApp& a : g_mixApps) if (a.master) a.pkTmp = ep * a.gain;

    // détection des sessions « miroir » (voir plus haut)
    if (ep > 0.002f) {
        const float tol = 0.08f * ep;
        for (const MixApp& a : g_mixApps) {
            if (!a.learn || a.sess.empty()) continue;
            MixLearn& L = *a.learn;
            if (a.rawTmp < 0.3f * ep && ++L.low >= 3) { L.proven = true; L.mirror = false; L.ties = 0; }   // 3 mesures : insensible à un accident de lecture
        }
        for (const MixApp& a : g_mixApps) {
            if (!a.learn || a.sess.empty()) continue;
            MixLearn& L = *a.learn;
            if (L.proven || L.mirror || fabsf(a.rawTmp - ep) > tol) continue;
            bool partner = false;   // une application prouvée réelle est, en même temps, égale à la sortie
            for (const MixApp& b : g_mixApps) {
                if (&b == &a || !b.learn || b.sess.empty()) continue;
                if (b.learn->proven && fabsf(b.rawTmp - ep) <= tol) { partner = true; break; }
            }
            if (partner && ++L.ties >= 3) L.mirror = true;
        }
    }

    // Niveau propre d'une session miroir (Discord...) : son compteur reproduit TOUTE la sortie, donc on ne le lit pas ; on l'estime par différence.
    // Les sons de plusieurs applications s'additionnent en puissance : propre² ~ sortie² - somme(niveaux des autres applications, après leur volume)².
    // Les compteurs ne sont pas lus exactement au même instant : la crête de chaque autre application est maintenue quelques images (retombée de 15 % par
    // image) et majorée de 12 %, sinon l'écart de lecture entre « sortie » et « autre application » ressemblerait à du son propre au miroir.
    // En dessous de 35 % de la sortie, la différence n'est que du bruit de mesure : niveau 0.
    // Limite : une application masquée dans le mixeur n'a pas de compteur suivi, son son est alors compté avec celui du miroir.
    bool anyMirror = false;
    float othersSq = 0.0f;
    for (MixApp& a : g_mixApps) {
        if (!a.learn || a.sess.empty()) continue;
        if (a.learn->mirror) { anyMirror = true; continue; }
        a.pkHold = std::max(a.pkTmp, a.pkHold * 0.85f);
        othersSq += a.pkHold * a.pkHold;
    }
    const float ownPk = (anyMirror && ep > 0.0f) ? sqrtf(std::max(0.0f, ep * ep - 1.25f * othersSq)) : 0.0f;   // 1,25 = 1,12²

    for (MixApp& a : g_mixApps) {
        float peak = a.pkTmp;
        if (a.learn && a.learn->mirror) peak = (ownPk >= 0.35f * ep) ? ownPk : 0.0f;   // session miroir : niveau estimé (voir plus haut)
        // couleur d'après la crête : monte tout de suite, ne retombe qu'après ~0,2 s (6 images) pour ne pas clignoter
        const int zn = a.muted ? 0 : MixZoneOf(peak);
        if (zn >= a.zone) { a.zone = zn; a.zoneHold = 0; }
        else if (a.zoneHold < 6) ++a.zoneHold;
        else a.zone = zn;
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
        if (c2) {
            c2->GetProcessId(&pid);
            sys = c2->IsSystemSoundsSession() == S_OK;
            c2->Release();
        }
        std::wstring key, name, path;
        if (sys) {
            key = L"*system*";
        } else if (MixProcPath(pid, path)) {
            key = path;
            CharLowerBuffW(&key[0], (DWORD)key.size());
            if (!g_mixHidden.count(key)) name = MixAppNameCached(key, path);   // application masquée : ni nom, ni icône, ni suivi
        } else {   // processus inaccessible : on garde un groupe par processus, avec le nom donné par la session
            wchar_t kb[32];
            StringCchPrintfW(kb, 32, L"pid:%lu", (unsigned long)pid);
            key = kb;
            LPWSTR dn = nullptr;
            if (SUCCEEDED(c->GetDisplayName(&dn)) && dn) { name = MixTrim(dn); CoTaskMemFree(dn); }
            if (name.empty() || name[0] == L'@') name = key;
        }

        if (g_mixHidden.count(key)) { c->Release(); continue; }   // application masquée : aucune session suivie (pas de compteur, pas de notification, pas de lecture périodique)

        MixSess ms;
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
            app->learn = &g_mixLearn[key];   // les entrées d'une std::map ne bougent pas : le pointeur reste valable
            // Discord est un miroir connu : on le marque dès le départ (sinon il affiche le son des autres applications le temps de l'apprentissage).
            // Si la mesure prouve le contraire (niveau nettement sous la sortie), l'apprentissage retire la marque.
            if (key.size() >= 12 && key.compare(key.size() - 12, 12, L"\\discord.exe") == 0 && !app->learn->proven) app->learn->mirror = true;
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
    // carte « Micro » : toujours la première (à gauche), si un micro est choisi dans SpectrAPO
    if (!g_mixMicGuid.empty() && g_mixEnum) {
        IMMDevice* md = nullptr;
        const std::wstring mid = L"{0.0.1.00000000}." + g_mixMicGuid;
        if (SUCCEEDED(g_mixEnum->GetDevice(mid.c_str(), &md)) && md) {
            md->Activate(__uuidof(IAudioEndpointVolume), CLSCTX_ALL, nullptr, (void**)&g_mixMicEpv);
            md->Activate(__uuidof(IAudioMeterInformation), CLSCTX_ALL, nullptr, (void**)&g_mixMicEpm);
            md->Release();
        }
        if (g_mixMicEpv || g_mixMicEpm) {
            MixApp m;
            m.key = L"*mic*";
            m.mic = true;
            m.active = true;
            auto it = oldLevel.find(m.key);
            if (it != oldLevel.end()) m.level = it->second;
            auto it2 = oldTrail.find(m.key);
            if (it2 != oldTrail.end()) m.trail = it2->second;
            g_mixApps.insert(g_mixApps.begin(), m);
        }
    }
    MixReadState(-1, true);
}

// ---------------------------------------------------------------------------
// Réglages
// ---------------------------------------------------------------------------
static void MixSetMute(int i, bool mute)
{
    if (i < 0 || i >= (int)g_mixApps.size()) return;
    MixApp& a = g_mixApps[i];
    if (a.master && g_mixEpv) g_mixEpv->SetMute(mute ? TRUE : FALSE, nullptr);
    if (a.mic && g_mixMicEpv) g_mixMicEpv->SetMute(mute ? TRUE : FALSE, nullptr);
    for (MixSess& s : a.sess) if (s.vol) { s.vol->SetMute(mute ? TRUE : FALSE, nullptr); s.muted = mute; }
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
    if (i < 0 || i >= (int)g_mixApps.size() || g_mixApps[i].mic) return;   // la carte Micro ne se masque pas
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
    if (a.mic && g_mixMicEpv) g_mixMicEpv->SetMasterVolumeLevelScalar(v, nullptr);
    for (MixSess& s : a.sess) if (s.vol) { s.vol->SetMasterVolume(v, nullptr); s.v = v; }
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
    MixLvOpen();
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
    g_mixNames.clear();
    MixLvClose();
    g_mixMicTick = 0; g_mixMicPeak = 0.0f;
    g_mixPending = false;
}
