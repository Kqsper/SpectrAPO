// SpectrAPO - interface de SpectrAPO : installe l'APO sur un micro, gère la liste des plugins .dll,
// et ouvre l'interface (curseur) d'un plugin.
#include "../common/SpectrAPO.h"
#include "../common/SpectrAPOPlugin.h"
#include "../common/Lang.h"     // langue de l'interface (anglais / français / espagnol / allemand)
#include "Strings.h"             // table de traductions de l'application : TR(L"texte français")
#include "../common/Vst2.h"
#include "../common/EqDsp.h"
#include "../common/CompDsp.h"
#include "../common/GateDsp.h"
#include "../common/NoiseSupParams.h"   // NS_VAD_* / NS_GRACE_* / NS_RETRO_* (bornes des 3 réglages de noisesuppression.dll)
#include "../common/SbVibrato.h"
#include "../common/SbPitch.h"
#include "../common/SoundboardShared.h"   // soundboard : sons décodés partagés avec l'APO (sounds.bin)
#include "SpectrAPOVersion.h"            // SPECTRAPO_VERSION (généré par CMake)
#include "Logos.h"                       // logos PNG intégrés : titre « SpectrAPO » (en-tête) et onde (barre d'onglets)
#include <initguid.h>
#include <commctrl.h>
#include <commdlg.h>
#include <shlwapi.h>
#include <shellapi.h>
#include <winhttp.h>   // vérification des mises à jour (GitHub)
#include <uiautomation.h>   // détection d'un champ de texte au focus (raccourcis « touche seule »)
#include <aclapi.h>
#include <sddl.h>
#include <mmreg.h>
#include <mmdeviceapi.h>
#include <audioclient.h>
#include <mfapi.h>
#include <mfidl.h>
#include <mfreadwrite.h>
#include <mferror.h>
#include <cstddef>
#include <thread>
#include <atomic>
#include <functiondiscoverykeys_devpkey.h>
#include <string>
#include <filesystem>
#include <vector>
#include <algorithm>
#include <cmath>
#include <objidl.h>
using std::min; using std::max;
#include "Mixer.h"               // mixeur de volume par application (onglet « Mixeur »)
#include <gdiplus.h>

#pragma comment(lib, "ole32.lib")
#pragma comment(lib, "oleaut32.lib")
#pragma comment(lib, "uuid.lib")
#pragma comment(lib, "advapi32.lib")
#pragma comment(lib, "comctl32.lib")
#pragma comment(lib, "comdlg32.lib")
#pragma comment(lib, "shlwapi.lib")
#pragma comment(lib, "user32.lib")
#pragma comment(lib, "gdi32.lib")
#pragma comment(lib, "gdiplus.lib")
#pragma comment(lib, "shell32.lib")
#pragma comment(lib, "winhttp.lib")
#pragma comment(lib, "mfplat.lib")
#pragma comment(lib, "mfreadwrite.lib")
#pragma comment(lib, "mfuuid.lib")
#pragma comment(lib, "propsys.lib")
#pragma comment(linker, "\"/manifestdependency:type='win32' name='Microsoft.Windows.Common-Controls' version='6.0.0.0' processorArchitecture='*' publicKeyToken='6595b64144ccf1df' language='*'\"")

enum { B_MIC = 1, B_REFRESH, B_INSTALL, B_UNINSTALL, B_GAIN, B_GAINTOG, B_ADD, B_OPEN, B_TOGGLE, B_REMOVE, B_EQ, B_EQTOG, B_REV, B_REVTOG, B_REVHK, B_DEL, B_DELTOG, B_DELHK, B_PIT, B_PITTOG, B_PITLOHK, B_PITHIHK, B_DES, B_DESTOG, B_COMP, B_COMPTOG, B_NG, B_NGTOG, B_NS, B_NSTOG, B_MEG, B_MEGATOG, B_MEGAHK, B_VIB, B_VIBTOG, B_VIBHK, B_LISTEN, B_AUTOEQ, B_EQRESET, B_EQFORGET, B_EQVOX, B_EQPROF, B_EQSTR, B_PRESET, B_PRESETSAVE, B_PRESETDEL, B_EQCURVE, B_ORD0, B_ORD1, B_ORD2, B_ORD3, B_ORD4, B_ORD5, B_ORD6, B_ORD7, B_ORD8, B_ORD9, B_ORD10, B_ORDBTN, B_LANG, B_BACK, B_DTOG, B_DORD, B_DHK0, B_DHK1, B_DDEF, B_MICBTN, B_MICPANEL, B_MICOUT, B_ORDPANEL, B_ORDOUT, B_ORDCARD, B_ORDRST, B_MIXBTN, B_MIXPANEL, B_MIXOUT, B_MIXDEV, B_TAB0, B_TAB1, B_TAB2, B_TAB3, B_MIXHID, B_ROW = 100, B_BAND = 1000, B_SLIDER = 3000, B_SB = 6000 };   // B_SB + 8 * son + partie : 0 lecture, 1 volume, 2 raccourci, 3 retirer, 4 importer, 5 vibrato, 6 pitch, 7 enregistrer le son du PC

// Emplacement de l'effet sur le micro (FxProperties du point de terminaison) :
//  - mode 0 "ancien" : GFX  {d04e05a6-...},2   (pilotes sans effets modernes)
//  - mode 1 "SFX"    : {d04e05a6-...},5        (pilotes récents ; Windows ignore alors souvent les clés ancien style)
// Un seul des deux est utilisé à la fois (sinon le gain serait appliqué deux fois).
static const wchar_t* kFxNames[2]   = { L"{d04e05a6-594b-4fb6-a80d-01af5eed7d1d},2", L"{d04e05a6-594b-4fb6-a80d-01af5eed7d1d},5" };
static const wchar_t* kFxModeNames[] = { L"{d04e05a6-594b-4fb6-a80d-01af5eed7d1d},5", L"{d04e05a6-594b-4fb6-a80d-01af5eed7d1d},6",
                                         L"{d04e05a6-594b-4fb6-a80d-01af5eed7d1d},7" };   // SFX/MFX/EFX définis par le pilote => "moderne"
// Modes de traitement pris en charge par le SFX (REG_MULTI_SZ) ; mode "Default" de Windows.
static const wchar_t* kFxProcModes  = L"{d3993a3f-99c2-4402-b5ec-a92a0367664b},5";
static const wchar_t  kDefaultMode[] = L"{C18E2F7E-933D-4965-B7D1-1EEF228D2AF3}\0";
// "Activer les améliorations audio" (0 = activées)
static const wchar_t* kFxEnableName = L"{1da5d803-d492-4edd-8c23-e0c0ffee7f0e},5";

struct LoadedPlugin {
    HMODULE            mod;
    SpectrAPO_OpenEditor_t openEditor;
    wchar_t            name[64];
    int                type;        // SPECTRAPO_SLOT_NATIVE / SPECTRAPO_SLOT_VST2
};

static SpectrAPOShared*              g_sh = nullptr;
static HANDLE                    g_hFile = INVALID_HANDLE_VALUE;
static HANDLE                    g_hMap = nullptr;
static std::vector<LoadedPlugin> g_loaded;        // index = slot
static std::vector<std::wstring> g_devGuids;      // même ordre que la liste déroulante
static HWND g_hwnd;
static std::vector<std::wstring> g_devNames;
static int  g_micSel = -1;
static bool g_installed = false;
static bool g_listen = false;      // « Écouter ce périphérique » (Windows) activé sur le micro choisi
// Raccourcis globaux : un par plugin intégré qu'on peut activer / désactiver (id RegisterHotKey = indice + 1)
enum { HK_GAIN = 0, HK_REV, HK_DEL, HK_PITL, HK_PITH, HK_MEG, HK_VIB, HK_SND0, HK_COUNT = HK_SND0 + SB_MAX_SOUNDS };   // + un raccourci par son de la soundboard
struct Hotkey { UINT mods, vk; bool reg, bare, susp; };   // bare : touche « de saisie » (sans Ctrl / Alt / Win) ; susp : désenregistrée temporairement pendant une saisie de texte           // vk = 0 : aucun raccourci
static Hotkey g_hk[HK_COUNT] = {};
static const wchar_t* const kHkRegName[HK_COUNT] = { L"GainHotkey", L"ReverbHotkey", L"DelayHotkey", L"PitchLowHotkey", L"PitchHighHotkey", L"MegaphoneHotkey", L"VibratoHotkey",
    L"Sound0Hotkey", L"Sound1Hotkey", L"Sound2Hotkey", L"Sound3Hotkey", L"Sound4Hotkey", L"Sound5Hotkey", L"Sound6Hotkey", L"Sound7Hotkey", L"Sound8Hotkey", L"Sound9Hotkey", L"Sound10Hotkey", L"Sound11Hotkey", L"Sound12Hotkey", L"Sound13Hotkey", L"Sound14Hotkey" };   // HKLM\\SOFTWARE\\SpectrAPO
static const wchar_t* const kHkTitle[HK_COUNT]   = { L"Raccourci du gain", L"Raccourci de la reverb", L"Raccourci du delay", L"Raccourci de la voix grave (Pitch)", L"Raccourci de la voix aiguë (Pitch)", L"Raccourci du mégaphone", L"Raccourci du vibrato",
    L"Raccourci du son 1", L"Raccourci du son 2", L"Raccourci du son 3", L"Raccourci du son 4", L"Raccourci du son 5", L"Raccourci du son 6", L"Raccourci du son 7", L"Raccourci du son 8", L"Raccourci du son 9", L"Raccourci du son 10",
    L"Raccourci du son 11", L"Raccourci du son 12", L"Raccourci du son 13", L"Raccourci du son 14", L"Raccourci du son 15" };
static const wchar_t* const kHkOf[HK_COUNT]      = { L"du gain", L"de la reverb", L"du delay", L"de la voix grave", L"de la voix aiguë", L"du mégaphone", L"du vibrato",
    L"du son 1", L"du son 2", L"du son 3", L"du son 4", L"du son 5", L"du son 6", L"du son 7", L"du son 8", L"du son 9", L"du son 10",
    L"du son 11", L"du son 12", L"du son 13", L"du son 14", L"du son 15" };
static std::vector<int> g_manual;   // indices de slots des plugins ajoutés à la main
static int  g_gainSlot = -1;        // slot du plugin intégré gain.dll
static int  g_eqSlot = -1;          // slot du plugin intégré equalizer.dll
static int  g_revSlot = -1;         // slot du plugin intégré reverb.dll
static int  g_delSlot = -1;         // slot du plugin intégré delay.dll
static int  g_pitSlot = -1;         // slot du plugin intégré pitch.dll
static int  g_desSlot = -1;         // slot du plugin intégré deesser.dll
static int  g_compSlot = -1;        // slot du plugin intégré compressor.dll
static int  g_ngSlot = -1;          // slot du plugin intégré noisegate.dll
static int  g_megSlot = -1;         // slot du plugin intégré megaphone.dll
static int  g_vibSlot = -1;         // slot du plugin intégré vibrato.dll
static int  g_nsSlot = -1;          // slot du plugin intégré noisesuppression.dll (RNNoise)
static bool g_eqOpen = false;       // panneau de l'égaliseur affiché à droite de la fenêtre
static int  g_dragBand = -1;        // bande de l'égaliseur en cours de glissement
static EqSpectrum* g_sp = nullptr;  // spectre de la voix (écrit par equalizer.dll dans audiodg)
static HANDLE g_spFile = INVALID_HANDLE_VALUE, g_spMap = nullptr;
static float g_liveS[EQ_NPTS], g_liveA = 0.0f;   // courbe « voix directe » lissée + opacité
static bool  g_liveInit = false, g_eqFresh = false;
static bool  g_eqAnimOn = false;
static bool  g_timerOn = false;     // minuteur de l'égaliseur : actif seulement quand le panneau est ouvert et visible
static float g_eqAnimT[EQ_BANDS];   // gains visés par l'animation (Auto-EQ / remise à zéro)
static int   g_saveTick = 0;
static int   g_vox = EQ_DEFAULT_VOICE, g_prof = EQ_DEFAULT_PROFILE;   // voix et micro cible choisis (courbe verte)
static int   g_auto = EQ_AUTO_DEFAULT;                                // force de l'Auto-EQ (0..100 %)
static float g_ref[EQ_NPTS];                                          // courbe cible
static bool  g_dragStr = false;     // curseur « Force Auto-EQ » en cours de glissement
static int   g_showCurve = EQ_CURVE_DEFAULT;   // courbe affichée (1) ou masquée (0) : masquée = aucune analyse, aucun minuteur
static std::wstring g_presetCur;    // nom du preset d'égaliseur choisi (vide = aucun)
static int  g_sel = -1;             // sélection dans g_manual
static int  g_scroll = 0;
static int  g_rowsVis = 5;         // nombre de lignes visibles de la liste des plugins ajoutés (calculé par Layout)
static int  g_hot = 0, g_down = 0;
static float g_s = 1.0f;            // échelle courante (DPI x taille de la fenêtre)
static float g_base = 1.0f;         // échelle DPI seule
static float g_ox = 0, g_oy = 0;    // décalage pour centrer le contenu
static void Redraw() { if (g_hwnd) InvalidateRect(g_hwnd, nullptr, FALSE); }
static void UpdateInstalled();
static wchar_t g_exeDir[MAX_PATH], g_dataDir[MAX_PATH];

// ---------------------------------------------------------------------------
static void SetStatus(const wchar_t* fmt, ...)
{
    wchar_t buf[512];
    va_list ap; va_start(ap, fmt);
    StringCchVPrintfW(buf, 512, fmt, ap);
    va_end(ap);
    Redraw();
    SpectrAPOLog(L"APP", L"%s", buf);
}

static bool RunHidden(const wchar_t* cmd)
{
    wchar_t line[512];
    StringCchCopyW(line, 512, cmd);
    STARTUPINFOW si = { sizeof(si) };
    PROCESS_INFORMATION pi = {};
    if (!CreateProcessW(nullptr, line, nullptr, nullptr, FALSE, CREATE_NO_WINDOW, nullptr, nullptr, &si, &pi))
        return false;
    WaitForSingleObject(pi.hProcess, 60000);
    CloseHandle(pi.hThread);
    CloseHandle(pi.hProcess);
    return true;
}

// ---------------------------------------------------------------------------
// Dossier de données + mémoire partagée
// ---------------------------------------------------------------------------
static void EnsureDataDir()
{
    SpectrAPODataDir(g_dataDir, MAX_PATH);
    CreateDirectoryW(g_dataDir, nullptr);
    wchar_t plug[MAX_PATH];
    StringCchPrintfW(plug, MAX_PATH, L"%s\\plugins", g_dataDir);
    CreateDirectoryW(plug, nullptr);

    // audiodg.exe tourne en LocalService (parfois avec le jeton "ALL APPLICATION PACKAGES") :
    // lecture/exécution pour tous, écriture pour LocalService (journal), contrôle total pour Admin/SYSTEM.
    PSECURITY_DESCRIPTOR sd = nullptr;
    if (ConvertStringSecurityDescriptorToSecurityDescriptorW(
            L"D:PAI(A;OICI;GA;;;SY)(A;OICI;GA;;;BA)(A;OICI;GRGX;;;WD)(A;OICI;GRGX;;;AC)"
            L"(A;OICI;GRGX;;;S-1-15-2-2)(A;OICI;GRGWGX;;;LS)", SDDL_REVISION_1, &sd, nullptr)) {
        BOOL present = FALSE, def = FALSE;
        PACL dacl = nullptr;
        if (GetSecurityDescriptorDacl(sd, &present, &dacl, &def) && present)
            SetNamedSecurityInfoW(g_dataDir, SE_FILE_OBJECT,
                                  DACL_SECURITY_INFORMATION | PROTECTED_DACL_SECURITY_INFORMATION,
                                  nullptr, nullptr, dacl, nullptr);
        LocalFree(sd);
    }
}

static bool OpenShared()
{
    wchar_t path[MAX_PATH];
    StringCchPrintfW(path, MAX_PATH, L"%s\\shared.bin", g_dataDir);
    g_hFile = CreateFileW(path, GENERIC_READ | GENERIC_WRITE, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE,
                          nullptr, OPEN_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (g_hFile == INVALID_HANDLE_VALUE) return false;
    LARGE_INTEGER sz = {};
    GetFileSizeEx(g_hFile, &sz);
    bool fresh = sz.QuadPart < (LONGLONG)sizeof(SpectrAPOShared);
    if (fresh) {
        LARGE_INTEGER n; n.QuadPart = sizeof(SpectrAPOShared);
        SetFilePointerEx(g_hFile, n, nullptr, FILE_BEGIN);
        SetEndOfFile(g_hFile);
    }
    g_hMap = CreateFileMappingW(g_hFile, nullptr, PAGE_READWRITE, 0, sizeof(SpectrAPOShared), nullptr);
    if (!g_hMap) return false;
    g_sh = (SpectrAPOShared*)MapViewOfFile(g_hMap, FILE_MAP_ALL_ACCESS, 0, 0, sizeof(SpectrAPOShared));
    if (!g_sh) return false;
    if (g_sh->magic != SPECTRAPO_SHARED_MAGIC) {   // fichier agrandi (nouveau plugin) : les réglages existants sont gardés
        ZeroMemory(g_sh, sizeof(SpectrAPOShared));
        g_sh->magic = SPECTRAPO_SHARED_MAGIC;
    }
    return true;
}

// ---------------------------------------------------------------------------
// Plugins
// ---------------------------------------------------------------------------
static bool LoadGuiPlugin(const wchar_t* path, LoadedPlugin& lp, SpectrAPOInfo& info)
{
    HMODULE m = LoadLibraryW(path);
    if (!m) return false;
    auto getInfo = (SpectrAPO_GetInfo_t)GetProcAddress(m, "SpectrAPO_GetInfo");
    auto proc    = GetProcAddress(m, "SpectrAPO_Process");
    auto create  = GetProcAddress(m, "SpectrAPO_Create");
    auto destroy = GetProcAddress(m, "SpectrAPO_Destroy");
    if (!getInfo || !proc || !create || !destroy) { FreeLibrary(m); return false; }
    ZeroMemory(&info, sizeof(info));
    getInfo(&info);
    if (info.apiVersion != SPECTRAPO_API_VERSION) { FreeLibrary(m); return false; }
    lp.mod = m;
    lp.openEditor = (SpectrAPO_OpenEditor_t)GetProcAddress(m, "SpectrAPO_OpenEditor");
    StringCchCopyW(lp.name, 64, info.name);
    return true;
}

static bool IsGainPath(const wchar_t* p) { return _wcsnicmp(PathFindFileNameW(p), L"gain", 4) == 0; }
static bool IsEqPath(const wchar_t* p)   { return _wcsnicmp(PathFindFileNameW(p), L"equalizer", 9) == 0; }
static bool IsRevPath(const wchar_t* p)  { return _wcsnicmp(PathFindFileNameW(p), L"reverb", 6) == 0; }
static bool IsDelPath(const wchar_t* p)  { return _wcsnicmp(PathFindFileNameW(p), L"delay", 5) == 0; }
static bool IsMegPath(const wchar_t* p)  { return _wcsnicmp(PathFindFileNameW(p), L"megaphone", 9) == 0; }
static bool IsVibPath(const wchar_t* p)  { return _wcsnicmp(PathFindFileNameW(p), L"vibrato", 7) == 0; }
static bool IsPitPath(const wchar_t* p)  { return _wcsnicmp(PathFindFileNameW(p), L"pitch", 5) == 0; }
static bool IsDesPath(const wchar_t* p)  { return _wcsnicmp(PathFindFileNameW(p), L"deesser", 7) == 0; }
static bool IsCompPath(const wchar_t* p) { return _wcsnicmp(PathFindFileNameW(p), L"compressor", 10) == 0; }
static bool IsNgPath(const wchar_t* p)   { return _wcsnicmp(PathFindFileNameW(p), L"noisegate", 9) == 0; }
static bool IsNsPath(const wchar_t* p)   { return _wcsnicmp(PathFindFileNameW(p), L"noisesuppression", 16) == 0; }

static void ComputeScale(HWND h);
static void RefreshList()
{
    int prevSlot = (g_sel >= 0 && g_sel < (int)g_manual.size()) ? g_manual[g_sel] : -1;
    g_manual.clear();
    g_gainSlot = -1;
    g_eqSlot = -1;
    g_revSlot = -1;
    g_delSlot = -1;
    g_pitSlot = -1;
    g_desSlot = -1;
    g_compSlot = -1;
    g_ngSlot = -1;
    g_nsSlot = -1;
    g_megSlot = -1;
    g_vibSlot = -1;
    for (LONG i = 0; i < g_sh->slotCount && i < (LONG)g_loaded.size(); ++i) {
        if (g_gainSlot < 0 && g_sh->slots[i].type == SPECTRAPO_SLOT_NATIVE && IsGainPath(g_sh->slots[i].path)) { g_gainSlot = (int)i; continue; }
        if (g_eqSlot < 0 && g_sh->slots[i].type == SPECTRAPO_SLOT_NATIVE && IsEqPath(g_sh->slots[i].path)) { g_eqSlot = (int)i; continue; }
        if (g_revSlot < 0 && g_sh->slots[i].type == SPECTRAPO_SLOT_NATIVE && IsRevPath(g_sh->slots[i].path)) { g_revSlot = (int)i; continue; }
        if (g_delSlot < 0 && g_sh->slots[i].type == SPECTRAPO_SLOT_NATIVE && IsDelPath(g_sh->slots[i].path)) { g_delSlot = (int)i; continue; }
        if (g_pitSlot < 0 && g_sh->slots[i].type == SPECTRAPO_SLOT_NATIVE && IsPitPath(g_sh->slots[i].path)) { g_pitSlot = (int)i; continue; }
        if (g_desSlot < 0 && g_sh->slots[i].type == SPECTRAPO_SLOT_NATIVE && IsDesPath(g_sh->slots[i].path)) { g_desSlot = (int)i; continue; }
        if (g_compSlot < 0 && g_sh->slots[i].type == SPECTRAPO_SLOT_NATIVE && IsCompPath(g_sh->slots[i].path)) { g_compSlot = (int)i; continue; }
        if (g_ngSlot < 0 && g_sh->slots[i].type == SPECTRAPO_SLOT_NATIVE && IsNgPath(g_sh->slots[i].path)) { g_ngSlot = (int)i; continue; }
        if (g_nsSlot < 0 && g_sh->slots[i].type == SPECTRAPO_SLOT_NATIVE && IsNsPath(g_sh->slots[i].path)) { g_nsSlot = (int)i; continue; }
        if (g_megSlot < 0 && g_sh->slots[i].type == SPECTRAPO_SLOT_NATIVE && IsMegPath(g_sh->slots[i].path)) { g_megSlot = (int)i; continue; }
        if (g_vibSlot < 0 && g_sh->slots[i].type == SPECTRAPO_SLOT_NATIVE && IsVibPath(g_sh->slots[i].path)) { g_vibSlot = (int)i; continue; }
        g_manual.push_back((int)i);
    }
    g_sel = -1;
    for (size_t k = 0; k < g_manual.size(); ++k) if (g_manual[k] == prevSlot) g_sel = (int)k;
    ComputeScale(g_hwnd);   // la liste s'adapte au nombre de plugins
    int maxScroll = std::max(0, (int)g_manual.size() - g_rowsVis);
    if (g_scroll > maxScroll) g_scroll = maxScroll;
    Redraw();
}

// ---- Ordre des plugins intégrés : c'est l'ordre des slots dans la chaîne (déjà mémorisé dans shared.bin).
// Index d'un plugin intégré : 0 Gain, 1 Égaliseur, 2 Reverb, 3 Delay, 4 Pitch, 5 De-esser, 6 Compresseur, 7 Noise Gate, 8 Suppression du bruit, 9 Mégaphone, 10 Vibrato (comme kSecX / kSecY).
static int* BuiltinSlotVar(int k)
{
    static int none = -1;
    switch (k) {
    case 0: return &g_gainSlot; case 1: return &g_eqSlot; case 2: return &g_revSlot;
    case 3: return &g_delSlot;  case 4: return &g_pitSlot; case 5: return &g_desSlot;
    case 6: return &g_compSlot;
    case 7: return &g_ngSlot;
    case 8: return &g_nsSlot;
    case 9: return &g_megSlot;
    case 10: return &g_vibSlot;
    }
    return &none;
}

// Rang (1 = premier à traiter le son) = position du slot dans la chaîne, plugins intégrés ET ajoutés confondus ; 0 si absent.
static int SlotRank(int slot) { return (slot >= 0 && g_sh && slot < (int)g_sh->slotCount) ? slot + 1 : 0; }

static void SelectSlot(int slot)
{
    for (size_t k = 0; k < g_manual.size(); ++k) if (g_manual[k] == slot) {
        g_sel = (int)k;
        if (g_sel < g_scroll) g_scroll = g_sel;
        if (g_sel >= g_scroll + g_rowsVis) g_scroll = g_sel - g_rowsVis + 1;
    }
    Redraw();
}

enum { KIND_NONE = 0, KIND_NATIVE = 1, KIND_VST2 = 2 };

// Regarde les exports du .dll SANS exécuter son code (DONT_RESOLVE_DLL_REFERENCES : pas de DllMain).
static int SniffKind(const wchar_t* path)
{
    HMODULE m = LoadLibraryExW(path, nullptr, DONT_RESOLVE_DLL_REFERENCES);
    if (!m) return KIND_NONE;
    int k = KIND_NONE;
    if (GetProcAddress(m, "SpectrAPO_GetInfo") && GetProcAddress(m, "SpectrAPO_Create") &&
        GetProcAddress(m, "SpectrAPO_Destroy") && GetProcAddress(m, "SpectrAPO_Process"))
        k = KIND_NATIVE;
    else if (GetProcAddress(m, "VSTPluginMain") || GetProcAddress(m, "main"))
        k = KIND_VST2;
    FreeLibrary(m);
    return k;
}

static bool UnderProgramFiles(const wchar_t* path)
{
    const wchar_t* vars[] = { L"ProgramFiles", L"ProgramFiles(x86)", L"CommonProgramFiles", L"CommonProgramFiles(x86)", L"SystemRoot" };
    for (const wchar_t* v : vars) {
        wchar_t base[MAX_PATH];
        DWORD n = GetEnvironmentVariableW(v, base, MAX_PATH);
        if (n == 0 || n >= MAX_PATH) continue;
        if (_wcsnicmp(path, base, n) == 0 && (path[n] == L'\\' || path[n] == 0)) return true;
    }
    return false;
}

// Copie un plugin natif (un seul .dll) dans ProgramData\SpectrAPO\plugins ; nom unique si l'ancien est verrouillé.
static bool StageNative(const wchar_t* src, wchar_t* dest)
{
    StringCchPrintfW(dest, MAX_PATH, L"%s\\plugins\\%s", g_dataDir, PathFindFileNameW(src));
    if (CopyFileW(src, dest, FALSE)) return true;
    DWORD err = GetLastError();
    wchar_t stem[MAX_PATH];
    StringCchCopyW(stem, MAX_PATH, PathFindFileNameW(src));
    PathRemoveExtensionW(stem);
    StringCchPrintfW(dest, MAX_PATH, L"%s\\plugins\\%s_%08lX.dll", g_dataDir, stem, GetTickCount());
    if (!CopyFileW(src, dest, FALSE)) {
        SetStatus(L"Copie du plugin impossible (erreur %lu puis %lu).", err, GetLastError());
        return false;
    }
    SpectrAPOLog(L"APP", L"%s est verrouillé (erreur %lu) : copié sous %s", PathFindFileNameW(src), err, dest);
    return true;
}

// Plugin VST : audiodg (LocalService) doit pouvoir lire le .dll ET ses fichiers voisins (autres .dll, ressources).
//  - sous Program Files / Windows : utilisé sur place ;
//  - ailleurs (Bureau, Documents...) : tout le dossier du plugin est copié dans ProgramData\SpectrAPO\plugins\vst_<nom>.
static bool StageVst(const wchar_t* src, wchar_t* dest)
{
    namespace fs = std::filesystem;
    if (UnderProgramFiles(src)) { StringCchCopyW(dest, MAX_PATH, src); return true; }

    fs::path sp(src);
    fs::path dstDir = fs::path(g_dataDir) / L"plugins" / (L"vst_" + sp.stem().wstring());
    std::error_code ec;
    fs::create_directories(dstDir, ec);

    // Limite : un dossier énorme (ex. tout le Bureau) n'est pas copié en entier.
    uintmax_t total = 0; size_t count = 0; bool tooBig = false;
    for (fs::recursive_directory_iterator it(sp.parent_path(), fs::directory_options::skip_permission_denied, ec), end; !ec && it != end; it.increment(ec)) {
        std::error_code e2;
        if (it->is_regular_file(e2)) { total += it->file_size(e2); ++count; }
        if (total > (400ull << 20) || count > 2000) { tooBig = true; break; }
    }
    ec.clear();
    if (!tooBig) {
        // Copie fichier par fichier : un fichier verrouillé (déjà chargé par audiodg) n'arrête pas le reste.
        int failed = 0;
        for (fs::recursive_directory_iterator it(sp.parent_path(), fs::directory_options::skip_permission_denied, ec), end; !ec && it != end; it.increment(ec)) {
            std::error_code e2;
            fs::path rel = fs::relative(it->path(), sp.parent_path(), e2);
            if (e2) continue;
            fs::path target = dstDir / rel;
            if (it->is_directory(e2)) { fs::create_directories(target, e2); continue; }
            fs::create_directories(target.parent_path(), e2);
            fs::copy_file(it->path(), target, fs::copy_options::overwrite_existing, e2);
            if (e2) ++failed;
        }
        if (failed) SpectrAPOLog(L"APP", L"Copie du dossier VST : %d fichier(s) non copié(s) (verrouillés ?)", failed);
    } else {
        ec.clear();
        fs::copy_file(sp, dstDir / sp.filename(), fs::copy_options::overwrite_existing, ec);
        SetStatus(L"Dossier du plugin trop gros : seul le .dll est copié (s'il lui manque des fichiers, installe-le dans Program Files).");
    }
    fs::path d = dstDir / sp.filename();
    if (!fs::exists(d)) { SetStatus(L"Copie du plugin VST impossible."); return false; }
    StringCchCopyW(dest, MAX_PATH, d.c_str());
    return true;
}

static void AddPlugin(const wchar_t* src)
{
    if (g_sh->slotCount >= SPECTRAPO_MAX_SLOTS) { SetStatus(L"Nombre maximum de plugins atteint (%d).", SPECTRAPO_MAX_SLOTS); return; }

    int kind = SniffKind(src);
    if (kind == KIND_NONE) {
        SetStatus(L"%s : ce n'est ni un plugin SpectrAPO ni un VST2 64 bits (un VST3 ou un VST 32 bits n'est pas pris en charge).", PathFindFileNameW(src));
        return;
    }

    wchar_t dest[MAX_PATH];
    LoadedPlugin lp = {};
    SpectrAPOInfo info;
    float vstParams[SPECTRAPO_MAX_PARAMS] = {};

    if (kind == KIND_NATIVE) {
        if (!StageNative(src, dest)) return;
        if (!LoadGuiPlugin(dest, lp, info)) {
            SetStatus(L"Ce .dll n'est pas un plugin SpectrAPO valide : %s", PathFindFileNameW(src));
            return;
        }
        lp.type = SPECTRAPO_SLOT_NATIVE;
    } else {
        if (!StageVst(src, dest)) return;
        VstPlugin v;
        wchar_t err[200] = L"";
        if (!v.Load(dest, 48000.0f, 512, err, 200)) {
            SetStatus(L"Plugin VST refusé (%s) : %s", err, PathFindFileNameW(src));
            return;
        }
        wchar_t stem[MAX_PATH];
        StringCchCopyW(stem, MAX_PATH, PathFindFileNameW(src));
        PathRemoveExtensionW(stem);
        v.GetName(lp.name, 64, stem);
        for (int p = 0; p < v.NumParams() && p < SPECTRAPO_MAX_PARAMS; ++p) vstParams[p] = v.GetParam(p);   // valeurs par défaut
        lp.mod = nullptr;
        lp.openEditor = nullptr;
        lp.type = SPECTRAPO_SLOT_VST2;
        if (!v.HasEditor()) SpectrAPOLog(L"APP", L"VST sans interface graphique : %s", dest);
    }

    int i = (int)g_sh->slotCount;
    SpectrAPOSlot& s = g_sh->slots[i];
    ZeroMemory(&s, sizeof(s));
    StringCchCopyW(s.path, MAX_PATH, dest);
    StringCchCopyW(s.name, 64, lp.name);
    s.type = lp.type;
    if (lp.type == SPECTRAPO_SLOT_NATIVE) { for (int p = 0; p < SPECTRAPO_PLUGIN_MAX_PARAMS; ++p) s.params[p] = info.defaults[p]; }
    else                              { for (int p = 0; p < SPECTRAPO_MAX_PARAMS; ++p) s.params[p] = vstParams[p]; }
    s.enabled = 1;
    g_loaded.push_back(lp);
    InterlockedIncrement(&g_sh->slotCount);
    InterlockedIncrement(&g_sh->chainGeneration);
    RefreshList();
    SelectSlot(i);
}

static void RemovePlugin(int i)
{
    if (i < 0 || i >= (int)g_sh->slotCount) return;
    if (g_loaded[i].mod) FreeLibrary(g_loaded[i].mod);
    g_loaded.erase(g_loaded.begin() + i);
    int n = (int)g_sh->slotCount;
    for (int j = i; j < n - 1; ++j) CopyMemory(&g_sh->slots[j], &g_sh->slots[j + 1], sizeof(SpectrAPOSlot));
    ZeroMemory(&g_sh->slots[n - 1], sizeof(SpectrAPOSlot));
    InterlockedDecrement(&g_sh->slotCount);
    InterlockedIncrement(&g_sh->chainGeneration);
    RefreshList();
    SetStatus(L"Plugin retiré.");
}

static void HostSetParam(void* ctx, uint32_t idx, float v)
{
    if (idx < SPECTRAPO_MAX_PARAMS) g_sh->slots[(INT_PTR)ctx].params[idx] = v;
}
static float HostGetParam(void* ctx, uint32_t idx)
{
    return idx < SPECTRAPO_MAX_PARAMS ? g_sh->slots[(INT_PTR)ctx].params[idx] : 0.0f;
}

// ---- Éditeur d'un plugin VST : le plugin est chargé ICI (pour sa fenêtre) ; ses paramètres sont recopiés
//      en temps réel dans la mémoire partagée, d'où l'instance de l'APO (dans audiodg) les relit. ----
struct VstEdCtx {
    int                slot;
    HWND               win;
    VstPlugin*         v;
    std::vector<float> cache;
    bool               done;
};
static const DWORD kVstEdStyle = WS_CAPTION | WS_SYSMENU | WS_POPUP;

static void VstEdAutomate(void* c, int idx, float val)
{
    VstEdCtx* x = (VstEdCtx*)c;
    if (idx >= 0 && idx < SPECTRAPO_MAX_PARAMS && idx < (int)x->cache.size()) {
        x->cache[idx] = val;
        g_sh->slots[x->slot].params[idx] = val;
    }
}
static void VstEdSize(void* c, int w, int h)
{
    VstEdCtx* x = (VstEdCtx*)c;
    if (!x->win || w <= 0 || h <= 0) return;
    RECT r = { 0, 0, w, h };
    AdjustWindowRect(&r, kVstEdStyle, FALSE);
    SetWindowPos(x->win, nullptr, 0, 0, r.right - r.left, r.bottom - r.top, SWP_NOMOVE | SWP_NOZORDER | SWP_NOACTIVATE);
}
static LRESULT CALLBACK VstEdProc(HWND h, UINT m, WPARAM w, LPARAM l)
{
    VstEdCtx* x = (VstEdCtx*)GetWindowLongPtrW(h, GWLP_USERDATA);
    if (m == WM_NCCREATE) {
        SetWindowLongPtrW(h, GWLP_USERDATA, (LONG_PTR)((CREATESTRUCTW*)l)->lpCreateParams);
        return DefWindowProcW(h, m, w, l);
    }
    if (!x) return DefWindowProcW(h, m, w, l);
    switch (m) {
    case WM_TIMER: {
        x->v->Dispatch(kEffEditIdle);
        const int n = x->v->NumParams() < SPECTRAPO_MAX_PARAMS ? x->v->NumParams() : SPECTRAPO_MAX_PARAMS;
        for (int p = 0; p < n; ++p) {          // les plugins ne préviennent pas tous : on surveille les paramètres
            float cur = x->v->GetParam(p);
            if (cur != x->cache[p]) { x->cache[p] = cur; g_sh->slots[x->slot].params[p] = cur; }
        }
        return 0;
    }
    case WM_CLOSE:
        KillTimer(h, 1);
        x->v->Dispatch(kEffEditClose);
        DestroyWindow(h);
        return 0;
    case WM_DESTROY:
        x->win = nullptr;
        x->done = true;
        return 0;
    }
    return DefWindowProcW(h, m, w, l);
}

static void OpenVstEditor(int i)
{
    SpectrAPOSlot& slot = g_sh->slots[i];
    VstPlugin v;
    wchar_t err[200] = L"";
    if (!v.Load(slot.path, 48000.0f, 512, err, 200)) { SetStatus(L"Impossible d'ouvrir ce VST : %s", err); return; }
    if (!v.HasEditor()) { SetStatus(L"Ce plugin VST n'a pas d'interface graphique."); return; }

    VstEdCtx ctx = {};
    ctx.slot = i; ctx.v = &v;
    const int n = v.NumParams() < SPECTRAPO_MAX_PARAMS ? v.NumParams() : SPECTRAPO_MAX_PARAMS;
    ctx.cache.assign(n > 0 ? n : 1, 0.0f);
    for (int p = 0; p < n; ++p) { v.SetParam(p, slot.params[p]); ctx.cache[p] = v.GetParam(p); }   // état actuel
    v.cbCtx = &ctx; v.onAutomate = VstEdAutomate; v.onSize = VstEdSize;

    VstRect* rc = nullptr;
    v.Dispatch(kEffEditGetRect, 0, 0, &rc);
    int w = 500, hgt = 300;
    if (rc && rc->right > rc->left && rc->bottom > rc->top) { w = rc->right - rc->left; hgt = rc->bottom - rc->top; }

    static bool registered = false;
    if (!registered) {
        WNDCLASSEXW wc = { sizeof(wc) };
        wc.lpfnWndProc = VstEdProc;
        wc.hInstance = GetModuleHandleW(nullptr);
        wc.hCursor = LoadCursorW(nullptr, IDC_ARROW);
        wc.hbrBackground = (HBRUSH)(COLOR_BTNFACE + 1);
        wc.lpszClassName = L"SpectrAPOVstEditor";
        RegisterClassExW(&wc);
        registered = true;
    }
    RECT r = { 0, 0, w, hgt };
    AdjustWindowRect(&r, kVstEdStyle, FALSE);
    HWND win = CreateWindowExW(WS_EX_DLGMODALFRAME, L"SpectrAPOVstEditor", slot.name, kVstEdStyle,
                               CW_USEDEFAULT, CW_USEDEFAULT, r.right - r.left, r.bottom - r.top,
                               g_hwnd, nullptr, GetModuleHandleW(nullptr), &ctx);
    if (!win) { SetStatus(L"Impossible de créer la fenêtre du plugin."); return; }
    ctx.win = win;
    v.Dispatch(kEffEditOpen, 0, 0, win);
    ShowWindow(win, SW_SHOW);
    UpdateWindow(win);
    SetTimer(win, 1, 30, nullptr);
    EnableWindow(g_hwnd, FALSE);

    MSG msg;
    while (!ctx.done && GetMessageW(&msg, nullptr, 0, 0) > 0) {
        TranslateMessage(&msg);
        DispatchMessageW(&msg);
    }
    EnableWindow(g_hwnd, TRUE);
    SetForegroundWindow(g_hwnd);
    SetStatus(L"Réglages de « %s » enregistrés (appliqués en direct).", slot.name);
}

// Ouvre l'interface d'un plugin (blocs du gain, ou fenêtre d'origine d'un VST).
static void OpenPlugin(int i)
{
    if (i < 0 || i >= (int)g_loaded.size()) { SetStatus(L"Sélectionne d'abord un plugin dans la liste."); return; }
    if (g_loaded[i].type == SPECTRAPO_SLOT_VST2) { OpenVstEditor(i); Redraw(); return; }
    if (!g_loaded[i].openEditor) { SetStatus(L"Ce plugin n'a pas d'interface."); return; }
    SpectrAPOHost host = { (void*)(INT_PTR)i, HostSetParam, HostGetParam };
    g_loaded[i].openEditor(g_hwnd, &host);
    Redraw();
}

static void ToggleSlot(int i)
{
    if (g_sh && i >= 0 && i < (int)g_sh->slotCount) {
        const bool turnOn = !g_sh->slots[i].enabled;
        if (turnOn && i == g_delSlot) {   // Delay : +1 ms sur le « Temps » à chaque activation (supprime les bruits parasites)
            float& t = g_sh->slots[i].params[1];
            float v = (t == t) ? t : 230.0f;
            t = (v + 1.0f <= 1000.0f) ? v + 1.0f : v - 1.0f;
        }
        g_sh->slots[i].enabled = !g_sh->slots[i].enabled;
        RefreshList();
    }
}

static void AddPluginDialog()
{
    wchar_t file[MAX_PATH] = L"";
    OPENFILENAMEW ofn = { sizeof(ofn) };
    ofn.hwndOwner = g_hwnd;
    wchar_t filter[256];   // « texte\0*.dll\0texte\0*.*\0\0 » (textes traduits)
    {
        size_t n = 0;
        auto add = [&](const wchar_t* t) { size_t l = wcslen(t); if (n + l + 2 < 256) { memcpy(filter + n, t, l * sizeof(wchar_t)); n += l; filter[n++] = 0; } };
        add(TR(L"Plugins SpectrAPO ou VST2 (*.dll)")); add(L"*.dll"); add(TR(L"Tous les fichiers")); add(L"*.*");
        filter[n] = 0;
    }
    ofn.lpstrFilter = filter;
    ofn.lpstrFile = file;
    ofn.nMaxFile = MAX_PATH;
    ofn.lpstrInitialDir = g_exeDir;
    ofn.Flags = OFN_FILEMUSTEXIST | OFN_PATHMUSTEXIST | OFN_HIDEREADONLY;
    if (!GetOpenFileNameW(&ofn)) return;
    if (IsGainPath(file) && g_gainSlot >= 0) { SetStatus(L"Le plugin Gain est déjà intégré au logiciel."); return; }
    if (IsEqPath(file) && g_eqSlot >= 0) { SetStatus(L"Le plugin Égaliseur est déjà intégré au logiciel."); return; }
    if (IsRevPath(file) && g_revSlot >= 0) { SetStatus(L"Le plugin Reverb est déjà intégré au logiciel."); return; }
    if (IsDelPath(file) && g_delSlot >= 0) { SetStatus(L"Le plugin Delay est déjà intégré au logiciel."); return; }
    if (IsDesPath(file) && g_desSlot >= 0) { SetStatus(L"Le plugin De-esser est déjà intégré au logiciel."); return; }
    if (IsCompPath(file) && g_compSlot >= 0) { SetStatus(L"Le plugin Compresseur est déjà intégré au logiciel."); return; }
    if (IsNgPath(file) && g_ngSlot >= 0) { SetStatus(L"Le plugin Noise Gate est déjà intégré au logiciel."); return; }
    if (IsNsPath(file) && g_nsSlot >= 0) { SetStatus(L"Le plugin Suppression du bruit est déjà intégré au logiciel."); return; }
    if (IsMegPath(file) && g_megSlot >= 0) { SetStatus(L"Le plugin Mégaphone est déjà intégré au logiciel."); return; }
    if (IsVibPath(file) && g_vibSlot >= 0) { SetStatus(L"Le plugin Vibrato est déjà intégré au logiciel."); return; }
    if (IsPitPath(file) && g_pitSlot >= 0) { SetStatus(L"Le plugin Pitch est déjà intégré au logiciel."); return; }
    AddPlugin(file);
}

// Déplace un slot (garde l'ordre de la chaîne quand le gain est mis à jour).
static void MoveSlot(int from, int to)
{
    int n = (int)g_sh->slotCount;
    if (from == to || from < 0 || to < 0 || from >= n || to >= n || from >= (int)g_loaded.size()) return;
    static SpectrAPOSlot tmp;
    CopyMemory(&tmp, &g_sh->slots[from], sizeof(SpectrAPOSlot));
    LoadedPlugin lp = g_loaded[from];
    int step = from < to ? 1 : -1;
    for (int j = from; j != to; j += step) {
        CopyMemory(&g_sh->slots[j], &g_sh->slots[j + step], sizeof(SpectrAPOSlot));
        g_loaded[j] = g_loaded[j + step];
    }
    CopyMemory(&g_sh->slots[to], &tmp, sizeof(SpectrAPOSlot));
    g_loaded[to] = lp;
    InterlockedIncrement(&g_sh->chainGeneration);
    SpectrAPOLog(L"APP", L"Ordre : plugin de la position %d déplacé en position %d (%d plugins)", from + 1, to + 1, n);
}

static bool NeedsUpdate(const wchar_t* a, const wchar_t* b)
{
    WIN32_FILE_ATTRIBUTE_DATA x, y;
    if (!GetFileAttributesExW(a, GetFileExInfoStandard, &x)) return false;
    if (!GetFileAttributesExW(b, GetFileExInfoStandard, &y)) return true;
    return x.nFileSizeLow != y.nFileSizeLow || CompareFileTime(&x.ftLastWriteTime, &y.ftLastWriteTime) != 0;
}

// ---------------------------------------------------------------------------
// Micros
// ---------------------------------------------------------------------------
static void RefreshDevices()
{
    std::wstring prev = (g_micSel >= 0 && g_micSel < (int)g_devGuids.size()) ? g_devGuids[g_micSel] : L"";
    g_devGuids.clear();
    g_devNames.clear();
    g_micSel = -1;
    IMMDeviceEnumerator* en = nullptr;
    if (SUCCEEDED(CoCreateInstance(__uuidof(MMDeviceEnumerator), nullptr, CLSCTX_ALL,
                                   __uuidof(IMMDeviceEnumerator), (void**)&en))) {
        IMMDeviceCollection* col = nullptr;
        if (SUCCEEDED(en->EnumAudioEndpoints(eCapture, DEVICE_STATE_ACTIVE, &col))) {
            UINT n = 0;
            col->GetCount(&n);
            for (UINT i = 0; i < n; ++i) {
                IMMDevice* d = nullptr;
                if (FAILED(col->Item(i, &d))) continue;
                LPWSTR id = nullptr;
                d->GetId(&id);
                std::wstring name = L"(micro)";
                IPropertyStore* ps = nullptr;
                if (SUCCEEDED(d->OpenPropertyStore(STGM_READ, &ps))) {
                    PROPVARIANT v; PropVariantInit(&v);
                    if (SUCCEEDED(ps->GetValue(PKEY_Device_FriendlyName, &v)) && v.vt == VT_LPWSTR) name = v.pwszVal;
                    PropVariantClear(&v);
                    ps->Release();
                }
                const wchar_t* g = id ? wcsrchr(id, L'{') : nullptr;   // "{0.0.1.00000000}.{GUID}" -> "{GUID}"
                if (g) { g_devGuids.push_back(g); g_devNames.push_back(name); }
                if (id) CoTaskMemFree(id);
                d->Release();
            }
            col->Release();
        }
        en->Release();
    }
    if (!g_devGuids.empty()) {
        g_micSel = 0;
        for (size_t i = 0; i < g_devGuids.size(); ++i) if (g_devGuids[i] == prev) g_micSel = (int)i;
    }
    UpdateInstalled();
}

// ---------------------------------------------------------------------------
// Installation de l'APO sur un micro (clés MMDevices appartenant à TrustedInstaller)
// ---------------------------------------------------------------------------
static void EnablePrivilege(LPCWSTR name)
{
    HANDLE tok = nullptr;
    if (!OpenProcessToken(GetCurrentProcess(), TOKEN_ADJUST_PRIVILEGES | TOKEN_QUERY, &tok)) return;
    TOKEN_PRIVILEGES tp = {};
    tp.PrivilegeCount = 1;
    LookupPrivilegeValueW(nullptr, name, &tp.Privileges[0].Luid);
    tp.Privileges[0].Attributes = SE_PRIVILEGE_ENABLED;
    AdjustTokenPrivileges(tok, FALSE, &tp, 0, nullptr, nullptr);
    CloseHandle(tok);
}

static LONG RegSetStr(HKEY k, const wchar_t* name, const wchar_t* v)
{
    return RegSetValueExW(k, name, 0, REG_SZ, (const BYTE*)v, (DWORD)((lstrlenW(v) + 1) * sizeof(wchar_t)));
}

static std::wstring BackupPath(const std::wstring& guid) { return L"SOFTWARE\\SpectrAPO\\Backup\\" + guid; }

static std::wstring CaptureKeyPath(const std::wstring& guid)
{
    return L"SOFTWARE\\Microsoft\\Windows\\CurrentVersion\\MMDevices\\Audio\\Capture\\" + guid;
}

// Sauvegarde (une seule fois) le propriétaire + la DACL d'origine d'une clé, avant qu'on les modifie.
static void SaveKeySd(const std::wstring& guid, const wchar_t* valName, const std::wstring& machinePath)
{
    HKEY bk = nullptr;
    if (RegCreateKeyExW(HKEY_LOCAL_MACHINE, BackupPath(guid).c_str(), 0, nullptr, 0, KEY_ALL_ACCESS, nullptr, &bk, nullptr) != ERROR_SUCCESS)
        return;
    DWORD type = 0, cb = 0;
    if (RegQueryValueExW(bk, valName, nullptr, &type, nullptr, &cb) != ERROR_SUCCESS) {   // pas encore sauvegardé
        PSECURITY_DESCRIPTOR sd = nullptr;
        DWORD r = GetNamedSecurityInfoW((LPWSTR)machinePath.c_str(), SE_REGISTRY_KEY,
                                        OWNER_SECURITY_INFORMATION | DACL_SECURITY_INFORMATION,
                                        nullptr, nullptr, nullptr, nullptr, &sd);
        if (r == ERROR_SUCCESS) {
            LPWSTR str = nullptr;
            if (ConvertSecurityDescriptorToStringSecurityDescriptorW(sd, SDDL_REVISION_1,
                    OWNER_SECURITY_INFORMATION | DACL_SECURITY_INFORMATION, &str, nullptr)) {
                RegSetStr(bk, valName, str);
                LocalFree(str);
            }
            LocalFree(sd);
        } else {
            SpectrAPOLog(L"APP", L"Lecture de la sécurité d'origine impossible (%lu) : %s", r, machinePath.c_str());
        }
    }
    RegCloseKey(bk);
}

// Remet le propriétaire + la DACL d'origine (TrustedInstaller, etc.) sauvegardés par SaveKeySd.
static void RestoreKeySd(HKEY bk, const wchar_t* valName, const std::wstring& machinePath)
{
    wchar_t str[2048];
    DWORD type = 0, cb = sizeof(str) - sizeof(wchar_t);
    if (!bk || RegQueryValueExW(bk, valName, nullptr, &type, (BYTE*)str, &cb) != ERROR_SUCCESS || type != REG_SZ) return;
    str[cb / sizeof(wchar_t)] = 0;

    PSECURITY_DESCRIPTOR sd = nullptr;
    if (!ConvertStringSecurityDescriptorToSecurityDescriptorW(str, SDDL_REVISION_1, &sd, nullptr)) return;
    PSID owner = nullptr; PACL dacl = nullptr; BOOL present = FALSE, def = FALSE;
    GetSecurityDescriptorOwner(sd, &owner, &def);
    GetSecurityDescriptorDacl(sd, &present, &dacl, &def);
    SECURITY_DESCRIPTOR_CONTROL ctl = 0; DWORD rev = 0;
    GetSecurityDescriptorControl(sd, &ctl, &rev);

    EnablePrivilege(SE_TAKE_OWNERSHIP_NAME);
    EnablePrivilege(SE_RESTORE_NAME);
    LPWSTR path = (LPWSTR)machinePath.c_str();
    if (present) {   // DACL d'abord (on est encore propriétaire), propriétaire en dernier
        DWORD flags = DACL_SECURITY_INFORMATION | ((ctl & SE_DACL_PROTECTED) ? PROTECTED_DACL_SECURITY_INFORMATION
                                                                              : UNPROTECTED_DACL_SECURITY_INFORMATION);
        DWORD r = SetNamedSecurityInfoW(path, SE_REGISTRY_KEY, flags, nullptr, nullptr, dacl, nullptr);
        if (r != ERROR_SUCCESS) SpectrAPOLog(L"APP", L"Restauration DACL impossible (%lu) : %s", r, path);
    }
    if (owner) {
        DWORD r = SetNamedSecurityInfoW(path, SE_REGISTRY_KEY, OWNER_SECURITY_INFORMATION, owner, nullptr, nullptr, nullptr);
        if (r != ERROR_SUCCESS) SpectrAPOLog(L"APP", L"Restauration du propriétaire impossible (%lu) : %s", r, path);
    }
    LocalFree(sd);
}

static bool GrantKeyAccess(const std::wstring& machinePath)   // "MACHINE\\SOFTWARE\\..."
{
    EnablePrivilege(SE_TAKE_OWNERSHIP_NAME);
    EnablePrivilege(SE_RESTORE_NAME);

    BYTE sidBuf[SECURITY_MAX_SID_SIZE];
    DWORD sz = sizeof(sidBuf);
    PSID admins = (PSID)sidBuf;
    if (!CreateWellKnownSid(WinBuiltinAdministratorsSid, nullptr, admins, &sz)) return false;

    LPWSTR path = (LPWSTR)machinePath.c_str();
    DWORD r = SetNamedSecurityInfoW(path, SE_REGISTRY_KEY, OWNER_SECURITY_INFORMATION, admins, nullptr, nullptr, nullptr);
    if (r != ERROR_SUCCESS) SpectrAPOLog(L"APP", L"SetOwner a échoué (%lu) : %s", r, path);

    PACL oldDacl = nullptr;
    PSECURITY_DESCRIPTOR sd = nullptr;
    r = GetNamedSecurityInfoW(path, SE_REGISTRY_KEY, DACL_SECURITY_INFORMATION, nullptr, nullptr, &oldDacl, nullptr, &sd);
    if (r != ERROR_SUCCESS) { SpectrAPOLog(L"APP", L"GetSecurityInfo a échoué (%lu) : %s", r, path); return false; }

    EXPLICIT_ACCESSW ea = {};
    ea.grfAccessPermissions = KEY_ALL_ACCESS;
    ea.grfAccessMode = GRANT_ACCESS;
    ea.grfInheritance = NO_INHERITANCE;
    ea.Trustee.TrusteeForm = TRUSTEE_IS_SID;
    ea.Trustee.TrusteeType = TRUSTEE_IS_GROUP;
    ea.Trustee.ptstrName = (LPWSTR)admins;
    PACL newDacl = nullptr;
    r = SetEntriesInAclW(1, &ea, oldDacl, &newDacl);
    bool ok = false;
    if (r == ERROR_SUCCESS) {
        r = SetNamedSecurityInfoW(path, SE_REGISTRY_KEY, DACL_SECURITY_INFORMATION, nullptr, nullptr, newDacl, nullptr);
        ok = (r == ERROR_SUCCESS);
        if (!ok) SpectrAPOLog(L"APP", L"SetDacl a échoué (%lu) : %s", r, path);
        LocalFree(newDacl);
    }
    LocalFree(sd);
    return ok;
}

static bool BackupExists(const std::wstring& guid)
{
    HKEY bk = nullptr;
    if (RegOpenKeyExW(HKEY_LOCAL_MACHINE, BackupPath(guid).c_str(), 0, KEY_READ, &bk) != ERROR_SUCCESS) return false;
    RegCloseKey(bk);
    return true;
}

static bool DetachFromCapture(const std::wstring& guid);

// « S'écouter » = l'option Windows « Écouter ce périphérique » du micro (propriété de l'endpoint), jouée sur la sortie par défaut.
// Elle passe par la chaîne d'effets du micro : on entend donc les plugins.
static const PROPERTYKEY kPkeyListen = { { 0x24dbb0fc, 0x9311, 0x4b3d, { 0x9c, 0xf0, 0x18, 0xff, 0x15, 0x56, 0x39, 0xd4 } }, 1 };

static IMMDevice* OpenCaptureDevice(const std::wstring& guid)
{
    IMMDeviceEnumerator* en = nullptr;
    IMMDevice* d = nullptr;
    if (SUCCEEDED(CoCreateInstance(__uuidof(MMDeviceEnumerator), nullptr, CLSCTX_ALL, __uuidof(IMMDeviceEnumerator), (void**)&en))) {
        std::wstring id = L"{0.0.1.00000000}." + guid;
        if (FAILED(en->GetDevice(id.c_str(), &d))) d = nullptr;
        en->Release();
    }
    return d;
}

static bool GetListen(const std::wstring& guid)
{
    bool on = false;
    IMMDevice* d = OpenCaptureDevice(guid);
    if (!d) return false;
    IPropertyStore* ps = nullptr;
    if (SUCCEEDED(d->OpenPropertyStore(STGM_READ, &ps))) {
        PROPVARIANT v; PropVariantInit(&v);
        if (SUCCEEDED(ps->GetValue(kPkeyListen, &v)) && v.vt == VT_BOOL) on = v.boolVal != VARIANT_FALSE;
        PropVariantClear(&v);
        ps->Release();
    }
    d->Release();
    return on;
}

static bool SetListen(const std::wstring& guid, bool on)
{
    bool ok = false;
    IMMDevice* d = OpenCaptureDevice(guid);
    if (!d) return false;
    IPropertyStore* ps = nullptr;
    if (SUCCEEDED(d->OpenPropertyStore(STGM_WRITE, &ps))) {
        PROPVARIANT v; PropVariantInit(&v);
        v.vt = VT_BOOL; v.boolVal = on ? VARIANT_TRUE : VARIANT_FALSE;
        ok = SUCCEEDED(ps->SetValue(kPkeyListen, v)) && SUCCEEDED(ps->Commit());
        ps->Release();
    }
    d->Release();
    return ok;
}

static void ToggleListen()
{
    if (g_micSel < 0 || g_micSel >= (int)g_devGuids.size()) { SetStatus(L"Aucun micro sélectionné."); return; }
    const std::wstring& g = g_devGuids[g_micSel];
    const bool want = !g_listen;
    if (!SetListen(g, want)) SpectrAPOLog(L"APP", L"Écoute : impossible de modifier la propriété du micro");
    g_listen = GetListen(g);
    Redraw();
}

static void UpdateInstalled()
{
    g_installed = g_micSel >= 0 && g_micSel < (int)g_devGuids.size() && BackupExists(g_devGuids[g_micSel]);
    g_listen = g_micSel >= 0 && g_micSel < (int)g_devGuids.size() && GetListen(g_devGuids[g_micSel]);
    Redraw();
}


// ---------------------------------------------------------------------------
// Micro « maintenu ouvert » : Windows ne fait tourner la chaîne d'effets d'un micro (donc l'APO qui analyse la voix)
// que si UNE application capture ce micro. Sans « S'écouter », personne ne le fait : la courbe restait vide.
// Tant que le panneau de l'égaliseur est ouvert avec la courbe affichée, on ouvre donc un flux de capture
// (les données sont lues puis jetées, rien n'est enregistré ni rejoué). Il est refermé dès que la courbe s'arrête.
// ---------------------------------------------------------------------------
static std::thread        g_kaThread;
static std::atomic<bool>  g_kaStop(false);
static std::atomic<bool>  g_kaRunning(false);
static std::wstring       g_kaGuid;

// Crête (0..1) d'un bloc de capture reçu : float 32 bits (format du moteur audio en mode partagé) ou entier 16 bits
static float KaPeakOf(const BYTE* d, UINT32 frames, const WAVEFORMATEX* w)
{
    const UINT32 n = frames * w->nChannels;
    float pk = 0.0f;
    if (w->wBitsPerSample == 32 && (w->wFormatTag == WAVE_FORMAT_IEEE_FLOAT || w->wFormatTag == WAVE_FORMAT_EXTENSIBLE)) {
        const float* f = reinterpret_cast<const float*>(d);
        for (UINT32 k = 0; k < n; ++k) { const float a = fabsf(f[k]); if (a > pk) pk = a; }
    } else if (w->wBitsPerSample == 16) {
        const int16_t* s = reinterpret_cast<const int16_t*>(d);
        for (UINT32 k = 0; k < n; ++k) { const float a = fabsf((float)s[k]) / 32768.0f; if (a > pk) pk = a; }
    }
    return pk;
}

static void KeepAliveProc(std::wstring guid)
{
    const HRESULT hrCo = CoInitializeEx(nullptr, COINIT_MULTITHREADED);
    IMMDevice* d = OpenCaptureDevice(guid);
    IAudioClient* ac = nullptr; IAudioCaptureClient* cc = nullptr; WAVEFORMATEX* wf = nullptr;
    bool ok = false;
    if (d && SUCCEEDED(d->Activate(__uuidof(IAudioClient), CLSCTX_ALL, nullptr, (void**)&ac)) &&
        SUCCEEDED(ac->GetMixFormat(&wf)) &&
        SUCCEEDED(ac->Initialize(AUDCLNT_SHAREMODE_SHARED, 0, 5000000, 0, wf, nullptr)) &&   // tampon de 500 ms (peu de réveils)
        SUCCEEDED(ac->GetService(__uuidof(IAudioCaptureClient), (void**)&cc)) &&
        SUCCEEDED(ac->Start()))
        ok = true;
    if (!ok) SpectrAPOLog(L"APP", L"Micro maintenu ouvert : impossible d'ouvrir le flux de capture");
    while (ok && !g_kaStop.load()) {
        Sleep(g_mixMicFast.load() ? 20 : 100);   // mixeur ouvert : 50 lectures par seconde pour le niveau du micro (sinon peu de réveils)
        UINT32 n = 0;
        while (SUCCEEDED(cc->GetNextPacketSize(&n)) && n > 0) {
            BYTE* data = nullptr; UINT32 frames = 0; DWORD flags = 0;
            if (FAILED(cc->GetBuffer(&data, &frames, &flags, nullptr, nullptr))) { ok = false; break; }
            // niveau du micro pour le mixeur : ces données sont celles que reçoit Discord, donc APRÈS le traitement de la voix (noise gate compris)
            const float pk = (data && wf && !(flags & AUDCLNT_BUFFERFLAGS_SILENT)) ? KaPeakOf(data, frames, wf) : 0.0f;
            { float cur = g_mixMicPeak.load(); while (pk > cur && !g_mixMicPeak.compare_exchange_weak(cur, pk)) {} }
            g_mixMicTick.store((unsigned)GetTickCount());
            cc->ReleaseBuffer(frames);
        }
        if (FAILED(cc->GetNextPacketSize(&n))) ok = false;   // micro débranché / flux perdu
    }
    if (ac && ok) ac->Stop();
    if (cc) cc->Release();
    if (wf) CoTaskMemFree(wf);
    if (ac) ac->Release();
    if (d) d->Release();
    if (SUCCEEDED(hrCo)) CoUninitialize();
    g_kaRunning = false;
}

static void KeepAliveStop()
{
    if (g_kaThread.joinable()) { g_kaStop = true; g_kaThread.join(); }
    g_kaRunning = false;
    g_kaGuid.clear();
}

static void KeepAliveSync(bool want)
{
    std::wstring guid = (want && g_micSel >= 0 && g_micSel < (int)g_devGuids.size()) ? g_devGuids[g_micSel] : L"";
    if (guid.empty()) { KeepAliveStop(); return; }
    if (g_kaThread.joinable() && (guid != g_kaGuid || !g_kaRunning.load())) KeepAliveStop();   // autre micro, ou flux tombé
    if (!g_kaThread.joinable()) {
        g_kaStop = false; g_kaRunning = true; g_kaGuid = guid;
        g_kaThread = std::thread(KeepAliveProc, guid);
    }
}

// Mode automatique : SFX si le pilote définit déjà des effets modernes, sinon ancien mode GFX (usedMode : 0 = GFX, 1 = SFX).
static bool AttachToCapture(const std::wstring& guid, int* usedMode)
{
    // Déjà installé (éventuellement dans un autre mode) : on remet d'abord l'état d'origine.
    if (BackupExists(guid)) DetachFromCapture(guid);

    std::wstring base = CaptureKeyPath(guid);
    SaveKeySd(guid, L"sdBase", L"MACHINE\\" + base);
    GrantKeyAccess(L"MACHINE\\" + base);

    HKEY fx = nullptr;
    LONG r = RegCreateKeyExW(HKEY_LOCAL_MACHINE, (base + L"\\FxProperties").c_str(), 0, nullptr, 0,
                             KEY_ALL_ACCESS, nullptr, &fx, nullptr);
    if (r != ERROR_SUCCESS) { SpectrAPOLog(L"APP", L"Création de FxProperties impossible (%ld)", r); return false; }
    RegCloseKey(fx);
    SaveKeySd(guid, L"sdFx", L"MACHINE\\" + base + L"\\FxProperties");
    GrantKeyAccess(L"MACHINE\\" + base + L"\\FxProperties");
    r = RegOpenKeyExW(HKEY_LOCAL_MACHINE, (base + L"\\FxProperties").c_str(), 0, KEY_ALL_ACCESS, &fx);
    if (r != ERROR_SUCCESS) { SpectrAPOLog(L"APP", L"Ouverture de FxProperties impossible (%ld)", r); return false; }

    int mode = 0;
    {   // détection : le pilote définit-il déjà un SFX / MFX / EFX ?
        for (const wchar_t* n : kFxModeNames)
            if (RegQueryValueExW(fx, n, nullptr, nullptr, nullptr, nullptr) == ERROR_SUCCESS) { mode = 1; break; }
        SpectrAPOLog(L"APP", L"Mode détecté automatiquement : %s", mode ? L"SFX (pilote moderne)" : L"ancien (GFX)");
    }
    if (usedMode) *usedMode = mode;
    const wchar_t* valName = kFxNames[mode];

    // Sauvegarde des valeurs d'origine (pilote du fabricant) pour pouvoir désinstaller proprement.
    HKEY bk = nullptr;
    if (RegCreateKeyExW(HKEY_LOCAL_MACHINE, BackupPath(guid).c_str(), 0, nullptr, 0, KEY_ALL_ACCESS, nullptr, &bk, nullptr) != ERROR_SUCCESS) {
        RegCloseKey(fx);
        SpectrAPOLog(L"APP", L"Création de la sauvegarde impossible");
        return false;
    }
    RegSetStr(bk, L"valueName", valName);

    wchar_t cur[128] = L"";
    DWORD type = 0, cb = sizeof(cur);
    bool had = RegQueryValueExW(fx, valName, nullptr, &type, (BYTE*)cur, &cb) == ERROR_SUCCESS && type == REG_SZ;
    DWORD hadDw = had ? 1 : 0;
    RegSetValueExW(bk, L"had", 0, REG_DWORD, (const BYTE*)&hadDw, sizeof(hadDw));
    if (had) RegSetStr(bk, L"orig", cur);

    DWORD en = 0, cbEn = sizeof(en);
    bool hadEn = RegQueryValueExW(fx, kFxEnableName, nullptr, &type, (BYTE*)&en, &cbEn) == ERROR_SUCCESS && type == REG_DWORD;
    DWORD hadEnDw = hadEn ? 1 : 0;
    RegSetValueExW(bk, L"hadEnable", 0, REG_DWORD, (const BYTE*)&hadEnDw, sizeof(hadEnDw));
    if (hadEn) RegSetValueExW(bk, L"origEnable", 0, REG_DWORD, (const BYTE*)&en, sizeof(en));

    r = RegSetStr(fx, valName, SPECTRAPO_CLSID_STRING);
    if (mode == 1 && RegQueryValueExW(fx, kFxProcModes, nullptr, nullptr, nullptr, nullptr) != ERROR_SUCCESS) {
        // Le pilote ne déclare aucun mode pour le SFX : on déclare le mode par défaut (supprimé à la désinstallation).
        RegSetValueExW(fx, kFxProcModes, 0, REG_MULTI_SZ, (const BYTE*)kDefaultMode, sizeof(kDefaultMode));
        DWORD one = 1;
        RegSetValueExW(bk, L"modesAdded", 0, REG_DWORD, (const BYTE*)&one, sizeof(one));
    }
    DWORD zero = 0;
    RegSetValueExW(fx, kFxEnableName, 0, REG_DWORD, (const BYTE*)&zero, sizeof(zero));
    RegCloseKey(fx);
    RegCloseKey(bk);
    if (r != ERROR_SUCCESS) { SpectrAPOLog(L"APP", L"Écriture de l'effet impossible (%ld)", r); return false; }
    return true;
}

static bool DetachFromCapture(const std::wstring& guid)
{
    std::wstring base = CaptureKeyPath(guid);
    GrantKeyAccess(L"MACHINE\\" + base + L"\\FxProperties");
    HKEY fx = nullptr;
    if (RegOpenKeyExW(HKEY_LOCAL_MACHINE, (base + L"\\FxProperties").c_str(), 0, KEY_ALL_ACCESS, &fx) != ERROR_SUCCESS) return false;

    DWORD had = 0, hadEn = 0, origEn = 0, modesAdded = 0, type = 0, cb;
    wchar_t orig[128] = L"", valName[128] = L"";
    StringCchCopyW(valName, 128, kFxNames[0]);   // anciennes sauvegardes : toujours le GFX
    HKEY bk = nullptr;
    std::wstring bpath = BackupPath(guid);
    bool haveBackup = RegOpenKeyExW(HKEY_LOCAL_MACHINE, bpath.c_str(), 0, KEY_READ, &bk) == ERROR_SUCCESS;
    if (haveBackup) {
        cb = sizeof(valName) - sizeof(wchar_t); RegQueryValueExW(bk, L"valueName", nullptr, &type, (BYTE*)valName, &cb);
        cb = sizeof(had);        RegQueryValueExW(bk, L"had", nullptr, &type, (BYTE*)&had, &cb);
        if (had) { cb = sizeof(orig) - sizeof(wchar_t); RegQueryValueExW(bk, L"orig", nullptr, &type, (BYTE*)orig, &cb); }
        cb = sizeof(hadEn);      RegQueryValueExW(bk, L"hadEnable", nullptr, &type, (BYTE*)&hadEn, &cb);
        cb = sizeof(origEn);     RegQueryValueExW(bk, L"origEnable", nullptr, &type, (BYTE*)&origEn, &cb);
        cb = sizeof(modesAdded); RegQueryValueExW(bk, L"modesAdded", nullptr, &type, (BYTE*)&modesAdded, &cb);
    }

    wchar_t cur[128] = L"";
    cb = sizeof(cur) - sizeof(wchar_t);
    bool isOurs = RegQueryValueExW(fx, valName, nullptr, &type, (BYTE*)cur, &cb) == ERROR_SUCCESS && type == REG_SZ &&
                  _wcsicmp(cur, SPECTRAPO_CLSID_STRING) == 0;
    if (isOurs || haveBackup) {
        if (had && orig[0]) RegSetStr(fx, valName, orig);
        else RegDeleteValueW(fx, valName);
    }
    if (modesAdded) RegDeleteValueW(fx, kFxProcModes);
    if (haveBackup && hadEn) RegSetValueExW(fx, kFxEnableName, 0, REG_DWORD, (const BYTE*)&origEn, sizeof(origEn));
    RegCloseKey(fx);

    // Remet les permissions / le propriétaire d'origine des clés (enfant d'abord).
    if (haveBackup) {
        RestoreKeySd(bk, L"sdFx", L"MACHINE\\" + base + L"\\FxProperties");
        RestoreKeySd(bk, L"sdBase", L"MACHINE\\" + base);
        RegCloseKey(bk);
    }
    RegDeleteTreeW(HKEY_LOCAL_MACHINE, bpath.c_str());
    return true;
}

static bool RegisterApo(const wchar_t* dll)
{
    HMODULE m = LoadLibraryW(dll);
    if (!m) { SpectrAPOLog(L"APP", L"LoadLibrary(APO) a échoué (%lu)", GetLastError()); return false; }
    typedef HRESULT(STDAPICALLTYPE* Fn)();
    Fn f = (Fn)GetProcAddress(m, "DllRegisterServer");
    HRESULT hr = f ? f() : E_FAIL;
    FreeLibrary(m);
    return SUCCEEDED(hr);
}

static void InstallOnSelected()
{
    int i = g_micSel;
    if (i < 0 || i >= (int)g_devGuids.size()) { SetStatus(L"Aucun micro sélectionné."); return; }
    if (g_installed) { SetStatus(L"SpectrAPO est déjà installé sur ce micro."); return; }
    HCURSOR old = SetCursor(LoadCursorW(nullptr, IDC_WAIT));

    wchar_t src[MAX_PATH], dstDir[MAX_PATH], dst[MAX_PATH], pf[MAX_PATH];
    StringCchPrintfW(src, MAX_PATH, L"%s\\SpectrAPO_APO.dll", g_exeDir);
    if (GetFileAttributesW(src) == INVALID_FILE_ATTRIBUTES) {
        SetStatus(L"SpectrAPO_APO.dll est introuvable : il doit être dans le même dossier que SpectrAPO.exe (%s).", g_exeDir);
        SetCursor(old);
        return;
    }
    if (GetEnvironmentVariableW(L"ProgramFiles", pf, MAX_PATH) == 0) StringCchCopyW(pf, MAX_PATH, L"C:\\Program Files");
    StringCchPrintfW(dstDir, MAX_PATH, L"%s\\SpectrAPO", pf);
    StringCchPrintfW(dst, MAX_PATH, L"%s\\SpectrAPO_APO.dll", dstDir);

    SetStatus(L"Arrêt du service audio...");
    RunHidden(L"cmd.exe /c net stop audiosrv /y");
    CreateDirectoryW(dstDir, nullptr);
    bool ok = CopyFileW(src, dst, FALSE) != 0;
    if (!ok) SetStatus(L"Copie de SpectrAPO_APO.dll impossible (erreur %lu).", GetLastError());
    if (ok && !RegisterApo(dst)) { ok = false; SetStatus(L"Enregistrement de l'APO impossible (voir spectrapo.log)."); }
    int usedMode = 0;
    if (ok && !AttachToCapture(g_devGuids[i], &usedMode)) {
        ok = false;
        DetachFromCapture(g_devGuids[i]);   // annule ce qui a été fait à moitié
        SetStatus(L"Impossible d'attacher l'APO au micro (voir spectrapo.log).");
    }
    RunHidden(L"cmd.exe /c net start audiosrv");
    if (ok) SetStatus(L"Installé (mode %s). Le son du micro passe maintenant par SpectrAPO (ouvre un plugin pour régler le gain).",
                      usedMode ? L"SFX" : L"ancien GFX");
    UpdateInstalled();
    SetCursor(old);
}

static void UninstallFromSelected()
{
    int i = g_micSel;
    if (i < 0 || i >= (int)g_devGuids.size()) { SetStatus(L"Aucun micro sélectionné."); return; }
    if (!g_installed) { SetStatus(L"SpectrAPO n'est pas installé sur ce micro."); return; }
    HCURSOR old = SetCursor(LoadCursorW(nullptr, IDC_WAIT));
    RunHidden(L"cmd.exe /c net stop audiosrv /y");
    bool ok = DetachFromCapture(g_devGuids[i]);
    RunHidden(L"cmd.exe /c net start audiosrv");
    SetStatus(ok ? L"Désinstallé de ce micro (effet d'origine restauré)." : L"Désinstallation incomplète (voir spectrapo.log).");
    UpdateInstalled();
    SetCursor(old);
}

// Met à jour la copie installée de SpectrAPO_APO.dll (Program Files\\SpectrAPO) quand celle à côté de l'exe est différente.
// Sans cela, une ancienne copie reste chargée par le service audio (ancienne limite du nombre de plugins, anciens correctifs...).
static void UpdateApoIfNeeded()
{
    wchar_t src[MAX_PATH], dst[MAX_PATH], pf[MAX_PATH];
    StringCchPrintfW(src, MAX_PATH, L"%s\\SpectrAPO_APO.dll", g_exeDir);
    if (GetEnvironmentVariableW(L"ProgramFiles", pf, MAX_PATH) == 0) StringCchCopyW(pf, MAX_PATH, L"C:\\Program Files");
    StringCchPrintfW(dst, MAX_PATH, L"%s\\SpectrAPO\\SpectrAPO_APO.dll", pf);
    if (GetFileAttributesW(src) == INVALID_FILE_ATTRIBUTES || GetFileAttributesW(dst) == INVALID_FILE_ATTRIBUTES) return;
    if (!NeedsUpdate(src, dst)) return;
    SetStatus(L"Mise à jour de SpectrAPO_APO.dll (le service audio redémarre)...");
    RunHidden(L"cmd.exe /c net stop audiosrv /y");
    const bool ok = CopyFileW(src, dst, FALSE) != 0;
    const DWORD err = GetLastError();
    RunHidden(L"cmd.exe /c net start audiosrv");
    if (ok) SetStatus(L"SpectrAPO_APO.dll mis à jour.");
    else    SetStatus(L"Mise à jour de SpectrAPO_APO.dll impossible (erreur %lu).", err);
    SpectrAPOLog(L"APP", L"Mise à jour de l'APO installé : %s (erreur %lu)", ok ? L"ok" : L"échec", ok ? 0 : err);
}

// ---------------------------------------------------------------------------
// Soundboard : jusqu'à 15 sons .mp3 / .wav de 120 s maximum chacun.
//  - chaque son est décodé (Media Foundation) en mono 48 kHz 16 bits dans sounds.bin (mémoire partagée) ;
//  - l'APO (SpectrAPO_APO.dll, dans audiodg.exe) les mélange dans le micro APRÈS tous les plugins : ils passent donc par le micro
//    sans être modifiés par les effets de voix ;
//  - le même son est joué ici, directement sur la sortie audio par défaut (WASAPI), au même déclenchement ;
//  - un curseur de volume par son (pas de volume général) et un raccourci clavier par son.
// ---------------------------------------------------------------------------
static SbShared* g_sb = nullptr;
static HANDLE g_sbFile = INVALID_HANDLE_VALUE, g_sbMap = nullptr;
struct SbEntry { bool used; wchar_t name[64]; };
static SbEntry g_sbe[SB_MAX_SOUNDS];
static SbVib  g_sbVib[SB_MAX_SOUNDS];
static SbPitch g_sbPit[SB_MAX_SOUNDS];   // état du vibrato de chaque son (sortie audio de l'application)
static void ApplyLayout();
static wchar_t g_sbIni[MAX_PATH], g_sbDir[MAX_PATH];
static HANDLE g_sbEvt = nullptr, g_sbQuit = nullptr, g_sbThread = nullptr;
static bool g_mfStarted = false;
static const GUID kSbIeeeFloat = { 0x00000003, 0x0000, 0x0010, { 0x80, 0x00, 0x00, 0xaa, 0x00, 0x38, 0x9b, 0x71 } };

enum { SBERR_NONE = 0, SBERR_UNREADABLE = 1, SBERR_TOOLONG = 2 };

static bool SbOpenShared()
{
    wchar_t path[MAX_PATH];
    SbSharedPath(path, MAX_PATH, g_dataDir);
    g_sbFile = CreateFileW(path, GENERIC_READ | GENERIC_WRITE, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE,
                           nullptr, OPEN_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (g_sbFile == INVALID_HANDLE_VALUE) return false;
    LARGE_INTEGER sz = {};
    GetFileSizeEx(g_sbFile, &sz);
    if (sz.QuadPart < (LONGLONG)sizeof(SbShared)) {
        LARGE_INTEGER n; n.QuadPart = (LONGLONG)sizeof(SbShared);
        SetFilePointerEx(g_sbFile, n, nullptr, FILE_BEGIN);
        SetEndOfFile(g_sbFile);
    }
    g_sbMap = CreateFileMappingW(g_sbFile, nullptr, PAGE_READWRITE, 0, (DWORD)sizeof(SbShared), nullptr);
    if (!g_sbMap) return false;
    g_sb = (SbShared*)MapViewOfFile(g_sbMap, FILE_MAP_ALL_ACCESS, 0, 0, sizeof(SbShared));
    if (!g_sb) return false;
    if (g_sb->magic != SB_MAGIC) {
        ZeroMemory(g_sb, offsetof(SbShared, pcm));   // seulement l'en-tête : les échantillons d'un fichier neuf sont déjà à zéro
        for (int i = 0; i < SB_MAX_SOUNDS; ++i) g_sb->slot[i].volume = 100;
        g_sb->magic = SB_MAGIC;
    }
    return true;
}

// Décode un .mp3 en mono 48 kHz 16 bits. Refuse les fichiers de plus de SB_MAX_SECONDS secondes.
static bool SbDecode(const wchar_t* path, std::vector<int16_t>& out, int* err)
{
    *err = SBERR_UNREADABLE;
    if (!g_mfStarted) {
        if (FAILED(MFStartup(MF_VERSION, MFSTARTUP_LITE))) return false;
        g_mfStarted = true;
    }
    IMFSourceReader* rd = nullptr;
    if (FAILED(MFCreateSourceReaderFromURL(path, nullptr, &rd)) || !rd) return false;

    bool ok = false;
    std::vector<float> mono;
    UINT32 ch = 0, sr = 0;
    do {
        PROPVARIANT pv; PropVariantInit(&pv);
        if (SUCCEEDED(rd->GetPresentationAttribute(MF_SOURCE_READER_MEDIASOURCE, MF_PD_DURATION, &pv)) && pv.vt == VT_UI8) {
            const double secs = (double)pv.uhVal.QuadPart / 10000000.0;
            PropVariantClear(&pv);
            if (secs > (double)SB_MAX_SECONDS + 0.5) { *err = SBERR_TOOLONG; break; }   // durée annoncée trop longue : inutile de décoder
        } else PropVariantClear(&pv);

        IMFMediaType* mt = nullptr;
        if (FAILED(MFCreateMediaType(&mt)) || !mt) break;
        mt->SetGUID(MF_MT_MAJOR_TYPE, MFMediaType_Audio);
        mt->SetGUID(MF_MT_SUBTYPE, MFAudioFormat_Float);
        HRESULT hr = rd->SetCurrentMediaType((DWORD)MF_SOURCE_READER_FIRST_AUDIO_STREAM, nullptr, mt);
        mt->Release();
        if (FAILED(hr)) break;
        rd->SetStreamSelection((DWORD)MF_SOURCE_READER_ALL_STREAMS, FALSE);
        rd->SetStreamSelection((DWORD)MF_SOURCE_READER_FIRST_AUDIO_STREAM, TRUE);

        IMFMediaType* cur = nullptr;
        if (FAILED(rd->GetCurrentMediaType((DWORD)MF_SOURCE_READER_FIRST_AUDIO_STREAM, &cur)) || !cur) break;
        cur->GetUINT32(MF_MT_AUDIO_NUM_CHANNELS, &ch);
        cur->GetUINT32(MF_MT_AUDIO_SAMPLES_PER_SECOND, &sr);
        cur->Release();
        if (ch == 0 || ch > 8 || sr < 4000 || sr > 192000) break;

        const size_t maxSrc = (size_t)((double)sr * ((double)SB_MAX_SECONDS + 0.15));   // un peu de marge (silence ajouté par le décodeur MP3)
        mono.reserve((size_t)sr * 11);
        bool tooLong = false;
        for (int guard = 0; guard < 200000; ++guard) {
            DWORD flags = 0;
            IMFSample* smp = nullptr;
            hr = rd->ReadSample((DWORD)MF_SOURCE_READER_FIRST_AUDIO_STREAM, 0, nullptr, &flags, nullptr, &smp);
            if (FAILED(hr)) { if (smp) smp->Release(); break; }
            if (flags & (MF_SOURCE_READERF_ENDOFSTREAM | MF_SOURCE_READERF_ERROR)) { if (smp) smp->Release(); break; }
            if (!smp) continue;
            IMFMediaBuffer* buf = nullptr;
            if (SUCCEEDED(smp->ConvertToContiguousBuffer(&buf)) && buf) {
                BYTE* data = nullptr; DWORD len = 0;
                if (SUCCEEDED(buf->Lock(&data, nullptr, &len)) && data) {
                    const float* f = (const float*)data;
                    const size_t nfr = (size_t)len / (sizeof(float) * ch);
                    for (size_t i = 0; i < nfr; ++i) {
                        float sum = 0.0f;
                        for (UINT32 c = 0; c < ch; ++c) sum += f[i * ch + c];
                        mono.push_back(sum / (float)ch);
                    }
                    buf->Unlock();
                }
                buf->Release();
            }
            smp->Release();
            if (mono.size() > maxSrc) { tooLong = true; break; }
        }
        if (tooLong) { *err = SBERR_TOOLONG; break; }
        if (mono.size() < 64) break;
        ok = true;
    } while (0);
    rd->Release();
    if (!ok) return false;

    // ré-échantillonnage linéaire vers 48 kHz
    size_t n = (size_t)((double)mono.size() * (double)SB_RATE / (double)sr);
    if (n > (size_t)SB_MAX_FRAMES) n = (size_t)SB_MAX_FRAMES;
    if (n < 2) { *err = SBERR_UNREADABLE; return false; }
    out.resize(n);
    const double step = (double)sr / (double)SB_RATE;
    for (size_t i = 0; i < n; ++i) {
        const double pos = (double)i * step;
        size_t i0 = (size_t)pos;
        if (i0 >= mono.size() - 1) i0 = mono.size() - 2;
        const float fr = (float)(pos - (double)i0);
        float v = mono[i0] + (mono[i0 + 1] - mono[i0]) * fr;
        if (v > 1.0f) v = 1.0f; else if (v < -1.0f) v = -1.0f;
        out[i] = (int16_t)lroundf(v * 32767.0f);
    }
    const size_t fade = std::min<size_t>(96, n);   // 2 ms de fondu à la fin : pas de « clic » si le son est coupé à la durée maximale
    for (size_t i = 0; i < fade; ++i) out[n - 1 - i] = (int16_t)((float)out[n - 1 - i] * ((float)i / (float)fade));
    *err = SBERR_NONE;
    return true;
}

static void SbFilePath(int s, wchar_t* out) { StringCchPrintfW(out, MAX_PATH, L"%s\\snd%d.mp3", g_sbDir, s); }
static void SbWavPath(int s, wchar_t* out)  { StringCchPrintfW(out, MAX_PATH, L"%s\\snd%d.wav", g_sbDir, s); }   // sons enregistrés

static void SbSaveSlot(int s)
{
    wchar_t sec[16];
    StringCchPrintfW(sec, 16, L"Sound%d", s);
    if (!g_sbe[s].used) { WritePrivateProfileStringW(sec, nullptr, nullptr, g_sbIni); return; }
    wchar_t v[16];
    StringCchPrintfW(v, 16, L"%d", g_sb ? (int)g_sb->slot[s].volume : 100);
    WritePrivateProfileStringW(sec, L"Name", g_sbe[s].name, g_sbIni);
    WritePrivateProfileStringW(sec, L"Volume", v, g_sbIni);
    WritePrivateProfileStringW(sec, L"Vibrato", (g_sb && g_sb->slot[s].vib) ? L"1" : L"0", g_sbIni);
    WritePrivateProfileStringW(sec, L"Pitch", (g_sb && g_sb->slot[s].pit) ? L"1" : L"0", g_sbIni);
}

// Recopie les réglages du plugin Vibrato (« Effets ») dans la mémoire partagée : l'APO et l'application les lisent à chaque son.
static void SbSyncVib()
{
    if (!g_sb) return;
    float sp = SBV_DEFAULT_SPEED, dp = SBV_DEFAULT_DEPTH;
    if (g_sh && g_vibSlot >= 0 && g_vibSlot < (int)g_sh->slotCount) { sp = g_sh->slots[g_vibSlot].params[0]; dp = g_sh->slots[g_vibSlot].params[1]; }
    if (!(sp >= 0.5f)) sp = 0.5f; if (sp > 15.0f) sp = 15.0f;
    if (!(dp >= 0.0f)) dp = 0.0f; if (dp > 100.0f) dp = 100.0f;
    InterlockedExchange(&g_sb->vibSpeed100, (LONG)lroundf(sp * 100.0f));
    InterlockedExchange(&g_sb->vibDepth, (LONG)lroundf(dp));
    // Pitch : demi-tons du réglage appliqué (grave ou aigu), comme dans le plugin
    float st = 0.0f;
    if (g_sh && g_pitSlot >= 0 && g_pitSlot < (int)g_sh->slotCount) {
        const float* q = g_sh->slots[g_pitSlot].params;
        float lo = q[0], hi = q[1];
        if (!(lo >= 0.0f)) lo = 0.0f; if (lo > 100.0f) lo = 100.0f;
        if (!(hi >= 0.0f)) hi = 0.0f; if (hi > 100.0f) hi = 100.0f;
        st = q[2] >= 0.5f ? 12.0f * hi / 100.0f : -12.0f * (1.0f - lo / 100.0f);
    }
    InterlockedExchange(&g_sb->pitSemi100, (LONG)lroundf(st * 100.0f));
}

static void SbWarn(const wchar_t* text)
{
    MessageBoxW(g_hwnd, text, L"SpectrAPO", MB_OK | MB_ICONWARNING);
}

// Importe un .mp3 dans la case s. Renvoie true si le son est prêt.
static bool SbImport(int s, const wchar_t* path)
{
    if (s < 0 || s >= SB_MAX_SOUNDS || !g_sb) return false;
    const bool isWav = _wcsicmp(PathFindExtensionW(path), L".wav") == 0;
    if (!isWav && _wcsicmp(PathFindExtensionW(path), L".mp3") != 0) { SbWarn(TR(L"Seuls les fichiers .mp3 et .wav sont acceptés.")); return false; }
    std::vector<int16_t> pcm;
    int err = SBERR_NONE;
    if (!SbDecode(path, pcm, &err)) {
        SbWarn(err == SBERR_TOOLONG ? TR(L"Ce son est trop long (maximum : 120 secondes).") : TR(L"Impossible de lire ce fichier MP3."));
        SpectrAPOLog(L"APP", L"Soundboard : import refusé (%s) : %s", err == SBERR_TOOLONG ? L"trop long" : L"illisible", path);
        return false;
    }
    InterlockedExchange(&g_sb->slot[s].frames, 0);   // l'APO ne lit plus la case pendant qu'on la remplit
    memcpy(g_sb->pcm[s], pcm.data(), pcm.size() * sizeof(int16_t));
    wchar_t dst[MAX_PATH], other[MAX_PATH];
    if (isWav) { SbWavPath(s, dst); SbFilePath(s, other); } else { SbFilePath(s, dst); SbWavPath(s, other); }
    DeleteFileW(other);
    CopyFileW(path, dst, FALSE);   // copie privée : le son reste là même si le fichier d'origine est déplacé
    wchar_t nm[MAX_PATH];
    StringCchCopyW(nm, MAX_PATH, PathFindFileNameW(path));
    PathRemoveExtensionW(nm);
    StringCchCopyW(g_sbe[s].name, 64, nm);
    g_sbe[s].used = true;
    InterlockedExchange(&g_sb->slot[s].volume, 100);
    InterlockedExchange(&g_sb->slot[s].vib, 0);
    InterlockedExchange(&g_sb->slot[s].pit, 0);
    InterlockedExchange(&g_sb->slot[s].frames, (LONG)pcm.size());
    SbSaveSlot(s);
    SpectrAPOLog(L"APP", L"Soundboard : son %d importé (%.2f s)", s + 1, (double)pcm.size() / (double)SB_RATE);
    ApplyLayout();   // la carte Soundboard change de hauteur
    return true;
}


// ---- Enregistrement de ce que joue le PC (WASAPI « loopback » sur la sortie par défaut), 5 s, ajouté aux sons importés ----
static const int kRecSec = 5;
static std::atomic<bool> g_recStop(false);           // un clic sur le bouton pendant l'enregistrement le coupe
static std::atomic<int> g_recState(0);              // 0 repos, 1 enregistrement en cours
static ULONGLONG        g_recT0 = 0;
static std::vector<int16_t> g_recPcm;               // résultat (48 kHz mono) rempli par le thread avant le message WM_APP + 41
static int              g_recErr = 0;               // 0 ok, 1 sortie indisponible, 2 format non géré, 3 silence
#define WM_SBREC (WM_APP + 41)

static void SbWriteWav(const wchar_t* path, const std::vector<int16_t>& pcm)
{
    HANDLE f = CreateFileW(path, GENERIC_WRITE, 0, nullptr, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (f == INVALID_HANDLE_VALUE) return;
    const DWORD dataLen = (DWORD)(pcm.size() * 2);
    BYTE h[44] = { 'R','I','F','F', 0,0,0,0, 'W','A','V','E', 'f','m','t',' ', 16,0,0,0, 1,0, 1,0, 0,0,0,0, 0,0,0,0, 2,0, 16,0, 'd','a','t','a', 0,0,0,0 };
    const DWORD riff = 36 + dataLen, rate = SB_RATE, byteRate = SB_RATE * 2;
    memcpy(h + 4, &riff, 4); memcpy(h + 24, &rate, 4); memcpy(h + 28, &byteRate, 4); memcpy(h + 40, &dataLen, 4);
    DWORD wr = 0;
    WriteFile(f, h, 44, &wr, nullptr);
    WriteFile(f, pcm.data(), dataLen, &wr, nullptr);
    CloseHandle(f);
}

static void SbRecordThread()
{
    CoInitializeEx(nullptr, COINIT_MULTITHREADED);
    int err = 1;
    std::vector<int16_t> out;
    IMMDeviceEnumerator* en = nullptr; IMMDevice* dev = nullptr; IAudioClient* ac = nullptr; IAudioCaptureClient* cc = nullptr;
    WAVEFORMATEX* wf = nullptr;
    do {
        if (FAILED(CoCreateInstance(__uuidof(MMDeviceEnumerator), nullptr, CLSCTX_ALL, __uuidof(IMMDeviceEnumerator), (void**)&en)) || !en) break;
        if (FAILED(en->GetDefaultAudioEndpoint(eRender, eConsole, &dev)) || !dev) break;
        if (FAILED(dev->Activate(__uuidof(IAudioClient), CLSCTX_ALL, nullptr, (void**)&ac)) || !ac) break;
        if (FAILED(ac->GetMixFormat(&wf)) || !wf) break;
        bool isFloat = wf->wFormatTag == WAVE_FORMAT_IEEE_FLOAT, isPcm = wf->wFormatTag == WAVE_FORMAT_PCM;
        if (wf->wFormatTag == WAVE_FORMAT_EXTENSIBLE && wf->cbSize >= 22) {
            const WAVEFORMATEXTENSIBLE* x = (const WAVEFORMATEXTENSIBLE*)wf;
            if (x->SubFormat.Data1 == 3) isFloat = true; else if (x->SubFormat.Data1 == 1) isPcm = true;
        }
        const UINT32 ch = wf->nChannels, bits = wf->wBitsPerSample, sr = wf->nSamplesPerSec;
        if (!ch || sr < 8000 || !((isFloat && bits == 32) || (isPcm && (bits == 16 || bits == 32)))) { err = 2; break; }
        if (FAILED(ac->Initialize(AUDCLNT_SHAREMODE_SHARED, AUDCLNT_STREAMFLAGS_LOOPBACK, 10000000, 0, wf, nullptr))) break;
        if (FAILED(ac->GetService(__uuidof(IAudioCaptureClient), (void**)&cc)) || !cc) break;
        const size_t total = (size_t)sr * kRecSec;
        std::vector<float> mono(total, 0.0f);
        if (FAILED(ac->Start())) break;
        const ULONGLONG t0 = GetTickCount64();
        bool haveBase = false; UINT64 base = 0;
        while (GetTickCount64() - t0 < (ULONGLONG)kRecSec * 1000 + 100 && !g_recStop.load()) {
            UINT32 pk = 0;
            if (FAILED(cc->GetNextPacketSize(&pk))) break;
            if (pk == 0) { Sleep(10); continue; }
            BYTE* data = nullptr; UINT32 n = 0; DWORD fl = 0; UINT64 dp = 0;
            if (FAILED(cc->GetBuffer(&data, &n, &fl, &dp, nullptr))) break;
            if (!haveBase) { base = dp; haveBase = true; }   // la position de l'appareil place chaque paquet : les silences (aucun paquet) restent des silences
            size_t pos = dp >= base ? (size_t)(dp - base) : 0;
            if (!(fl & AUDCLNT_BUFFERFLAGS_SILENT)) {
                for (UINT32 i = 0; i < n && pos + i < total; ++i) {
                    float sum = 0.0f;
                    for (UINT32 c = 0; c < ch; ++c) {
                        if (isFloat) sum += ((const float*)data)[(size_t)i * ch + c];
                        else if (bits == 16) sum += (float)((const int16_t*)data)[(size_t)i * ch + c] / 32768.0f;
                        else sum += (float)((const int32_t*)data)[(size_t)i * ch + c] / 2147483648.0f;
                    }
                    mono[pos + i] = sum / (float)ch;
                }
            }
            cc->ReleaseBuffer(n);
        }
        ac->Stop();
        size_t got = (size_t)((GetTickCount64() - t0) * (ULONGLONG)sr / 1000ull);   // durée réellement enregistrée (coupée si l'utilisateur a recliqué)
        if (g_recStop.load() == false || got > total) got = total;
        // ré-échantillonnage linéaire vers 48 kHz
        size_t nOut = (size_t)((double)got * (double)SB_RATE / (double)sr);
        if (nOut > (size_t)SB_RATE * kRecSec) nOut = (size_t)SB_RATE * kRecSec;
        if (nOut < 2400) { err = 3; break; }   // moins de 50 ms : rien d'utile
        out.resize(nOut);
        const double step = (double)sr / (double)SB_RATE;
        float peak = 0.0f;
        for (size_t i = 0; i < nOut; ++i) {
            const double p = (double)i * step;
            size_t i0 = (size_t)p; if (i0 >= total - 1) i0 = total - 2;
            const float fr = (float)(p - (double)i0);
            float v = mono[i0] + (mono[i0 + 1] - mono[i0]) * fr;
            if (v > 1.0f) v = 1.0f; else if (v < -1.0f) v = -1.0f;
            if (fabsf(v) > peak) peak = fabsf(v);
            out[i] = (int16_t)lroundf(v * 32767.0f);
        }
        const size_t fade = 96;
        for (size_t i = 0; i < fade; ++i) out[nOut - 1 - i] = (int16_t)((float)out[nOut - 1 - i] * ((float)i / (float)fade));
        err = peak < 0.002f ? 3 : 0;
    } while (0);
    if (wf) CoTaskMemFree(wf);
    if (cc) cc->Release();
    if (ac) ac->Release();
    if (dev) dev->Release();
    if (en) en->Release();
    CoUninitialize();
    g_recPcm.swap(out);
    g_recErr = err;
    if (g_hwnd) PostMessageW(g_hwnd, WM_SBREC, 0, 0);
    else g_recState = 0;
}

static void SbRecordStart()
{
    if (!g_sb) return;
    if (g_recState.load() != 0) { g_recStop = true; return; }   // déjà en cours : le clic coupe l'enregistrement
    g_recStop = false;
    g_recState = 1;
    g_recT0 = GetTickCount64();
    try { std::thread(SbRecordThread).detach(); } catch (...) { g_recState = 0; return; }
    if (g_hwnd) { SetTimer(g_hwnd, 4, 250, nullptr); Redraw(); }
}

// Fin de l'enregistrement (thread principal) : le son va dans la première case libre, comme un mp3 importé.
static void SbRecordDone()
{
    KillTimer(g_hwnd, 4);
    g_recState = 0;
    if (g_recErr == 3) { SbWarn(TR(L"Aucun son n'a été capté. Lancez le son sur le PC, puis appuyez sur Enregistrer.")); Redraw(); return; }
    if (g_recErr != 0 || g_recPcm.empty()) { SbWarn(TR(L"Impossible d'enregistrer le son du PC (sortie audio indisponible).")); Redraw(); return; }
    int s = -1;
    for (int i = 0; i < SB_MAX_SOUNDS; ++i) if (!g_sbe[i].used) { s = i; break; }
    if (s < 0) { SbWarn(TR(L"Nombre maximum de sons atteint (15).")); Redraw(); return; }
    int num = 1;
    for (;; ++num) {   // plus petit numéro libre : « Enregistrement 1 », « Enregistrement 2 »...
        wchar_t nm[64]; StringCchPrintfW(nm, 64, L"%s %d", TR(L"Enregistrement"), num);
        bool taken = false;
        for (int i = 0; i < SB_MAX_SOUNDS; ++i) if (g_sbe[i].used && wcscmp(g_sbe[i].name, nm) == 0) taken = true;
        if (!taken) { StringCchCopyW(g_sbe[s].name, 64, nm); break; }
    }
    InterlockedExchange(&g_sb->slot[s].frames, 0);
    memcpy(g_sb->pcm[s], g_recPcm.data(), g_recPcm.size() * sizeof(int16_t));
    wchar_t f[MAX_PATH];
    SbFilePath(s, f); DeleteFileW(f);
    SbWavPath(s, f); SbWriteWav(f, g_recPcm);
    g_sbe[s].used = true;
    InterlockedExchange(&g_sb->slot[s].volume, 100);
    InterlockedExchange(&g_sb->slot[s].vib, 0);
    InterlockedExchange(&g_sb->slot[s].pit, 0);
    InterlockedExchange(&g_sb->slot[s].frames, (LONG)g_recPcm.size());
    g_recPcm.clear();
    SbSaveSlot(s);
    SpectrAPOLog(L"APP", L"Soundboard : son %d enregistré (%d s)", s + 1, kRecSec);
    ApplyLayout();
}

static void SbRemove(int s)
{
    if (s < 0 || s >= SB_MAX_SOUNDS || !g_sb) return;
    InterlockedExchange(&g_sb->slot[s].frames, 0);
    InterlockedExchange(&g_sb->slot[s].vib, 0);
    InterlockedExchange(&g_sb->slot[s].pit, 0);
    g_sbe[s].used = false;
    g_sbe[s].name[0] = 0;
    wchar_t f[MAX_PATH];
    SbFilePath(s, f);
    DeleteFileW(f);
    SbWavPath(s, f);
    DeleteFileW(f);
    SbSaveSlot(s);
    ApplyLayout();   // la carte Soundboard change de hauteur
}

static void SbSetVolume(int s, int v)
{
    if (!g_sb || s < 0 || s >= SB_MAX_SOUNDS) return;
    v = std::max(0, std::min(100, v));
    InterlockedExchange(&g_sb->slot[s].volume, v);
}

// Joue le son s : l'APO (micro) et le moteur ci-dessous (sortie par défaut) repartent du début.
static void SbToggleVib(int s)
{
    if (!g_sb || s < 0 || s >= SB_MAX_SOUNDS || !g_sbe[s].used) return;
    InterlockedExchange(&g_sb->slot[s].vib, g_sb->slot[s].vib ? 0 : 1);
    SbSaveSlot(s);
    Redraw();
}

static void SbTogglePit(int s)
{
    if (!g_sb || s < 0 || s >= SB_MAX_SOUNDS || !g_sbe[s].used) return;
    InterlockedExchange(&g_sb->slot[s].pit, g_sb->slot[s].pit ? 0 : 1);
    SbSaveSlot(s);
    Redraw();
}

// État « en lecture » (pour le logo Play / Pause) : heure de départ + durée du son
static ULONGLONG g_sbT0[SB_MAX_SOUNDS];
// Le logo Play / Pause n'est redessiné que si la fenêtre est au premier plan (pas réduite, pas dans la zone de notification, pas derrière une autre fenêtre)
static bool SbWinFront() { return g_hwnd && IsWindowVisible(g_hwnd) && !IsIconic(g_hwnd) && GetForegroundWindow() == g_hwnd; }
static bool SbIsPlaying(int s)
{
    if (!g_sb || s < 0 || s >= SB_MAX_SOUNDS || !g_sbT0[s]) return false;
    return GetTickCount64() - g_sbT0[s] < (ULONGLONG)g_sb->slot[s].frames * 1000ull / SB_RATE;
}
static bool SbAnyPlaying() { for (int i = 0; i < SB_MAX_SOUNDS; ++i) if (SbIsPlaying(i)) return true; return false; }

static void SbPlay(int s)
{
    if (!g_sb || s < 0 || s >= SB_MAX_SOUNDS || !g_sbe[s].used || g_sb->slot[s].frames < 2) return;
    SbSyncVib();
    g_sbT0[s] = GetTickCount64();
    InterlockedIncrement(&g_sb->slot[s].serial);
    if (g_sbEvt) SetEvent(g_sbEvt);
    if (SbWinFront()) { SetTimer(g_hwnd, 3, 100, nullptr); Redraw(); }   // le timer suit la fin du son pour remettre le logo Play
}

static void SbStop(int s)
{
    if (!g_sb || s < 0 || s >= SB_MAX_SOUNDS) return;
    g_sbT0[s] = 0;
    InterlockedIncrement(&g_sb->slot[s].stop);
    if (SbWinFront()) Redraw();
}

// ---- Sortie audio par défaut (WASAPI partagé, flux 48 kHz float stéréo converti par Windows) ----
struct SbEng { LONG stp[SB_MAX_SOUNDS]; LONG last[SB_MAX_SOUNDS]; LONG pos[SB_MAX_SOUNDS]; bool act[SB_MAX_SOUNDS]; float gain[SB_MAX_SOUNDS]; };
enum { SBS_QUIT = 0, SBS_IDLE = 1, SBS_RETRY = 2 };

static bool SbEngActive(const SbEng& e) { for (int i = 0; i < SB_MAX_SOUNDS; ++i) if (e.act[i]) return true; return false; }

static void SbEngMix(SbEng& e, float* out, UINT32 frames)
{
    ZeroMemory(out, (size_t)frames * 2 * sizeof(float));
    SbSyncVib();
    bool any = false;
    for (int s = 0; s < SB_MAX_SOUNDS; ++s) {
        SbSlot& sl = g_sb->slot[s];
        LONG vol = sl.volume; if (vol < 0) vol = 0; if (vol > 100) vol = 100;
        const float target = (float)vol * 0.013f;   // 100 % = 1,3 x le niveau d'origine
        if (sl.stop != e.stp[s]) { e.stp[s] = sl.stop; e.act[s] = false; }   // arrêt demandé par le bouton Pause
        const LONG ser = sl.serial;
        if (ser != e.last[s]) { e.last[s] = ser; e.pos[s] = 0; e.act[s] = sl.frames > 1; e.gain[s] = target; g_sbVib[s].Reset(); g_sbPit[s].Reset(); }
        if (!e.act[s]) continue;
        LONG n = sl.frames; if (n > SB_MAX_FRAMES) n = SB_MAX_FRAMES;
        if (n < 2) { e.act[s] = false; continue; }
        const int16_t* pcm = g_sb->pcm[s];
        float g = e.gain[s];
        LONG p = e.pos[s];
        const bool vibOn = sl.vib != 0, pitOn = sl.pit != 0;
        const float pSemi = (float)g_sb->pitSemi100 * 0.01f;
        const float vSpeed = g_sb->vibSpeed100 > 0 ? (float)g_sb->vibSpeed100 * 0.01f : SBV_DEFAULT_SPEED;
        const float vDepth = (float)g_sb->vibDepth;
        for (UINT32 i = 0; i < frames; ++i) {
            if (p >= n) { e.act[s] = false; break; }
            g += (target - g) * 0.004f;   // même lissage que dans l'APO : pas de « clic » quand on bouge le curseur
            float v = g_sbPit[s].Process((float)pcm[p++] * (1.0f / 32768.0f), pSemi, (float)SB_RATE, pitOn);
            v = g_sbVib[s].Process(v, vSpeed, vDepth, (float)SB_RATE, vibOn) * g;
            out[2 * i] += v; out[2 * i + 1] += v;
        }
        e.gain[s] = g; e.pos[s] = p;
        any = true;
    }
    if (any) for (size_t k = 0; k < (size_t)frames * 2; ++k) { if (out[k] > 1.0f) out[k] = 1.0f; else if (out[k] < -1.0f) out[k] = -1.0f; }
}

// Ouvre la sortie par défaut, mixe tant qu'un son joue, puis ferme le flux après 15 s sans son.
static int SbStream(SbEng& e)
{
    int result = SBS_RETRY;
    IMMDeviceEnumerator* en = nullptr; IMMDevice* dev = nullptr; IAudioClient* ac = nullptr; IAudioRenderClient* rc = nullptr;
    std::wstring curId;
    bool started = false;
    do {
        if (FAILED(CoCreateInstance(__uuidof(MMDeviceEnumerator), nullptr, CLSCTX_ALL, __uuidof(IMMDeviceEnumerator), (void**)&en)) || !en) break;
        if (FAILED(en->GetDefaultAudioEndpoint(eRender, eConsole, &dev)) || !dev) break;
        LPWSTR id = nullptr;
        if (SUCCEEDED(dev->GetId(&id)) && id) { curId = id; CoTaskMemFree(id); }
        if (FAILED(dev->Activate(__uuidof(IAudioClient), CLSCTX_ALL, nullptr, (void**)&ac)) || !ac) break;
        WAVEFORMATEXTENSIBLE wf = {};
        wf.Format.wFormatTag = WAVE_FORMAT_EXTENSIBLE;
        wf.Format.nChannels = 2;
        wf.Format.nSamplesPerSec = SB_RATE;
        wf.Format.wBitsPerSample = 32;
        wf.Format.nBlockAlign = 8;
        wf.Format.nAvgBytesPerSec = SB_RATE * 8;
        wf.Format.cbSize = 22;
        wf.Samples.wValidBitsPerSample = 32;
        wf.dwChannelMask = 0x3;   // avant gauche + avant droit
        wf.SubFormat = kSbIeeeFloat;
        if (FAILED(ac->Initialize(AUDCLNT_SHAREMODE_SHARED, AUDCLNT_STREAMFLAGS_AUTOCONVERTPCM | AUDCLNT_STREAMFLAGS_SRC_DEFAULT_QUALITY,
                                  1000000, 0, &wf.Format, nullptr))) break;   // tampon de 100 ms
        UINT32 bufFrames = 0;
        if (FAILED(ac->GetBufferSize(&bufFrames)) || bufFrames < 512) break;
        if (FAILED(ac->GetService(__uuidof(IAudioRenderClient), (void**)&rc)) || !rc) break;
        const UINT32 target = std::min<UINT32>(bufFrames, 3072);   // on garde ~64 ms d'avance : réactif et sans coupure
        BYTE* data = nullptr;
        if (FAILED(rc->GetBuffer(target, &data)) || !data) break;
        SbEngMix(e, (float*)data, target);
        rc->ReleaseBuffer(target, 0);
        if (FAILED(ac->Start())) break;
        started = true;
        result = SBS_IDLE;
        ULONGLONG lastActive = GetTickCount64(), lastCheck = lastActive;
        for (;;) {
            if (WaitForSingleObject(g_sbQuit, 5) == WAIT_OBJECT_0) { result = SBS_QUIT; break; }
            UINT32 pad = 0;
            if (FAILED(ac->GetCurrentPadding(&pad))) { result = SBS_RETRY; break; }
            if (pad < target) {
                const UINT32 n = target - pad;
                if (FAILED(rc->GetBuffer(n, &data)) || !data) { result = SBS_RETRY; break; }
                SbEngMix(e, (float*)data, n);
                rc->ReleaseBuffer(n, 0);
            }
            const ULONGLONG now = GetTickCount64();
            if (SbEngActive(e)) lastActive = now;
            else if (now - lastActive > 15000) { result = SBS_IDLE; break; }
            if (now - lastCheck > 500) {   // la sortie par défaut a changé (casque branché...) : on suit
                lastCheck = now;
                IMMDevice* d2 = nullptr;
                if (SUCCEEDED(en->GetDefaultAudioEndpoint(eRender, eConsole, &d2)) && d2) {
                    LPWSTR id2 = nullptr;
                    bool changed = false;
                    if (SUCCEEDED(d2->GetId(&id2)) && id2) { changed = curId != id2; CoTaskMemFree(id2); }
                    d2->Release();
                    if (changed) { result = SBS_RETRY; break; }
                }
            }
        }
    } while (0);
    if (started && ac) ac->Stop();
    if (rc) rc->Release();
    if (ac) ac->Release();
    if (dev) dev->Release();
    if (en) en->Release();
    return result;
}

static DWORD WINAPI SbEngineThread(LPVOID)
{
    CoInitializeEx(nullptr, COINIT_MULTITHREADED);
    SbEng e = {};
    for (int i = 0; i < SB_MAX_SOUNDS; ++i) { e.last[i] = g_sb->slot[i].serial; e.stp[i] = g_sb->slot[i].stop; }
    HANDLE w[2] = { g_sbQuit, g_sbEvt };
    for (;;) {
        if (WaitForMultipleObjects(2, w, FALSE, INFINITE) == WAIT_OBJECT_0) break;
        int fails = 0;
        bool quit = false;
        for (;;) {
            const int r = SbStream(e);
            if (r == SBS_QUIT) { quit = true; break; }
            if (r == SBS_IDLE) break;
            if (++fails > 8) {   // pas de sortie audio utilisable : on abandonne ce son (le micro, lui, l'a quand même reçu)
                for (int i = 0; i < SB_MAX_SOUNDS; ++i) { e.act[i] = false; e.last[i] = g_sb->slot[i].serial; }
                SpectrAPOLog(L"APP", L"Soundboard : sortie audio par défaut indisponible");
                break;
            }
            if (WaitForSingleObject(g_sbQuit, 300) == WAIT_OBJECT_0) { quit = true; break; }
        }
        if (quit) break;
    }
    CoUninitialize();
    return 0;
}

static void SbInit()
{
    ZeroMemory(g_sbe, sizeof(g_sbe));
    StringCchPrintfW(g_sbDir, MAX_PATH, L"%s\\sounds", g_dataDir);
    CreateDirectoryW(g_sbDir, nullptr);
    StringCchPrintfW(g_sbIni, MAX_PATH, L"%s\\soundboard.ini", g_dataDir);
    if (GetFileAttributesW(g_sbIni) == INVALID_FILE_ATTRIBUTES) {   // fichier UTF-16 : les noms de sons avec accents sont conservés
        HANDLE f = CreateFileW(g_sbIni, GENERIC_WRITE, FILE_SHARE_READ, nullptr, CREATE_NEW, FILE_ATTRIBUTE_NORMAL, nullptr);
        if (f != INVALID_HANDLE_VALUE) { const BYTE bom[2] = { 0xFF, 0xFE }; DWORD wr = 0; WriteFile(f, bom, 2, &wr, nullptr); CloseHandle(f); }
    }
    if (!SbOpenShared()) { SpectrAPOLog(L"APP", L"Soundboard : sounds.bin indisponible (erreur %lu)", GetLastError()); return; }
    for (int s = 0; s < SB_MAX_SOUNDS; ++s) InterlockedExchange(&g_sb->slot[s].frames, 0);
    for (int s = 0; s < SB_MAX_SOUNDS; ++s) {
        wchar_t sec[16], name[64] = L"", f[MAX_PATH];
        StringCchPrintfW(sec, 16, L"Sound%d", s);
        GetPrivateProfileStringW(sec, L"Name", L"", name, 64, g_sbIni);
        if (!name[0]) continue;
        SbFilePath(s, f);
        if (GetFileAttributesW(f) == INVALID_FILE_ATTRIBUTES) SbWavPath(s, f);   // son enregistré
        std::vector<int16_t> pcm; int err = SBERR_NONE;
        if (GetFileAttributesW(f) == INVALID_FILE_ATTRIBUTES || !SbDecode(f, pcm, &err)) {
            SpectrAPOLog(L"APP", L"Soundboard : son %d illisible, retiré", s + 1);
            WritePrivateProfileStringW(sec, nullptr, nullptr, g_sbIni);
            continue;
        }
        memcpy(g_sb->pcm[s], pcm.data(), pcm.size() * sizeof(int16_t));
        StringCchCopyW(g_sbe[s].name, 64, name);
        g_sbe[s].used = true;
        const int vol = (int)GetPrivateProfileIntW(sec, L"Volume", 100, g_sbIni);
        InterlockedExchange(&g_sb->slot[s].volume, std::max(0, std::min(100, vol)));
        InterlockedExchange(&g_sb->slot[s].vib, GetPrivateProfileIntW(sec, L"Vibrato", 0, g_sbIni) ? 1 : 0);
        InterlockedExchange(&g_sb->slot[s].pit, GetPrivateProfileIntW(sec, L"Pitch", 0, g_sbIni) ? 1 : 0);
        InterlockedExchange(&g_sb->slot[s].frames, (LONG)pcm.size());
    }
    SbSyncVib();
    g_sbEvt = CreateEventW(nullptr, FALSE, FALSE, nullptr);
    g_sbQuit = CreateEventW(nullptr, TRUE, FALSE, nullptr);
    if (g_sbEvt && g_sbQuit) g_sbThread = CreateThread(nullptr, 0, SbEngineThread, nullptr, 0, nullptr);
}

static void SbShutdown()
{
    if (g_sbThread) {
        SetEvent(g_sbQuit);
        WaitForSingleObject(g_sbThread, 3000);
        CloseHandle(g_sbThread); g_sbThread = nullptr;
    }
    if (g_sbEvt) { CloseHandle(g_sbEvt); g_sbEvt = nullptr; }
    if (g_sbQuit) { CloseHandle(g_sbQuit); g_sbQuit = nullptr; }
    if (g_sb) { UnmapViewOfFile(g_sb); g_sb = nullptr; }
    if (g_sbMap) { CloseHandle(g_sbMap); g_sbMap = nullptr; }
    if (g_sbFile != INVALID_HANDLE_VALUE) { CloseHandle(g_sbFile); g_sbFile = INVALID_HANDLE_VALUE; }
    if (g_mfStarted) { MFShutdown(); g_mfStarted = false; }
}

// ---------------------------------------------------------------------------
// Interface moderne (dessinée avec GDI+, coordonnées logiques 620 x 620 mises à l'échelle du DPI)
// ---------------------------------------------------------------------------
using namespace Gdiplus;

static const int kMixShift = 0;   // (plus de bouton « Mixeur » sous « Micro » : les onglets sont à gauche)
static const int kSideW = 220;      // largeur de la barre d'onglets à gauche (coordonnées logiques) : le contenu est décalé vers la droite        // hauteur ajoutée en haut de la vue d'ensemble pour le bouton « Mixeur » (sous « Micro »)
static const int kBaseH = 786;          // hauteur du contenu sans la soundboard (vue « paramètres », panneau d'ordre)
static const int kClientW = 1176, kClientH = 1016 + kMixShift;   // + la carte Soundboard sous les plugins ajoutés
static const int kShiftY = 72;          // hauteur de l'en-tête : le contenu est décalé vers le bas, l'en-tête a des coordonnées y négatives      // 2 colonnes « Traitement de la voix » + 1 colonne « Effets » à droite
static const int kClientWEq = kClientW;      // le panneau de l'égaliseur est maintenant la vue « paramètres » de sa carte : plus d'élargissement           // largeur du contenu quand l'égaliseur est ouvert (panneau à droite)
static const int kEqOx = 0, kEqT = 3;       // panneau de l'égaliseur : à gauche, sous le bloc micro                 // décalage horizontal du panneau de l'égaliseur et position de son haut
static ULONG_PTR g_gdipToken;

// Positions des éléments : recalculées par Layout() à chaque changement de taille de fenêtre.
// Les éléments gardent TOUJOURS leur taille ; quand la fenêtre grandit, l'espace en plus s'ajoute ENTRE les éléments.
static RECT kRcMic, kRcRefresh, kRcInstall, kRcUninst, kRcGainTog,
            kRcList, kRcAdd, kRcOpen, kRcToggle, kRcRemove, kRcStatus,
            kRcEqTog, kRcEqInfo, kRcAuto, kRcEqReset, kRcEqForget, kRcEqVox, kRcEqProf, kRcEqStr, kRcGraph, kRcSliders,
            kRcPreset, kRcPresetSave, kRcPresetDel, kRcEqCurve, kRcRevTog, kRcRevHk, kRcDelTog, kRcDelHk, kRcPitTog, kRcPitLoHk, kRcPitHiHk, kRcDesTog, kRcCompTog, kRcNgTog, kRcNsTog, kRcListen;
static RECT kRcEqPanel;                                   // grande carte du panneau de l'égaliseur (vue « paramètres »)
static int  kEqHdrY, kEqDivY1, kEqDivY2, kEqRow2Y, kEqBarY, kEqVDiv1 = -1, kEqVDiv2 = -1;   // repères de mise en page du panneau
static RECT kRcOrdBtn;                                    // bouton « Ordre d'application »
static bool  g_ordOpen = false;                           // panneau « Ordre d'application » déplié
static int   g_ordFrom = -1, g_ordTo = -1;                // glisser-déposer : position d'origine / position visée (-1 = pas de glissement)
static float g_ordY = 0.0f;                               // ordonnée (logique) de la souris pendant le glissement
static const wchar_t* AppVersionW()          // version de ce programme (donnée par CMake : SPECTRAPO_VERSION), constante : sûre entre les threads
{
    return L"" SPECTRAPO_VERSION;
}

static RECT kRcLang;                                      // onglet de langue (en haut à droite, dans l'en-tête)
static RECT kRcBack, kRcDTog, kRcDOrd, kRcDHk0, kRcDHk1, kRcDDef;   // vue « paramètres » : retour, Activer/Désactiver, ordre, raccourcis, valeurs par défaut
static RECT kRcPar[8];                                    // cartes des curseurs de la vue « paramètres »
static int  g_detail = -1;                                // carte ouverte (0..10), -1 = vue d'ensemble
static bool g_micOpen = false;                            // panneau « Micro » déplié (sélection, actualiser, installer, désinstaller, s'écouter)
static RECT kRcMicBtn, kRcMicPanel;                       // bouton « Micro » (sous le titre) et panneau qu'il déplie
enum { TAB_MIC = 0, TAB_MIX = 1, TAB_FX = 2, TAB_SB = 3 };   // onglets de la barre de gauche
static int  g_tab = TAB_MIC;                              // onglet affiché
static RECT kRcTab[4], kRcSide;                           // onglets et panneau de la barre de gauche (x négatifs : à gauche du contenu)
static RECT kRcMixBtn;                                    // bouton « Mixeur » (juste sous « Micro »)
static int  g_dragSl = -1;                                // curseur de paramètre en cours de glissement
static RECT kRcVibTog, kRcVibHk;                                  // bouton Actif / Inactif du vibrato
static RECT kRcMegTog, kRcMegHk;                          // bouton Actif / Inactif et raccourci du mégaphone
static RECT kRcOrd[11];                                    // numéros d'ordre (bas gauche de chaque carte) : 0 Gain, 1 Égaliseur, 2 Reverb, 3 Delay, 4 Pitch, 5 De-esser, 6 Compresseur, 7 Noise Gate, 8 Suppression du bruit
// Plugins intégrés en 2 parties : « Traitement de la voix » (Gain, Égaliseur, Compresseur, De-esser, Suppression du bruit, Noise Gate)
// et « Effets » (Pitch, Delay, Reverb). Origine (x, y) de chaque bloc.
static float kSecX[11], kSecY[11];                         // 0 Gain, 1 Égaliseur, 2 Reverb, 3 Delay, 4 Pitch, 5 De-esser, 6 Compresseur
static RECT  kRcCard[11];                                 // une carte (fenêtre) par plugin intégré
static int  kGainCx, kGainCy, kEqCx, kEqCy, kRevCx, kRevCy, kDelCx, kDelCy, kPitCx, kPitCy, kDesCx, kDesCy, kCompCx, kCompCy, kNgCx, kNgCy, kNsCx, kNsCy, kMegCx, kMegCy, kVibCx, kVibCy;
static const int kGainR = 34, kEqR = 34, kRevR = 34, kDelR = 34, kPitR = 34, kDesR = 34, kCompR = 34, kNgR = 34, kNsR = 34, kMegR = 34, kVibR = 34;                 // boutons ronds (étaient 50)
static const int kRowH = 32, kRows = 5;
static int   kSlTop, kSlBot;                             // course des curseurs (+12 dB en haut, -12 dB en bas)
static float kSlX0, kSlPitch;

static bool PtIn(const RECT& r, int x, int y) { return x >= r.left && x < r.right && y >= r.top && y < r.bottom; }
static RectF RF(const RECT& r) { return RectF((REAL)r.left, (REAL)r.top, (REAL)(r.right - r.left), (REAL)(r.bottom - r.top)); }

static void ToLogical(int px, int py, int* x, int* y);
// ---- Soundboard : carte sous les plugins ajoutés, 15 cases maximum (une par ligne) ----
static RECT kRcSbRec;                                      // bouton « Enregistrer » sous la carte Soundboard
static RECT kRcSb;                                         // carte Soundboard (placée par Layout)
static int  g_dragSb = -1;                                 // curseur de volume en cours de glissement (case)
static const int kSbRowH = 44, kSbCellW = 1104, kSbCellH = 44, kSbHdrH = 64;   // kSbHdrH : en-tête de la carte (logo + titre + « Importer un son »)
// Seules les cases utiles sont affichées, une par ligne (les sons importés). L'import se fait avec le bouton « Importer un son » de l'en-tête.
// Renvoie la ligne d'affichage de la case s, ou -1 si elle est masquée (case vide).
static int SbVisPos(int s)
{
    int pos = 0;
    for (int i = 0; i < SB_MAX_SOUNDS; ++i) {
        if (g_sbe[i].used) { if (i == s) return pos; ++pos; }
    }
    return -1;
}
static int SbVisCount()
{
    int n = 0;
    for (int i = 0; i < SB_MAX_SOUNDS; ++i) if (g_sbe[i].used) ++n;
    return n;
}
static int SbFreeSlot()   // première case libre (pour « Importer un son »), -1 s'il n'en reste plus
{
    for (int i = 0; i < SB_MAX_SOUNDS; ++i) if (!g_sbe[i].used) return i;
    return -1;
}
static int SbCardH() { return kSbHdrH + 8 + std::max(SbVisCount(), 1) * kSbRowH + 12; }   // la carte Soundboard s'adapte au nombre de sons
static RECT SbCell(int s)
{
    int p = SbVisPos(s); if (p < 0) p = 0;
    RECT r;
    r.left = kRcSb.left + 12; r.top = kRcSb.top + kSbHdrH + 4 + p * kSbRowH;
    r.right = r.left + kSbCellW; r.bottom = r.top + kSbCellH;
    return r;
}
static RECT SbImportR() { RECT r = { kRcSb.right - 20 - 176, kRcSb.top + 14, kRcSb.right - 20, kRcSb.top + 50 }; return r; }   // bouton « Importer un son » (en-tête, à droite)
static RECT SbPlayR(const RECT& c)   { RECT r = { c.left + 8,   c.top + 6, c.left + 40,  c.top + 38 }; return r; }
static RECT SbSliderR(const RECT& c) { RECT r = { c.left + 430, c.top,     c.left + 766, c.bottom };   return r; }   // zone de clic du curseur
static RECT SbHkR(const RECT& c)     { RECT r = { c.right - 144, c.top + 8, c.right - 56, c.top + 36 }; return r; }
static RECT SbPitR(const RECT& c)    { RECT r = { c.right - 224, c.top + 8, c.right - 192, c.top + 36 }; return r; }   // bouton Pitch (à gauche du Vibrato)
static RECT SbVibR(const RECT& c)    { RECT r = { c.right - 184, c.top + 8, c.right - 152, c.top + 36 }; return r; }   // bouton Vibrato (à gauche du raccourci)
static RECT SbDelR(const RECT& c)    { RECT r = { c.right - 48, c.top + 8, c.right - 6, c.top + 36 }; return r; }
static const int kSbTrackX0 = 440, kSbTrackW = 320;        // course du curseur, relative à la case
static const int B_SBREC = B_SB + 8 * SB_MAX_SOUNDS;     // bouton « Enregistrer » (hors des cases)
static int SbHit(int x, int y)
{
    if (PtIn(kRcSbRec, x, y)) return B_SBREC;
    { const int fs = SbFreeSlot(); if (fs >= 0 && PtIn(SbImportR(), x, y)) return B_SB + fs * 8 + 4; }   // « Importer un son »
    for (int s = 0; s < SB_MAX_SOUNDS; ++s) {
        if (SbVisPos(s) < 0) continue;
        const RECT c = SbCell(s);
        if (!PtIn(c, x, y)) continue;
        const int base = B_SB + s * 8;
        if (!g_sbe[s].used) return base + 4;               // case vide : importer
        if (PtIn(SbDelR(c), x, y))    return base + 3;
        if (PtIn(SbHkR(c), x, y))     return base + 2;
        if (PtIn(SbVibR(c), x, y))    return base + 5;
        if (PtIn(SbPitR(c), x, y))    return base + 6;
        if (PtIn(SbSliderR(c), x, y)) return base + 1;
        if (PtIn(SbPlayR(c), x, y))   return base + 0;     // seul le bouton Play lance le son (pas le titre)
        return 0;
    }
    return 0;
}
static void SbVolFromPx(int s, int px)
{
    int lx, ly; ToLogical(px, 0, &lx, &ly);
    const RECT c = SbCell(s);
    const float t = ((float)lx - (float)(c.left + kSbTrackX0)) / (float)kSbTrackW;
    SbSetVolume(s, (int)lroundf(t * 100.0f));
    Redraw();
}

static const RECT* BtnRect(int id)
{
    switch (id) {
    case B_MIC: return &kRcMic;         case B_REFRESH: return &kRcRefresh;
    case B_INSTALL: return &kRcInstall; case B_UNINSTALL: return &kRcUninst;
    case B_GAINTOG: return &kRcGainTog;
    case B_ADD: return &kRcAdd;         case B_OPEN: return &kRcOpen;
    case B_TOGGLE: return &kRcToggle;   case B_REMOVE: return &kRcRemove;
    case B_EQTOG: return &kRcEqTog;
    case B_REVTOG: return &kRcRevTog;
    case B_REVHK: return &kRcRevHk;
    case B_DELTOG: return &kRcDelTog;
    case B_DELHK: return &kRcDelHk;
    case B_PITTOG: return &kRcPitTog;
    case B_DESTOG: return &kRcDesTog;
    case B_COMPTOG: return &kRcCompTog;
    case B_NGTOG: return &kRcNgTog;
    case B_NSTOG: return &kRcNsTog;
    case B_LISTEN: return &kRcListen;
    case B_PITLOHK: return &kRcPitLoHk;
    case B_PITHIHK: return &kRcPitHiHk;
    case B_AUTOEQ: return &kRcAuto;
    case B_EQRESET: return &kRcEqReset;
    case B_EQFORGET: return &kRcEqForget;
    case B_EQVOX: return &kRcEqVox;
    case B_EQPROF: return &kRcEqProf;
    case B_EQSTR: return &kRcEqStr;
    case B_PRESET: return &kRcPreset;
    case B_PRESETSAVE: return &kRcPresetSave;
    case B_PRESETDEL: return &kRcPresetDel;
    case B_EQCURVE: return &kRcEqCurve;
    case B_ORD0: case B_ORD1: case B_ORD2: case B_ORD3: case B_ORD4: case B_ORD5: case B_ORD6: case B_ORD7: case B_ORD8: case B_ORD9: case B_ORD10: return &kRcOrd[id - B_ORD0];
    case B_MEGATOG: return &kRcMegTog;
    case B_VIBTOG: return &kRcVibTog;
    case B_VIBHK: return &kRcVibHk;
    case B_MEGAHK: return &kRcMegHk;
    case B_ORDBTN: return &kRcOrdBtn;
    case B_LANG: return &kRcLang;
    case B_MICBTN: return &kRcMicBtn;
    case B_TAB0: case B_TAB1: case B_TAB2: case B_TAB3: return &kRcTab[id - B_TAB0];
    case B_BACK: return &kRcBack;       case B_DTOG: return &kRcDTog;
    case B_DORD: return &kRcDOrd;       case B_DDEF: return &kRcDDef;
    case B_DHK0: return &kRcDHk0;       case B_DHK1: return &kRcDHk1;
    }
    return nullptr;
}

static bool HasSel() { return g_sel >= 0 && g_sel < (int)g_manual.size(); }

static bool IsEnabled(int id)
{
    switch (id) {
    case B_MICPANEL: case B_MICOUT: case B_ORDPANEL: case B_ORDOUT: case B_MIXPANEL: case B_MIXOUT: return false;
    case B_INSTALL:   return g_micSel >= 0 && !g_installed;
    case B_UNINSTALL: return g_micSel >= 0 && g_installed;
    case B_GAIN:      return g_gainSlot >= 0 && g_gainSlot < (int)g_loaded.size();
    case B_GAINTOG:   return g_gainSlot >= 0;
    case B_REVHK:     return g_revSlot >= 0;
    case B_DEL:       return g_delSlot >= 0 && g_delSlot < (int)g_loaded.size();
    case B_DELTOG:    return g_delSlot >= 0;
    case B_DELHK:     return g_delSlot >= 0;
    case B_PIT:       return g_pitSlot >= 0 && g_pitSlot < (int)g_loaded.size();
    case B_PITTOG: case B_PITLOHK: case B_PITHIHK: return g_pitSlot >= 0;
    case B_DES:       return g_desSlot >= 0 && g_desSlot < (int)g_loaded.size();
    case B_DESTOG:    return g_desSlot >= 0;
    case B_COMP:      return g_compSlot >= 0 && g_compSlot < (int)g_loaded.size();
    case B_COMPTOG:   return g_compSlot >= 0;
    case B_NG:        return g_ngSlot >= 0 && g_ngSlot < (int)g_loaded.size();
    case B_NGTOG:     return g_ngSlot >= 0;
    case B_NS:        return g_nsSlot >= 0 && g_nsSlot < (int)g_loaded.size();
    case B_NSTOG:     return g_nsSlot >= 0;
    case B_LISTEN:    return g_micSel >= 0 && g_micSel < (int)g_devGuids.size();
    case B_EQ: case B_EQTOG: return g_eqSlot >= 0;
    case B_REV:       return g_revSlot >= 0 && g_revSlot < (int)g_loaded.size();
    case B_REVTOG:    return g_revSlot >= 0;
    case B_AUTOEQ: case B_EQRESET: return g_eqOpen && g_eqSlot >= 0;
    case B_EQVOX: case B_EQPROF: case B_EQSTR: case B_PRESET: case B_EQCURVE: return g_eqOpen;
    case B_PRESETSAVE: return g_eqOpen && g_eqSlot >= 0;
    case B_PRESETDEL:  return g_eqOpen && !g_presetCur.empty();
    case B_EQFORGET:  return g_eqOpen && g_sp != nullptr;
    case B_OPEN: case B_TOGGLE: case B_REMOVE: return HasSel();
    case B_ORD0: case B_ORD1: case B_ORD2: case B_ORD3: case B_ORD4: case B_ORD5: case B_ORD6: case B_ORD7: case B_ORD8: case B_ORD9: case B_ORD10: return *BuiltinSlotVar(id - B_ORD0) >= 0;
    case B_MEG:       return g_megSlot >= 0 && g_megSlot < (int)g_loaded.size();
    case B_MEGATOG: case B_MEGAHK: return g_megSlot >= 0;
    case B_VIB:       return g_vibSlot >= 0 && g_vibSlot < (int)g_loaded.size();
    case B_VIBTOG: case B_VIBHK: return g_vibSlot >= 0;
    case B_ORDBTN:  return g_sh && g_sh->slotCount >= 2;
    }
    return true;
}

// ---------------------------------------------------------------------------
// Vue « paramètres » d'un plugin : les réglages de base sont des curseurs intégrés à la fenêtre (mêmes valeurs que dans l'APO : params[] du slot)
// ---------------------------------------------------------------------------
enum { F_PCT, F_MS, F_DB, F_DBS1, F_RATIO, F_MS1, F_NEGDB, F_KHZ, F_HZ, F_HZ1, F_PLUSDB1, F_VAD, F_STLOW, F_STHIGH };
struct ParDesc { int idx; const wchar_t* label; float mn, mx, step, def; int fmt; };
static const ParDesc kParGain[] = { { 0, L"Gain", -20.0f, 20.0f, 0.5f, 0.0f, F_DBS1 } };
static const ParDesc kParRev[]  = { { 0, L"Mix", 0, 100, 1, 35, F_PCT }, { 1, L"Taille", 0, 100, 1, 50, F_PCT }, { 2, L"Amortissement", 0, 100, 1, 10, F_PCT }, { 3, L"Pré-délai", 0, 100, 1, 0, F_MS } };
static const ParDesc kParDel[]  = { { 0, L"Mix", 0, 100, 1, 25, F_PCT }, { 1, L"Temps", 20, 1000, 1, 230, F_MS }, { 2, L"Répétitions", 0, 90, 1, 35, F_PCT }, { 3, L"Amortissement", 0, 100, 1, 40, F_PCT } };
static const ParDesc kParPit[]  = { { 0, L"Voix grave", 0, 100, 1, 50, F_STLOW }, { 1, L"Voix aiguë", 0, 100, 1, 50, F_STHIGH } };
static const ParDesc kParDes[]  = { { 0, L"Seuil", -70, -10, 1, -40, F_DB }, { 1, L"Fréquence de coupure", 4000, 10000, 100, 5300, F_KHZ }, { 2, L"Réduction max", 0, 12, 1, 12, F_DB } };   // 100 % du curseur = 12 dB
static const ParDesc kParComp[] = { { 0, L"Seuil", COMP_THR_MIN, COMP_THR_MAX, 1, COMP_DEF_THR, F_DB }, { 1, L"Ratio", COMP_RATIO_MIN, COMP_RATIO_MAX, 0.5f, COMP_DEF_RATIO, F_RATIO },
                                    { 2, L"Attaque", COMP_ATT_MIN, COMP_ATT_MAX, 1, COMP_DEF_ATT, F_MS }, { 3, L"Relâchement", COMP_REL_MIN, COMP_REL_MAX, 5, COMP_DEF_REL, F_MS },
                                    { 4, L"Gain de sortie", COMP_MK_MIN, COMP_MK_MAX, 0.5f, COMP_DEF_MK, F_PLUSDB1 } };
static const ParDesc kParNg[]   = { { 0, L"Seuil", NG_THR_MIN, NG_THR_MAX, 1, NG_DEF_THR, F_DB }, { 1, L"Attaque", NG_ATT_MIN, NG_ATT_MAX, 0.5f, NG_DEF_ATT, F_MS1 },
                                    { 2, L"Maintien", NG_HOLD_MIN, NG_HOLD_MAX, 5, NG_DEF_HOLD, F_MS }, { 3, L"Relâchement", NG_REL_MIN, NG_REL_MAX, 5, NG_DEF_REL, F_MS },
                                    { 4, L"Réduction", NG_RED_MIN, NG_RED_MAX, 1, NG_DEF_RED, F_NEGDB } };
static const ParDesc kParNs[]   = { { 0, L"Sensibilité", NS_VAD_MIN, NS_VAD_MAX, 5, NS_VAD_DEF, F_VAD }, { 1, L"Maintien", NS_GRACE_MIN, NS_GRACE_MAX, 10, NS_GRACE_DEF, F_MS },
                                    { 2, L"Anticipation vocale", NS_RETRO_MIN, NS_RETRO_MAX, 10, NS_RETRO_DEF, F_MS } };
static const ParDesc kParMeg[]  = { { 0, L"Mix", 0, 100, 1, 100, F_PCT }, { 1, L"Distorsion", 0, 100, 1, 80, F_PCT }, { 2, L"Coupe-graves", 200, 1200, 25, 500, F_HZ }, { 3, L"Coupe-aigus", 1500, 6000, 50, 3500, F_HZ } };
static const ParDesc kParVib[]  = { { 0, L"Vitesse", 0.5f, 15, 0.1f, 3.5f, F_HZ1 }, { 1, L"Puissance du formant", 0, 100, 1, 100, F_PCT } };

// Cartes, dans l'ordre : 0 Gain, 1 Égaliseur, 2 Reverb, 3 Delay, 4 Pitch, 5 De-esser, 6 Compresseur, 7 Noise Gate, 8 Suppression du bruit, 9 Mégaphone, 10 Vibrato
static const ParDesc* DetailPars(int k, int* n)
{
    #define SPA_PARS(arr) { *n = (int)(sizeof(arr) / sizeof(arr[0])); return arr; }
    switch (k) {
    case 0: SPA_PARS(kParGain) case 2: SPA_PARS(kParRev) case 3: SPA_PARS(kParDel) case 4: SPA_PARS(kParPit) case 5: SPA_PARS(kParDes)
    case 6: SPA_PARS(kParComp) case 7: SPA_PARS(kParNg) case 8: SPA_PARS(kParNs) case 9: SPA_PARS(kParMeg) case 10: SPA_PARS(kParVib)
    }
    #undef SPA_PARS
    *n = 0; return nullptr;   // l'égaliseur a son propre panneau
}
static const int kCardId[11] = { B_GAIN, B_EQ, B_REV, B_DEL, B_PIT, B_DES, B_COMP, B_NG, B_NS, B_MEG, B_VIB };
static const wchar_t* const kCardTitle[11] = { L"Gain", L"Égaliseur", L"Reverb", L"Delay", L"Pitch", L"De-esser", L"Compresseur", L"Noise Gate", L"Suppression du bruit", L"Mégaphone", L"Vibrato" };
static const wchar_t* const kNotFound[11] = { L"gain.dll introuvable", L"equalizer.dll introuvable", L"reverb.dll introuvable", L"delay.dll introuvable", L"pitch.dll introuvable",
                                              L"deesser.dll introuvable", L"compressor.dll introuvable", L"noisegate.dll introuvable", L"noisesuppression.dll introuvable",
                                              L"megaphone.dll introuvable", L"vibrato.dll introuvable" };
// Raccourci clavier(s) de la carte : n = 0 ou 1 ; renvoie l'indice HK_* ou -1
static int DetailHk(int k, int n)
{
    switch (k) {
    case 2: return n == 0 ? HK_REV : -1;
    case 3: return n == 0 ? HK_DEL : -1;
    case 4: return n == 0 ? HK_PITL : n == 1 ? HK_PITH : -1;
    case 9: return n == 0 ? HK_MEG : -1;
    case 10: return n == 0 ? HK_VIB : -1;
    }
    return -1;
}
static int DetailHkCount(int k) { return (DetailHk(k, 0) >= 0 ? 1 : 0) + (DetailHk(k, 1) >= 0 ? 1 : 0); }

// Valeur affichée en deux morceaux : le nombre (gros) et l'unité (petite)
static void FmtParts(int fmt, float v, wchar_t* num, wchar_t* unit)
{
    unit[0] = 0;
    const int iv = (int)lroundf(v);
    switch (fmt) {
    case F_PCT:     StringCchPrintfW(num, 32, L"%d", iv);       StringCchCopyW(unit, 24, L"%"); break;
    case F_MS:      StringCchPrintfW(num, 32, L"%d", iv);       StringCchCopyW(unit, 24, L"ms"); break;
    case F_DB:      StringCchPrintfW(num, 32, L"%d", iv);       StringCchCopyW(unit, 24, L"dB"); break;
    case F_DBS1:    StringCchPrintfW(num, 32, L"%+.1f", v);     StringCchCopyW(unit, 24, L"dB"); break;
    case F_PLUSDB1: StringCchPrintfW(num, 32, L"+%.1f", v);     StringCchCopyW(unit, 24, L"dB"); break;
    case F_RATIO:   StringCchPrintfW(num, 32, L"%.1f", v);      StringCchCopyW(unit, 24, L": 1"); break;
    case F_MS1:     StringCchPrintfW(num, 32, L"%.1f", v);      StringCchCopyW(unit, 24, L"ms"); break;
    case F_NEGDB:   StringCchPrintfW(num, 32, L"-%d", iv);      StringCchCopyW(unit, 24, L"dB"); break;
    case F_KHZ:     StringCchPrintfW(num, 32, L"%.1f", v / 1000.0f); StringCchCopyW(unit, 24, L"kHz"); break;
    case F_HZ:      StringCchPrintfW(num, 32, L"%d", iv);       StringCchCopyW(unit, 24, L"Hz"); break;
    case F_HZ1:     StringCchPrintfW(num, 32, L"%.1f", v);      StringCchCopyW(unit, 24, L"Hz"); break;
    case F_VAD:
        StringCchPrintfW(num, 32, L"%d", iv); StringCchCopyW(unit, 24, L"%");   // 0 % = aucune coupure (RNNoise nettoie seulement)
        break;
    case F_STLOW:   // Voix grave : 100 = normale, 0 = −12 demi-tons
        if (v >= 100.0f) StringCchCopyW(num, 32, TR(L"Normale"));
        else { StringCchPrintfW(num, 32, L"-%.1f", 12.0f * (1.0f - v / 100.0f)); StringCchCopyW(unit, 24, TR(L"demi-tons")); }
        break;
    case F_STHIGH:  // Voix aiguë : 0 = normale, 100 = +12 demi-tons
        if (v <= 0.0f) StringCchCopyW(num, 32, TR(L"Normale"));
        else { StringCchPrintfW(num, 32, L"+%.1f", 12.0f * v / 100.0f); StringCchCopyW(unit, 24, TR(L"demi-tons")); }
        break;
    default: num[0] = 0; break;
    }
}

static int CurBodyH() { return std::max(kBaseH, 78 + SbCardH() + 8 + 32 + 24); }   // hauteur du contenu : s'adapte au nombre de sons de la soundboard
static int CurClientH() { return CurBodyH() + kShiftY; }
static int CurClientW() { return kClientW + kSideW; }

// Calcule la position de tous les éléments. lw / lh = taille de la zone cliente en unités logiques.
// Les éléments ne grossissent jamais : seul le graphique de l'égaliseur (et la liste des plugins ajoutés) prend l'espace en plus.
static void Layout(float lw, float lh)
{
    // Les boutons et les curseurs gardent leur taille et leur place ;
    // quand la fenêtre grandit, seul le graphique de l'égaliseur prend l'espace en plus (largeur et hauteur),
    // et les curseurs restent collés sous lui.
    auto P = [](RECT& o, int l, int t, int r, int b) { o.left = l; o.top = t; o.right = r; o.bottom = b; };
    // bloc 0 : bouton « Micro » (sous le titre) + panneau déplié par-dessus le contenu
    P(kRcSide, -kSideW + 12, -kShiftY + 8, -12, CurBodyH() - 12);   // barre d'onglets (à gauche du contenu)
    for (int t = 0; t < 4; ++t) P(kRcTab[t], kRcSide.left + 10, kRcSide.top + 96 + t * 54, kRcSide.right - 10, kRcSide.top + 96 + t * 54 + 46);
    P(kRcMicBtn,   24, 10, 576, 46);   // choix du micro (onglet « Micro »)
    P(kRcMixBtn,   24, 52, 194, 88);   // bouton « Mixeur » : juste sous « Micro », même taille
    const int mS = kMixShift;           // les panneaux déroulants s'ouvrent sous le bouton « Mixeur »
    P(kRcMicPanel, 24, 52 + mS, 788, 214 + mS);
    P(kRcMic,      40, 64 + mS, 648, 106 + mS);
    P(kRcRefresh, 660, 64 + mS, 772, 106 + mS);
    // bouton de langue : tout en haut à droite du contenu (à droite du panneau de l'égaliseur quand il est ouvert)
    // en-tête (coordonnées y négatives, au-dessus du contenu) : onglet orange de la langue en haut à droite, bouton retour à gauche
    P(kRcLang, kRcSide.left + 10, kRcSide.bottom - 26 - 58, kRcSide.right - 10, kRcSide.bottom - 26);   // en bas de la barre d'onglets
    P(kRcBack, 24, -64, 134, -20);
    // bloc 1 : installer / désinstaller
    P(kRcInstall, 40, 118 + mS, 400, 160 + mS);
    P(kRcUninst,  412, 118 + mS, 772, 160 + mS);
    // ligne « S'écouter »
    P(kRcListen,  40, 170 + mS, 400, 202 + mS);
    // bloc 2 : plugins intégrés en 2 parties
    //   « Traitement de la voix » : 2 colonnes, dans l'ordre de lecture : Gain, Égaliseur / Compresseur, De-esser / Suppression du bruit, Noise Gate
    //   « Effets » : une colonne à droite (la fenêtre s'agrandit vers la droite) : Pitch, Delay, Reverb
    const int kTop = 78 + (g_detail < 0 ? kMixShift : 0);   // vue d'ensemble : les cartes sont sous les boutons « Micro » et « Mixeur »
    const int kGap = 16, kHv = 118, kHp = 118;   // kHp : la carte du Pitch a 3 boutons, elle est plus haute
    const int cAl = 24, cAr = 384, cBl = 408, cBr = 768, cCl = 792, cCr = 1152;   // 3 colonnes de 360 px, toutes séparées par le même espace (24 px)
    const int cs = (g_detail < 0 && (g_tab == TAB_MIC || g_tab == TAB_FX)) ? 30 : 0;   // cartes des plugins intégrés : plus bas, pour laisser la place au bouton « Ordre d'application » sous le trait du titre
    const int v0 = kTop + cs, v1 = v0 + kHv + kGap, v2 = v1 + kHv + kGap;
    for (int k = 0; k < 11; ++k) P(kRcCard[k], 0, 0, 0, 0);   // seules les cartes de l'onglet affiché ont une place
    if (g_tab == TAB_MIC) {   // onglet « Micro » : 3 colonnes x 2 lignes
        const int mAl = 24, mAr = 576, mBl = 600, mBr = 1152;   // 2 colonnes x 3 lignes
        P(kRcCard[0], mAl, v0, mAr, v0 + kHv);   // Gain
        P(kRcCard[1], mBl, v0, mBr, v0 + kHv);   // Égaliseur
        P(kRcCard[5], mAl, v1, mAr, v1 + kHv);   // De-esser
        P(kRcCard[8], mBl, v1, mBr, v1 + kHv);   // Suppression du bruit (RNNoise)
        P(kRcCard[6], mAl, v2, mAr, v2 + kHv);   // Compresseur
        P(kRcCard[7], mBl, v2, mBr, v2 + kHv);   // Noise Gate
    } else if (g_tab == TAB_FX) {   // onglet « Effets »
        const int mAl = 24, mAr = 576, mBl = 600, mBr = 1152;   // mêmes cartes que dans l'onglet « Micro » : 2 colonnes
        P(kRcCard[4],  mAl, v0, mAr, v0 + kHv);  // Pitch
        P(kRcCard[3],  mBl, v0, mBr, v0 + kHv);  // Delay
        P(kRcCard[2],  mAl, v1, mAr, v1 + kHv);  // Reverb
        P(kRcCard[9],  mBl, v1, mBr, v1 + kHv);  // Mégaphone
        P(kRcCard[10], mAl, v2, mAr, v2 + kHv);  // Vibrato
    }
    for (int k = 0; k < 11; ++k) { kSecX[k] = (float)kRcCard[k].left; kSecY[k] = (float)(kRcCard[k].top + 7); }
    {
        const int gx0 = (int)kSecX[0], gy0 = (int)kSecY[0];
        kGainCx = gx0 + 52; kGainCy = gy0 + 46;
        kRcGainTog = { kRcCard[0].right - 108, gy0 + 32, kRcCard[0].right - 42, gy0 + 60 };
        const int ex0 = (int)kSecX[1], ey0 = (int)kSecY[1];
        kEqCx = ex0 + 52; kEqCy = ey0 + 46;
        kRcEqTog = { kRcCard[1].right - 108, ey0 + 32, kRcCard[1].right - 42, ey0 + 60 };
        const int rx0 = (int)kSecX[2], ry0 = (int)kSecY[2];
        kRevCx = rx0 + 52; kRevCy = ry0 + 46;
        kRcRevTog = { kRcCard[2].right - 108, ry0 + 32, kRcCard[2].right - 42, ry0 + 60 };
        kRcRevHk  = { rx0 + 272, ry0 + 32, rx0 + 348, ry0 + 60 };
        const int dx0 = (int)kSecX[3], dy0 = (int)kSecY[3];
        kDelCx = dx0 + 52; kDelCy = dy0 + 46;
        kRcDelTog = { kRcCard[3].right - 108, dy0 + 32, kRcCard[3].right - 42, dy0 + 60 };
        kRcDelHk  = { dx0 + 272, dy0 + 32, dx0 + 348, dy0 + 60 };
        const int tx0 = (int)kSecX[4], ty0 = (int)kSecY[4];
        kPitCx = tx0 + 52; kPitCy = ty0 + 46;
        kRcPitTog  = { kRcCard[4].right - 108, ty0 + 32, kRcCard[4].right - 42, ty0 + 60 };
        kRcPitLoHk = { tx0 + 152, ty0 + 74, tx0 + 228, ty0 + 100 };
        kRcPitHiHk = { tx0 + 152, ty0 + 104, tx0 + 228, ty0 + 130 };
        const int mx0 = (int)kSecX[9], my0 = (int)kSecY[9];
        kMegCx = mx0 + 52; kMegCy = my0 + 46;
        kRcMegTog = { kRcCard[9].right - 108, my0 + 32, kRcCard[9].right - 42, my0 + 60 };
        kRcMegHk  = { mx0 + 272, my0 + 32, mx0 + 348, my0 + 60 };
        const int vx0 = (int)kSecX[10], vy0 = (int)kSecY[10];
        kVibCx = vx0 + 52; kVibCy = vy0 + 46;
        kRcVibTog = { kRcCard[10].right - 108, vy0 + 32, kRcCard[10].right - 42, vy0 + 60 };
        kRcVibHk  = { vx0 + 272, vy0 + 32, vx0 + 348, vy0 + 60 };
        const int sx0 = (int)kSecX[5], sy0 = (int)kSecY[5];
        kDesCx = sx0 + 52; kDesCy = sy0 + 46;
        kRcDesTog = { kRcCard[5].right - 108, sy0 + 32, kRcCard[5].right - 42, sy0 + 60 };
        const int cx0 = (int)kSecX[6], cy0 = (int)kSecY[6];
        kCompCx = cx0 + 52; kCompCy = cy0 + 46;
        kRcCompTog = { kRcCard[6].right - 108, cy0 + 32, kRcCard[6].right - 42, cy0 + 60 };
        const int nx0 = (int)kSecX[7], ny0 = (int)kSecY[7];
        kNgCx = nx0 + 52; kNgCy = ny0 + 46;
        kRcNgTog = { kRcCard[7].right - 108, ny0 + 32, kRcCard[7].right - 42, ny0 + 60 };
        const int zx0 = (int)kSecX[8], zy0 = (int)kSecY[8];
        kNsCx = zx0 + 52; kNsCy = zy0 + 46;
        kRcNsTog = { kRcCard[8].right - 108, zy0 + 32, kRcCard[8].right - 42, zy0 + 60 };
        {   // numéro d'ordre : juste SOUS le bouton « Actif / Inactif » de chaque carte (même largeur)
            const RECT* tg[11] = { &kRcGainTog, &kRcEqTog, &kRcRevTog, &kRcDelTog, &kRcPitTog, &kRcDesTog, &kRcCompTog, &kRcNgTog, &kRcNsTog, &kRcMegTog, &kRcVibTog };
            for (int k = 0; k < 11; ++k) {
                const int gap = 6;
                kRcOrd[k] = { tg[k]->left, tg[k]->bottom + gap, tg[k]->right, tg[k]->bottom + gap + 18 };
            }
        }
        P(kRcOrdBtn, cCr - 220, kTop - 4, cCr, kTop + 20);   // même bouton dans « Micro » et « Effets » : sous le trait du titre de la section (trait à kTop - 12)
    }
    // Vue « paramètres » : la carte ouverte devient la carte résumé de la colonne de droite ; les autres cartes disparaissent
    if (g_detail >= 0) P(kRcCard[g_detail], cCl, kTop, cCr, kTop + kHv);
    if (g_detail == 1) P(kRcCard[1], 0, 0, 0, 0);   // égaliseur : pas de carte résumé à droite
    {   // les logos (sans rond) sont en bas à droite de leur carte
        int* icx[11] = { &kGainCx, &kEqCx, &kRevCx, &kDelCx, &kPitCx, &kDesCx, &kCompCx, &kNgCx, &kNsCx, &kMegCx, &kVibCx };
        int* icy[11] = { &kGainCy, &kEqCy, &kRevCy, &kDelCy, &kPitCy, &kDesCy, &kCompCy, &kNgCy, &kNsCy, &kMegCy, &kVibCy };
        for (int k = 0; k < 11; ++k) { *icx[k] = kRcCard[k].right - 52; *icy[k] = kRcCard[k].bottom - 42; }
    }
    {   // cartes des curseurs (colonne de gauche) et boutons de la colonne de droite
        for (int i = 0; i < 8; ++i) P(kRcPar[i], 24, kTop + i * 110, 756, kTop + i * 110 + 96);
        int by = kTop + kHv + 16;
        P(kRcDTog, cCl, by, cCr, by + 50); by += 62;
        if (g_detail == 1) P(kRcDTog, 0, 0, 0, 0);   // égaliseur : pas de bouton Désactiver à droite
        P(kRcDOrd, 0, 0, 0, 0);   // bouton « Ordre N » supprimé de la vue paramètres
        const int nhk = DetailHkCount(g_detail);
        P(kRcDHk0, cCl, by, cCr, by + 50); if (nhk >= 1) by += 62;
        P(kRcDHk1, cCl, by, cCr, by + 50); if (nhk >= 2) by += 62;
        P(kRcDDef, cCl, by, cCr, by + 50);
        if (g_detail == 0) {   // Gain : grande carte à gauche (le curseur est dans sa moitié basse), carte à droite (valeur, interrupteur, valeurs par défaut)
            const int ch = 320;
            P(kRcCard[0], cCl, kTop, cCr, kTop + ch);
            P(kRcPar[0], 24, kTop + 190, 756, kTop + 296);
            P(kRcDTog, cCr - 28 - 68, kTop + 22, cCr - 28, kTop + 56);   // interrupteur en haut à droite de la carte (même taille que celui de l'égaliseur)
            P(kRcDDef, cCl + 16, kTop + ch - 66, cCr - 16, kTop + ch - 16);
        }
        if (g_detail >= 2 && g_detail != 5) {   // tous les autres plugins : comme le De-esser (grande carte, réglages côte à côte, puis les graphiques éventuels)
            int np = 0; DetailPars(g_detail, &np);
            if (np < 1) np = 1;
            const int top = kTop, cb = kTop + 236, cw = (cCr - 24 - 56) / np;
            P(kRcCard[g_detail], 24, top, cCr, cb);
            for (int i = 0; i < np; ++i) P(kRcPar[i], 24 + 28 + i * cw, top + 60, 24 + 28 + (i + 1) * cw, cb);
            P(kRcDTog, cCr - 28 - 68, top + 28, cCr - 28, top + 62);
            {   // « Raccourci » : à gauche de l'interrupteur
                const int nhk = DetailHkCount(g_detail), hr = cCr - 28 - 68 - 16, bw = 250, bt = top + 24, bb = top + 66;
                if (nhk >= 2) { P(kRcDHk1, hr - bw, bt, hr, bb); P(kRcDHk0, hr - bw - 12 - bw, bt, hr - bw - 12, bb); }
                else if (nhk == 1) P(kRcDHk0, hr - bw, bt, hr, bb);
            }
            {   // « Valeurs par défaut » : à 14 px sous les graphiques (comme dans le De-esser), ou à 14 px sous la carte s'il n'y a pas de graphique
                const int dy = (g_detail == 6 || g_detail == 7) ? cb + 14 + 320 + 14 : cb + 14;
                P(kRcDDef, cCr - 300, dy, cCr, dy + 50);
            }
        }
        if (g_detail == 5) {   // De-esser : une grande carte (logo, titre, interrupteur ; 3 réglages côte à côte), puis le graphique pleine largeur, puis « Valeurs par défaut »
            const int top = kTop, cb = kTop + 236, cw = (cCr - 24 - 56) / 3;
            P(kRcCard[5], 24, top, cCr, cb);
            for (int i = 0; i < 3; ++i) P(kRcPar[i], 24 + 28 + i * cw, top + 60, 24 + 28 + (i + 1) * cw, cb);
            P(kRcDTog, cCr - 28 - 68, top + 28, cCr - 28, top + 62);   // interrupteur de l'en-tête (même taille que celui de l'égaliseur)
            const int gy = cb + 14, gb = gy + 320;                       // graphique : gy .. gb
            P(kRcDDef, cCr - 300, gb + 14, cCr, gb + 64);
        }
    }
    P(kRcStatus,  24, 514, 384, 586);
    // panneau de l'égaliseur (vue « paramètres ») : une grande carte, comme sur le modèle fourni
    //   en-tête (logo, titre, pastille Activé) / ligne « Afficher la courbe » + Correction automatique /
    //   [courbe affichée : profils + Correction automatique, puis la courbe] / presets / curseurs / Réinitialiser + Enregistrer
    {
        const int ox = kEqOx, T = kEqT;
        const int PL = 24 + ox, PR = kClientW - 24 + ox, IL = PL + 16, IR = PR - 16;   // carte et marges intérieures
        P(kRcEqVox, 0, 0, 0, 0); P(kRcEqProf, 0, 0, 0, 0); P(kRcEqStr, 0, 0, 0, 0); P(kRcEqInfo, 0, 0, 0, 0);
        P(kRcAuto, 0, 0, 0, 0); P(kRcEqForget, 0, 0, 0, 0); P(kRcGraph, 0, 0, 0, 0);
        kEqVDiv1 = kEqVDiv2 = -1;
        kEqHdrY = T + 10;
        if (g_eqOpen) P(kRcEqTog, IR - 68, kEqHdrY + 3, IR, kEqHdrY + 37);   // pastille « Activé » (clic = active / désactive l'égaliseur)
        kEqDivY1 = T + 56;
        const int r2 = T + 62;
        kEqRow2Y = r2;
        P(kRcEqCurve, IL, r2 + 7, IL + 230, r2 + 51);
        if (!g_showCurve) {   // courbe masquée : rien à droite du bouton (ni Correction automatique, ni Auto-EQ, ni Force)
        } else {              // courbe affichée : « S'écouter », infos sur la voix + « Oublier voix » à droite du bouton
            P(kRcListen, IL + 246, r2 + 7, IL + 246 + 220, r2 + 51);
            P(kRcEqInfo, IL + 246 + 220 + 16, r2 + 7, IR - 132, r2 + 51);
            P(kRcEqForget, IR - 124, r2 + 7, IR, r2 + 51);
        }
        kEqDivY2 = r2 + 64;
        int cur = kEqDivY2 + 8;
        if (g_showCurve) {    // barre « Profil vocal / Profil micro / Correction automatique », puis la courbe (centrée, au-dessus des presets)
            kEqBarY = cur;
            P(kRcEqVox,  IL,       cur + 20, IL + 150, cur + 54);
            P(kRcEqProf, IL + 158, cur + 20, IL + 360, cur + 54);
            kEqVDiv2 = IL + 372;
            const int ax = IL + 388;
            P(kRcAuto,  ax,       cur + 20, ax + 96, cur + 54);
            P(kRcEqStr, ax + 108, cur + 20, IR,      cur + 54);
            cur += 62;
            P(kRcGraph, IL, cur, IR, cur + 196);
            cur += 196 + 10;
        }
        P(kRcPreset,    IR - 48 - 170, cur, IR - 48, cur + 34);   // liste des presets (à droite)
        P(kRcPresetDel, IR - 40,       cur, IR,      cur + 34);   // corbeille : supprime le preset
        cur += 34 + 8;
        P(kRcSliders, IL, cur, IR, cur + 186);
        kSlTop = kRcSliders.top + 38;
        kSlBot = kSlTop + 104;
        kSlX0 = (float)kRcSliders.left + 10.0f;
        kSlPitch = (float)(kRcSliders.right - kRcSliders.left - 20) / (float)EQ_BANDS;
        cur += 186 + 10;
        P(kRcEqReset,    IL,       cur, IL + 346, cur + 40);
        P(kRcPresetSave, IL + 354, cur, IR,       cur + 40);
        P(kRcEqPanel, PL, T, PR, cur + 40 + 14);
    }
    // bloc 5 (tout en bas) : plugins ajoutés (.dll), sur toute la largeur
    const int listTop = (g_tab == TAB_MIC ? v2 : v1) + kHv + 60;   // la liste est toujours sous les plugins intégrés (l'égaliseur est à droite)
    {   // la liste ne prend que la place nécessaire (réduite par le bas) ; si la fenêtre est agrandie, elle suit et affiche plus de lignes
        const int avail = std::max(1, ((int)lh - (listTop + 10 + 34 + 24)) / kRowH), cnt = (int)g_manual.size();   // la liste remplit la place restante de l'onglet
        g_rowsVis = cnt == 0 ? 2 : std::max(1, std::min(cnt, avail));
        const int maxScroll = std::max(0, cnt - g_rowsVis);
        if (g_scroll > maxScroll) g_scroll = maxScroll;
    }
    P(kRcList,   24,  listTop, 1152, listTop + g_rowsVis * kRowH);
    const int by = listTop + g_rowsVis * kRowH + 10;
    P(kRcAdd,    24,  by, 250, by + 40);
    if (g_manual.empty()) { P(kRcOpen, 0, 0, 0, 0); P(kRcToggle, 0, 0, 0, 0); P(kRcRemove, 0, 0, 0, 0); }   // aucun plugin ajouté : pas de boutons Ouvrir / On-Off / Retirer
    else {
        P(kRcOpen,   262, by, 436, by + 40);
        P(kRcToggle, 448, by, 622, by + 40);
        P(kRcRemove, 634, by, 808, by + 40);
    }
    const int sbTop = kTop;   // carte Soundboard : sous la liste des plugins ajoutés (et sous la colonne « Effets »)
    P(kRcSb, 24, sbTop, 1152, sbTop + SbCardH());
    P(kRcSbRec, 1152 - 220, sbTop + SbCardH() + 8, 1152, sbTop + SbCardH() + 8 + 32);   // juste sous la carte Soundboard, alignée à droite
}

static void ComputeScale(HWND h)
{
    // Tout le contenu est redimensionné d'un bloc (même facteur en largeur et en hauteur) : il grandit quand la fenêtre grandit et
    // rétrécit quand elle rétrécit. La taille minimale de la fenêtre (WM_GETMINMAXINFO) est la taille de base du contenu ; le contenu
    // n'est donc plus petit que ça que si l'écran lui-même est trop petit. Si la fenêtre n'a pas les mêmes proportions que le contenu,
    // celui-ci est centré.
    const float needW = CurClientW() * g_base, needH = CurClientH() * g_base;
    float sc = g_base;
    RECT rc = {};
    bool ok = h && GetClientRect(h, &rc) && rc.right > 0 && rc.bottom > 0;
    g_ox = 0; g_oy = 0;
    if (ok) {
        sc = g_base * std::min((float)rc.right / needW, (float)rc.bottom / needH);
        g_ox = std::max(0.0f, ((float)rc.right  - needW * sc / g_base) * 0.5f);
        g_oy = std::max(0.0f, ((float)rc.bottom - needH * sc / g_base) * 0.5f);
    }
    g_s = sc;
    Layout((float)kClientW, (float)(CurClientH() - kShiftY));
}

static void WorkAreaOf(HWND h, RECT* wa)
{
    MONITORINFO mi = { sizeof(mi) };
    if (GetMonitorInfoW(MonitorFromWindow(h, MONITOR_DEFAULTTONEAREST), &mi)) *wa = mi.rcWork;
    else SystemParametersInfoW(SPI_GETWORKAREA, 0, wa, 0);
}
static void NeedWinSize(int* w, int* h)
{
    RECT r = { 0, 0, (LONG)(CurClientW() * g_base), (LONG)(CurClientH() * g_base) };
    AdjustWindowRect(&r, WS_OVERLAPPEDWINDOW, FALSE);
    *w = r.right - r.left; *h = r.bottom - r.top;
}
// Élargit la fenêtre vers la droite quand l'égaliseur s'ouvre (panneau à droite), la rétrécit quand il se ferme.
static void ApplyLayout()
{
    static bool wasEq = false;
    const bool prev = wasEq;
    wasEq = g_eqOpen;
    if (!g_hwnd) return;
    if (IsZoomed(g_hwnd) || IsIconic(g_hwnd)) { ComputeScale(g_hwnd); Redraw(); return; }
    RECT wr, wa;
    GetWindowRect(g_hwnd, &wr);
    WorkAreaOf(g_hwnd, &wa);
    int needW, needH;
    NeedWinSize(&needW, &needH);
    int w = wr.right - wr.left, h = wr.bottom - wr.top;
    if (g_eqOpen != prev) {   // le panneau de l'égaliseur apparaît / disparaît : la largeur change dans la même proportion que le contenu (même échelle)
        RECT cr; GetClientRect(g_hwnd, &cr);
        const float k = cr.bottom > 0 ? (float)cr.bottom / (CurClientH() * g_base) : 1.0f;
        const int frameW = w - (int)(cr.right);
        w = frameW + (int)(CurClientW() * g_base * k + 0.5f);
    }
    {   // la hauteur du contenu change (sons importés / retirés) : la fenêtre grandit / rétrécit dans la même proportion
        static int lastH = 0;
        const int curH = CurClientH();
        if (lastH > 0 && curH != lastH) {
            RECT cr; GetClientRect(g_hwnd, &cr);
            const float k = cr.bottom > 0 ? (float)cr.bottom / ((float)lastH * g_base) : 1.0f;
            const int frameH = h - (int)cr.bottom;
            h = frameH + (int)((float)curH * g_base * k + 0.5f);
        }
        lastH = curH;
    }
    if (w < needW) w = needW;
    if (h < needH) h = needH;
    const int maxW = wa.right - wa.left, maxH = wa.bottom - wa.top;
    if (w > maxW) w = maxW;
    if (h > maxH) h = maxH;
    int x = wr.left, y = wr.top;
    if (x + w > wa.right)  x = std::max((int)wa.left, (int)wa.right - w);
    if (y + h > wa.bottom) y = std::max((int)wa.top,  (int)wa.bottom - h);
    SetWindowPos(g_hwnd, nullptr, x, y, w, h, SWP_NOZORDER | SWP_NOACTIVATE);
    ComputeScale(g_hwnd);
    Redraw();
}
static void ToLogical(int px, int py, int* x, int* y)
{
    *x = (int)floorf((px - g_ox) / g_s) - kSideW;   // coordonnées du contenu : la barre d'onglets a des x négatifs
    *y = (int)floorf((py - g_oy) / g_s) - kShiftY;
}

// ---- Panneau « Ordre d'application » : une petite carte par plugin (intégrés + ajoutés), dans l'ordre de la chaîne ; numéros à droite.
static int OrdN() { return g_sh ? std::min((int)g_sh->slotCount, (int)g_loaded.size()) : 0; }
static void OrdGeom(RECT* panel, float* listTop, float* pitch)
{
    const int n = std::max(OrdN(), 1);
    const int top = kRcOrdBtn.bottom + 8;
    float p = (float)(kBaseH + kMixShift - 12 - top - 64 - 16) / (float)n;
    p = std::max(22.0f, std::min(38.0f, p));
    panel->left = kRcOrdBtn.right - 440; panel->right = kRcOrdBtn.right;
    panel->top = top; panel->bottom = top + 64 + (int)(p * n) + 16;
    *listTop = (float)(top + 64); *pitch = p;
}
static RECT OrdRstRect(const RECT& pr) { RECT r = { pr.right - 16 - 96, pr.top + 8, pr.right - 16, pr.top + 32 }; return r; }   // petit bouton « Réinitialiser » (haut à droite)
static int OrdRowAt(float y)   // rangée visée (0..n-1), même hors du panneau
{
    RECT pr; float lt, p; OrdGeom(&pr, &lt, &p);
    const int n = OrdN();
    int r = (int)((y - lt) / p);
    return std::max(0, std::min(std::max(n - 1, 0), r));
}
static bool OrdCardHit(int x, int y)
{
    RECT pr; float lt, p; OrdGeom(&pr, &lt, &p);
    return x >= pr.left + 16 && x < pr.right - 72 && y >= (int)lt && y < (int)(lt + p * OrdN());
}
static const wchar_t* SlotName(int s)
{
    for (int k = 0; k < 11; ++k) if (*BuiltinSlotVar(k) == s) return TR(kCardTitle[k]);
    return (s >= 0 && s < (int)g_loaded.size()) ? TR(g_loaded[s].name) : L"?";
}

// ---- Mixeur : page complète (onglet « Mixeur ») : sortie audio en haut, puis une carte verticale par application ----
static bool g_mixOpen = false;                 // onglet « Mixeur » affiché
static int  g_mixScroll = 0;                   // première application affichée (défilement à la molette)
static int  g_dragMix = -1;                    // curseur de volume en cours de glissement (index d'application)
static bool g_mixTimerOn = false;              // minuteur 5 : relit les niveaux sonores 30 fois par seconde
static const int B_MIX = 9000;                 // B_MIX + 4 * application + partie : 0 muet, 1 curseur de volume
static const int kMixTop = 66, kMixCardW = 126, kMixPitch = 140, kMixVis = 8, kMixCardH = 600;   // cartes : haut, largeur, pas, nombre visible (au-delà : défilement), hauteur

static RECT MixDevRect() { RECT r = { 24, 10, 544, 48 }; return r; }                 // carte « Sortie audio » (courte)
static RECT MixHiddenRect() { RECT r = { 560, 10, 800, 48 }; return r; }             // bouton « Applications masquées » (à droite, avec un espace)
// Carte « Micro » : toujours la première, tout à gauche, fixe (elle ne défile pas), à 50 px de la carte des onglets. Les cartes des applications restent
// centrées dans le logiciel comme si le micro n'existait pas ; seulement quand elles sont trop nombreuses pour tenir à côté du micro, elles s'arrêtent
// à kMixMicGap de la carte du micro (au lieu de passer dessous).
static const int kMixMicOffset = 50, kMixMicGap = 24;
static bool MixHasMic() { return !g_mixApps.empty() && g_mixApps[0].mic; }
static int  MixPinned() { return MixHasMic() ? 1 : 0; }                                   // nombre de cartes fixes (micro)
static int  MixShown()                                                                     // nombre d'emplacements affichés (micro compris)
{
    const int m = MixPinned(), n = (int)MixVisible().size();
    return m + std::max(0, std::min(n - m, kMixVis - m));
}
static int  MixSlotApp(int v)                                                              // index (dans g_mixApps) de la carte de l'emplacement v, -1 si aucun
{
    const std::vector<int> vl = MixVisible();
    const int k = v < MixPinned() ? v : v + g_mixScroll;
    return k >= 0 && k < (int)vl.size() ? vl[k] : -1;
}
static RECT MixCardRect(int vis)
{
    // les cartes sont toujours centrées dans le logiciel (recentrées automatiquement quand une application apparaît ou disparaît)
    RECT r; r.top = kMixTop; r.bottom = r.top + kMixCardH;
    const int m = MixPinned();
    if (m && vis == 0) { r.left = kRcSide.right + kMixMicOffset; r.right = r.left + kMixCardW; return r; }   // micro : tout à gauche, 50 px après la carte des onglets
    const int napps = std::max(1, MixShown() - m);   // le micro n'est pas compté dans le centrage
    const int total = napps * kMixPitch - (kMixPitch - kMixCardW);
    int left = 24 + (1128 - total) / 2;
    if (m) left = std::max(left, (int)kRcSide.right + kMixMicOffset + kMixCardW + kMixMicGap);   // (int) : kRcSide.right est un LONG
    r.left = left + (vis - m) * kMixPitch; r.right = r.left + kMixCardW; return r;
}
static int  MixTrackTop(const RECT& c) { return c.top + 146; }       // haut de la course du curseur vertical (100 %)
static int  MixTrackBot(const RECT& c) { return c.bottom - 136; }    // bas de la course (0 %)
static RECT MixHideRect(const RECT& c)   { const int cx = (c.left + c.right) / 2; RECT r = { cx - 20, c.bottom - 28, cx + 20, c.bottom - 6 }; return r; }   // petit « ^ » : masque la carte
static RECT MixMuteRect(const RECT& c)   { const int cx = (c.left + c.right) / 2; RECT r = { cx - 31, c.bottom - 70, cx + 31, c.bottom - 30 }; return r; }
static RECT MixSliderRect(const RECT& c) { const int cx = (c.left + c.right) / 2; RECT r = { cx - 28, MixTrackTop(c) - 14, cx + 28, MixTrackBot(c) + 14 }; return r; }
static void MixClampScroll()
{
    const int n = (int)MixVisible().size() - MixPinned();   // cartes qui défilent (le micro, fixe, n'en fait pas partie)
    g_mixScroll = std::max(0, std::min(g_mixScroll, std::max(0, n - (kMixVis - MixPinned()))));
}
// Élément sous le curseur de la souris quand l'onglet « Mixeur » est affiché
static int MixHit(int x, int y)
{
    if (PtIn(MixDevRect(), x, y)) return B_MIXDEV;
    if (PtIn(MixHiddenRect(), x, y)) return B_MIXHID;
    MixClampScroll();
    const int vis = MixShown();
    for (int v = 0; v < vis; ++v) {
        const RECT c = MixCardRect(v);
        const int i = MixSlotApp(v);
        if (i < 0) continue;
        if (!g_mixApps[i].mic && PtIn(MixHideRect(c), x, y)) return B_MIX + 4 * i + 2;
        if (PtIn(MixMuteRect(c), x, y)) return B_MIX + 4 * i;
        if (PtIn(MixSliderRect(c), x, y)) return B_MIX + 4 * i + 1;
    }
    return B_MIXPANEL;
}
// Curseur de volume vertical : y (pixels de la fenêtre) -> 0..100 %
static void MixVolFromPy(int i, int py)
{
    int lx, ly;
    ToLogical(0, py, &lx, &ly);
    int pos = 0;
    { const std::vector<int> vl = MixVisible(); for (int k = 0; k < (int)vl.size(); ++k) if (vl[k] == i) { pos = k; break; } }
    const int vis = (i >= 0 && i < (int)g_mixApps.size() && g_mixApps[i].mic) ? 0 : std::max(MixPinned(), std::min(kMixVis - 1, pos - g_mixScroll));
    const RECT c = MixCardRect(vis);
    const float y0 = (float)MixTrackTop(c), y1 = (float)MixTrackBot(c);
    const int pct = (int)floorf((y1 - (float)ly) / (y1 - y0) * 100.0f + 0.5f);
    MixSetVolume(i, (float)std::max(0, std::min(100, pct)) / 100.0f);
}
// Molette : sur un curseur = volume (pas de 5 %), ailleurs sur la page = défilement des cartes
static void MixWheel(int wid, int delta)
{
    if (wid >= B_MIX && ((wid - B_MIX) & 3) == 1) {
        const int i = (wid - B_MIX) >> 2;
        if (i >= 0 && i < (int)g_mixApps.size()) MixSetVolume(i, g_mixApps[i].volume + (delta > 0 ? 0.05f : -0.05f));
    } else {
        g_mixScroll += delta > 0 ? -1 : 1;
        MixClampScroll();
    }
    Redraw();
}
// Le minuteur des niveaux ne tourne que si le panneau est déplié ET la fenêtre visible (pas réduite dans la zone de notification)
static void MixFreeIcons();
static void UpdateEqTimer();
static void UpdateMixTimer()
{
    // Le mixeur (COM, notifications, compteurs, icônes, minuteurs) n'existe QUE tant que l'onglet « Mixeur » est affiché et la fenêtre visible :
    // dès qu'on change d'onglet, qu'on ouvre un plugin, qu'on réduit la fenêtre ou qu'on la cache, tout est arrêté et libéré.
    const bool need = g_mixOpen && g_detail < 0 && g_hwnd && IsWindowVisible(g_hwnd) && !IsIconic(g_hwnd);
    if (g_hwnd && need != g_mixTimerOn) {
        if (need) {
            g_mixMicGuid = (g_micSel >= 0 && g_micSel < (int)g_devGuids.size()) ? g_devGuids[g_micSel] : std::wstring();   // carte « Micro » : le micro choisi dans SpectrAPO
            MixStart(g_hwnd); MixClampScroll(); SetTimer(g_hwnd, 5, 33, nullptr);
        } else { KillTimer(g_hwnd, 5); KillTimer(g_hwnd, 6); MixStop(); MixFreeIcons(); }
        g_mixTimerOn = need;
        g_mixMicFast = need;
        UpdateEqTimer();   // le micro n'est mesuré par Windows que si une application le capture : le flux « maintenu ouvert » suit l'ouverture du mixeur
    }
}
static void MixOpenClose(bool open)
{
    if (open == g_mixOpen) return;
    g_mixOpen = open;
    g_dragMix = -1;
    if (open) g_mixScroll = 0;
    UpdateMixTimer();   // démarre ou arrête (et libère) le mixeur
}

static int HitTest(int px, int py)
{
    int x, y;
    ToLogical(px, py, &x, &y);
    if (PtIn(kRcLang, x, y)) return B_LANG;
    for (int t = 0; t < 4; ++t) if (PtIn(kRcTab[t], x, y)) return B_TAB0 + t;   // barre d'onglets : toujours cliquable
    if (g_detail >= 0 && PtIn(kRcBack, x, y)) return B_BACK;
    // bouton « Micro » : toujours visible ; son panneau (micro, actualiser, installer, désinstaller, s'écouter) n'existe que déplié
    if (g_detail < 0 && g_tab == TAB_MIC && PtIn(kRcMicBtn, x, y)) return B_MICBTN;
    if (g_detail < 0 && g_tab == TAB_MIX) return MixHit(x, y);   // onglet « Mixeur » : sortie audio, une carte par application
    if (g_detail < 0 && (g_tab == TAB_MIC || g_tab == TAB_FX) && g_ordOpen) {   // panneau « Ordre d'application » (onglets Micro et Effets)
        if (PtIn(kRcOrdBtn, x, y)) return B_ORDBTN;
        RECT pr; float lt, p; OrdGeom(&pr, &lt, &p);
        if (PtIn(OrdRstRect(pr), x, y)) return B_ORDRST;
        if (OrdCardHit(x, y)) return B_ORDCARD;
        return PtIn(pr, x, y) ? B_ORDPANEL : B_ORDOUT;
    }
    if (g_detail < 0 && g_tab == TAB_MIC && g_micOpen) {
        static const int kTopIds[] = { B_MIC, B_REFRESH, B_INSTALL, B_UNINSTALL, B_LISTEN };
        for (int id : kTopIds) if (PtIn(*BtnRect(id), x, y)) return id;
        return PtIn(kRcMicPanel, x, y) ? B_MICPANEL : B_MICOUT;   // hors du panneau : un clic le referme
    }
    if (g_detail < 0) {
        // vue d'ensemble : un clic sur une carte ouvre ses paramètres
        if (g_tab == TAB_SB) { const int sbid = SbHit(x, y); return sbid; }   // onglet « Soundboard »
        const bool fxTab = g_tab == TAB_FX;
        for (int k = 0; k < 11; ++k) {
            const bool fxCard = (k == 2 || k == 3 || k == 4 || k == 9 || k == 10);
            if (fxCard == fxTab && PtIn(kRcCard[k], x, y)) return kCardId[k];
        }
        if (fxTab) return PtIn(kRcOrdBtn, x, y) ? B_ORDBTN : 0;   // onglet « Effets » : bouton « Ordre d'application » comme dans « Micro »
        static const int kOvIds[] = { B_ORDBTN, B_ADD, B_OPEN, B_TOGGLE, B_REMOVE };
        for (int id : kOvIds) if (PtIn(*BtnRect(id), x, y)) return id;
        if (PtIn(kRcList, x, y)) {
            int row = g_scroll + (y - kRcList.top) / kRowH;
            if (row < (int)g_manual.size()) return B_ROW + row;
        }
        return 0;
    }
    // vue « paramètres »
    if (PtIn(kRcDTog, x, y)) return B_DTOG;
    const int nhk = DetailHkCount(g_detail);
    if (nhk >= 1 && PtIn(kRcDHk0, x, y)) return B_DHK0;
    if (nhk >= 2 && PtIn(kRcDHk1, x, y)) return B_DHK1;
    int np = 0; DetailPars(g_detail, &np);
    if (np > 0 && PtIn(kRcDDef, x, y)) return B_DDEF;
    for (int i = 0; i < np; ++i) if (PtIn(kRcPar[i], x, y) && y >= kRcPar[i].top + 40) return B_SLIDER + i;
    if (g_eqOpen && g_detail == 1) {
        if (PtIn(kRcEqTog, x, y)) return B_EQTOG;   // pastille « Activé » de l'en-tête
        if (g_showCurve && PtIn(kRcListen, x, y)) return B_LISTEN;
        for (int id = B_AUTOEQ; id <= B_EQCURVE; ++id) {
            const RECT* r = BtnRect(id);
            if (r && PtIn(*r, x, y)) return id;
        }
        if (y >= kSlTop - 12 && y <= kSlBot + 14 && x >= kSlX0 && x < kSlX0 + EQ_BANDS * kSlPitch) {
            int k = (int)((x - kSlX0) / kSlPitch);
            if (k >= 0 && k < EQ_BANDS) return B_BAND + k;
        }
    }
    return 0;
}

// ---------------------------------------------------------------------------
// Égaliseur : spectre de la voix (écrit par equalizer.dll), voix moyenne mémorisée, Auto-EQ
// ---------------------------------------------------------------------------
struct EqVoiceBlob { LONG count; float pow[EQ_NPTS]; };
static LONG g_lastSavedFrames = 0;

static bool OpenEqSpectrum()
{
    wchar_t path[MAX_PATH];
    EqSpectrumPath(path, MAX_PATH);
    g_spFile = CreateFileW(path, GENERIC_READ | GENERIC_WRITE, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE,
                           nullptr, OPEN_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (g_spFile == INVALID_HANDLE_VALUE) return false;
    LARGE_INTEGER sz = {};
    GetFileSizeEx(g_spFile, &sz);
    if (sz.QuadPart < (LONGLONG)sizeof(EqSpectrum)) {
        LARGE_INTEGER n; n.QuadPart = sizeof(EqSpectrum);
        SetFilePointerEx(g_spFile, n, nullptr, FILE_BEGIN);
        SetEndOfFile(g_spFile);
    }
    g_spMap = CreateFileMappingW(g_spFile, nullptr, PAGE_READWRITE, 0, sizeof(EqSpectrum), nullptr);
    if (!g_spMap) return false;
    g_sp = (EqSpectrum*)MapViewOfFile(g_spMap, FILE_MAP_ALL_ACCESS, 0, 0, sizeof(EqSpectrum));
    if (!g_sp) return false;
    if (g_sp->magic != EQ_SPEC_MAGIC) {
        ZeroMemory(g_sp, sizeof(EqSpectrum));
        g_sp->magic = EQ_SPEC_MAGIC;
    }
    g_sp->cmd = 0;
    return true;
}

// Écriture dans le registre (HKLM) : peut bloquer quelques instants (antivirus, disque), donc jamais dans le thread de
// l'interface pendant que la courbe s'affiche : c'était ce qui figeait la courbe d'une à plusieurs secondes toutes les 10 s.
static void WriteVoiceBlob(const EqVoiceBlob& b)
{
    HKEY k = nullptr;
    if (RegCreateKeyExW(HKEY_LOCAL_MACHINE, L"SOFTWARE\\SpectrAPO", 0, nullptr, 0, KEY_ALL_ACCESS, nullptr, &k, nullptr) != ERROR_SUCCESS) return;
    if (b.count > 0) RegSetValueExW(k, L"EqVoice2", 0, REG_BINARY, (const BYTE*)&b, sizeof(b));
    else             RegDeleteValueW(k, L"EqVoice2");
    RegCloseKey(k);
}

static std::atomic<bool> g_saveBusy(false);

static void SaveVoice(bool async = false)
{
    if (!g_sp) return;
    EqVoiceBlob b = {};
    b.count = g_sp->speechFrames;
    for (int p = 0; p < EQ_NPTS; ++p) b.pow[p] = g_sp->avgPow[p];
    if (async) {
        if (g_saveBusy.exchange(true)) return;          // une sauvegarde est déjà en cours : on réessaiera au prochain passage
        g_lastSavedFrames = b.count;
        try { std::thread([b]() { WriteVoiceBlob(b); g_saveBusy = false; }).detach(); }
        catch (...) { g_saveBusy = false; WriteVoiceBlob(b); }
        return;
    }
    WriteVoiceBlob(b);
    g_lastSavedFrames = b.count;
}

// Rend à l'application la voix moyenne de la session précédente (si le plugin n'a encore rien analysé).
static void LoadVoice()
{
    if (!g_sp || g_sp->speechFrames > 0) return;
    HKEY k = nullptr;
    if (RegOpenKeyExW(HKEY_LOCAL_MACHINE, L"SOFTWARE\\SpectrAPO", 0, KEY_READ, &k) != ERROR_SUCCESS) return;
    EqVoiceBlob b = {};
    DWORD cb = sizeof(b), type = 0;
    if (RegQueryValueExW(k, L"EqVoice2", nullptr, &type, (BYTE*)&b, &cb) == ERROR_SUCCESS && type == REG_BINARY &&
        cb == sizeof(b) && b.count > 0) {
        for (int p = 0; p < EQ_NPTS; ++p) g_sp->avgPow[p] = (b.pow[p] == b.pow[p] && b.pow[p] >= 0.0f) ? b.pow[p] : 0.0f;
        g_sp->speechFrames = b.count;
        g_lastSavedFrames = b.count;
    }
    RegCloseKey(k);
}

// Voix de référence, micro cible et force de l'Auto-EQ : mémorisés dans HKLM\SOFTWARE\SpectrAPO
static void SaveEqPrefs()
{
    HKEY k = nullptr;
    if (RegCreateKeyExW(HKEY_LOCAL_MACHINE, L"SOFTWARE\\SpectrAPO", 0, nullptr, 0, KEY_ALL_ACCESS, nullptr, &k, nullptr) != ERROR_SUCCESS) return;
    DWORD v[4] = { (DWORD)g_vox, (DWORD)g_prof, (DWORD)g_auto, (DWORD)g_showCurve };
    RegSetValueExW(k, L"EqVoiceType", 0, REG_DWORD, (const BYTE*)&v[0], sizeof(DWORD));
    RegSetValueExW(k, L"EqMicProfile", 0, REG_DWORD, (const BYTE*)&v[1], sizeof(DWORD));
    RegSetValueExW(k, L"EqAuto2", 0, REG_DWORD, (const BYTE*)&v[2], sizeof(DWORD));
    RegSetValueExW(k, L"EqShowCurve2", 0, REG_DWORD, (const BYTE*)&v[3], sizeof(DWORD));
    RegCloseKey(k);
}

static void LoadEqPrefs()
{
    g_vox = EQ_DEFAULT_VOICE; g_prof = EQ_DEFAULT_PROFILE; g_auto = EQ_AUTO_DEFAULT; g_showCurve = EQ_CURVE_DEFAULT;
    HKEY k = nullptr;
    if (RegOpenKeyExW(HKEY_LOCAL_MACHINE, L"SOFTWARE\\SpectrAPO", 0, KEY_READ, &k) == ERROR_SUCCESS) {
        auto rd = [&](const wchar_t* name, int& dst, int lo, int hi) {
            DWORD v = 0, cb = sizeof(v), type = 0;
            if (RegQueryValueExW(k, name, nullptr, &type, (BYTE*)&v, &cb) == ERROR_SUCCESS && type == REG_DWORD && (int)v >= lo && (int)v <= hi)
                dst = (int)v;
        };
        rd(L"EqVoiceType", g_vox, 0, EQ_NVOICES - 1);
        rd(L"EqMicProfile", g_prof, 0, EQ_NPROFILES - 1);
        rd(L"EqAuto2", g_auto, 0, 100);   // EqAuto2 : l'ancienne valeur (EqAuto) est ignorée, le défaut est 50 %
        rd(L"EqShowCurve2", g_showCurve, 0, 1);
        RegCloseKey(k);
    }
    EqComputeRef(g_vox, g_prof, g_ref);
}

static float BandGain(int k)
{
    if (g_eqSlot < 0 || k < 0 || k >= EQ_BANDS) return 0.0f;
    float g = g_sh->slots[g_eqSlot].params[k];
    if (g != g) return 0.0f;
    return std::max(-EQ_GAIN_MAX, std::min(EQ_GAIN_MAX, g));
}

static void SetBand(int k, float db)
{
    if (g_eqSlot < 0 || k < 0 || k >= EQ_BANDS) return;
    if (!(db >= -EQ_GAIN_MAX)) db = -EQ_GAIN_MAX;
    if (db > EQ_GAIN_MAX) db = EQ_GAIN_MAX;
    const float nv = roundf(db * 2.0f) / 2.0f;                      // pas de 0,5 dB
    if (nv != g_sh->slots[g_eqSlot].params[k]) g_presetCur.clear();   // réglage modifié à la main : ce n'est plus le preset enregistré
    g_sh->slots[g_eqSlot].params[k] = nv;
    Redraw();
}

static float YToBandGain(int py)
{
    int x, y;
    ToLogical(0, py, &x, &y);
    return EQ_GAIN_MAX - (y - (float)kSlTop) / (float)(kSlBot - kSlTop) * 2.0f * EQ_GAIN_MAX;
}

// L'analyse de la voix (dans audiodg.exe) et le minuteur de l'interface ne tournent QUE quand le panneau de
// l'égaliseur est ouvert et que la fenêtre est visible. Sinon : plus de minuteur, plus d'analyse en arrière-plan.
static bool EqActive() { return g_eqOpen && g_hwnd && IsWindowVisible(g_hwnd) && !IsIconic(g_hwnd); }
// La courbe (analyse de la voix + dessin) ne tourne que si le panneau est ouvert ET que la personne l'a affichée.
static bool CurveOn() { return g_showCurve && EqActive(); }

// Signal « l'interface a besoin de l'analyse » pour le plugin (0 = ne rien analyser)
static void EqPing()
{
    if (g_sp) g_sp->appTick = CurveOn() ? (LONG)(GetTickCount() | 1u) : 0;
}

static void UpdateEqTimer()
{
    bool need = CurveOn() || g_eqAnimOn;
    if (g_hwnd && need != g_timerOn) {
        if (need) SetTimer(g_hwnd, 1, 50, nullptr); else KillTimer(g_hwnd, 1);
        g_timerOn = need;
    }
    KeepAliveSync(CurveOn() || g_mixTimerOn);   // aussi pour le niveau du micro dans le mixeur
    EqPing();
}

static void StartEqAnim(const float* target)
{
    for (int k = 0; k < EQ_BANDS; ++k) g_eqAnimT[k] = target[k];
    g_eqAnimOn = true;
    UpdateEqTimer();
}

// Message affiché dans le panneau de l'égaliseur (à côté des boutons), jamais dans la zone d'état du menu de base
static std::wstring g_eqNote;
static DWORD g_eqNoteTick = 0;
static void SetEqNote(const wchar_t* fmt, ...)
{
    wchar_t buf[512], disp[512];
    va_list ap; va_start(ap, fmt);
    StringCchVPrintfW(buf, 512, fmt, ap);         // journal : toujours en français
    va_end(ap);
    va_start(ap, fmt);
    StringCchVPrintfW(disp, 512, TR(fmt), ap);    // affichage : langue choisie
    va_end(ap);
    g_eqNote = disp;
    g_eqNoteTick = GetTickCount();
    if (g_hwnd) SetTimer(g_hwnd, 2, 5050, nullptr);   // redessin une fois les 5 s écoulées
    Redraw();
    SpectrAPOLog(L"APP", L"%s", buf);
}

static void AutoEq()
{
    if (g_eqSlot < 0 || !g_sp) { SetEqNote(L"Auto-EQ indisponible : le plugin Égaliseur est introuvable."); return; }
    LONG n = g_sp->speechFrames;
    if (n < 3) {   // la courbe de voix (orange) n'est pas affichée : rien à corriger, pas de message « affiné »
        SetEqNote(g_showCurve ? L"Auto-EQ : parle d'abord dans ton micro, la courbe de ta voix doit s'afficher."
                              : L"Auto-EQ : affiche la courbe et parle dans ton micro pour analyser ta voix.");
        return;
    }
    // La mesure est faite sur la voix brute du micro (avant l'égaliseur) : EqAutoStep y ajoute l'égaliseur actuel,
    // calcule l'écart qui reste avec la cible et n'ajoute que cette correction aux gains actuels.
    float avg[EQ_NPTS], cur[EQ_BANDS], gains[EQ_BANDS];
    for (int p = 0; p < EQ_NPTS; ++p) avg[p] = 10.0f * log10f(std::max(1e-18f, g_sp->avgPow[p]));
    for (int k = 0; k < EQ_BANDS; ++k) cur[k] = BandGain(k);
    EqAutoStep(avg, g_ref, cur, (float)g_auto / 100.0f * EQ_AUTO_SCALE, gains);
    g_presetCur.clear();   // l'Auto-EQ change les gains : plus le preset enregistré
    StartEqAnim(gains);
    SetEqNote(L"Auto-EQ affiné : chaque clic ajoute la correction qui reste vers la courbe cible (plus tu parles, plus c'est précis).");
}

static void ResetEq()
{
    float z[EQ_BANDS] = {};
    g_presetCur.clear();   // remise à zéro : plus le preset enregistré
    StartEqAnim(z);
    SetEqNote(L"Égaliseur remis à zéro.");
}

static void ForgetVoice()
{
    if (!g_sp) return;
    ZeroMemory((void*)g_sp->avgPow, sizeof(g_sp->avgPow));
    g_sp->speechFrames = 0;
    InterlockedExchange(&g_sp->cmd, 1);     // le plugin remet aussi sa moyenne à zéro
    SaveVoice();
    SetEqNote(L"Voix moyenne effacée : l'analyse repart de zéro.");
}

static float StrX0() { return (float)kRcEqStr.left + 54.0f; }
static float StrX1() { return (float)kRcEqStr.right - 62.0f; }

// Force de l'Auto-EQ : 0..100 %, par pas de 10
static void SetStrengthFromX(int px)
{
    int x, y;
    ToLogical(px, 0, &x, &y);
    float v = ((float)x - StrX0()) / (StrX1() - StrX0()) * 100.0f;
    int a = (int)(floorf(v / 10.0f + 0.5f)) * 10;
    g_auto = std::max(0, std::min(100, a));
    Redraw();
}


// ---------------------------------------------------------------------------
// Courbe : affichée ou masquée (masquée = aucune analyse dans audiodg, aucun minuteur)
// ---------------------------------------------------------------------------
static void ToggleCurve()
{
    g_showCurve = g_showCurve ? 0 : 1;
    if (!g_showCurve) {
        g_liveInit = false; g_liveA = 0.0f; g_eqFresh = false;
        if (g_sp && g_sp->speechFrames != g_lastSavedFrames) SaveVoice();
    }
    SaveEqPrefs();
    g_hot = 0; g_down = 0;
    ApplyLayout();
    UpdateEqTimer();
}

// ---------------------------------------------------------------------------
// Presets d'égaliseur : les 20 gains, mémorisés par nom dans HKLM\SOFTWARE\SpectrAPO\EqPresets
// ---------------------------------------------------------------------------
static const wchar_t kPresetKey[] = L"SOFTWARE\\SpectrAPO\\EqPresets";

static std::vector<std::wstring> ListPresets()
{
    std::vector<std::wstring> v;
    HKEY k = nullptr;
    if (RegOpenKeyExW(HKEY_LOCAL_MACHINE, kPresetKey, 0, KEY_READ, &k) != ERROR_SUCCESS) return v;
    for (DWORD i = 0;; ++i) {
        wchar_t nm[256]; DWORD cn = 256, type = 0, cb = 0;
        LONG r = RegEnumValueW(k, i, nm, &cn, nullptr, &type, nullptr, &cb);
        if (r == ERROR_NO_MORE_ITEMS) break;
        if (r != ERROR_SUCCESS) continue;
        if (type == REG_BINARY && cb == sizeof(float) * EQ_BANDS) v.push_back(nm);
    }
    RegCloseKey(k);
    std::sort(v.begin(), v.end(), [](const std::wstring& a, const std::wstring& b) { return lstrcmpiW(a.c_str(), b.c_str()) < 0; });
    return v;
}

static bool SavePreset(const wchar_t* name, const float* gains)
{
    HKEY k = nullptr;
    if (RegCreateKeyExW(HKEY_LOCAL_MACHINE, kPresetKey, 0, nullptr, 0, KEY_ALL_ACCESS, nullptr, &k, nullptr) != ERROR_SUCCESS) return false;
    LONG r = RegSetValueExW(k, name, 0, REG_BINARY, (const BYTE*)gains, sizeof(float) * EQ_BANDS);
    RegCloseKey(k);
    return r == ERROR_SUCCESS;
}

static bool LoadPresetGains(const wchar_t* name, float* gains)
{
    HKEY k = nullptr;
    if (RegOpenKeyExW(HKEY_LOCAL_MACHINE, kPresetKey, 0, KEY_READ, &k) != ERROR_SUCCESS) return false;
    DWORD cb = sizeof(float) * EQ_BANDS, type = 0;
    LONG r = RegQueryValueExW(k, name, nullptr, &type, (BYTE*)gains, &cb);
    RegCloseKey(k);
    if (r != ERROR_SUCCESS || type != REG_BINARY || cb != sizeof(float) * EQ_BANDS) return false;
    for (int i = 0; i < EQ_BANDS; ++i) {
        if (!(gains[i] == gains[i])) gains[i] = 0.0f;
        gains[i] = std::max(-EQ_GAIN_MAX, std::min(EQ_GAIN_MAX, gains[i]));
    }
    return true;
}

static bool DeletePresetValue(const wchar_t* name)
{
    HKEY k = nullptr;
    if (RegOpenKeyExW(HKEY_LOCAL_MACHINE, kPresetKey, 0, KEY_SET_VALUE, &k) != ERROR_SUCCESS) return false;
    LONG r = RegDeleteValueW(k, name);
    RegCloseKey(k);
    return r == ERROR_SUCCESS;
}

// Nom du preset choisi : mémorisé (HKLM\SOFTWARE\SpectrAPO\EqPresetCur) pour le réafficher au lancement suivant.
static void SavePresetCurName(const wchar_t* name)
{
    HKEY k = nullptr;
    if (RegCreateKeyExW(HKEY_LOCAL_MACHINE, L"SOFTWARE\\SpectrAPO", 0, nullptr, 0, KEY_ALL_ACCESS, nullptr, &k, nullptr) != ERROR_SUCCESS) return;
    if (name && name[0]) RegSetValueExW(k, L"EqPresetCur", 0, REG_SZ, (const BYTE*)name, (DWORD)((lstrlenW(name) + 1) * sizeof(wchar_t)));
    else RegDeleteValueW(k, L"EqPresetCur");
    RegCloseKey(k);
}

// Au lancement : si le preset mémorisé existe encore et que les gains actuels de l'égaliseur sont ceux de ce preset, on le remet comme preset courant
// (sinon la carte affiche « Aucun preset » alors que ses réglages sont bien chargés).
static void RestorePresetCur()
{
    g_presetCur.clear();
    if (g_eqSlot < 0) return;
    wchar_t name[64] = {};
    HKEY k = nullptr;
    if (RegOpenKeyExW(HKEY_LOCAL_MACHINE, L"SOFTWARE\\SpectrAPO", 0, KEY_READ, &k) != ERROR_SUCCESS) return;
    DWORD cb = sizeof(name) - sizeof(wchar_t), type = 0;
    const bool ok = RegQueryValueExW(k, L"EqPresetCur", nullptr, &type, (BYTE*)name, &cb) == ERROR_SUCCESS && type == REG_SZ;
    RegCloseKey(k);
    if (!ok || !name[0]) return;
    float gains[EQ_BANDS];
    if (!LoadPresetGains(name, gains)) return;   // preset supprimé entre-temps
    for (int b = 0; b < EQ_BANDS; ++b)
        if (fabsf(BandGain(b) - gains[b]) > 0.06f) return;   // réglages modifiés depuis : ce n'est plus ce preset
    g_presetCur = name;
}

// --- vue « paramètres » ---
static void OpenDetail(int k)
{
    if (k < 0 || k >= 11 || *BuiltinSlotVar(k) < 0) return;   // plugin introuvable : rien à régler
    g_detail = k; g_hot = 0; g_down = 0; g_dragSl = -1; g_dragBand = -1; g_micOpen = false; g_ordOpen = false; g_ordFrom = -1; MixOpenClose(false);
    const bool wantEq = (k == 1);
    if (g_eqOpen != wantEq) { g_eqOpen = wantEq; g_eqNote.clear(); }
    ApplyLayout();
    UpdateEqTimer();
    Redraw();
}
static void CloseDetail()
{
    g_detail = -1; g_hot = 0; g_down = 0; g_dragSl = -1; g_dragBand = -1;
    if (g_eqOpen) { g_eqOpen = false; g_eqNote.clear(); }
    ApplyLayout();
    UpdateEqTimer();
    Redraw();
}
static float ParVal(int k, const ParDesc& d)
{
    const int slot = *BuiltinSlotVar(k);
    if (slot < 0 || !g_sh) return d.def;
    float v = g_sh->slots[slot].params[d.idx];
    if (!(v == v)) v = d.def;
    return v < d.mn ? d.mn : (v > d.mx ? d.mx : v);
}
static void SetParamValue(int k, int i, float v)
{
    int n = 0; const ParDesc* d = DetailPars(k, &n);
    const int slot = *BuiltinSlotVar(k);
    if (!d || i < 0 || i >= n || slot < 0 || !g_sh) return;
    const ParDesc& p = d[i];
    v = p.mn + roundf((v - p.mn) / p.step) * p.step;
    if (v < p.mn) v = p.mn;
    if (v > p.mx) v = p.mx;
    g_sh->slots[slot].params[p.idx] = v;
    if (k == 4) g_sh->slots[slot].params[2] = (i == 1) ? 1.0f : 0.0f;   // Pitch : le curseur touché devient le réglage appliqué
    Redraw();
}
static void SliderRange(int i, float* x0, float* x1)
{
    *x0 = (float)kRcPar[i].left + 28.0f; *x1 = (float)kRcPar[i].right - 28.0f;
}
static void SetSliderFromPx(int i, int px)
{
    int n = 0; const ParDesc* d = DetailPars(g_detail, &n);
    if (!d || i < 0 || i >= n) return;
    int lx, ly; ToLogical(px, 0, &lx, &ly);
    float x0, x1; SliderRange(i, &x0, &x1);
    float f = ((float)lx - x0) / (x1 - x0);
    f = f < 0.0f ? 0.0f : (f > 1.0f ? 1.0f : f);
    SetParamValue(g_detail, i, d[i].mn + f * (d[i].mx - d[i].mn));
}
static void StepSlider(int i, int dir)
{
    int n = 0; const ParDesc* d = DetailPars(g_detail, &n);
    if (!d || i < 0 || i >= n) return;
    const float st = d[i].step * ((d[i].mx - d[i].mn) > 200.0f ? 5.0f : 1.0f);
    SetParamValue(g_detail, i, ParVal(g_detail, d[i]) + dir * st);
}
static void ResetDetailDefaults()
{
    int n = 0; const ParDesc* d = DetailPars(g_detail, &n);
    const int slot = g_detail >= 0 ? *BuiltinSlotVar(g_detail) : -1;
    if (!d || slot < 0 || !g_sh) return;
    for (int i = 0; i < n; ++i) g_sh->slots[slot].params[d[i].idx] = d[i].def;
    if (g_detail == 4) g_sh->slots[slot].params[2] = 0.0f;
    Redraw();
}

// Appelée toutes les 50 ms
static void EqTick()
{
    if (g_eqAnimOn && g_eqSlot >= 0) {
        bool more = false;
        for (int k = 0; k < EQ_BANDS; ++k) {
            float cur = g_sh->slots[g_eqSlot].params[k], d = g_eqAnimT[k] - cur;
            if (!(cur == cur)) cur = 0.0f;
            if (fabsf(d) < 0.08f) cur = g_eqAnimT[k];
            else { cur += d * 0.3f; more = true; }
            g_sh->slots[g_eqSlot].params[k] = cur;
        }
        g_eqAnimOn = more;
    }
    if (!CurveOn()) { UpdateEqTimer(); return; }   // panneau fermé / courbe masquée / fenêtre cachée : rien à faire (et le plugin n'analyse plus)
    if (!g_sp) return;
    EqPing();
    static int s_kaTick = 0;
    if (++s_kaTick >= 40) { s_kaTick = 0; KeepAliveSync(true); }   // toutes les 2 s : micro changé, flux tombé
    DWORD age = GetTickCount() - (DWORD)g_sp->heartbeat;
    g_eqFresh = g_sp->heartbeat != 0 && age < 6000;   // 6 s : on peut faire une pause entre deux phrases sans voir « En attente du micro »
    bool speaking = g_eqFresh && g_sp->speaking;
    for (int p = 0; p < EQ_NPTS; ++p) {
        float t = g_sp->live[p];
        if (!(t == t)) t = -60.0f;
        g_liveS[p] = g_liveInit ? g_liveS[p] + 0.45f * (t - g_liveS[p]) : t;
    }
    g_liveInit = true;
    g_liveA += ((speaking ? 1.0f : 0.0f) - g_liveA) * 0.25f;
    if (++g_saveTick >= 200) {            // toutes les 10 s : la voix moyenne est mémorisée pour la prochaine session
        g_saveTick = 0;
        if (g_sp->speechFrames != g_lastSavedFrames) SaveVoice(true);   // en arrière-plan : l'interface ne se fige pas
    }
}

// --- primitives de dessin ---
static void RoundPath(GraphicsPath& p, RectF r, float rad)
{
    float d = rad * 2;
    p.AddArc(r.X, r.Y, d, d, 180, 90);
    p.AddArc(r.GetRight() - d, r.Y, d, d, 270, 90);
    p.AddArc(r.GetRight() - d, r.GetBottom() - d, d, d, 0, 90);
    p.AddArc(r.X, r.GetBottom() - d, d, d, 90, 90);
    p.CloseFigure();
}
static void FillRound(Graphics& g, RectF r, float rad, Color c)
{
    GraphicsPath p; RoundPath(p, r, rad);
    SolidBrush b(c);
    g.FillPath(&b, &p);
}
// Polices GDI+ créées une seule fois (créer une police à chaque texte dessiné coûte cher en processeur)
struct FontEntry { float px; bool bold; Font* font; };
static std::vector<FontEntry> g_fontCache;
// Formats de texte GDI+ réutilisés (un StringFormat était créé puis détruit à CHAQUE texte dessiné : des centaines de fois par image)
static StringFormat*          g_sfCache[3][3][2] = {};   // [alignement horizontal][alignement vertical][retour à la ligne]
static const StringFormat* CachedSf(StringAlignment h, StringAlignment v, bool wrap)
{
    const int ih = (int)h, iv = (int)v;
    if (ih < 0 || ih > 2 || iv < 0 || iv > 2) return nullptr;
    StringFormat*& sf = g_sfCache[ih][iv][wrap ? 1 : 0];
    if (!sf) {
        sf = new StringFormat();
        sf->SetAlignment(h); sf->SetLineAlignment(v);
        sf->SetTrimming(StringTrimmingEllipsisCharacter);
        if (!wrap) sf->SetFormatFlags(StringFormatFlagsNoWrap);
    }
    return sf;
}
static FontFamily*            g_fontFamily = nullptr;
static FontFamily*            g_monoFamily = nullptr;   // Consolas (tableau « Écart vs cible »)
static Font*                  g_monoFont = nullptr;
static const Font* CachedFont(float px, bool bold)
{
    for (const FontEntry& e : g_fontCache) if (e.px == px && e.bold == bold) return e.font;
    if (!g_fontFamily) g_fontFamily = new FontFamily(L"Segoe UI");
    Font* f = new Font(g_fontFamily, px, bold ? FontStyleBold : FontStyleRegular, UnitPixel);
    g_fontCache.push_back({ px, bold, f });
    return f;
}
static void FreeFontCache()   // à appeler avant GdiplusShutdown
{
    for (FontEntry& e : g_fontCache) delete e.font;
    g_fontCache.clear();
    delete g_fontFamily; g_fontFamily = nullptr;
    delete g_monoFont; g_monoFont = nullptr;
    delete g_monoFamily; g_monoFamily = nullptr;
    for (auto& a : g_sfCache) for (auto& b : a) for (StringFormat*& sf : b) { delete sf; sf = nullptr; }
}

static void Txt(Graphics& g, const wchar_t* t, float px, bool bold, Color c, RectF r,
                StringAlignment h = StringAlignmentNear, StringAlignment v = StringAlignmentCenter, bool wrap = false)
{
    const Font* f = CachedFont(px, bold);
    const StringFormat* sf = CachedSf(h, v, wrap);
    SolidBrush b(c);
    g.DrawString(t, -1, f, r, sf, &b);
}

static const Color cBg(255, 50, 46, 104), cCard(42, 255, 255, 255), cText(255, 248, 247, 252), cMuted(255, 184, 180, 214),
                   cAccent(255, 245, 166, 35), cGreen(255, 74, 222, 128), cRed(255, 239, 68, 68);
static const Color cIconOn(240, 255, 255, 255), cIconOff(125, 255, 255, 255);   // logos : blancs, sans rond autour
// couleur d'accent de chaque plugin (barre en haut à gauche de la carte), dans l'ordre des cartes : Gain, Égaliseur, Reverb, Delay, Pitch, De-esser, Compresseur, Noise Gate, Suppression du bruit, Mégaphone, Vibrato
static const Color cYellow(255, 242, 198, 109);   // #F2C66D
static const Color kPlugCol[11] = { cYellow, cYellow, cYellow, cYellow, cYellow, cYellow, cYellow, cYellow, cYellow, cYellow, cYellow };

// style : 0 normal, 1 principal (accent), 2 danger
static void DrawBtn(Graphics& g, int id, const wchar_t* text, int style)
{
    const RECT& r = *BtnRect(id);
    bool en = IsEnabled(id), hot = en && g_hot == id, down = hot && g_down == id;
    Color fill, tc;
    if (!en)              { fill = Color(22, 255, 255, 255);  tc = Color(120, 255, 255, 255); }
    else if (style == 1)  { fill = down ? Color(255, 214, 138, 18) : hot ? Color(255, 255, 190, 80) : cAccent; tc = Color(255, 255, 255, 255); }
    else if (style == 3)  { fill = down ? Color(255, 205, 165, 80) : hot ? Color(255, 249, 214, 140) : cYellow; tc = Color(255, 44, 38, 80); }   // jaune #F2C66D (Ajouter un plugin)
    else                  { fill = down ? Color(24, 255, 255, 255) : hot ? Color(80, 255, 255, 255) : cCard;
                            tc = style == 2 ? Color(255, 255, 150, 150) : cText; }
    FillRound(g, RF(r), 12, fill);
    Txt(g, text, 14, true, tc, RF(r), StringAlignmentCenter);
}

static void DrawMicIcon(Graphics& g, float x, float y, Pen& pen, const Color* capCol = nullptr)   // capCol : couleur du haut du micro (le reste garde la couleur du stylo)
{
    GraphicsPath cap; RoundPath(cap, RectF(x - 5, y - 17, 10, 19), 5);
    if (capCol) { Pen cp(*capCol, pen.GetWidth()); cp.SetStartCap(LineCapRound); cp.SetEndCap(LineCapRound); g.DrawPath(&cp, &cap); }
    else g.DrawPath(&pen, &cap);
    g.DrawArc(&pen, x - 10, y - 8, 20.0f, 20.0f, 0.0f, 180.0f);
    g.DrawLine(&pen, x, y + 12, x, y + 17);
    g.DrawLine(&pen, x - 6, y + 17, x + 6, y + 17);
}

static void DrawGainLogoAt(Graphics& g, float cx, float cy, float sc, Color ic);
// Logo du Gain : 8 barres verticales arrondies (hautes au milieu, basses aux bords), repris du dessin fourni (990 x 895 px)
static void DrawGainButton(Graphics& g)
{
    bool en = IsEnabled(B_GAIN), on = g_gainSlot >= 0 && g_sh && g_sh->slots[g_gainSlot].enabled;
    bool hot = en && g_hot == B_GAIN, down = hot && g_down == B_GAIN;
    (void)hot;
    float cx = (float)kGainCx, cy = (float)kGainCy, r = (float)kGainR - (down ? 2.0f : 0.0f);
    DrawGainLogoAt(g, cx, cy, 1.1f * kGainR / 50.0f, on ? cIconOn : cIconOff);
    (void)r;
}
static void DrawGainLogoAt(Graphics& g, float cx, float cy, float sc, Color ic)
{
    GraphicsState st = g.Save();
    g.TranslateTransform(cx, cy);
    g.ScaleTransform(sc, sc);
    // { gauche, haut, bas } en pixels du dessin ; largeur d'une barre = 61 px ; centre du dessin = (507.5 ; 454)
    static const float bars[8][3] = { { 158, 388, 531 }, { 250, 340, 591 }, { 342, 273, 634 }, { 434, 207, 701 },
                                      { 527, 139, 769 }, { 619, 234, 663 }, { 704, 300, 590 }, { 796, 388, 488 } };
    const float k = 0.075f;   // 1 px du dessin = 0,075 unité (le logo mesure environ 52 x 47 unités)
    for (int i = 0; i < 8; ++i) {
        const float x = (bars[i][0] - 507.5f) * k, y = (bars[i][1] - 454.0f) * k;
        FillRound(g, RectF(x, y, 61.0f * k, (bars[i][2] - bars[i][1]) * k), 1.0f, ic);
    }
    g.Restore(st);
}

static void DrawChevron(Graphics& g, float x, float y, bool white = false)
{
    Pen p(white ? cText : cMuted, 2.0f); p.SetStartCap(LineCapRound); p.SetEndCap(LineCapRound); p.SetLineJoin(LineJoinRound);
    PointF pts[3] = { PointF(x - 5, y - 2), PointF(x, y + 3), PointF(x + 5, y - 2) };
    g.DrawLines(&p, pts, 3);
}

// logo de l'égaliseur (centre cx, cy ; sc = échelle, 0,68 = taille de la carte)
static void DrawEqLogoAt(Graphics& g, float cx, float cy, float sc, bool on)
{
    // logo : 4 curseurs verticaux, boutons ronds de tailles différentes (boutons blancs si actif)
    GraphicsState st = g.Save();
    g.TranslateTransform(cx, cy);
    g.ScaleTransform(sc, sc);
    const float tx[4] = { -27.0f, -9.0f, 9.0f, 27.0f };
    const float ky[4] = { 17.0f, 3.0f, -10.0f, 3.0f };
    const float kr[4] = { 8.5f, 5.5f, 8.5f, 5.5f };
    Color knob = on ? cIconOn : cIconOff;
    const Color trackC(on ? 95 : 55, 255, 255, 255);
    for (int i = 0; i < 4; ++i) FillRound(g, RectF(tx[i] - 3.0f, -32.0f, 6.0f, 64.0f), 3.0f, trackC);
    // petits repères (comme sur le modèle) : un trait au-dessus du 1er bouton, un carré sous le 3e
    FillRound(g, RectF(tx[0] - 2.0f, ky[0] - kr[0] - 15.0f, 4.0f, 10.0f), 1.5f, knob);
    FillRound(g, RectF(tx[2] - 2.0f, ky[2] + kr[2] + 4.0f, 4.0f, 4.0f), 1.5f, knob);
    for (int i = 0; i < 4; ++i) {
        SolidBrush kb(knob);
        g.FillEllipse(&kb, tx[i] - kr[i], ky[i] - kr[i], kr[i] * 2, kr[i] * 2);
    }
    g.Restore(st);
}
static void DrawEqButton(Graphics& g)
{
    const bool on = g_eqSlot >= 0 && g_sh && g_sh->slots[g_eqSlot].enabled;
    DrawEqLogoAt(g, (float)kEqCx, (float)kEqCy, kEqR / 50.0f, on);
}

// Logo de la Reverb : 5 arcs concentriques (cx, cy, rayon extérieur, rayon intérieur), repris du dessin fourni (352 x 610 px)
static void DrawRevButton(Graphics& g)
{
    bool en = IsEnabled(B_REV), on = g_revSlot >= 0 && g_sh && g_sh->slots[g_revSlot].enabled;
    bool hot = en && g_hot == B_REV, down = hot && g_down == B_REV;
    float cx = (float)kRevCx, cy = (float)kRevCy, r = (float)kRevR - (down ? 2.0f : 0.0f);

    static const float arcs[5][3] = { { 434.0f, 376.0f, 321.0f }, { 444.0f, 278.0f, 232.0f }, { 452.0f, 197.0f, 161.0f },
                                      { 458.0f, 133.0f, 106.0f }, { 462.5f, 85.5f, 68.5f } };
    GraphicsState st = g.Save();
    g.TranslateTransform(cx, cy + 1.0f);
    const float sc = (r * 1.30f) / 752.0f;       // le logo (752 px de large) occupe ~65 % du bouton
    g.ScaleTransform(sc, sc);
    g.TranslateTransform(-464.0f, -363.0f);      // centre du dessin
    Color ic = on ? cIconOn : cIconOff;
    for (int i = 0; i < 5; ++i) {
        const float acy = arcs[i][0], ro = arcs[i][1], ri = arcs[i][2];
        const float rm = (ro + ri) * 0.5f;
        Pen pen(ic, ro - ri);
        pen.SetStartCap(LineCapFlat); pen.SetEndCap(LineCapFlat);
        g.DrawArc(&pen, 464.0f - rm, acy - rm, rm * 2, rm * 2, 145.0f, 250.0f);   // de 145° à 35° (par le haut), bouts coupés en biais
    }
    g.Restore(st);
}

// Logo du Delay : 3 cercles qui se chevauchent, les zones communes sont évidées (remplissage « alternate »).
// Mesures prises sur le dessin fourni (cx, cy, rayon) ; le dessin occupe 187..814 x 143..770 px.
static void DrawDelButton(Graphics& g)
{
    bool en = IsEnabled(B_DEL), on = g_delSlot >= 0 && g_sh && g_sh->slots[g_delSlot].enabled;
    bool hot = en && g_hot == B_DEL, down = hot && g_down == B_DEL;
    float cx = (float)kDelCx, cy = (float)kDelCy, r = (float)kDelR - (down ? 2.0f : 0.0f);

    static const float circ[3][3] = { { 590.3f, 366.0f, 223.3f }, { 418.2f, 536.2f, 171.2f }, { 307.2f, 651.3f, 119.1f } };
    GraphicsState st = g.Save();
    g.TranslateTransform(cx, cy);
    const float sc = (r * 1.22f) / 627.0f;       // le logo (627 px de large) occupe ~61 % du bouton
    g.ScaleTransform(sc, sc);
    g.TranslateTransform(-500.5f, -456.5f);      // centre du dessin
    GraphicsPath path(FillModeAlternate);
    for (int i = 0; i < 3; ++i) path.AddEllipse(circ[i][0] - circ[i][2], circ[i][1] - circ[i][2], circ[i][2] * 2, circ[i][2] * 2);
    SolidBrush ic(on ? cIconOn : cIconOff);
    g.FillPath(&ic, &path);
    g.Restore(st);
}

// Logo du Mégaphone : cône + poignée + deux ondes sonores.
static void DrawMegButton(Graphics& g)
{
    bool en = IsEnabled(B_MEG), on = g_megSlot >= 0 && g_sh && g_sh->slots[g_megSlot].enabled;
    bool hot = en && g_hot == B_MEG, down = hot && g_down == B_MEG;
    float cx = (float)kMegCx, cy = (float)kMegCy, r = (float)kMegR - (down ? 2.0f : 0.0f);

    const Color ic = on ? cIconOn : cIconOff;
    GraphicsState st = g.Save();
    g.TranslateTransform(cx - r * 0.12f, cy);
    const float sc = r * 0.60f;
    g.ScaleTransform(sc, sc);
    const PointF body[6] = { PointF(-0.85f, -0.20f), PointF(-0.35f, -0.20f), PointF(0.30f, -0.66f),
                             PointF(0.30f, 0.66f),   PointF(-0.35f, 0.20f),  PointF(-0.85f, 0.20f) };
    const PointF handle[4] = { PointF(-0.68f, 0.20f), PointF(-0.42f, 0.20f), PointF(-0.34f, 0.72f), PointF(-0.58f, 0.72f) };
    SolidBrush fill(ic);
    g.FillPolygon(&fill, body, 6);
    g.FillPolygon(&fill, handle, 4);
    Pen wave(ic, 0.16f);
    wave.SetStartCap(LineCapRound); wave.SetEndCap(LineCapRound);
    g.DrawArc(&wave, 0.38f - 0.40f, -0.40f, 0.80f, 0.80f, -42.0f, 84.0f);
    g.DrawArc(&wave, 0.38f - 0.72f, -0.72f, 1.44f, 1.44f, -42.0f, 84.0f);
    g.Restore(st);
}

static std::wstring HotkeyText(UINT mods, UINT vk);


// Logo du Vibrato : deux ondes qui se croisent (une grande, une petite)
static void DrawVibButton(Graphics& g)
{
    bool en = IsEnabled(B_VIB), on = g_vibSlot >= 0 && g_sh && g_sh->slots[g_vibSlot].enabled;
    bool hot = en && g_hot == B_VIB, down = hot && g_down == B_VIB;
    float cx = (float)kVibCx, cy = (float)kVibCy, r = (float)kVibR - (down ? 2.0f : 0.0f);

    Color ic = on ? cIconOn : cIconOff;
    Pen wave(ic, 2.8f);
    wave.SetStartCap(LineCapRound); wave.SetEndCap(LineCapRound); wave.SetLineJoin(LineJoinRound);
    // deux ondes qui se croisent : une grande (la voix) et une petite, plus lente et en opposition de phase
    PointF wBig[48], wSml[48];
    const int n = 48;
    for (int i = 0; i < n; ++i) {
        float t = (float)i / (float)(n - 1);
        float x = cx + (t - 0.5f) * r * 1.30f;
        wBig[i] = PointF(x, cy - sinf(6.2831853f * (1.15f * t + 0.10f) - 0.9f) * r * 0.44f);
        wSml[i] = PointF(x, cy + sinf(6.2831853f * (0.85f * t + 0.05f) + 0.2f) * r * 0.17f);
    }
    g.DrawLines(&wave, wBig, n);
    g.DrawLines(&wave, wSml, n);
}

// Logo du Pitch : une onde dont la fréquence augmente (grave à gauche -> aiguë à droite)
static void DrawPitButton(Graphics& g)
{
    bool en = IsEnabled(B_PIT), on = g_pitSlot >= 0 && g_sh && g_sh->slots[g_pitSlot].enabled;
    bool hot = en && g_hot == B_PIT, down = hot && g_down == B_PIT;
    float cx = (float)kPitCx, cy = (float)kPitCy, r = (float)kPitR - (down ? 2.0f : 0.0f);

    Color ic = on ? cIconOn : cIconOff;
    Pen wave(ic, 2.8f);
    wave.SetStartCap(LineCapRound); wave.SetEndCap(LineCapRound); wave.SetLineJoin(LineJoinRound);
    PointF pts[64];
    const int n = 64;
    for (int i = 0; i < n; ++i) {
        float t = (float)i / (float)(n - 1);
        float ph = 6.2831853f * (0.9f * t + 1.5f * t * t);   // la fréquence augmente le long de la courbe
        float env = 0.55f + 0.45f * sinf(3.14159265f * t);   // amplitude plus petite aux deux bouts
        pts[i] = PointF(cx + (t - 0.5f) * r * 1.34f, cy - sinf(ph) * r * 0.34f * env);
    }
    g.DrawLines(&wave, pts, n);
}

// Logo du De-esser : des barres (les « s » aiguës) dont les plus hautes sont coupées par une ligne (le seuil)
static void DrawDesButton(Graphics& g)
{
    bool en = IsEnabled(B_DES), on = g_desSlot >= 0 && g_sh && g_sh->slots[g_desSlot].enabled;
    bool hot = en && g_hot == B_DES, down = hot && g_down == B_DES;
    float cx = (float)kDesCx, cy = (float)kDesCy, r = (float)kDesR - (down ? 2.0f : 0.0f);

    Color ic = on ? cIconOn : cIconOff;
    static const float hgt[5] = { 0.40f, 0.70f, 1.00f, 0.80f, 0.45f };   // hauteur des barres (1 = plein)
    const float bw = r * 0.15f, step = r * 0.27f, hmax = r * 1.05f;
    const float thrY = cy + hmax * 0.5f - hmax * 0.62f;                   // ligne du seuil
    SolidBrush bar(ic);
    for (int i = 0; i < 5; ++i) {
        const float x = cx + (i - 2) * step - bw * 0.5f;
        const float top = std::max(cy + hmax * 0.5f - hmax * hgt[i], thrY);   // la barre est coupée au niveau du seuil
        FillRound(g, RectF(x, top, bw, cy + hmax * 0.5f - top), bw * 0.4f, ic);
    }
    Pen thr(ic, 1.6f);
    thr.SetDashStyle(DashStyleDash);
    g.DrawLine(&thr, cx - r * 0.62f, thrY, cx + r * 0.62f, thrY);
}

// Logo du Compresseur : une onde écrasée entre deux flèches (le haut et le bas sont poussés vers le centre)
static void DrawCompButton(Graphics& g)
{
    bool en = IsEnabled(B_COMP), on = g_compSlot >= 0 && g_sh && g_sh->slots[g_compSlot].enabled;
    bool hot = en && g_hot == B_COMP, down = hot && g_down == B_COMP;
    float cx = (float)kCompCx, cy = (float)kCompCy, r = (float)kCompR - (down ? 2.0f : 0.0f);

    Color ic = on ? cIconOn : cIconOff;
    Pen pen(ic, 2.2f);
    pen.SetStartCap(LineCapRound); pen.SetEndCap(LineCapRound); pen.SetLineJoin(LineJoinRound);
    // flèche du haut (vers le bas) et flèche du bas (vers le haut)
    g.DrawLine(&pen, cx, cy - r * 0.82f, cx, cy - r * 0.40f);
    g.DrawLine(&pen, cx - r * 0.22f, cy - r * 0.58f, cx, cy - r * 0.38f);
    g.DrawLine(&pen, cx + r * 0.22f, cy - r * 0.58f, cx, cy - r * 0.38f);
    g.DrawLine(&pen, cx, cy + r * 0.82f, cx, cy + r * 0.40f);
    g.DrawLine(&pen, cx - r * 0.22f, cy + r * 0.58f, cx, cy + r * 0.38f);
    g.DrawLine(&pen, cx + r * 0.22f, cy + r * 0.58f, cx, cy + r * 0.38f);
    // onde au milieu (courte : elle a été compressée)
    PointF pts[25];
    for (int i = 0; i < 25; ++i) {
        const float t = (float)i / 24.0f;
        const float env = sinf(3.14159265f * t);
        pts[i] = PointF(cx + (t - 0.5f) * r * 1.5f, cy - r * 0.22f * env * sinf(6.2831853f * 2.0f * t));
    }
    g.DrawLines(&pen, pts, 25);
}

// Logo du Noise Gate : une onde dont le début (le bruit de fond, petit) reste DANS la bande du seuil et est grisé,
// et dont la fin (la voix, grande) dépasse la bande : tout ce qui est sous les deux lignes pointillées est coupé
static void DrawNgButton(Graphics& g)
{
    bool en = IsEnabled(B_NG), on = g_ngSlot >= 0 && g_sh && g_sh->slots[g_ngSlot].enabled;
    bool hot = en && g_hot == B_NG, down = hot && g_down == B_NG;
    float cx = (float)kNgCx, cy = (float)kNgCy, r = (float)kNgR - (down ? 2.0f : 0.0f);

    Color ic = on ? cIconOn : cIconOff;
    Color dim = Color(on ? 130 : 80, 255, 255, 255);
    const float x0 = cx - r * 0.72f, x1 = cx + r * 0.72f, band = r * 0.20f;   // la bande du seuil : cy +/- band
    // lignes du seuil (en haut et en bas)
    Pen thr(Color(on ? 255 : 150, 255, 255, 255), 1.5f);   // lignes du seuil : blanches
    thr.SetDashStyle(DashStyleDash);
    g.DrawLine(&thr, x0, cy - band, x1, cy - band);
    g.DrawLine(&thr, x0, cy + band, x1, cy + band);
    // onde : bruit (petite amplitude, grisé) puis voix (grande amplitude, blanche)
    const int n = 40;
    PointF pn[n], pv[n];
    int nn = 0, nv = 0;
    for (int i = 0; i < n; ++i) {
        const float t = (float)i / (float)(n - 1);
        const float x = x0 + (x1 - x0) * t;
        if (t < 0.42f) {
            pn[nn++] = PointF(x, cy + sinf(6.2831853f * 5.5f * t) * band * 0.55f);
        } else {
            const float u = (t - 0.42f) / 0.58f;
            const float env = sinf(3.14159265f * std::min(1.0f, u * 1.15f));
            pv[nv++] = PointF(x, cy - sinf(6.2831853f * 2.2f * u) * r * 0.62f * env);
        }
    }
    Pen pDim(dim, 2.0f);
    pDim.SetStartCap(LineCapRound); pDim.SetEndCap(LineCapRound); pDim.SetLineJoin(LineJoinRound);
    g.DrawLines(&pDim, pn, nn);
    Pen pVox(ic, 2.2f);
    pVox.SetStartCap(LineCapRound); pVox.SetEndCap(LineCapRound); pVox.SetLineJoin(LineJoinRound);
    if (nv > 1) g.DrawLines(&pVox, pv, nv);
}

// Logo de la Suppression du bruit : à gauche une onde parasite (petite, irrégulière, grisée), à droite la même voix nettoyée (sinusoïde blanche)
static void DrawNsButton(Graphics& g)
{
    bool en = IsEnabled(B_NS), on = g_nsSlot >= 0 && g_sh && g_sh->slots[g_nsSlot].enabled;
    bool hot = en && g_hot == B_NS, down = hot && g_down == B_NS;
    float cx = (float)kNsCx, cy = (float)kNsCy, r = (float)kNsR - (down ? 2.0f : 0.0f);

    Color ic = on ? cIconOn : cIconOff;
    Color dim = Color(on ? 130 : 80, 255, 255, 255);
    const float x0 = cx - r * 0.72f, x1 = cx + r * 0.72f;
    const int n = 48;
    PointF pn[n], pv[n];
    int nn = 0, nv = 0;
    for (int i = 0; i < n; ++i) {
        const float t = (float)i / (float)(n - 1);
        const float x = x0 + (x1 - x0) * t;
        if (t < 0.46f) {   // bruit : somme de sinus incommensurables (aspect aléatoire, toujours le même dessin)
            const float a = sinf(6.2831853f * 11.0f * t) * 0.55f + sinf(6.2831853f * 17.3f * t + 1.0f) * 0.35f + sinf(6.2831853f * 29.1f * t + 2.0f) * 0.25f;
            pn[nn++] = PointF(x, cy + a * r * 0.30f);
        } else {           // voix nettoyée
            const float u = (t - 0.46f) / 0.54f;
            pv[nv++] = PointF(x, cy - sinf(6.2831853f * 1.5f * u) * r * 0.45f);
        }
    }
    Pen pDim(dim, 1.6f);
    pDim.SetStartCap(LineCapRound); pDim.SetEndCap(LineCapRound); pDim.SetLineJoin(LineJoinRound);
    g.DrawLines(&pDim, pn, nn);
    Pen pVox(ic, 2.4f);
    pVox.SetStartCap(LineCapRound); pVox.SetEndCap(LineCapRound); pVox.SetLineJoin(LineJoinRound);
    if (nv > 1) g.DrawLines(&pVox, pv, nv);
}

static void (*const kIconFn[11])(Graphics&) = { DrawGainButton, DrawEqButton, DrawRevButton, DrawDelButton, DrawPitButton, DrawDesButton,
                                                 DrawCompButton, DrawNgButton, DrawNsButton, DrawMegButton, DrawVibButton };

static float TextW(Graphics& g, const wchar_t* t, float px, bool bold)
{
    StringFormat sf(StringFormat::GenericTypographic());
    RectF bb;
    g.MeasureString(t, -1, CachedFont(px, bold), PointF(0, 0), &sf, &bb);
    return bb.Width;
}

// Valeur principale affichée en gros sur la carte (nombre + petite unité)
static void CardSummary(int k, wchar_t* v, size_t n, const wchar_t** unit)
{
    const int s = *BuiltinSlotVar(k);
    *unit = L""; v[0] = 0;
    if (s < 0 || !g_sh) return;
    const float* p = g_sh->slots[s].params;
    auto fin = [](float x, float d) { return x == x ? x : d; };
    switch (k) {
    case 0: StringCchPrintfW(v, n, L"%+.1f", std::min(20.0f, std::max(-20.0f, fin(p[0], 0.0f)))); *unit = L"DB"; break;
    case 1: StringCchCopyW(v, n, g_presetCur.empty() ? TR(L"Aucun preset") : g_presetCur.c_str()); break;   // nom du preset choisi
    case 2: StringCchPrintfW(v, n, L"%d", (int)lroundf(fin(p[0], 0.0f))); *unit = L"% MIX"; break;
    case 3: StringCchPrintfW(v, n, L"%d", (int)lroundf(fin(p[0], 0.0f))); *unit = L"% MIX"; break;
    case 4: {   // Pitch : réglage appliqué (grave ou aigu) en demi-tons
        const bool high = fin(p[2], 0.0f) > 0.5f;
        const float st = high ? 12.0f * fin(p[1], 50.0f) / 100.0f : -12.0f * (1.0f - fin(p[0], 50.0f) / 100.0f);
        if (fabsf(st) < 0.05f) StringCchCopyW(v, n, L"0"); else StringCchPrintfW(v, n, L"%+.1f", st);
        *unit = L"ST"; break; }
    case 5: StringCchPrintfW(v, n, L"%d", (int)lroundf(fin(p[0], -40.0f))); *unit = L"DB"; break;
    case 6: StringCchPrintfW(v, n, L"%d", (int)lroundf(fin(p[0], -22.0f))); *unit = L"DB"; break;   // seuil
    case 7: StringCchPrintfW(v, n, L"%d", (int)lroundf(fin(p[0], -45.0f))); *unit = L"DB"; break;
    case 8: StringCchPrintfW(v, n, L"%d", (int)lroundf(fin(p[0], 20.0f))); *unit = L"%"; break;   // sensibilité (0 % = rien n'est coupé)
    case 9: StringCchPrintfW(v, n, L"%d", (int)lroundf(fin(p[0], 100.0f))); *unit = L"% MIX"; break;
    case 10: StringCchPrintfW(v, n, L"%d", (int)lroundf(fin(p[1], 100.0f))); *unit = L"% FORMANT"; break;
    }
}

// Une carte « verre » : barre de couleur, nom, valeur en gros, logo en bas à droite (sans rond). Cliquer dessus ouvre ses paramètres.
static void DrawCard(Graphics& g, int k)
{
    const RECT& r = kRcCard[k];
    const int slot = *BuiltinSlotVar(k);
    const bool found = slot >= 0 && g_sh;
    const bool on = found && g_sh->slots[slot].enabled;
    const bool hot = g_detail < 0 && g_hot == kCardId[k];
    const RectF rc = RF(r);
    FillRound(g, rc, 22, hot ? Color(64, 255, 255, 255) : Color(40, 255, 255, 255));
    if (on) FillRound(g, RectF(rc.X + 28, rc.Y + 22, 64, 5), 2.5f, kPlugCol[k]);
    else    FillRound(g, RectF(rc.X + 28, rc.Y + 22, 14, 5), 2.5f, Color(235, 255, 255, 255));
    const Color tc = on ? cText : Color(178, 255, 255, 255);
    Txt(g, TR(kCardTitle[k]), 17, false, tc, RectF(rc.X + 28, rc.Y + 32, rc.Width - 110, 26));
    if (!found) {
        Txt(g, TR(kNotFound[k]), 12, false, cRed, RectF(rc.X + 28, rc.Y + 62, rc.Width - 110, 40), StringAlignmentNear, StringAlignmentNear, true);
    } else {
        wchar_t v[48]; const wchar_t* unit = L"";
        CardSummary(k, v, 48, &unit);
        if (k == 1) Txt(g, v, 24, true, tc, RectF(rc.X + 28, rc.Y + 56, rc.Width - 110, 46));   // égaliseur : nom du preset (plus petit, coupé par « … » s'il est trop long)
        else        Txt(g, v, 34, true, tc, RectF(rc.X + 28, rc.Y + 56, 240, 46));
        if (k != 1 && unit[0]) Txt(g, unit, 13, true, Color(on ? 195 : 120, 255, 255, 255), RectF(rc.X + 28 + TextW(g, v, 34, true) + 6, rc.Y + 74, 120, 22));
    }
    kIconFn[k](g);
}

// Carte d'un curseur de la vue « paramètres » : même style que les cartes de la vue d'ensemble
static void DrawParCard(Graphics& g, int k, int i, const ParDesc& d)
{
    const RECT& r = kRcPar[i];
    const int slot = *BuiltinSlotVar(k);
    const bool on = slot >= 0 && g_sh && g_sh->slots[slot].enabled;
    const bool hot = g_hot == B_SLIDER + i || g_dragSl == i;
    const bool inactivePitch = (k == 4) && slot >= 0 && g_sh && ((int)(g_sh->slots[slot].params[2] + 0.5f) != i);   // Pitch : un seul des deux réglages est appliqué
    const bool lit = on && !inactivePitch;
    const float v = ParVal(k, d);
    const RectF rc = RF(r);
    FillRound(g, rc, 22, hot ? Color(58, 255, 255, 255) : Color(40, 255, 255, 255));
    FillRound(g, RectF(rc.X + 28, rc.Y + 18, 64, 5), 2.5f, lit ? kPlugCol[k] : Color(200, 255, 255, 255));
    Txt(g, TR(d.label), 16, false, lit ? cText : Color(190, 255, 255, 255), RectF(rc.X + 28, rc.Y + 28, 400, 26));
    {   // valeur à droite : nombre en gros + unité
        wchar_t num[32], unit[24];
        FmtParts(d.fmt, v, num, unit);
        const float wn = TextW(g, num, 30, true), wu = unit[0] ? TextW(g, unit, 14, true) : 0.0f;
        const float xr = rc.GetRight() - 28.0f, xu = xr - wu, xn = xu - (unit[0] ? 6.0f : 0.0f) - wn;
        Txt(g, num, 30, true, lit ? cText : Color(200, 255, 255, 255), RectF(xn - 4, rc.Y + 12, wn + 14, 40), StringAlignmentFar);
        if (unit[0]) Txt(g, unit, 14, true, Color(200, 255, 255, 255), RectF(xu, rc.Y + 28, wu + 12, 24));
    }
    float x0, x1; SliderRange(i, &x0, &x1);
    const float cy = (float)r.bottom - 28.0f;
    const float f = (d.mx > d.mn) ? (v - d.mn) / (d.mx - d.mn) : 0.0f;
    const float kx = x0 + (x1 - x0) * f;
    FillRound(g, RectF(x0, cy - 4.0f, x1 - x0, 8.0f), 4.0f, Color(55, 255, 255, 255));
    if (kx > x0 + 1.0f) FillRound(g, RectF(x0, cy - 4.0f, kx - x0, 8.0f), 4.0f, lit ? kPlugCol[k] : Color(170, 255, 255, 255));
    SolidBrush sh(Color(60, 0, 0, 0)), kb(Color(255, 255, 255, 255));
    g.FillEllipse(&sh, kx - 10.0f, cy - 8.0f, 20.0f, 20.0f);
    g.FillEllipse(&kb, kx - 10.0f, cy - 10.0f, 20.0f, 20.0f);
}

// Logo PNG intégré (fond transparent) -> Bitmap GDI+ autonome (copie en mémoire, le flux n'est pas conservé)
static Bitmap* LoadPngLogo(const unsigned char* data, size_t n)
{
    IStream* st = SHCreateMemStream(data, (UINT)n);
    if (!st) return nullptr;
    Bitmap* src = Bitmap::FromStream(st);
    Bitmap* out = nullptr;
    if (src && src->GetLastStatus() == Ok) {
        out = new Bitmap((INT)src->GetWidth(), (INT)src->GetHeight(), PixelFormat32bppPARGB);
        Graphics gg(out);
        gg.SetCompositingMode(CompositingModeSourceCopy);
        gg.DrawImage(src, 0, 0, (INT)src->GetWidth(), (INT)src->GetHeight());
    }
    delete src;
    st->Release();
    return out;
}
static void DrawLogoImage(Graphics& g, Bitmap* bmp, const RectF& dst)
{
    if (!bmp) return;
    GraphicsState gs = g.Save();
    g.SetInterpolationMode(InterpolationModeHighQualityBicubic);
    g.SetPixelOffsetMode(PixelOffsetModeHalf);
    ImageAttributes ia; ia.SetWrapMode(WrapModeTileFlipXY);
    g.DrawImage(bmp, dst, 0.0f, 0.0f, (REAL)bmp->GetWidth(), (REAL)bmp->GetHeight(), UnitPixel, &ia);
    g.Restore(gs);
}

// En-tête : titre, trait fin avec segment blanc, bouton retour (vue paramètres) et onglet orange de la langue (coin haut droit)
// Titre « SpectrAPO » : image fournie (le « S » et le « O » se prolongent en onde audio).
static void DrawTitleWave(Graphics& g)
{
    static Bitmap* bmp = LoadPngLogo(kLogoTitlePng, sizeof(kLogoTitlePng));
    const float h = 52.0f, w = h * (float)kLogoTitleW / (float)kLogoTitleH;
    DrawLogoImage(g, bmp, RectF(24.0f, -68.0f, w, h));
}

static void DrawHeader(Graphics& g)
{
    const bool det = g_detail >= 0;
    if (det) { /* aucun titre à côté du bouton retour dans les paramètres */ }   // pas de titre à côté du bouton retour pour Gain, Égaliseur, Reverb, Delay, Pitch, Mégaphone, Vibrato
    else     DrawTitleWave(g);
    {
        const REAL xe = (REAL)(kClientW - 190);
        Pen thin(Color(55, 255, 255, 255), 2.0f);
        g.DrawLine(&thin, 24.0f, -10.0f, xe, -10.0f);
    }
    if (det) {
        const bool hot = g_hot == B_BACK;
        FillRound(g, RF(kRcBack), 14, Color(hot ? 255 : 240, 255, 255, 255));
        Pen ar(Color(255, 44, 38, 80), 2.4f);
        ar.SetStartCap(LineCapRound); ar.SetEndCap(LineCapRound); ar.SetLineJoin(LineJoinRound);
        const float cx = (kRcBack.left + kRcBack.right) * 0.5f, cy = (kRcBack.top + kRcBack.bottom) * 0.5f;
        g.DrawLine(&ar, cx + 20.0f, cy, cx - 20.0f, cy);
        g.DrawLine(&ar, cx - 20.0f, cy, cx - 12.0f, cy - 8.0f);
        g.DrawLine(&ar, cx - 20.0f, cy, cx - 12.0f, cy + 8.0f);
    }
}

static void DrawLang(Graphics& g)   // bouton de langue : en bas de la barre d'onglets, dessiné après elle
{
    {   // onglet de la langue
        const bool hot = g_hot == B_LANG, down = hot && g_down == B_LANG;
        const REAL x = (REAL)kRcLang.left, y = (REAL)kRcLang.top, w = (REAL)(kRcLang.right - kRcLang.left), h = (REAL)(kRcLang.bottom - kRcLang.top);
        const Color tc = down ? Color(200, 255, 255, 255) : hot ? Color(255, 255, 255, 255) : Color(235, 248, 247, 252);   // plus de carte : globe + nom seulement
        const float cx = x + 34.0f, cy = y + h * 0.5f + 6.0f;
        Pen pen(tc, 1.8f);
        g.DrawEllipse(&pen, cx - 9.0f, cy - 9.0f, 18.0f, 18.0f);
        g.DrawEllipse(&pen, cx - 3.8f, cy - 9.0f, 7.6f, 18.0f);
        g.DrawLine(&pen, cx - 9.0f, cy, cx + 9.0f, cy);
        const std::wstring label = std::wstring(kSpectrLangNames[SpectrLangGet()]) + L"  \u25BE";
        Txt(g, label.c_str(), 15, true, tc, RectF(x + 52.0f, y + 8.0f, w - 54.0f, h - 4.0f));
        // numéro de version, en petit sous la langue (en haut à droite) : format dédié, sans retour à la ligne ni points de suspension
        {
            wchar_t ver[48];
            StringCchPrintfW(ver, ARRAYSIZE(ver), L"v%s", AppVersionW());
            StringFormat vf;
            vf.SetAlignment(StringAlignmentFar); vf.SetLineAlignment(StringAlignmentCenter);
            vf.SetTrimming(StringTrimmingNone); vf.SetFormatFlags(StringFormatFlagsNoWrap | StringFormatFlagsNoClip);
            const Font* vfont = CachedFont(11, false);
            SolidBrush vb(Color(210, 255, 255, 255));
            g.DrawString(ver, -1, vfont, RectF(x - 80.0f, (REAL)kRcLang.bottom - 8.0f, w + 80.0f - 14.0f, 14.0f), &vf, &vb);
        }
    }
}

// ---------------------------------------------------------------------------
// Graphiques de la vue « paramètres » (Compresseur, Noise Gate). Ils sont recalculés à chaque dessin à partir de la valeur des curseurs :
// ils bougent donc en même temps que les réglages. Aucune mesure du son : rien ne tourne en plus, ni fenêtre ouverte ni fermée.
//  - courbe d'entrée / sortie (niveau en dB) ;
//  - réponse dans le temps : un signal-test (bruit de fond, puis voix, puis bruit de fond) passe dans la même logique que le DSP
//    (compresseur : attaque / relâchement ; gate : seuil, maintien, attaque, relâchement, réduction).
// ---------------------------------------------------------------------------
static const Color kGrThr(255, 250, 170, 100);   // orange : seuil

static inline float GrClampF(float v, float lo, float hi) { return v < lo ? lo : (v > hi ? hi : v); }
static void GraphPlotRect(const RectF& rc, float* L, float* T, float* R, float* B)
{
    *L = rc.X + 48.0f; *T = rc.Y + 54.0f; *R = rc.GetRight() - 22.0f; *B = rc.GetBottom() - 32.0f;
}
static void GraphPanel(Graphics& g, const RectF& rc, const wchar_t* title)
{
    FillRound(g, rc, 18, Color(40, 255, 255, 255));
    Txt(g, title, 13, true, cMuted, RectF(rc.X + 20, rc.Y + 5, rc.Width - 40, 20));
}
static float GrX(float v, float lo, float hi, float L, float R) { return L + (GrClampF(v, lo, hi) - lo) / (hi - lo) * (R - L); }
static float GrY(float v, float lo, float hi, float T, float B) { return B - (GrClampF(v, lo, hi) - lo) / (hi - lo) * (B - T); }

// Quadrillage + valeurs : axe Y (yLo..yHi, pas yStep, en dB) et axe X (xLo..xHi, pas xStep)
static void GraphGrid(Graphics& g, float L, float T, float R, float B, float xLo, float xHi, float xStep, float yLo, float yHi, float yStep,
                      const wchar_t* xTitle, const wchar_t* yTitle)
{
    Pen grid(Color(34, 255, 255, 255), 1.0f);
    const Color lab(170, 255, 255, 255);
    wchar_t t[16];
    for (float v = xLo; v <= xHi + 0.01f; v += xStep) {
        const float x = GrX(v, xLo, xHi, L, R);
        g.DrawLine(&grid, x, T, x, B);
        StringCchPrintfW(t, 16, L"%d", (int)lroundf(v));
        Txt(g, t, 10, false, lab, RectF(x - 22, B + 4, 44, 14), StringAlignmentCenter);
    }
    for (float v = yLo; v <= yHi + 0.01f; v += yStep) {
        const float y = GrY(v, yLo, yHi, T, B);
        g.DrawLine(&grid, L, y, R, y);
        StringCchPrintfW(t, 16, L"%d", (int)lroundf(v));
        Txt(g, t, 10, false, lab, RectF(L - 44, y - 7, 38, 14), StringAlignmentFar);
    }
    Txt(g, yTitle, 10, true, cMuted, RectF(L - 44, T - 19, 140, 14));
    Txt(g, xTitle, 10, true, cMuted, RectF(L, B + 17, R - L, 14), StringAlignmentCenter);
}

// Légende (trait + mot) en haut à droite du graphique
static void GraphLegend(Graphics& g, const RectF& rc, const wchar_t* a, Color ca, const wchar_t* b, Color cb)
{
    const float wb = TextW(g, b, 10, false), wa = TextW(g, a, 10, false);
    float x = rc.GetRight() - 20.0f - wb;
    Txt(g, b, 10, false, cMuted, RectF(x, rc.Y + 5, wb + 8, 20));
    Pen pb(cb, 3.0f); pb.SetStartCap(LineCapRound); pb.SetEndCap(LineCapRound);
    g.DrawLine(&pb, x - 22.0f, rc.Y + 15, x - 8.0f, rc.Y + 15);
    x -= 22.0f + 14.0f + wa;
    Txt(g, a, 10, false, cMuted, RectF(x, rc.Y + 5, wa + 8, 20));
    Pen pa(ca, 3.0f); pa.SetStartCap(LineCapRound); pa.SetEndCap(LineCapRound);
    g.DrawLine(&pa, x - 22.0f, rc.Y + 15, x - 8.0f, rc.Y + 15);
}

static void GraphLine(Graphics& g, const std::vector<PointF>& pts, Color c, float w)
{
    if (pts.size() < 2) return;
    Pen pen(c, w); pen.SetLineJoin(LineJoinRound); pen.SetStartCap(LineCapRound); pen.SetEndCap(LineCapRound);
    g.DrawLines(&pen, pts.data(), (INT)pts.size());
}

static void DrawThreshold(Graphics& g, float x, float T, float B, float L, float R, int thr)
{
    Pen p(kGrThr, 1.5f); p.SetDashStyle(DashStyleDash);
    g.DrawLine(&p, x, T, x, B);
    wchar_t t[48]; StringCchPrintfW(t, 48, TR(L"Seuil %d dB"), thr);
    const float w = 92.0f;
    const bool left = x > R - w - 6.0f;
    Txt(g, t, 10, true, kGrThr, left ? RectF(x - w - 4, T + 3, w, 14) : RectF(x + 4, T + 3, w, 14), left ? StringAlignmentFar : StringAlignmentNear);
    (void)L;
}

// ---- Compresseur -----------------------------------------------------------
static void DrawCompGraphs(Graphics& g)
{
    const float thr = ParVal(6, kParComp[0]), ratio = ParVal(6, kParComp[1]), att = ParVal(6, kParComp[2]), rel = ParVal(6, kParComp[3]), mk = ParVal(6, kParComp[4]);
    const int gk = 6;
    const float x0 = (float)kRcCard[gk].left, wt = (float)(kRcCard[gk].right - kRcCard[gk].left), w = (wt - 12.0f) * 0.5f;   // deux graphiques côte à côte, sous la grande carte
    const float y0 = (float)kRcCard[gk].bottom + 14.0f, yEnd = (float)kBaseH - 16.0f;
    const float h1 = std::min(320.0f, yEnd - y0), h2 = h1;
    float L, T, R, B;

    // 1) courbe d'entrée / sortie
    {
        const RectF rc(x0, y0, w, h1);
        GraphPanel(g, rc, TR(L"Courbe d'entrée / sortie"));
        GraphPlotRect(rc, &L, &T, &R, &B);
        GraphGrid(g, L, T, R, B, -60, 0, 12, -60, 0, 12, TR(L"Entrée (dB)"), TR(L"Sortie (dB)"));
        Pen diag(Color(110, 255, 255, 255), 1.2f); diag.SetDashStyle(DashStyleDot);
        g.DrawLine(&diag, L, B, R, T);                                           // 1:1 : sans compression
        DrawThreshold(g, GrX(thr, -60, 0, L, R), T, B, L, R, (int)lroundf(thr));
        std::vector<PointF> pts;
        const int N = 120;
        for (int i = 0; i <= N; ++i) {
            const float in = -60.0f + 60.0f * (float)i / (float)N;
            const float out = in + CompStaticGain(in, thr, ratio) + mk;
            pts.push_back(PointF(GrX(in, -60, 0, L, R), GrY(out, -60, 0, T, B)));
        }
        GraphLine(g, pts, cYellow, 2.8f);
    }
    // 2) réponse dans le temps : silence -> voix forte -> silence (la distance entrée / sortie = réduction de gain)
    if (h2 > 90.0f) {
        const RectF rc(x0 + w + 12.0f, y0, w, h2);
        GraphPanel(g, rc, TR(L"Réponse dans le temps"));
        GraphPlotRect(rc, &L, &T, &R, &B);
        const float tmax = 1200.0f;
        GraphGrid(g, L, T, R, B, 0, tmax, 300, -60, 0, 20, TR(L"Temps (ms)"), TR(L"Niveau (dB)"));
        {
            Pen p(kGrThr, 1.5f); p.SetDashStyle(DashStyleDash);
            const float y = GrY(thr, -60, 0, T, B);
            g.DrawLine(&p, L, y, R, y);
        }
        float quiet = std::min(-45.0f, thr - 10.0f); if (quiet < -58.0f) quiet = -58.0f;
        float loud  = std::min(-3.0f, thr + 18.0f);  if (loud < quiet + 8.0f) loud = quiet + 8.0f;
        const float aAtt = 1.0f - expf(-1.0f / att), aRel = 1.0f - expf(-1.0f / rel);   // lissage à chaque ms (comme le DSP, à l'échelle de 1 ms)
        float gr = 0.0f;
        std::vector<PointF> pin, pout;
        for (int ms = 0; ms <= (int)tmax; ++ms) {
            const float in = (ms >= 150 && ms < 550) ? loud : quiet;
            const float target = CompStaticGain(in, thr, ratio);
            gr += (target - gr) * (target < gr ? aAtt : aRel);
            const float out = in + gr + mk;
            const float x = GrX((float)ms, 0, tmax, L, R);
            pin.push_back(PointF(x, GrY(in, -60, 0, T, B)));
            pout.push_back(PointF(x, GrY(out, -60, 0, T, B)));
        }
        GraphLine(g, pin, Color(150, 255, 255, 255), 1.8f);
        GraphLine(g, pout, cYellow, 2.6f);
        GraphLegend(g, rc, TR(L"entrée"), Color(150, 255, 255, 255), TR(L"sortie"), cYellow);
    }
}

// ---- Noise Gate ------------------------------------------------------------
static void DrawGateGraphs(Graphics& g)
{
    const float thr = ParVal(7, kParNg[0]), att = ParVal(7, kParNg[1]), hold = ParVal(7, kParNg[2]), rel = ParVal(7, kParNg[3]), red = ParVal(7, kParNg[4]);
    const int gk = 7;
    const float x0 = (float)kRcCard[gk].left, wt = (float)(kRcCard[gk].right - kRcCard[gk].left), w = (wt - 12.0f) * 0.5f;   // deux graphiques côte à côte, sous la grande carte
    const float y0 = (float)kRcCard[gk].bottom + 14.0f, yEnd = (float)kBaseH - 16.0f;
    const float h1 = std::min(320.0f, yEnd - y0), h2 = h1;
    float L, T, R, B;

    // 1) courbe d'entrée / sortie : sous le seuil, le son est baissé de « Réduction » dB ; la zone orange = hystérésis (le gate se referme à seuil - 4 dB)
    {
        const RectF rc(x0, y0, w, h1);
        GraphPanel(g, rc, TR(L"Courbe d'entrée / sortie"));
        GraphPlotRect(rc, &L, &T, &R, &B);
        GraphGrid(g, L, T, R, B, -80, 0, 20, -80, 0, 20, TR(L"Entrée (dB)"), TR(L"Sortie (dB)"));
        {
            SolidBrush hz(Color(34, 250, 170, 100));
            const float xa = GrX(thr - NG_HYST_DB, -80, 0, L, R), xb = GrX(thr, -80, 0, L, R);
            g.FillRectangle(&hz, xa, T, xb - xa, B - T);
        }
        Pen diag(Color(110, 255, 255, 255), 1.2f); diag.SetDashStyle(DashStyleDot);
        g.DrawLine(&diag, L, B, R, T);
        DrawThreshold(g, GrX(thr, -80, 0, L, R), T, B, L, R, (int)lroundf(thr));
        std::vector<PointF> lo, hi;
        const int N = 160;
        for (int i = 0; i <= N; ++i) {
            const float in = -80.0f + 80.0f * (float)i / (float)N;
            if (in < thr) lo.push_back(PointF(GrX(in, -80, 0, L, R), GrY(NgStaticOut(in, thr, red), -80, 0, T, B)));
            else          hi.push_back(PointF(GrX(in, -80, 0, L, R), GrY(NgStaticOut(in, thr, red), -80, 0, T, B)));
        }
        GraphLine(g, lo, cYellow, 2.8f);
        GraphLine(g, hi, cYellow, 2.8f);
    }
    // 2) réponse dans le temps : bruit de fond -> voix -> bruit de fond (ouverture : attaque, fermeture : maintien puis relâchement)
    if (h2 > 90.0f) {
        const RectF rc(x0 + w + 12.0f, y0, w, h2);
        GraphPanel(g, rc, TR(L"Réponse dans le temps"));
        GraphPlotRect(rc, &L, &T, &R, &B);
        const float tmax = 1600.0f;
        GraphGrid(g, L, T, R, B, 0, tmax, 400, -80, 0, 20, TR(L"Temps (ms)"), TR(L"Niveau (dB)"));
        {
            Pen p(kGrThr, 1.5f); p.SetDashStyle(DashStyleDash);
            const float y = GrY(thr, -80, 0, T, B);
            g.DrawLine(&p, L, y, R, y);
        }
        float noise = GrClampF(thr - 10.0f, -78.0f, -20.0f);
        float voice = std::min(-6.0f, thr + 25.0f); if (voice < thr + 4.0f) voice = thr + 4.0f;
        const float aAtt = 1.0f - expf(-1.0f / (att / 2.2f)), aRel = 1.0f - expf(-1.0f / (rel / 4.6f)), aDet = 1.0f - expf(-1.0f / 10.0f);
        const float floorG = expf(-red * 0.11512925f);
        const float openLin = expf(thr * 0.11512925f), closeLin = expf((thr - NG_HYST_DB) * 0.11512925f);
        const int holdN = (int)hold;
        float envL = 0.0f, gain = floorG; bool open = false; int holdLeft = 0;
        std::vector<PointF> pin, pout;
        for (int ms = 0; ms <= (int)tmax; ++ms) {
            const float inDb = (ms >= 250 && ms < 650) ? voice : noise;
            const float inLin = expf(inDb * 0.11512925f);
            envL = inLin > envL ? inLin : envL + (inLin - envL) * aDet;
            if (!open) { if (envL >= openLin) { open = true; holdLeft = holdN; } }
            else {
                if (envL >= closeLin) holdLeft = holdN;
                else if (holdLeft > 0) --holdLeft;
                else open = false;
            }
            const float target = open ? 1.0f : floorG;
            gain += (target - gain) * (target > gain ? aAtt : aRel);
            if (gain < floorG) gain = floorG;
            if (gain > 1.0f) gain = 1.0f;
            const float outDb = inDb + 20.0f * log10f(gain);
            const float x = GrX((float)ms, 0, tmax, L, R);
            pin.push_back(PointF(x, GrY(inDb, -80, 0, T, B)));
            pout.push_back(PointF(x, GrY(outDb, -80, 0, T, B)));
        }
        GraphLine(g, pin, Color(150, 255, 255, 255), 1.8f);
        GraphLine(g, pout, cYellow, 2.6f);
        GraphLegend(g, rc, TR(L"entrée"), Color(150, 255, 255, 255), TR(L"sortie"), cYellow);
    }
}

// ---- De-esser --------------------------------------------------------------
// Graphique construit à partir du vrai fonctionnement de deesser.dll (lu dans la DLL) :
//  - le son est coupé en deux à la fréquence de coupure (filtres Linkwitz-Riley d'ordre 4) : graves/médiums d'un côté, aigus de l'autre ;
//  - le niveau des aigus est comparé au seuil ; au-dessus, une compression 6:1 (coude de 6 dB) calcule la réduction ;
//  - elle n'est appliquée que si les aigus dominent les graves/médiums (le « s » ; coefficient de 0 à 1 : 0 quand les aigus sont 10 dB sous les graves, 1 quand ils les égalent) ;
//  - seuls les aigus sont baissés (au maximum de « Réduction max ») ; sortie = graves + aigus × gain.
// Le spectre dessiné est celui d'un « s » type (fixe) ; la courbe « après » applique la vraie réponse du filtre : (1 + g·x⁴) / (1 + x⁴), x = f / coupure.
static float DesSibDb(float khz)   // spectre d'un « s » : peu de graves, une bosse vers 7 kHz
{
    const float f = std::max(khz, 0.3f);
    const float low = -44.0f - 5.0f * log2f(f / 0.3f);
    const float z = (khz - 7.0f) / 2.5f;
    const float bump = -25.0f - 18.0f * z * z;
    return 10.0f * log10f(powf(10.0f, low / 10.0f) + powf(10.0f, bump / 10.0f));
}
static void DrawDesGraph(Graphics& g)
{
    const float thr = ParVal(5, kParDes[0]), fc = ParVal(5, kParDes[1]) / 1000.0f, maxRed = std::min(30.0f, ParVal(5, kParDes[2]));
    const float x0 = (float)kRcCard[5].left, w = (float)(kRcCard[5].right - kRcCard[5].left);   // même largeur que la grande carte
    const float y0 = (float)kRcCard[5].bottom + 14.0f, yEnd = (float)kBaseH - 16.0f;            // juste en dessous
    const float h = std::min(320.0f, yEnd - y0);
    if (h < 150.0f) return;
    const RectF rc(x0, y0, w, h);
    float L, T, R, B;
    GraphPanel(g, rc, L"");
    GraphPlotRect(rc, &L, &T, &R, &B);
    const float yLo = -80.0f, yHi = 0.0f, fMax = 12.0f;
    GraphGrid(g, L, T, R, B, 0, fMax, 2, yLo, yHi, 20, TR(L"Fréquence (kHz)"), TR(L"Niveau (dB)"));

    // même calcul que le DSP : niveau des aigus (au-dessus de la coupure) et des graves/médiums (filtre passe-bas à max(1,5 kHz ; 0,4 × coupure))
    float hiDb = -200.0f, loDb = -200.0f;
    const float lpFc = std::max(1.5f, 0.4f * fc);
    for (float f = 0.05f; f <= fMax; f += 0.05f) {
        const float v = DesSibDb(f);
        if (f >= fc) hiDb = std::max(hiDb, v);
        if (f <= lpFc) loDb = std::max(loDb, v);
    }
    const float over = hiDb - thr;                                           // dépassement du seuil
    float target = 0.0f;                                                     // compression 6:1, coude de 6 dB
    if (over >= 3.0f) target = over * (5.0f / 6.0f);
    else if (over > -3.0f) target = (5.0f / 6.0f) * (over + 3.0f) * (over + 3.0f) / 12.0f;
    const float dom = GrClampF((hiDb - loDb + 10.0f) / 10.0f, 0.0f, 1.0f);  // les aigus dominent-ils les graves ?
    const float red = std::min(maxRed, target * dom);
    const float gl = powf(10.0f, -red / 20.0f);                              // gain appliqué aux aigus

    {   // zone traitée : à droite de la fréquence de coupure
        SolidBrush zb(Color(30, 255, 214, 92));
        const float xa = GrX(fc, 0, fMax, L, R);
        g.FillRectangle(&zb, xa, T, R - xa, B - T);
        Pen cp(Color(150, 255, 214, 92), 1.2f); cp.SetDashStyle(DashStyleDot);
        g.DrawLine(&cp, xa, T, xa, B);
        wchar_t t[64]; StringCchPrintfW(t, 64, TR(L"Zone traitée (à partir de %.1f kHz)"), fc);
        Txt(g, t, 10, true, Color(255, 255, 214, 92), RectF(xa + 6.0f, B - 20.0f, R - xa - 8.0f, 14.0f));
    }
    {   // seuil
        Pen p(kGrThr, 1.5f); p.SetDashStyle(DashStyleDash);
        const float y = GrY(thr, yLo, yHi, T, B);
        g.DrawLine(&p, L, y, R, y);
        wchar_t t[48]; StringCchPrintfW(t, 48, TR(L"Seuil %d dB"), (int)lroundf(thr));
        Txt(g, t, 10, true, kGrThr, RectF(L + 6.0f, y - 16.0f, 120.0f, 14.0f));
    }
    // voix avant (blanc) et après (jaune) : réponse exacte du filtre (graves + aigus × gain)
    std::vector<PointF> pin, pout;
    for (float f = 0.1f; f <= fMax + 0.001f; f += 0.05f) {
        const float in = DesSibDb(f);
        const float x = f / fc, x4 = x * x * x * x;
        const float resp = (1.0f + gl * x4) / (1.0f + x4);
        pin.push_back(PointF(GrX(f, 0, fMax, L, R), GrY(in, yLo, yHi, T, B)));
        pout.push_back(PointF(GrX(f, 0, fMax, L, R), GrY(in + 20.0f * log10f(resp), yLo, yHi, T, B)));
    }
    GraphLine(g, pin, Color(150, 255, 255, 255), 1.8f);
    GraphLine(g, pout, cYellow, 2.8f);
    GraphLegend(g, rc, TR(L"avant"), Color(150, 255, 255, 255), TR(L"après"), cYellow);
    {   // repères : les sifflantes, et la réduction obtenue
        Txt(g, TR(L"Sifflantes (« s », « ch »)"), 10, true, Color(200, 255, 255, 255),
            RectF(GrX(7.0f, 0, fMax, L, R) - 90.0f, GrY(DesSibDb(7.0f), yLo, yHi, T, B) - 20.0f, 180.0f, 14.0f), StringAlignmentCenter);
        wchar_t t[64];
        if (red > 0.05f)                    StringCchPrintfW(t, 64, TR(L"Réduction : -%.0f dB"), red);
        else if (over > -3.0f && dom < 0.99f) StringCchPrintfW(t, 64, TR(L"Aucune réduction : les aigus ne dominent pas assez"));
        else                                StringCchPrintfW(t, 64, TR(L"Aucune réduction : sous le seuil"));
        Txt(g, t, 12, true, cYellow, RectF(L + 6.0f, T + 4.0f, 420.0f, 18.0f));
    }
}

// Icône « Réinitialiser » (deux flèches courbes) : la même pour l'égaliseur et pour « Valeurs par défaut » de tous les plugins
static void DrawResetIcon(Graphics& gg, Pen& p, float cx, float cy)
{
        // deux grosses flèches courbes en contour (symbole « actualiser »), la 2e est la 1re tournée de 180°
        const float rm = 8.0f, hw = 1.8f, hh = 3.7f;
        auto pt = [&](float r, float deg) { const float a = deg * 0.0174532925f; return PointF(cx + r * cosf(a), cy + r * sinf(a)); };
        for (int k = 0; k < 2; ++k) {
            const float o = 180.0f * (float)k;
            std::vector<PointF> v;
            for (float d = -25.0f; d >= -150.0f; d -= 5.0f) v.push_back(pt(rm + hw, d + o));   // bord extérieur
            v.push_back(pt(rm + hh, -150.0f + o));
            v.push_back(pt(rm, -180.0f + o));                                                   // pointe
            v.push_back(pt(rm - hh, -150.0f + o));
            for (float d = -150.0f; d <= -25.0f; d += 5.0f) v.push_back(pt(rm - hw, d + o));   // bord intérieur
            gg.DrawPolygon(&p, v.data(), (INT)v.size());
        }
}

// Bouton « Valeurs par défaut » (vue « paramètres ») : icône + texte, comme « Réinitialiser » de l'égaliseur
static void DrawDefBtn(Graphics& g, const wchar_t* lab)
{
    const RECT& r = kRcDDef;
    DrawBtn(g, B_DDEF, L"", 0);
    const Color tc = IsEnabled(B_DDEF) ? cText : Color(120, 255, 255, 255);
    const float tw = TextW(g, lab, 14, true), cx = (float)(r.left + r.right) * 0.5f, cy = (float)(r.top + r.bottom) * 0.5f;
    Pen p(tc, 1.8f); p.SetStartCap(LineCapRound); p.SetEndCap(LineCapRound); p.SetLineJoin(LineJoinRound);
    DrawResetIcon(g, p, cx - tw * 0.5f - 22.0f, cy);   // logo juste avant le texte ; le texte, lui, est centré dans le bouton
    Txt(g, lab, 14, true, tc, RF(r), StringAlignmentCenter);
}

// Interrupteur commun (De-esser, Égaliseur, Gain) : piste violette + rond jaune quand c'est actif
static void DrawSwitch(Graphics& g, const RECT& r, bool on, bool hot, bool down)
{
    const float h = (float)(r.bottom - r.top), d = h - 10.0f;
    FillRound(g, RF(r), h * 0.5f, on ? (down ? Color(255, 96, 72, 210) : hot ? Color(255, 128, 104, 245) : Color(255, 112, 86, 232))
                                     : (down ? Color(40, 255, 255, 255) : hot ? Color(95, 255, 255, 255) : Color(70, 255, 255, 255)));
    const float kx = on ? (float)r.right - 5.0f - d : (float)r.left + 5.0f, ky = (float)r.top + 5.0f;
    if (on) { SolidBrush gl(Color(70, 255, 214, 92)); g.FillEllipse(&gl, kx - 4.0f, ky - 4.0f, d + 8.0f, d + 8.0f); }
    SolidBrush kb(on ? cYellow : Color(255, 226, 220, 240));
    g.FillEllipse(&kb, kx, ky, d, d);
}

// Logo du De-esser (fourni) : 5 barres arrondies, coupées net par un trait pointillé (le seuil) ; boîte de 42 x 22 centrée en (cx, cy)
static void DrawDesLogoAt(Graphics& g, float cx, float cy, float sc, bool on)
{
    GraphicsState st = g.Save();
    g.TranslateTransform(cx, cy);
    g.ScaleTransform(sc, sc);
    g.SetSmoothingMode(SmoothingModeAntiAlias);
    const Color col = on ? Color(255, 245, 245, 250) : Color(150, 255, 255, 255);
    static const float topY[5] = { -1.0f, -11.0f, -11.0f, -11.0f, -4.0f };   // sommet de chaque barre (les 3 hautes touchent le seuil)
    Pen bar(col, 5.0f);
    for (int i = 0; i < 5; ++i) {
        const float x = -18.5f + 9.0f * (float)i;
        const bool cut = topY[i] <= -10.9f;
        bar.SetStartCap(cut ? LineCapFlat : LineCapRound);   // barre coupée au seuil : sommet plat
        bar.SetEndCap(LineCapRound);
        g.DrawLine(&bar, x, topY[i] + (cut ? 0.0f : 2.5f), x, 11.0f - 2.5f);
    }
    Pen thr(col, 1.4f);
    const REAL dp[2] = { 3.0f, 1.4f };
    thr.SetDashPattern(dp, 2);
    g.DrawLine(&thr, -21.0f, -10.3f, 21.0f, -10.3f);
    g.Restore(st);
}

// Vue « paramètres » du De-esser : une seule carte (en-tête : logo, titre, interrupteur) puis les 3 réglages côte à côte
static void DrawParamsPanel(Graphics& g, int k)
{
    const int slot = *BuiltinSlotVar(k);
    const bool on = slot >= 0 && g_sh && g_sh->slots[slot].enabled;
    const RectF rc = RF(kRcCard[k]);
    FillRound(g, rc, 22, Color(40, 255, 255, 255));
    if (k == 5) DrawDesLogoAt(g, rc.X + 58.0f, rc.Y + 45.0f, 1.7f, on);
    else {   // logo de la carte (le même que dans la vue d'ensemble), agrandi
        int* cxp[11] = { &kGainCx, &kEqCx, &kRevCx, &kDelCx, &kPitCx, &kDesCx, &kCompCx, &kNgCx, &kNsCx, &kMegCx, &kVibCx };
        int* cyp[11] = { &kGainCy, &kEqCy, &kRevCy, &kDelCy, &kPitCy, &kDesCy, &kCompCy, &kNgCy, &kNsCy, &kMegCy, &kVibCy };
        int* px = cxp[k]; int* py = cyp[k];
        const int sx = *px, sy = *py; *px = 0; *py = 0;
        GraphicsState ls = g.Save();
        g.TranslateTransform(rc.X + 58.0f, rc.Y + 45.0f); g.ScaleTransform(1.5f, 1.5f);
        kIconFn[k](g);
        g.Restore(ls); *px = sx; *py = sy;
    }
    Txt(g, TR(kCardTitle[k]), 24, true, cText, RectF(rc.X + 112.0f, rc.Y + 22.0f, 420.0f, 46.0f), StringAlignmentNear, StringAlignmentCenter);
    DrawSwitch(g, kRcDTog, on, g_hot == B_DTOG, g_hot == B_DTOG && g_down == B_DTOG);   // interrupteur Activé / Désactivé
    int n = 0; const ParDesc* pd = DetailPars(k, &n);
    for (int i = 0; i < n; ++i) {
        const RECT& c = kRcPar[i];
        const ParDesc& d = pd[i];
        const bool hot = g_hot == B_SLIDER + i || g_dragSl == i;
        const bool lit = on && !(k == 4 && (int)(g_sh->slots[slot].params[2] + 0.5f) != i);   // Pitch : un seul des deux réglages est appliqué
        const float v = ParVal(k, d);
        const float cw = (float)(c.right - c.left), cx = (float)(c.left + c.right) * 0.5f;
        if (i > 0) { Pen dv(Color(46, 255, 255, 255), 1.0f); g.DrawLine(&dv, (float)c.left, (float)c.top + 30.0f, (float)c.left, (float)c.bottom - 22.0f); }   // séparation entre les réglages
        Txt(g, TR(d.label), 16, false, lit ? cText : Color(190, 255, 255, 255), RectF((REAL)c.left, (REAL)c.top + 36.0f, cw, 26.0f), StringAlignmentCenter);
        wchar_t num[32], unit[24];
        FmtParts(d.fmt, v, num, unit);
        const float wn = TextW(g, num, 28, true), wu = unit[0] ? TextW(g, unit, 14, true) : 0.0f;
        const float tot = wn + (unit[0] ? 6.0f + wu : 0.0f), xs = cx - tot * 0.5f;
        Txt(g, num, 28, true, lit ? cText : Color(200, 255, 255, 255), RectF(xs - 4.0f, (REAL)c.top + 72.0f, wn + 40.0f, 40.0f));
        if (unit[0]) Txt(g, unit, 14, true, Color(200, 255, 255, 255), RectF(xs + wn + 6.0f, (REAL)c.top + 88.0f, wu + 30.0f, 24.0f));
        float x0, x1; SliderRange(i, &x0, &x1);
        const float cy = (float)c.bottom - 36.0f;
        const float f = (d.mx > d.mn) ? (v - d.mn) / (d.mx - d.mn) : 0.0f;
        const float kx = x0 + (x1 - x0) * f, kr = hot ? 11.0f : 10.0f;
        FillRound(g, RectF(x0, cy - 4.0f, x1 - x0, 8.0f), 4.0f, Color(55, 255, 255, 255));
        if (kx > x0 + 1.0f) FillRound(g, RectF(x0, cy - 4.0f, kx - x0, 8.0f), 4.0f, lit ? kPlugCol[k] : Color(170, 255, 255, 255));
        SolidBrush sh(Color(60, 0, 0, 0)), kb(Color(255, 255, 255, 255));
        g.FillEllipse(&sh, kx - kr, cy - kr + 2.0f, kr * 2, kr * 2);
        g.FillEllipse(&kb, kx - kr, cy - kr, kr * 2, kr * 2);
    }
}

// Vue « paramètres » du Gain : une grande carte (logo, titre, valeur, curseur) + une carte à droite (valeur, interrupteur, valeurs par défaut)
static void DrawGainPanel(Graphics& g)
{
    int n = 0; const ParDesc* pd = DetailPars(0, &n);
    if (n < 1) return;
    const ParDesc& d = pd[0];
    const bool on = g_gainSlot >= 0 && g_sh && g_sh->slots[g_gainSlot].enabled;
    const bool hotS = g_hot == B_SLIDER || g_dragSl == 0;
    float v = ParVal(0, d);
    if (fabsf(v) < 0.05f) v = 0.0f;   // pas de « -0.0 »
    const Color bd(48, 255, 255, 255), dim(200, 255, 255, 255);
    wchar_t num[32], unit[24];
    FmtParts(d.fmt, v, num, unit);

    // ---- grande carte à gauche
    const RectF rr = RF(kRcCard[0]);
    const RectF lc(24.0f, rr.Y, 732.0f, rr.Height);
    FillRound(g, lc, 22, Color(40, 255, 255, 255));
    { GraphicsPath bp; RoundPath(bp, lc, 22); Pen bpn(bd, 1.2f); g.DrawPath(&bpn, &bp); }
    DrawGainLogoAt(g, lc.X + 70.0f, lc.Y + 68.0f, 1.5f, on ? cIconOn : cIconOff);
    Txt(g, TR(kCardTitle[0]), 34, true, on ? cText : Color(200, 255, 255, 255), RectF(lc.X + 124.0f, lc.Y + 30.0f, 420.0f, 44.0f));
    Txt(g, TR(L"Ajustez le volume du signal."), 16, false, dim, RectF(lc.X + 126.0f, lc.Y + 76.0f, 520.0f, 26.0f));
    {   // valeur dans une pastille centrée
        const float wn = TextW(g, num, 38, true), wu = unit[0] ? TextW(g, unit, 18, true) : 0.0f;
        const float tot = wn + (unit[0] ? 8.0f + wu : 0.0f), pw = std::max(tot + 64.0f, 230.0f), ph = 66.0f;
        const float px = lc.X + (lc.Width - pw) * 0.5f, py = lc.Y + 140.0f;
        FillRound(g, RectF(px, py, pw, ph), ph * 0.5f, Color(26, 255, 255, 255));
        { GraphicsPath pp; RoundPath(pp, RectF(px, py, pw, ph), ph * 0.5f); Pen ppn(Color(70, 255, 255, 255), 1.4f); g.DrawPath(&ppn, &pp); }
        const float xs = px + (pw - tot) * 0.5f;
        Txt(g, num, 38, true, on ? cText : dim, RectF(xs - 4.0f, py, wn + 40.0f, ph));
        if (unit[0]) Txt(g, unit, 18, true, dim, RectF(xs + wn + 10.0f, py + 8.0f, wu + 40.0f, ph - 8.0f));
    }
    {   // curseur
        float x0, x1; SliderRange(0, &x0, &x1);
        const float cy = lc.Y + 244.0f;
        const float f = (d.mx > d.mn) ? (v - d.mn) / (d.mx - d.mn) : 0.0f;
        const float kx = x0 + (x1 - x0) * f, kr = hotS ? 19.0f : 18.0f;
        FillRound(g, RectF(x0, cy - 7.0f, x1 - x0, 14.0f), 7.0f, Color(55, 255, 255, 255));
        if (kx > x0 + 1.0f) FillRound(g, RectF(x0, cy - 7.0f, kx - x0, 14.0f), 7.0f, on ? kPlugCol[0] : Color(170, 255, 255, 255));
        SolidBrush sh(Color(60, 0, 0, 0)), kb(Color(255, 255, 255, 255));
        g.FillEllipse(&sh, kx - kr, cy - kr + 2.0f, kr * 2, kr * 2);
        g.FillEllipse(&kb, kx - kr, cy - kr, kr * 2, kr * 2);
        wchar_t t[32];
        StringCchPrintfW(t, 32, L"%+.0f dB", d.mn);
        Txt(g, t, 16, false, dim, RectF(x0 - 2.0f, cy + 24.0f, 140.0f, 24.0f));
        StringCchPrintfW(t, 32, L"%+.0f dB", d.mx);
        Txt(g, t, 16, false, dim, RectF(x1 - 138.0f, cy + 24.0f, 140.0f, 24.0f), StringAlignmentFar);
    }

    // ---- carte de droite
    FillRound(g, rr, 22, Color(40, 255, 255, 255));
    { GraphicsPath bp; RoundPath(bp, rr, 22); Pen bpn(bd, 1.2f); g.DrawPath(&bpn, &bp); }
    Pen dv(Color(55, 255, 255, 255), 1.0f);
    g.DrawLine(&dv, rr.X + 28.0f, rr.Y + 76.0f, rr.GetRight() - 28.0f, rr.Y + 76.0f);
    {
        const float wn = TextW(g, num, 44, true), wu = unit[0] ? TextW(g, unit, 20, true) : 0.0f;
        const float tot = wn + (unit[0] ? 6.0f + wu : 0.0f), xs = rr.X + (rr.Width - tot) * 0.5f;
        Txt(g, num, 44, true, on ? cText : dim, RectF(xs - 4.0f, rr.Y + 120.0f, wn + 40.0f, 70.0f));
        if (unit[0]) Txt(g, unit, 20, true, dim, RectF(xs + wn + 10.0f, rr.Y + 142.0f, wu + 40.0f, 40.0f));
    }
    DrawSwitch(g, kRcDTog, on, g_hot == B_DTOG, g_hot == B_DTOG && g_down == B_DTOG);
}

// Vue « paramètres » : carte résumé + boutons à droite, curseurs à gauche (l'égaliseur affiche son panneau à la place des curseurs)
static void DrawDetail(Graphics& g)
{
    const int k = g_detail;
    const int slot = *BuiltinSlotVar(k);
    const bool on = slot >= 0 && g_sh && g_sh->slots[slot].enabled;
    int n = 0; const ParDesc* d = DetailPars(k, &n);
    if (k == 0) DrawGainPanel(g);        // Gain : grande carte (logo, titre, valeur, curseur) + carte à droite (valeur, interrupteur, valeur par défaut)
    else if (k != 1) DrawParamsPanel(g, k);   // tous les autres plugins : une grande carte (logo, titre, interrupteur, raccourci, réglages côte à côte)
    (void)on; (void)d;                   // l'égaliseur a son propre panneau
    for (int h = 0; h < 2; ++h) {
        const int hk = DetailHk(k, h);
        if (hk < 0) continue;
        std::wstring t = TR(L"Raccourci");
        if (k == 4) t += std::wstring(L" ") + (h == 0 ? TR(L"Grave") : TR(L"Aiguë"));
        t += L" : " + HotkeyText(g_hk[hk].mods, g_hk[hk].vk);
        DrawBtn(g, h == 0 ? B_DHK0 : B_DHK1, t.c_str(), 0);
    }
    if (n > 0) DrawDefBtn(g, k == 0 ? TR(L"Valeur par défaut") : TR(L"Valeurs par défaut"));   // avec l'icône « Réinitialiser » (le Gain n'a qu'une valeur)
    if (k == 6) DrawCompGraphs(g);        // Compresseur : courbe + réponse dans le temps
    else if (k == 7) DrawGateGraphs(g);   // Noise Gate : courbe + réponse dans le temps
    else if (k == 5) DrawDesGraph(g);     // De-esser : spectre de la voix avant / après
}

static void DrawEqGraph(Graphics& g)
{
    FillRound(g, RF(kRcGraph), 12, cCard);
    const float L = (float)kRcGraph.left, T = (float)kRcGraph.top, R = (float)kRcGraph.right, B = (float)kRcGraph.bottom;
    const Color cTarget(255, 110, 215, 160), cLiveC(255, 110, 140, 230), cAvgC(255, 250, 170, 100), cPredC(255, 190, 160, 250);

    // légende (passe à la ligne si elle est trop large)
    struct Leg { const wchar_t* t; Color c; float w; };
    static const wchar_t* const kVoxLower[EQ_NVOICES] = { L"moyenne", L"homme", L"femme" };
    wchar_t targetLabel[96];
    StringCchPrintfW(targetLabel, 96, TR(L"Cible : %s · voix %s"), TR(kEqProfile[g_prof].name), TR(kVoxLower[g_vox]));
    const Leg leg[4] = { { targetLabel, cTarget, 3.0f }, { TR(L"Ta voix (direct)"), cLiveC, 1.6f },
                         { TR(L"Ta voix (moyenne)"), cAvgC, 1.8f }, { TR(L"Après égaliseur (prévu)"), cPredC, 1.8f } };
    {
        const Font& lf = *CachedFont(11, false);
        float x = L + 14, y = T + 8;
        for (const Leg& e : leg) {
            RectF bb;
            g.MeasureString(e.t, -1, &lf, PointF(0, 0), &bb);
            float need = 24 + bb.Width + 6;
            if (x + need > R - 8 && x > L + 15) { x = L + 14; y += 17; }
            Pen sw(e.c, e.w); sw.SetStartCap(LineCapRound); sw.SetEndCap(LineCapRound);
            g.DrawLine(&sw, x, y + 8, x + 16, y + 8);
            Txt(g, e.t, 11, false, Color(255, 200, 204, 214), RectF(x + 22, y, bb.Width + 8, 16));
            x += need + 8;
        }
    }

    const float px0 = L + 52, px1 = R - 16, py0 = T + 38, py1 = B - 32;
    const float fMin = 45.0f, fMax = 20000.0f, dbMax = 5.0f, dbMin = -55.0f;
    auto X = [&](float f) { return px0 + (px1 - px0) * logf(f / fMin) / logf(fMax / fMin); };
    auto Y = [&](float db) { if (db > dbMax) db = dbMax; if (db < dbMin) db = dbMin; return py0 + (py1 - py0) * (dbMax - db) / (dbMax - dbMin); };

    // grille + axes
    Pen grid(Color(255, 44, 49, 60), 1.0f), zero(Color(255, 64, 71, 86), 1.0f);
    for (int db = 0; db >= -50; db -= 10) {
        float y = Y((float)db);
        g.DrawLine(db == 0 ? &zero : &grid, px0, y, px1, y);
        wchar_t t[8]; StringCchPrintfW(t, 8, L"%d", db);
        Txt(g, t, 10, false, cMuted, RectF(L + 18, y - 8, 30, 16), StringAlignmentFar);
    }
    const float fl[8] = { 50, 100, 200, 500, 1000, 2000, 5000, 10000 };
    const wchar_t* ft[8] = { L"50", L"100", L"200", L"500", L"1k", L"2k", L"5k", L"10k" };
    for (int i = 0; i < 8; ++i) {
        float x = X(fl[i]);
        g.DrawLine(&grid, x, py0, x, py1);
        Txt(g, ft[i], 10, false, cMuted, RectF(x - 20, py1 + 2, 40, 14), StringAlignmentCenter);
    }
    Txt(g, TR(L"Fréquence (Hz)"), 10, false, cMuted, RectF(px0, B - 16, px1 - px0, 14), StringAlignmentCenter);
    {
        GraphicsState st = g.Save();
        g.TranslateTransform(L + 10, (py0 + py1) / 2);
        g.RotateTransform(-90.0f);
        Txt(g, TR(L"Niveau relatif (dB)"), 10, false, cMuted, RectF(-60, -8, 120, 16), StringAlignmentCenter);
        g.Restore(st);
    }

    GraphicsState clip = g.Save();
    g.SetClip(RectF(px0, py0 - 2, px1 - px0, py1 - py0 + 4));

    auto Curve = [&](const float* db, const Color& c, float w) {
        PointF pts[EQ_NPTS];
        for (int p = 0; p < EQ_NPTS; ++p) pts[p] = PointF(X(kEqPtFreq[p]), Y(db[p]));
        Pen pen(c, w); pen.SetStartCap(LineCapRound); pen.SetEndCap(LineCapRound); pen.SetLineJoin(LineJoinRound);
        g.DrawCurve(&pen, pts, EQ_NPTS, 0.35f);
    };

    Curve(g_ref, cTarget, 3.0f);

    // voix moyenne alignée sur la cible (moyenne de l'écart entre 250 Hz et 2,5 kHz ; même décalage pour la voix directe)
    bool haveAvg = g_sp && g_sp->speechFrames >= 3;
    float avg[EQ_NPTS], off = 0.0f;
    if (haveAvg) {
        for (int p = 0; p < EQ_NPTS; ++p) avg[p] = 10.0f * log10f(std::max(1e-18f, g_sp->avgPow[p]));
        off = EqOffset(avg, g_ref);
    }
    if (g_liveInit && g_liveA > 0.04f) {
        float lv[EQ_NPTS], lo = haveAvg ? off : EqOffset(g_liveS, g_ref);
        for (int p = 0; p < EQ_NPTS; ++p) lv[p] = g_liveS[p] + lo;
        int a = (int)(255.0f * std::min(1.0f, g_liveA));
        Curve(lv, Color((BYTE)a, 110, 140, 230), 1.6f);
    }
    float av[EQ_NPTS], pr[EQ_NPTS];
    if (haveAvg) {
        // « après égaliseur » : voix + gains interpolés entre les bandes (zéro si l'égaliseur est désactivé)
        const bool eqOn = g_eqSlot >= 0 && g_sh->slots[g_eqSlot].enabled;
        float gains[EQ_BANDS];
        for (int k = 0; k < EQ_BANDS; ++k) gains[k] = eqOn ? BandGain(k) : 0.0f;
        for (int p = 0; p < EQ_NPTS; ++p) {
            av[p] = avg[p] + off;
            pr[p] = av[p] + EqInterpGains(gains, kEqPtFreq[p]);
        }
        Curve(av, cAvgC, 1.8f);
        Curve(pr, cPredC, 1.8f);
    }
    g.Restore(clip);

    // rapport « écart vs cible » par zone de fréquences : avant -> après l'égaliseur
    if (haveAvg) {
        wchar_t lines[EQ_NGROUPS + 1][48];
        StringCchCopyW(lines[0], 48, TR(L"Écart vs cible   avant → après"));
        for (int gi = 0; gi < EQ_NGROUPS; ++gi)
            StringCchPrintfW(lines[gi + 1], 48, L"%-12s %+6.1f → %+6.1f dB", TR(kEqGroupName[gi]),
                             EqGroupDev(av, g_ref, gi), EqGroupDev(pr, g_ref, gi));
        const float lh = 14.0f, bw = 232.0f, bh = lh * (EQ_NGROUPS + 1) + 14.0f;
        const float bx = px0 + 10.0f, by = py1 - bh - 8.0f;
        FillRound(g, RectF(bx, by, bw, bh), 8, Color(170, 24, 20, 56));
        if (!g_monoFont) { g_monoFamily = new FontFamily(L"Consolas"); g_monoFont = new Font(g_monoFamily, 12, FontStyleRegular, UnitPixel); }
        const Font& mf = *g_monoFont;
        StringFormat sf; sf.SetFormatFlags(StringFormatFlagsNoWrap);
        SolidBrush tb(Color(255, 232, 234, 240)), hb(Color(255, 160, 166, 180));
        for (int li = 0; li <= EQ_NGROUPS; ++li)
            g.DrawString(lines[li], -1, &mf, PointF(bx + 9.0f, by + 7.0f + li * lh), &sf, li == 0 ? &hb : &tb);
    }

    // message d'état quand il n'y a rien à montrer
    const wchar_t* msg = nullptr;
    if (g_eqSlot < 0)                                msg = TR(L"equalizer.dll est introuvable (garde-le à côté de SpectrAPO.exe).");
    else if (!g_sh->slots[g_eqSlot].enabled)         msg = TR(L"Égaliseur inactif : active-le pour analyser ta voix.");
    else if (!g_eqFresh)                             msg = g_installed ? TR(L"En attente du micro… parle pour afficher ta voix.")
                                                                       : TR(L"Installe SpectrAPO sur ton micro (bouton « Installer »), puis parle.");
    else if (!haveAvg && g_liveA < 0.05f)            msg = TR(L"Parle dans ton micro : ta voix s'affichera ici.");
    if (msg) Txt(g, msg, 12, false, Color(255, 160, 166, 180), RectF(px0, py1 - 24, px1 - px0, 20), StringAlignmentCenter);
}

static void DrawEqSliders(Graphics& g)
{
    FillRound(g, RF(kRcSliders), 12, cCard);
    bool on = g_eqSlot >= 0 && g_sh && g_sh->slots[g_eqSlot].enabled;
    int hotBand = g_dragBand >= 0 ? g_dragBand : (g_hot >= B_BAND ? g_hot - B_BAND : -1);

    wchar_t t[96];
    if (hotBand >= 0) {
        StringCchPrintfW(t, 96, L"%s Hz   %+.1f dB", kEqBandLabel[hotBand], BandGain(hotBand));
        Txt(g, t, 13, true, cText, RectF((REAL)kRcSliders.left + 16, (REAL)kRcSliders.top + 8, 540, 20));
    }

    const float yT = (float)kSlTop, yB = (float)kSlBot, yC = (yT + yB) * 0.5f;
    Pen mid(Color(60, 255, 255, 255), 1.0f);
    g.DrawLine(&mid, kSlX0, yC, kSlX0 + EQ_BANDS * kSlPitch, yC);
    const Color trackC(255, 24, 27, 34);
    for (int k = 0; k < EQ_BANDS; ++k) {
        float cx = kSlX0 + (k + 0.5f) * kSlPitch;
        float gain = BandGain(k);
        float ky = yT + (EQ_GAIN_MAX - gain) / (2.0f * EQ_GAIN_MAX) * (yB - yT);
        bool hov = (k == hotBand);
        Color knob = on ? Color(255, 200, 204, 214) : Color(255, 150, 156, 170);

        FillRound(g, RectF(cx - 3.0f, yT - 6.0f, 6.0f, (yB - yT) + 12.0f), 3.0f, trackC);
        float a = std::min(yC, ky), h = fabsf(ky - yC);
        if (h > 0.5f) FillRound(g, RectF(cx - 3.0f, a, 6.0f, h), 2.0f, on ? Color(255, 255, 255, 255) : Color(120, 255, 255, 255));
        float kr = hov ? 8.0f : 7.0f;
        SolidBrush cut(cCard), kb(knob);
        g.FillEllipse(&cut, cx - kr - 3.0f, ky - kr - 3.0f, (kr + 3.0f) * 2, (kr + 3.0f) * 2);
        g.FillEllipse(&kb, cx - kr, ky - kr, kr * 2, kr * 2);
        Txt(g, kEqBandLabel[k], 9, hov, hov ? cText : cMuted, RectF(cx - 14, yB + 12, 28, 14), StringAlignmentCenter);
    }
}

// Bouton déroulant : texte à gauche + triangle à droite (même fond que les autres boutons)
static void DrawEqDropdown(Graphics& g, int id, const wchar_t* text, bool compact = false)
{
    const RECT& r = *BtnRect(id);
    DrawBtn(g, id, L"", 0);
    const Color tc = IsEnabled(id) ? cText : Color(120, 255, 255, 255);
    Txt(g, text, compact ? 11.0f : 13.0f, false, tc, RectF((REAL)r.left + 14, (REAL)r.top, (REAL)(r.right - r.left - 40), (REAL)(r.bottom - r.top)));
    const float cx = (float)r.right - 20.0f, cy = (float)(r.top + r.bottom) * 0.5f;
    PointF tri[3] = { PointF(cx - 5.5f, cy - 3.0f), PointF(cx + 5.5f, cy - 3.0f), PointF(cx, cy + 4.0f) };
    SolidBrush b(tc);
    g.FillPolygon(&b, tri, 3);
}

// Bouton avec une petite icône (dessinée par ic) suivie du texte, le tout centré
template <class F>
static void DrawIconBtn(Graphics& g, int id, const wchar_t* text, F ic, int iconLeft = 0)   // 1 : logo collé à gauche ; 2 : texte centré dans le bouton, logo juste avant le texte   // iconLeft : logo collé à gauche, texte centré dans tout le bouton
{
    const RECT& r = *BtnRect(id);
    DrawBtn(g, id, L"", 0);
    const Color tc = IsEnabled(id) ? cText : Color(120, 255, 255, 255);
    if (iconLeft) {
        Pen p(tc, 1.8f); p.SetStartCap(LineCapRound); p.SetEndCap(LineCapRound); p.SetLineJoin(LineJoinRound);
        const float icx = iconLeft == 2 ? (float)(r.left + r.right) * 0.5f - TextW(g, text, 14, true) * 0.5f - 18.0f : (float)r.left + 24.0f;
        ic(g, p, icx, (float)(r.top + r.bottom) * 0.5f);
        Txt(g, text, 14, true, tc, RF(r), StringAlignmentCenter);
        return;
    }
    const float tw = TextW(g, text, 14, true), total = 20.0f + 9.0f + tw;
    const float x0 = (float)(r.left + r.right) * 0.5f - total * 0.5f, cy = (float)(r.top + r.bottom) * 0.5f;
    Pen p(tc, 1.8f); p.SetStartCap(LineCapRound); p.SetEndCap(LineCapRound); p.SetLineJoin(LineJoinRound);
    ic(g, p, x0 + 10.0f, cy);
    Txt(g, text, 14, true, tc, RectF(x0 + 29.0f, (REAL)r.top, tw + 14.0f, (REAL)(r.bottom - r.top)));
}

static void DrawEqPanel(Graphics& g)
{
    const bool on = g_eqSlot >= 0 && g_sh && g_sh->slots[g_eqSlot].enabled;
    FillRound(g, RF(kRcEqPanel), 22, Color(40, 255, 255, 255));
    const REAL IL = (REAL)kRcEqPanel.left + 16.0f, IR = (REAL)kRcEqPanel.right - 16.0f;

    // en-tête : logo, titre, message de la dernière action, pastille Activé / Désactivé
    DrawEqLogoAt(g, IL + 22.0f, (float)kEqHdrY + 20.0f, 0.50f, on);
    Txt(g, TR(kCardTitle[1]), 22, true, cText, RectF(IL + 56.0f, (REAL)kEqHdrY, 150.0f, 40.0f));
    if (!g_eqNote.empty() && GetTickCount() - g_eqNoteTick < 5000) {
        const REAL nx = IL + 214.0f;
        Txt(g, g_eqNote.c_str(), 11, false, Color(255, 200, 204, 214), RectF(nx, (REAL)kEqHdrY, (REAL)kRcEqTog.left - 10.0f - nx, 40.0f), StringAlignmentNear, StringAlignmentCenter, true);
    }
    {   // interrupteur Activé / Désactivé : le même que dans le De-esser
        const bool en = IsEnabled(B_EQTOG), hot = en && g_hot == B_EQTOG, down = hot && g_down == B_EQTOG;
        DrawSwitch(g, kRcEqTog, on, hot, down);
    }
    Pen dv(Color(55, 255, 255, 255), 1.0f);
    g.DrawLine(&dv, IL, (REAL)kEqDivY1, IR, (REAL)kEqDivY1);
    g.DrawLine(&dv, IL, (REAL)kEqDivY2, IR, (REAL)kEqDivY2);

    // ligne 2 : « Afficher / Masquer la courbe »
    DrawIconBtn(g, B_EQCURVE, g_showCurve ? TR(L"Masquer la courbe") : TR(L"Afficher la courbe"), [](Graphics& gg, Pen& p, float cx, float cy) {
        PointF pts[7];   // petite onde
        for (int i = 0; i < 7; ++i) { const float u = (float)i / 6.0f; pts[i] = PointF(cx - 9.0f + u * 18.0f, cy - sinf(u * 6.2831853f) * 5.0f); }
        gg.DrawCurve(&p, pts, 7, 0.5f);
    }, true);

    if (g_showCurve) {
        {   // S'écouter (comme dans l'onglet Micro)
            const bool en = IsEnabled(B_LISTEN), hot = en && g_hot == B_LISTEN, down = hot && g_down == B_LISTEN;
            Color fill = !en ? Color(24, 255, 255, 255)
                       : g_listen ? (down ? Color(255, 20, 60, 38) : hot ? Color(255, 36, 96, 62) : Color(255, 28, 78, 50))
                       : (down ? Color(70, 0, 0, 0) : hot ? Color(80, 255, 255, 255) : cCard);
            FillRound(g, RF(kRcListen), 10, fill);
            Txt(g, g_listen ? TR(L"S'écouter : activé") : TR(L"S'écouter : désactivé"), 14, true,
                !en ? Color(120, 255, 255, 255) : g_listen ? cGreen : cText, RF(kRcListen), StringAlignmentCenter);
        }
        wchar_t info[96];
        const LONG fr = g_sp ? g_sp->speechFrames : 0;
        if (fr < 20) StringCchCopyW(info, 96, TR(L"Parle pour analyser ta voix"));
        else         StringCchPrintfW(info, 96, TR(L"Voix analysée : %d s"), (int)(fr * EQ_FRAME_SEC));
        Txt(g, info, 13, false, Color(255, 138, 145, 160), RectF((REAL)kRcEqInfo.left + 16.0f, (REAL)kRcEqInfo.top, (REAL)(kRcEqInfo.right - kRcEqInfo.left - 16), (REAL)(kRcEqInfo.bottom - kRcEqInfo.top)));
        DrawBtn(g, B_EQFORGET, L"", 0);
        Txt(g, TR(L"Oublier voix"), 11, false, IsEnabled(B_EQFORGET) ? cText : Color(120, 255, 255, 255), RF(kRcEqForget), StringAlignmentCenter);

        // barre au-dessus de la courbe : profil vocal, profil micro, correction automatique
        Txt(g, TR(L"Profil vocal"), 12, false, cMuted, RectF((REAL)kRcEqVox.left, (REAL)kEqBarY, 160.0f, 20.0f));
        Txt(g, TR(L"Profil micro"), 12, false, cMuted, RectF((REAL)kRcEqProf.left, (REAL)kEqBarY, 160.0f, 20.0f));
        Txt(g, TR(L"Correction automatique"), 12, false, cMuted, RectF((REAL)kRcAuto.left, (REAL)kEqBarY, 260.0f, 20.0f));
        wchar_t t[96];
        StringCchPrintfW(t, 96, TR(L"Voix : %s"), TR(kEqVoiceName[g_vox]));
        DrawEqDropdown(g, B_EQVOX, t, true);
        StringCchPrintfW(t, 96, TR(L"Micro : %s"), TR(kEqProfile[g_prof].name));
        DrawEqDropdown(g, B_EQPROF, t, true);
        const Pen vd(Color(110, 184, 180, 214), 1.5f);
        g.DrawLine(&vd, (REAL)kEqVDiv2, (REAL)kEqBarY + 4.0f, (REAL)kEqVDiv2, (REAL)kEqBarY + 54.0f);
    }

    if (g_showCurve) DrawBtn(g, B_AUTOEQ, L"Auto-EQ", 1);
    if (g_showCurve) {   // force de l'Auto-EQ (curseur horizontal 0..100 %)
        const RECT& r = kRcEqStr;
        const bool hot = g_hot == B_EQSTR || g_dragStr;
        wchar_t t[32];
        Txt(g, TR(L"Force :"), 13, false, cMuted, RectF((REAL)r.left, (REAL)r.top, 54.0f, (REAL)(r.bottom - r.top)));
        const float x0 = StrX0(), x1 = StrX1(), cy = (float)(r.top + r.bottom) * 0.5f;
        const float kx = x0 + (x1 - x0) * (float)g_auto / 100.0f;
        FillRound(g, RectF(x0, cy - 3.0f, x1 - x0, 6.0f), 3.0f, Color(70, 0, 0, 0));
        if (kx > x0 + 0.5f) FillRound(g, RectF(x0, cy - 3.0f, kx - x0, 6.0f), 3.0f, Color(255, 255, 255, 255));
        SolidBrush kb(Color(255, 232, 232, 242));
        const float kr = hot ? 9.5f : 8.5f;
        g.FillEllipse(&kb, kx - kr, cy - kr, kr * 2.0f, kr * 2.0f);
        StringCchPrintfW(t, 32, L"%d %%", g_auto);
        Txt(g, t, 13, true, cText, RectF(x1 + 10.0f, (REAL)r.top, (REAL)r.right - x1 - 10.0f, (REAL)(r.bottom - r.top)), StringAlignmentFar);
    }

    if (g_showCurve) DrawEqGraph(g);

    // presets : liste déroulante + corbeille
    DrawEqDropdown(g, B_PRESET, g_presetCur.empty() ? TR(L"Presets") : g_presetCur.c_str());
    {
        DrawBtn(g, B_PRESETDEL, L"", 0);
        const RECT& r = kRcPresetDel;
        const Color tc = IsEnabled(B_PRESETDEL) ? cText : Color(120, 255, 255, 255);
        const float cx = (float)(r.left + r.right) * 0.5f, cy = (float)(r.top + r.bottom) * 0.5f;
        Pen p(tc, 1.8f); p.SetStartCap(LineCapRound); p.SetEndCap(LineCapRound); p.SetLineJoin(LineJoinRound);
        g.DrawLine(&p, cx - 8.0f, cy - 5.0f, cx + 8.0f, cy - 5.0f);                                  // couvercle
        PointF poignee[4] = { PointF(cx - 3.0f, cy - 5.0f), PointF(cx - 3.0f, cy - 8.0f), PointF(cx + 3.0f, cy - 8.0f), PointF(cx + 3.0f, cy - 5.0f) };
        g.DrawLines(&p, poignee, 4);
        PointF corps[4] = { PointF(cx - 6.0f, cy - 2.0f), PointF(cx - 5.0f, cy + 8.0f), PointF(cx + 5.0f, cy + 8.0f), PointF(cx + 6.0f, cy - 2.0f) };
        g.DrawLines(&p, corps, 4);
        g.DrawLine(&p, cx - 2.0f, cy + 1.0f, cx - 2.0f, cy + 5.0f);
        g.DrawLine(&p, cx + 2.0f, cy + 1.0f, cx + 2.0f, cy + 5.0f);
    }

    DrawEqSliders(g);

    // Réinitialiser (EQ à zéro) / Enregistrer le preset
    DrawIconBtn(g, B_EQRESET, TR(L"Réinitialiser"), [](Graphics& gg, Pen& p, float cx, float cy) {
        DrawResetIcon(gg, p, cx, cy);
    }, 2);
    DrawIconBtn(g, B_PRESETSAVE, TR(L"Enregistrer le preset"), [](Graphics& gg, Pen& p, float cx, float cy) {
        GraphicsPath path; RoundPath(path, RectF(cx - 8.0f, cy - 8.0f, 16.0f, 16.0f), 2.5f);   // disquette
        gg.DrawPath(&p, &path);
        gg.DrawRectangle(&p, cx - 4.5f, cy - 8.0f, 9.0f, 5.0f);
        gg.DrawRectangle(&p, cx - 5.0f, cy + 1.0f, 10.0f, 7.0f);
    }, 2);
}

static std::wstring HotkeyText(UINT mods, UINT vk);

static void DrawMicPanel(Graphics& g)
{
    if (g_detail >= 0 || g_tab != TAB_MIC) return;   // seulement dans l'onglet « Micro » (pas dans les paramètres d'un plugin)
    // Bouton « Micro » (sous le titre)
    {
        const bool hot = g_hot == B_MICBTN, down = hot && g_down == B_MICBTN;
        FillRound(g, RF(kRcMicBtn), 10, (g_micOpen || down) ? Color(90, 255, 255, 255) : hot ? Color(80, 255, 255, 255) : cCard);
        Pen ip(cText, 1.8f); ip.SetStartCap(LineCapRound); ip.SetEndCap(LineCapRound);
        GraphicsState st = g.Save();
        g.TranslateTransform((REAL)kRcMicBtn.left + 24.0f, (REAL)(kRcMicBtn.top + kRcMicBtn.bottom) * 0.5f);
        g.ScaleTransform(0.62f, 0.62f);
        DrawMicIcon(g, 0.0f, 0.0f, ip);
        g.Restore(st);
        const wchar_t* mbName = (g_micSel >= 0 && g_micSel < (int)g_devNames.size()) ? TR(g_devNames[g_micSel].c_str()) : TR(L"Aucun micro détecté");
        Txt(g, mbName, 15, true, cText, RectF((REAL)kRcMicBtn.left + 44, (REAL)kRcMicBtn.top, (REAL)(kRcMicBtn.right - kRcMicBtn.left) - 44 - 34, (REAL)(kRcMicBtn.bottom - kRcMicBtn.top)));
        DrawChevron(g, (REAL)kRcMicBtn.right - 18, (REAL)(kRcMicBtn.top + kRcMicBtn.bottom) / 2);
    }
    if (!g_micOpen) return;
    // Panneau déplié : fond opaque au-dessus du contenu
    FillRound(g, RF(kRcMicPanel), 16, Color(255, 66, 54, 124));
    {
        GraphicsPath bp; RoundPath(bp, RF(kRcMicPanel), 16);
        Pen bd(Color(70, 255, 255, 255), 1.0f);
        g.DrawPath(&bd, &bp);
    }
    bool hotMic = g_hot == B_MIC;
    FillRound(g, RF(kRcMic), 10, hotMic ? Color(80, 255, 255, 255) : cCard);
    const wchar_t* micName = (g_micSel >= 0 && g_micSel < (int)g_devNames.size()) ? TR(g_devNames[g_micSel].c_str()) : TR(L"Aucun micro détecté");
    Txt(g, micName, 15, false, cText, RectF((REAL)kRcMic.left + 16, (REAL)kRcMic.top, (REAL)(kRcMic.right - kRcMic.left) - 170, (REAL)(kRcMic.bottom - kRcMic.top)));
    if (g_micSel >= 0) {
        SolidBrush dot(g_installed ? cGreen : Color(255, 176, 172, 208));
        g.FillEllipse(&dot, (REAL)kRcMic.right - 136, (REAL)(kRcMic.top + kRcMic.bottom) / 2 - 4, 8.0f, 8.0f);
        Txt(g, g_installed ? TR(L"Installé") : TR(L"Non installé"), 13, false, g_installed ? cGreen : cMuted,
            RectF((REAL)kRcMic.right - 122, (REAL)kRcMic.top, 90, (REAL)(kRcMic.bottom - kRcMic.top)));
    }
    DrawChevron(g, (REAL)kRcMic.right - 18, (REAL)(kRcMic.top + kRcMic.bottom) / 2);

    DrawBtn(g, B_REFRESH, TR(L"Actualiser"), 0);
    DrawBtn(g, B_INSTALL, TR(L"Installer sur ce micro"), 1);
    DrawBtn(g, B_UNINSTALL, TR(L"Désinstaller"), 0);
    {   // S'écouter : active « Écouter ce périphérique » (on entend sa voix avec les plugins)
        const bool en = IsEnabled(B_LISTEN), hot = en && g_hot == B_LISTEN, down = hot && g_down == B_LISTEN;
        Color fill = !en ? Color(24, 255, 255, 255)
                   : g_listen ? (down ? Color(255, 20, 60, 38) : hot ? Color(255, 36, 96, 62) : Color(255, 28, 78, 50))
                   : (down ? Color(70, 0, 0, 0) : hot ? Color(80, 255, 255, 255) : cCard);
        FillRound(g, RF(kRcListen), 10, fill);
        Txt(g, g_listen ? TR(L"S'écouter : activé") : TR(L"S'écouter : désactivé"), 14, true,
            !en ? Color(120, 255, 255, 255) : g_listen ? cGreen : cText, RF(kRcListen), StringAlignmentCenter);
        Txt(g, TR(L"Entends ta voix avec les plugins en direct (casque conseillé pour éviter l'écho)."), 12, false,
            Color(255, 176, 172, 208), RectF((REAL)kRcListen.right + 12, (REAL)kRcListen.top, 360, (REAL)(kRcListen.bottom - kRcListen.top)),
            StringAlignmentNear, StringAlignmentCenter, true);
    }
}

// Logo « haut-parleur » (muet : une croix à la place des ondes)
static void DrawSpeakerIcon(Graphics& g, float cx, float cy, Color col, bool muted)
{
    SolidBrush br(col);
    PointF body[6] = { PointF(cx - 9, cy - 3), PointF(cx - 5, cy - 3), PointF(cx, cy - 7), PointF(cx, cy + 7), PointF(cx - 5, cy + 3), PointF(cx - 9, cy + 3) };
    g.FillPolygon(&br, body, 6);
    Pen p(col, 1.8f); p.SetStartCap(LineCapRound); p.SetEndCap(LineCapRound);
    if (muted) {
        g.DrawLine(&p, cx + 4, cy - 3, cx + 10, cy + 3);
        g.DrawLine(&p, cx + 10, cy - 3, cx + 4, cy + 3);
    } else {
        g.DrawArc(&p, cx - 5.0f, cy - 5.0f, 10.0f, 10.0f, -50.0f, 100.0f);
        g.DrawArc(&p, cx - 9.0f, cy - 9.0f, 18.0f, 18.0f, -50.0f, 100.0f);
    }
}

// Logo du bouton « Mixeur » : 3 curseurs verticaux
static void DrawMixerIcon(Graphics& g, float cx, float cy, Color col, const Color* midKnob = nullptr)   // midKnob : couleur du curseur du centre
{
    Pen p(col, 1.8f); p.SetStartCap(LineCapRound); p.SetEndCap(LineCapRound);
    SolidBrush br(col);
    static const float ox[3] = { -8.0f, 0.0f, 8.0f }, oy[3] = { -3.0f, 4.0f, -1.0f };
    for (int k = 0; k < 3; ++k) {
        g.DrawLine(&p, cx + ox[k], cy - 9.0f, cx + ox[k], cy + 9.0f);
        if (k == 1 && midKnob) { SolidBrush kb(*midKnob); g.FillEllipse(&kb, cx + ox[k] - 3.5f, cy + oy[k] - 3.5f, 7.0f, 7.0f); }
        else g.FillEllipse(&br, cx + ox[k] - 3.5f, cy + oy[k] - 3.5f, 7.0f, 7.0f);
    }
}

// Logos des onglets (blancs, sans rond autour, comme les autres logos du logiciel)
static void DrawTabIcon(Graphics& g, int t, float cx, float cy, Color col)
{
    SolidBrush br(col);
    GraphicsState st = g.Save();
    g.TranslateTransform(cx, cy);
    if (t == TAB_MIC) {
        g.ScaleTransform(0.72f, 0.72f);
        Pen p(col, 2.5f); p.SetStartCap(LineCapRound); p.SetEndCap(LineCapRound);
        DrawMicIcon(g, 0.0f, 0.0f, p, &cYellow);   // haut du micro en jaune, socle de la couleur de l'onglet
    } else if (t == TAB_MIX) {
        g.ScaleTransform(1.2f, 1.2f);
        DrawMixerIcon(g, 0.0f, 0.0f, col, &cYellow);   // seul le curseur du centre est jaune
    } else if (t == TAB_FX) {   // étincelles (effets)
        const float PI = 3.14159265f;
        auto star = [&](float x, float y, float r) {
            PointF pts[8];
            for (int i = 0; i < 8; ++i) {
                const float a = (float)i * PI / 4.0f - PI / 2.0f, rr = (i % 2 == 0) ? r : r * 0.3f;
                pts[i] = PointF(x + rr * cosf(a), y + rr * sinf(a));
            }
            g.FillPolygon(&br, pts, 8);
        };
        star(-2.0f, 2.5f, 10.0f);
        { SolidBrush yb(cYellow); PointF pts[8]; const float x = 8.0f, y = -8.0f, r = 5.0f;   // petite étoile en haut à droite : jaune
          for (int i = 0; i < 8; ++i) { const float a = (float)i * PI / 4.0f - PI / 2.0f, rr = (i % 2 == 0) ? r : r * 0.3f; pts[i] = PointF(x + rr * cosf(a), y + rr * sinf(a)); }
          g.FillPolygon(&yb, pts, 8); }
        star(8.5f, 8.5f, 3.2f);
    } else {   // soundboard : 4 pads
        for (int r = 0; r < 2; ++r)
            for (int c = 0; c < 2; ++c)
                FillRound(g, RectF(-9.5f + c * 10.5f, -9.5f + r * 10.5f, 8.5f, 8.5f), 2.5f, (r == 0 && c == 1) ? Color(255, 242, 198, 109) : col);
    }
    g.Restore(st);
}

// Barre d'onglets à gauche : logo, puis Micro / Mixeur / Effets / Soundboard
static void DrawSidebar(Graphics& g)
{
    const RectF pr = RF(kRcSide);
    FillRound(g, pr, 22, Color(80, 12, 9, 44));
    {
        GraphicsPath bp; RoundPath(bp, pr, 22);
        Pen bd(Color(34, 255, 255, 255), 1.0f);
        g.DrawPath(&bd, &bp);
    }
    {   // logo : l'onde fournie, centrée en haut de la carte des onglets
        static Bitmap* bmp = LoadPngLogo(kLogoWavePng, sizeof(kLogoWavePng));
        const float w = 140.0f, h = w * (float)kLogoWaveH / (float)kLogoWaveW;
        DrawLogoImage(g, bmp, RectF(pr.X + (pr.Width - w) * 0.5f, pr.Y + 46.0f - h * 0.5f, w, h));
    }
    static const wchar_t* const kTabNames[4] = { L"Micro", L"Mixeur", L"Effets", L"Soundboard" };
    for (int t = 0; t < 4; ++t) {
        const RectF rf = RF(kRcTab[t]);
        const bool act = g_tab == t, hot = g_hot == B_TAB0 + t, down = hot && g_down == B_TAB0 + t;
        if (act) {
            FillRound(g, rf, 14, Color(74, 255, 255, 255));
            FillRound(g, RectF(rf.X, rf.Y + 11.0f, 4.0f, rf.Height - 22.0f), 2.0f, cYellow);
        } else if (hot) {
            FillRound(g, rf, 14, down ? Color(22, 255, 255, 255) : Color(36, 255, 255, 255));
        }
        const Color ic = act ? cIconOn : Color(205, 216, 212, 240);
        DrawTabIcon(g, t, rf.X + 34.0f, rf.Y + rf.Height * 0.5f, ic);
        Txt(g, TR(kTabNames[t]), 15, act, act ? cText : Color(240, 216, 212, 240), RectF(rf.X + 60.0f, rf.Y, rf.Width - 66.0f, rf.Height));
    }
}

// Logo des applications du mixeur : vraie icône du .exe (mise en cache) ; null = pas d'icône (sons système, processus inaccessible)
static std::map<std::wstring, Bitmap*> g_mixIcons;
static Bitmap* MixIconForKey(const std::wstring& key)
{
    if (key.empty() || key[0] == L'*' || key.compare(0, 4, L"pid:") == 0) return nullptr;
    auto it = g_mixIcons.find(key);
    if (it != g_mixIcons.end()) return it->second;
    Bitmap* bmp = nullptr;
    HICON hi = nullptr;
    UINT iid = 0;
    if (PrivateExtractIconsW(key.c_str(), 0, 64, 64, &hi, &iid, 1, 0) < 1 || !hi) {
        HICON hiSmall = nullptr;
        hi = nullptr;
        if (ExtractIconExW(key.c_str(), 0, &hi, &hiSmall, 1) < 1) hi = nullptr;
        if (hiSmall) DestroyIcon(hiSmall);
    }
    if (hi) {
        Bitmap* b = Bitmap::FromHICON(hi);
        if (b && b->GetLastStatus() == Ok) bmp = b; else delete b;
        DestroyIcon(hi);
    }
    g_mixIcons[key] = bmp;
    return bmp;
}
static Bitmap* MixIconFor(const MixApp& a) { return a.system ? nullptr : MixIconForKey(a.key); }
static void MixFreeIcons() { for (auto& kv : g_mixIcons) delete kv.second; g_mixIcons.clear(); }   // onglet Mixeur quitté : plus aucune icône en mémoire

// Page « Mixeur » : sortie audio, puis une carte verticale par application (icône, nom, curseur vertical avec niveau en direct translucide, %, muet)
static void DrawMixPage(Graphics& g)
{
    MixClampScroll();
    {   // choix de la sortie audio
        const RECT dv = MixDevRect();
        const float dh = (float)(dv.bottom - dv.top), dmid = (float)(dv.top + dv.bottom) * 0.5f;
        FillRound(g, RF(dv), 12, g_hot == B_MIXDEV ? Color(80, 255, 255, 255) : cCard);
        DrawSpeakerIcon(g, (float)dv.left + 26.0f, dmid, cText, false);
        Txt(g, TR(L"Sortie audio"), 12, true, cMuted, RectF((REAL)dv.left + 50, (REAL)dv.top, 100, dh));
        const bool follow = g_mixDevId.empty() && !g_mixDevName.empty();
        Txt(g, g_mixDevName.empty() ? TR(L"Aucune sortie audio détectée") : g_mixDevName.c_str(), 15, false, cText,
            RectF((REAL)dv.left + 156, (REAL)dv.top, (REAL)(dv.right - dv.left) - 156 - 58, dh));
        if (follow) {   // sortie par défaut de Windows (suivie) : simple point vert
            SolidBrush dot(cGreen);
            g.FillEllipse(&dot, (REAL)dv.right - 46, dmid - 4, 8.0f, 8.0f);
        }
        DrawChevron(g, (REAL)dv.right - 20, dmid);
    }
    {   // bouton « Applications masquées »
        const RECT hr = MixHiddenRect();
        const RectF hf = RF(hr);
        const bool hot = g_hot == B_MIXHID, down = hot && g_down == B_MIXHID;
        FillRound(g, hf, 14, down ? Color(34, 255, 255, 255) : hot ? Color(74, 255, 255, 255) : Color(48, 255, 255, 255));
        {
            GraphicsPath bp; RoundPath(bp, hf, 14);
            Pen bd(Color(hot ? 90 : 56, 255, 255, 255), 1.0f);
            g.DrawPath(&bd, &bp);
        }
        const float ex = hf.X + 28.0f, ey = hf.Y + hf.Height * 0.5f;   // logo : œil barré
        Pen ep(cText, 1.8f); ep.SetStartCap(LineCapRound); ep.SetEndCap(LineCapRound);
        g.DrawBezier(&ep, ex - 10.0f, ey, ex - 5.0f, ey - 7.0f, ex + 5.0f, ey - 7.0f, ex + 10.0f, ey);
        g.DrawBezier(&ep, ex - 10.0f, ey, ex - 5.0f, ey + 7.0f, ex + 5.0f, ey + 7.0f, ex + 10.0f, ey);
        g.DrawEllipse(&ep, ex - 2.6f, ey - 2.6f, 5.2f, 5.2f);
        g.DrawLine(&ep, ex - 8.0f, ey + 8.0f, ex + 8.0f, ey - 8.0f);
        Txt(g, TR(L"Applications masquées"), 14, false, cText, RectF(hf.X + 50.0f, hf.Y, hf.Width - 58.0f, hf.Height));
    }
    const int pinned = MixPinned();
    const int n = (int)MixVisible().size() - pinned, vis = MixShown();   // n : cartes d'applications (hors micro)
    if (n == 0) {
        const float tx = pinned ? (float)(kRcSide.right + kMixMicOffset + kMixCardW + kMixMicGap) : 24.0f;
        Txt(g, g_mixHidden.empty() ? TR(L"Aucune application n'utilise le son pour le moment.") : TR(L"Toutes les applications sont masquées."), 14, false, cMuted, RectF(tx, (REAL)kMixTop, 1152.0f - tx, 80.0f), StringAlignmentCenter);
        if (!pinned) return;
    }
    for (int v = 0; v < vis; ++v) {
        const int i = MixSlotApp(v);
        if (i < 0) continue;
        const MixApp& a = g_mixApps[i];
        const RECT c = MixCardRect(v);
        const float cx = (float)(c.left + c.right) * 0.5f;
        const bool dim = a.muted || !a.active;
        FillRound(g, RF(c), 22, Color(36, 255, 255, 255));

        {   // icône de l'application
            const float is = 44.0f, ix = cx - is * 0.5f, iy = (float)c.top + 24.0f;
            Bitmap* ic = a.mic ? nullptr : MixIconFor(a);
            if (a.mic) {   // micro : même logo que l'onglet « Micro » (haut du micro en jaune)
                FillRound(g, RectF(ix, iy, is, is), 13, Color(40, 255, 255, 255));
                GraphicsState st = g.Save();
                g.TranslateTransform(cx, iy + is * 0.5f);
                Pen mp(a.muted ? cMuted : cText, 2.5f); mp.SetStartCap(LineCapRound); mp.SetEndCap(LineCapRound);
                const Color capc = a.muted ? cMuted : cYellow;
                DrawMicIcon(g, 0.0f, 0.0f, mp, &capc);
                g.Restore(st);
            } else if (ic) {
                const float al = dim ? 0.45f : 1.0f;
                ImageAttributes ia;
                ColorMatrix cm = {{ { 1, 0, 0, 0, 0 }, { 0, 1, 0, 0, 0 }, { 0, 0, 1, 0, 0 }, { 0, 0, 0, al, 0 }, { 0, 0, 0, 0, 1 } }};
                ia.SetColorMatrix(&cm);
                GraphicsState st = g.Save();
                g.SetInterpolationMode(InterpolationModeHighQualityBicubic);
                g.DrawImage(ic, Rect((INT)ix, (INT)iy, (INT)is, (INT)is), 0, 0, (INT)ic->GetWidth(), (INT)ic->GetHeight(), UnitPixel, &ia);
                g.Restore(st);
            } else {
                FillRound(g, RectF(ix, iy, is, is), 13, Color(40, 255, 255, 255));
                GraphicsState st = g.Save();
                g.TranslateTransform(cx, iy + is * 0.5f);
                g.ScaleTransform(1.5f, 1.5f);
                DrawSpeakerIcon(g, 0.0f, 0.0f, dim ? cMuted : (a.master ? cYellow : cText), a.muted);
                g.Restore(st);
            }
        }
        Txt(g, a.mic ? TR(L"Micro") : a.master ? TR(L"Volume Windows") : a.system ? TR(L"Sons système") : a.name.c_str(), 14, false, dim ? cMuted : cText,
            RectF((REAL)c.left + 6, (REAL)c.top + 76, (REAL)(c.right - c.left) - 12, 26), StringAlignmentCenter);

        // curseur vertical + niveau sonore en direct (colonne translucide derrière le curseur)
        const float ty0 = (float)MixTrackTop(c), ty1 = (float)MixTrackBot(c);
        {
            const float colW = 26.0f;
            const RectF col(cx - colW * 0.5f, ty0 - 8.0f, colW, ty1 - ty0 + 16.0f);
            FillRound(g, col, 13.0f, Color(20, 255, 255, 255));
            const float lv = std::max(0.0f, std::min(1.0f, a.level));
            // niveau en direct et traînée : deux « pilules » arrondies de même largeur, alignées en bas ; la traînée (toujours >= niveau en direct)
            // est dessinée dessous. Alpha 40 + alpha 66 par-dessus = même rendu qu'avant pour le niveau en direct (alpha 96), bout arrondi comme la traînée.
            const float colBot = col.Y + col.Height;
            const float liveH = lv > 0.01f ? std::max(14.0f, col.Height * lv) : 0.0f;
            const float trH = std::max(0.0f, std::min(1.0f, a.trail)) > 0.01f ? std::max(14.0f, col.Height * std::min(1.0f, a.trail)) : 0.0f;
            if (trH > 0.0f) FillRound(g, RectF(col.X, colBot - trH, colW, trH), 13.0f, Color(40, 255, 255, 255));        // traînée (plus sombre)
            // niveau en direct : couleur d'après la crête, toujours translucide (normal : blanc ; -6 à 0 dB : orange ; 0 dB et plus : rouge)
            const Color liveCol = a.zone >= 2 ? Color(120, 239, 68, 68) : a.zone == 1 ? Color(120, 255, 152, 0) : Color(66, 255, 255, 255);
            if (liveH > 0.0f) FillRound(g, RectF(col.X, colBot - liveH, colW, liveH), 13.0f, liveCol);   // niveau en direct
            {   // niveau en décibels (échelle de la barre : -60 dB = vide, 0 dB = pleine), à côté de la barre
                wchar_t db[16];
                float ly = col.Y + col.Height - 10.0f;
                if (lv > 0.01f) {
                    StringCchPrintfW(db, 16, L"%d dB", (int)floorf(-60.0f + 60.0f * lv + 0.5f));
                    ly = col.Y + col.Height - std::max(14.0f, col.Height * lv);
                } else StringCchPrintfW(db, 16, L"-\u221E dB");
                ly = std::max(col.Y + 2.0f, std::min(col.Y + col.Height - 16.0f, ly));
                Txt(g, db, 11, false, dim ? cMuted : Color(235, 216, 212, 240), RectF(cx + colW * 0.5f + 4.0f, ly, 52.0f, 14.0f));
            }
        }
        {
            const int vol = (int)floorf(a.volume * 100.0f + 0.5f);
            const float yv = ty1 - (ty1 - ty0) * (float)vol / 100.0f;
            const bool hot = g_hot == B_MIX + 4 * i + 1 || g_dragMix == i;
            Pen tr(Color(70, 255, 255, 255), 6.0f); tr.SetStartCap(LineCapRound); tr.SetEndCap(LineCapRound);
            g.DrawLine(&tr, cx, ty0, cx, ty1);
            if (vol > 0) {
                const Color fc = a.muted ? Color(110, 242, 198, 109) : cYellow;
                Pen gl(Color(a.muted ? 14 : 44, 242, 198, 109), 14.0f); gl.SetStartCap(LineCapRound); gl.SetEndCap(LineCapRound);
                g.DrawLine(&gl, cx, ty1, cx, yv);
                Pen fp(fc, 6.0f); fp.SetStartCap(LineCapRound); fp.SetEndCap(LineCapRound);
                g.DrawLine(&fp, cx, ty1, cx, yv);
            }
            SolidBrush sh(Color(50, 0, 0, 0));
            g.FillEllipse(&sh, cx - 11.0f, yv - 9.0f, 22.0f, 22.0f);
            SolidBrush th(hot ? Color(255, 255, 255, 255) : Color(255, 244, 242, 250));
            g.FillEllipse(&th, cx - 10.0f, yv - 10.0f, 20.0f, 20.0f);
            wchar_t pc[16];
            StringCchPrintfW(pc, 16, L"%d %%", vol);
            Txt(g, pc, 15, true, dim ? cMuted : cText, RectF((REAL)c.left, ty1 + 26.0f, (REAL)(c.right - c.left), 24.0f), StringAlignmentCenter);
        }
        {   // bouton muet
            const RECT mr = MixMuteRect(c);
            const int mid = B_MIX + 4 * i;
            const bool hot = g_hot == mid, down = hot && g_down == mid;
            Color fill = a.muted ? (down ? Color(150, 239, 68, 68) : hot ? Color(120, 239, 68, 68) : Color(80, 239, 68, 68))
                                 : (down ? Color(24, 255, 255, 255) : hot ? Color(80, 255, 255, 255) : Color(34, 255, 255, 255));
            FillRound(g, RF(mr), 12, fill);
            const float bx = (float)(mr.left + mr.right) * 0.5f - 0.5f, by = (float)(mr.top + mr.bottom) * 0.5f;
            const Color ic = a.muted ? Color(255, 255, 150, 150) : cText;
            if (a.mic) {   // micro : bouton muet avec un micro (barré quand il est coupé)
                GraphicsState st = g.Save();
                g.TranslateTransform(bx, by);
                g.ScaleTransform(0.62f, 0.62f);
                Pen mp(ic, 3.0f); mp.SetStartCap(LineCapRound); mp.SetEndCap(LineCapRound);
                DrawMicIcon(g, 0.0f, 0.0f, mp);
                if (a.muted) g.DrawLine(&mp, -15.0f, -18.0f, 15.0f, 20.0f);
                g.Restore(st);
            } else DrawSpeakerIcon(g, bx, by, ic, a.muted);
        }
        if (!a.mic) {   // petit « ^ » en bas au centre : masque la carte de cette application (pas pour le micro)
            const RECT hr = MixHideRect(c);
            const bool hot = g_hot == B_MIX + 4 * i + 2;
            const float hx = (float)(hr.left + hr.right) * 0.5f, hy = (float)(hr.top + hr.bottom) * 0.5f;
            if (hot) FillRound(g, RF(hr), 8, Color(40, 255, 255, 255));
            Pen cp(hot ? cText : cMuted, 2.0f); cp.SetStartCap(LineCapRound); cp.SetEndCap(LineCapRound); cp.SetLineJoin(LineJoinRound);
            PointF pts[3] = { PointF(hx - 6, hy + 3), PointF(hx, hy - 3), PointF(hx + 6, hy + 3) };
            g.DrawLines(&cp, pts, 3);
        }
    }
    if (n > vis - pinned) {   // barre de défilement horizontale (molette) : défilent les cartes d'applications, pas le micro
        const int cap = vis - pinned;
        const float tx = 24.0f, tw = 1128.0f, ty = (float)(kMixTop + kMixCardH + 20);
        FillRound(g, RectF(tx, ty, tw, 4.0f), 2.0f, Color(30, 255, 255, 255));
        const float hw = std::max(40.0f, tw * (float)cap / (float)n);
        const float hx = tx + (tw - hw) * (float)g_mixScroll / (float)(n - cap);
        FillRound(g, RectF(hx, ty, hw, 4.0f), 2.0f, Color(120, 255, 255, 255));
    }
}

static void DrawOrdPanel(Graphics& g)
{
    if (g_detail >= 0 || (g_tab != TAB_MIC && g_tab != TAB_FX) || !g_ordOpen || !g_sh) return;
    RECT pr; float lt, p; OrdGeom(&pr, &lt, &p);
    const int n = OrdN();
    FillRound(g, RF(pr), 16, Color(255, 66, 54, 124));
    {
        GraphicsPath bp; RoundPath(bp, RF(pr), 16);
        Pen bd(Color(70, 255, 255, 255), 1.0f);
        g.DrawPath(&bd, &bp);
    }
    Txt(g, TR(L"ORDRE D'APPLICATION"), 11, true, cMuted, RectF((REAL)pr.left + 20, (REAL)pr.top + 12, 300, 16));
    {   // petit bouton « Réinitialiser » : remet l'ordre par défaut
        const RECT rr = OrdRstRect(pr);
        const bool hot = g_hot == B_ORDRST, down = hot && g_down == B_ORDRST;
        FillRound(g, RF(rr), 9, down ? Color(24, 255, 255, 255) : hot ? Color(80, 255, 255, 255) : cCard);
        Txt(g, TR(L"Réinitialiser"), 12, true, cText, RF(rr), StringAlignmentCenter);
    }
    Txt(g, TR(L"Glisse-dépose les plugins pour changer l'ordre. Le n°1 traite le son en premier."), 12, false, Color(255, 176, 172, 208),
        RectF((REAL)pr.left + 20, (REAL)pr.top + 30, (REAL)(pr.right - pr.left) - 40, 30), StringAlignmentNear, StringAlignmentNear, true);
    std::vector<int> ord;   // ord[position] = slot affiché à cette position
    for (int i = 0; i < n; ++i) ord.push_back(i);
    const bool drag = g_ordFrom >= 0 && g_ordFrom < n;
    const int to = std::max(0, std::min(n - 1, g_ordTo));
    if (drag) { ord.erase(ord.begin() + g_ordFrom); ord.insert(ord.begin() + to, g_ordFrom); }
    const float cl = (REAL)pr.left + 16.0f, cw = (REAL)(pr.right - pr.left) - 16.0f - 72.0f, ch = p - 6.0f;
    auto card = [&](int slot, float y, bool lifted) {
        const bool en = g_sh->slots[slot].enabled != 0;
        const RectF rc(cl, y, cw, ch);
        FillRound(g, rc, 9, lifted ? Color(110, 255, 255, 255) : Color(42, 255, 255, 255));
        if (lifted) {
            GraphicsPath bp; RoundPath(bp, rc, 9);
            Pen bd(cYellow, 2.0f);
            g.DrawPath(&bd, &bp);
        }
        FillRound(g, RectF(rc.X + 10, rc.Y + ch * 0.5f - 3.0f, 6, 6), 3.0f, en ? cYellow : Color(110, 255, 255, 255));   // pastille : plugin actif / inactif
        Txt(g, SlotName(slot), 14, false, en ? cText : cMuted, RectF(rc.X + 26, rc.Y, rc.Width - 34, ch));
    };
    for (int i = 0; i < n; ++i) {
        const float y = lt + p * i + 3.0f;
        if (!(drag && i == to)) card(ord[i], y, false);
        wchar_t nb[16]; StringCchPrintfW(nb, 16, L"%d", i + 1);
        Txt(g, nb, 15, true, (drag && i == to) ? cYellow : cText, RectF((REAL)pr.right - 16.0f - 48.0f, y, 48, ch), StringAlignmentCenter);
    }
    if (drag) {
        float y = g_ordY - ch * 0.5f;
        y = std::max(lt, std::min(lt + p * n - ch, y));
        card(g_ordFrom, y, true);
    }
}

static const Color kSbPurple(255, 108, 76, 240), kSbPurpleHot(255, 138, 112, 255), kSbPurpleDown(255, 86, 58, 210), kSbLav(255, 196, 178, 255);   // accent de l'onglet Soundboard
static void DrawSoundboard(Graphics& g)
{
    const RectF card = RF(kRcSb);
    FillRound(g, card, 22, Color(40, 255, 255, 255));   // même carte que les plugins de l'onglet « Micro »
    const int nVis = SbVisCount();
    {   // en-tête : logo onde + titre souligné à gauche, « Importer un son » à droite
        static const float hs[5] = { 10, 22, 32, 20, 8 };
        Pen lp(kSbLav, 3.0f); lp.SetStartCap(LineCapRound); lp.SetEndCap(LineCapRound);
        const float x0 = card.X + 24.0f, cy = card.Y + 32.0f;
        for (int i = 0; i < 5; ++i) g.DrawLine(&lp, x0 + i * 6.5f, cy - hs[i] * 0.5f, x0 + i * 6.5f, cy + hs[i] * 0.5f);
        const wchar_t* title = TR(L"Soundboard");
        Txt(g, title, 18, true, kSbLav, RectF(card.X + 66.0f, card.Y + 16.0f, 320.0f, 32.0f));
        FillRound(g, RectF(card.X + 22.0f, card.Y + 54.0f, 44.0f + TextW(g, title, 18, true), 3.0f), 1.5f, kSbPurple);
        const int fs = SbFreeSlot();
        const RECT ir = SbImportR();
        if (fs >= 0) {
            const int ib = B_SB + fs * 8 + 4;
            const bool hot = g_hot == ib, down = hot && g_down == ib;
            FillRound(g, RF(ir), 18, down ? Color(16, 255, 255, 255) : hot ? Color(70, 255, 255, 255) : Color(28, 255, 255, 255));
            std::wstring t = L"+   " + std::wstring(TR(L"Importer un son"));
            Txt(g, t.c_str(), 13, false, hot ? cText : Color(255, 214, 210, 236), RF(ir), StringAlignmentCenter);
        }
        Txt(g, TR(L"mp3 / wav"), 11, false, cMuted, RectF((REAL)ir.left - 316.0f, card.Y + 22.0f, 300.0f, 16.0f), StringAlignmentFar);
    }
    FillRound(g, RectF(card.X + 12.0f, card.Y + (REAL)kSbHdrH, (REAL)kSbCellW, (REAL)(8 + std::max(nVis, 1) * kSbRowH)), 16, Color(46, 0, 0, 0));   // fond des lignes
    if (nVis == 0)
        Txt(g, TR(L"Aucun son"), 13, false, cMuted, RectF(card.X + 12.0f, card.Y + (REAL)kSbHdrH + 4.0f, (REAL)kSbCellW, (REAL)kSbRowH), StringAlignmentCenter);
    for (int s = 0; s < SB_MAX_SOUNDS; ++s) {
        const int vp = SbVisPos(s);
        if (vp < 0) continue;
        const RECT c = SbCell(s);
        const int base = B_SB + s * 8;
        if (vp > 0) {   // fine séparation entre deux lignes
            Pen sep(Color(22, 255, 255, 255), 1.0f);
            g.DrawLine(&sep, (float)c.left + 10.0f, (float)c.top, (float)c.right - 10.0f, (float)c.top);
        }
        // bouton lecture : rond violet
        {
            const RECT pr = SbPlayR(c);
            const bool hot = g_hot == base, down = hot && g_down == base;
            SolidBrush pb(down ? Color(255, 205, 165, 80) : hot ? Color(255, 249, 214, 140) : cYellow);   // play / pause : jaune
            g.FillEllipse(&pb, RF(pr));
            const float cx = (float)(pr.left + pr.right) * 0.5f + 1.0f, cy = (float)(pr.top + pr.bottom) * 0.5f;
            SolidBrush tb(Color(255, 44, 38, 80));   // icône sombre sur le jaune
            if (SbIsPlaying(s)) {   // en lecture : logo Pause (deux barres)
                g.FillRectangle(&tb, cx - 6.0f, cy - 6.0f, 4.0f, 12.0f);
                g.FillRectangle(&tb, cx + 2.0f, cy - 6.0f, 4.0f, 12.0f);
            } else {                // logo Play (triangle)
                PointF tri[3] = { PointF(cx - 4.5f, cy - 6.5f), PointF(cx - 4.5f, cy + 6.5f), PointF(cx + 6.5f, cy) };
                g.FillPolygon(&tb, tri, 3);
            }
        }
        // nom
        Txt(g, g_sbe[s].name, 14, false, cText, RectF((REAL)c.left + 58, (REAL)c.top, 362, (REAL)(c.bottom - c.top)));
        // curseur de volume propre à ce son
        {
            const int vol = g_sb ? (int)g_sb->slot[s].volume : 100;
            const float x0 = (float)(c.left + kSbTrackX0), x1 = x0 + (float)kSbTrackW, my = (float)(c.top + c.bottom) * 0.5f;
            const bool hot = g_hot == base + 1 || g_dragSb == s;
            Pen tr(Color(46, 255, 255, 255), 5.0f); tr.SetStartCap(LineCapRound); tr.SetEndCap(LineCapRound);
            g.DrawLine(&tr, x0, my, x1, my);
            const float xv = x0 + (x1 - x0) * (float)vol / 100.0f;
            if (vol > 0) {
                Pen fp(cYellow, 5.0f); fp.SetStartCap(LineCapRound); fp.SetEndCap(LineCapRound);
                g.DrawLine(&fp, x0, my, xv, my);
            }
            SolidBrush th(hot ? Color(255, 255, 255, 255) : Color(255, 226, 218, 255));
            g.FillEllipse(&th, xv - 8.0f, my - 8.0f, 16.0f, 16.0f);
            wchar_t pc[16];
            StringCchPrintfW(pc, 16, L"%d %%", vol);
            Txt(g, pc, 13, false, cText, RectF((REAL)(c.left + kSbTrackX0 + kSbTrackW + 8), (REAL)c.top, 50, (REAL)(c.bottom - c.top)), StringAlignmentFar);
        }
        // pitch (jaune = actif)
        {
            const RECT pr = SbPitR(c);
            const bool pon = g_sb && g_sb->slot[s].pit != 0;
            const bool hot = g_hot == base + 6, down = hot && g_down == base + 6;
            if (pon) FillRound(g, RF(pr), 8, down ? Color(255, 205, 165, 80) : hot ? Color(255, 249, 214, 140) : cYellow);
            else     FillRound(g, RF(pr), 8, down ? Color(24, 255, 255, 255) : hot ? Color(80, 255, 255, 255) : cCard);
            const float cx = (float)(pr.left + pr.right) * 0.5f, cy = (float)(pr.top + pr.bottom) * 0.5f, r = 15.0f;
            Pen wave(pon ? Color(255, 44, 38, 80) : cMuted, 2.0f);
            wave.SetStartCap(LineCapRound); wave.SetEndCap(LineCapRound); wave.SetLineJoin(LineJoinRound);
            PointF pts[32];
            const int n = 32;
            for (int i = 0; i < n; ++i) {   // même logo que le plugin Pitch : une onde dont la fréquence augmente
                const float u = (float)i / (float)(n - 1);
                const float ph = 6.2831853f * (0.9f * u + 1.5f * u * u);
                const float env = 0.55f + 0.45f * sinf(3.14159265f * u);
                pts[i] = PointF(cx + (u - 0.5f) * r * 1.34f, cy - sinf(ph) * r * 0.34f * env);
            }
            g.DrawLines(&wave, pts, n);
        }
        // vibrato (jaune = actif)
        {
            const RECT vr = SbVibR(c);
            const bool von = g_sb && g_sb->slot[s].vib != 0;
            const bool hot = g_hot == base + 5, down = hot && g_down == base + 5;
            if (von) FillRound(g, RF(vr), 8, down ? Color(255, 205, 165, 80) : hot ? Color(255, 249, 214, 140) : cYellow);
            else     FillRound(g, RF(vr), 8, down ? Color(24, 255, 255, 255) : hot ? Color(80, 255, 255, 255) : cCard);
            const float cx = (float)(vr.left + vr.right) * 0.5f, cy = (float)(vr.top + vr.bottom) * 0.5f, r = 15.0f;
            Pen wave(von ? Color(255, 44, 38, 80) : cMuted, 2.0f);
            wave.SetStartCap(LineCapRound); wave.SetEndCap(LineCapRound); wave.SetLineJoin(LineJoinRound);
            PointF wBig[24], wSml[24];
            const int n = 24;
            for (int i = 0; i < n; ++i) {   // même logo que le plugin Vibrato : deux ondes qui se croisent
                const float u = (float)i / (float)(n - 1);
                const float x = cx + (u - 0.5f) * r * 1.30f;
                wBig[i] = PointF(x, cy - sinf(6.2831853f * (1.15f * u + 0.10f) - 0.9f) * r * 0.44f);
                wSml[i] = PointF(x, cy + sinf(6.2831853f * (0.85f * u + 0.05f) + 0.2f) * r * 0.17f);
            }
            g.DrawLines(&wave, wBig, n);
            g.DrawLines(&wave, wSml, n);
        }
        // raccourci
        {
            const RECT hr = SbHkR(c);
            const bool hot = g_hot == base + 2, down = hot && g_down == base + 2;
            FillRound(g, RF(hr), 8, down ? Color(24, 255, 255, 255) : hot ? Color(80, 255, 255, 255) : cCard);
            const Hotkey& hk = g_hk[HK_SND0 + s];
            if (hk.vk) { std::wstring t = HotkeyText(hk.mods, hk.vk); Txt(g, t.c_str(), 12, true, cText, RF(hr), StringAlignmentCenter); }
            else       Txt(g, TR(L"Raccourci"), 12, false, cMuted, RF(hr), StringAlignmentCenter);
        }
        // retirer : poubelle de l'égaliseur
        {
            const RECT dr = SbDelR(c);
            const bool hot = g_hot == base + 3, down = hot && g_down == base + 3;
            FillRound(g, RF(dr), 8, down ? Color(24, 255, 255, 255) : hot ? Color(90, 255, 90, 90) : Color(0, 255, 255, 255));
            const Color tc = hot ? Color(255, 255, 170, 170) : Color(255, 214, 210, 236);
            const float cx = (float)(dr.left + dr.right) * 0.5f, cy = (float)(dr.top + dr.bottom) * 0.5f;
            Pen p(tc, 1.8f); p.SetStartCap(LineCapRound); p.SetEndCap(LineCapRound); p.SetLineJoin(LineJoinRound);
            g.DrawLine(&p, cx - 8.0f, cy - 5.0f, cx + 8.0f, cy - 5.0f);                                  // couvercle
            PointF poignee[4] = { PointF(cx - 3.0f, cy - 5.0f), PointF(cx - 3.0f, cy - 8.0f), PointF(cx + 3.0f, cy - 8.0f), PointF(cx + 3.0f, cy - 5.0f) };
            g.DrawLines(&p, poignee, 4);
            PointF corps[4] = { PointF(cx - 6.0f, cy - 2.0f), PointF(cx - 5.0f, cy + 8.0f), PointF(cx + 5.0f, cy + 8.0f), PointF(cx + 6.0f, cy - 2.0f) };
            g.DrawLines(&p, corps, 4);
            g.DrawLine(&p, cx - 2.0f, cy + 1.0f, cx - 2.0f, cy + 5.0f);
            g.DrawLine(&p, cx + 2.0f, cy + 1.0f, cx + 2.0f, cy + 5.0f);
        }
    }
    {   // bouton « Enregistrer » sous la carte : enregistre ce que joue le PC ; recliquer pendant l'enregistrement le coupe
        const RECT rr = kRcSbRec;
        const bool rec = g_recState.load() != 0;
        const bool rh = g_hot == B_SBREC, rd = rh && g_down == B_SBREC;
        FillRound(g, RF(rr), 10, rec ? Color(90, 255, 90, 90) : rd ? Color(24, 255, 255, 255) : rh ? Color(80, 255, 255, 255) : cCard);
        const float dy = (float)(rr.top + rr.bottom) * 0.5f;
        if (rec) { SolidBrush sq(Color(255, 235, 90, 90)); g.FillRectangle(&sq, (float)rr.left + 16.0f, dy - 5.0f, 10.0f, 10.0f); }
        else     { SolidBrush dot(Color(255, 235, 90, 90)); g.FillEllipse(&dot, (float)rr.left + 15.0f, dy - 6.0f, 12.0f, 12.0f); }
        wchar_t rt[64];
        if (rec) {
            int left = kRecSec - (int)((GetTickCount64() - g_recT0) / 1000); if (left < 0) left = 0; if (left > kRecSec) left = kRecSec;
            StringCchPrintfW(rt, 64, L"%s · %d s", TR(L"Arrêter"), left);
        } else StringCchPrintfW(rt, 64, TR(L"Enregistrer %d s"), kRecSec);
        Txt(g, rt, 13, true, cText, RectF((REAL)rr.left + 32, (REAL)rr.top, (REAL)(rr.right - rr.left - 36), (REAL)(rr.bottom - rr.top)), StringAlignmentCenter);
    }
}

static void PaintAll(Graphics& g)
{
    g.SetSmoothingMode(SmoothingModeAntiAlias);
    g.SetTextRenderingHint(TextRenderingHintClearTypeGridFit);
    DrawHeader(g);
    DrawSidebar(g);
    DrawLang(g);

    static const int kMicCards[6] = { 0, 1, 6, 5, 8, 7 };   // Gain, Égaliseur, Compresseur / De-esser, Suppression du bruit, Noise Gate
    static const int kFxCards[5]  = { 4, 3, 2, 9, 10 };      // Pitch, Delay, Reverb / Mégaphone, Vibrato

    if (g_detail >= 0) DrawDetail(g);
    else if (g_tab == TAB_MIX) DrawMixPage(g);   // l'onglet « Mixeur » masque les cartes des autres onglets
    else if (g_tab == TAB_SB) DrawSoundboard(g);
    else if (g_tab == TAB_FX) {
        {   // titre + trait de la section ; le bouton « Ordre d'application » est juste SOUS le trait (identique dans « Micro »)
            const float ly = (float)kRcOrdBtn.top - 8.0f;
            Txt(g, TR(L"EFFETS"), 11, true, cMuted, RectF((REAL)kRcCard[4].left, ly - 8.0f, 300, 16));
            const Pen ln(Color(60, 184, 180, 214), 1.0f);
            const float lx = (float)kRcCard[4].left + TextW(g, TR(L"EFFETS"), 11, true) + 14.0f;
            g.DrawLine(&ln, lx, ly, (float)kRcOrdBtn.right - 6.0f, ly);
        }
        DrawBtn(g, B_ORDBTN, TR(L"Ordre d'application"), 0);
        DrawChevron(g, (REAL)kRcOrdBtn.right - 18, (REAL)(kRcOrdBtn.top + kRcOrdBtn.bottom) / 2, true);
        for (int k : kFxCards) DrawCard(g, k);
    } else {
        // Plugins intégrés (traitement de la voix)
        {   // titre + trait de la section ; le bouton « Ordre d'application » est juste SOUS le trait (identique dans « Effets »)
            const float ly = (float)kRcOrdBtn.top - 8.0f;
            Txt(g, TR(L"TRAITEMENT DE LA VOIX"), 11, true, cMuted, RectF((REAL)kRcCard[0].left, ly - 8.0f, 300, 16));
            const Pen ln(Color(60, 184, 180, 214), 1.0f);
            const float lx = (float)kRcCard[0].left + TextW(g, TR(L"TRAITEMENT DE LA VOIX"), 11, true) + 14.0f;
            g.DrawLine(&ln, lx, ly, (float)kRcOrdBtn.right - 6.0f, ly);
        }
        DrawBtn(g, B_ORDBTN, TR(L"Ordre d'application"), 0);
        DrawChevron(g, (REAL)kRcOrdBtn.right - 18, (REAL)(kRcOrdBtn.top + kRcOrdBtn.bottom) / 2, true);
        for (int k : kMicCards) DrawCard(g, k);

        // Plugins ajoutés à la main
        Txt(g, TR(L"PLUGINS AJOUTÉS (.dll)"), 11, true, cMuted, RectF((REAL)kRcList.left, (REAL)kRcList.top - 20, 300, 16));
        {
            const Pen ln(Color(60, 184, 180, 214), 1.0f);
            const float lx = (float)kRcList.left + TextW(g, TR(L"PLUGINS AJOUTÉS (.dll)"), 11, true) + 14.0f, ly = (float)kRcList.top - 12.0f;
            g.DrawLine(&ln, lx, ly, (float)kRcList.right - 6.0f, ly);
        }
        FillRound(g, RF(kRcList), 12, cCard);
        if (g_manual.empty()) {
            Txt(g, TR(L"Aucun plugin ajouté."), 13, false, Color(255, 176, 172, 208), RF(kRcList), StringAlignmentCenter);
        } else {
            GraphicsState st = g.Save();
            g.SetClip(RF(kRcList));
            for (int row = 0; row < g_rowsVis; ++row) {
                int k = g_scroll + row;
                if (k >= (int)g_manual.size()) break;
                int slot = g_manual[k];
                RectF rr((REAL)kRcList.left + 6, (REAL)(kRcList.top + row * kRowH) + 3, (REAL)(kRcList.right - kRcList.left) - 12, (REAL)kRowH - 6);
                bool sel = (k == g_sel), hov = (g_hot == B_ROW + k);
                if (sel)      FillRound(g, rr, 8, Color(90, 245, 166, 35));
                else if (hov) FillRound(g, rr, 8, Color(80, 255, 255, 255));
                bool en = g_sh->slots[slot].enabled != 0;
                wchar_t nm[96];
                StringCchPrintfW(nm, 96, L"%s", slot < (int)g_loaded.size() ? TR(g_loaded[slot].name) : L"?");
                Txt(g, nm, 14, false, en ? cText : cMuted, RectF(rr.X + 14, rr.Y, rr.Width - 114, rr.Height));
                Txt(g, en ? TR(L"actif") : TR(L"désactivé"), 12, true, en ? cGreen : cMuted, RectF(rr.GetRight() - 100, rr.Y, 90, rr.Height), StringAlignmentFar);
            }
            g.Restore(st);
        }
        DrawBtn(g, B_ADD, TR(L"Ajouter un plugin"), 3);
        if (!g_manual.empty()) {   // visibles seulement si un plugin a été ajouté
            DrawBtn(g, B_OPEN, TR(L"Ouvrir"), 0);
            DrawBtn(g, B_TOGGLE, L"On / Off", 0);
            DrawBtn(g, B_REMOVE, TR(L"Retirer"), 2);
        }
    }

    // (plus de texte d'état sous les plugins intégrés ; les messages restent dans spectrapo.log)

    if (g_eqOpen) DrawEqPanel(g);
    DrawOrdPanel(g);
    DrawMicPanel(g);   // en dernier : le panneau « Micro » recouvre le contenu quand il est déplié
}

static void OnPaint(HWND h)
{
    PAINTSTRUCT ps;
    HDC dc = BeginPaint(h, &ps);
    ComputeScale(h);
    RECT rc; GetClientRect(h, &rc);
    HDC m = CreateCompatibleDC(dc);
    HBITMAP bmp = CreateCompatibleBitmap(dc, rc.right, rc.bottom);
    HGDIOBJ old = SelectObject(m, bmp);
    {
        Graphics g(m);
        {   // fond : dégradé violet -> bleu (comme sur le modèle)
            LinearGradientBrush grad(Point(0, 0), Point(0, std::max((int)rc.bottom, 1)), Color(255, 56, 40, 94), Color(255, 30, 38, 100));
            g.FillRectangle(&grad, 0, 0, (int)rc.right, (int)rc.bottom);
        }
        g.TranslateTransform(g_ox, g_oy);
        g.ScaleTransform(g_s, g_s);
        g.TranslateTransform((REAL)kSideW, (REAL)kShiftY);   // le contenu est à droite de la barre d'onglets (x négatifs) et sous l'en-tête (y négatifs)
        PaintAll(g);
    }
    BitBlt(dc, 0, 0, rc.right, rc.bottom, m, 0, 0, SRCCOPY);
    SelectObject(m, old);
    DeleteObject(bmp);
    DeleteDC(m);
    EndPaint(h, &ps);
}

static void DarkTitleBar(HWND h)
{
    HMODULE dwm = LoadLibraryW(L"dwmapi.dll");
    if (!dwm) return;
    typedef HRESULT(WINAPI* Fn)(HWND, DWORD, LPCVOID, DWORD);
    Fn f = (Fn)GetProcAddress(dwm, "DwmSetWindowAttribute");
    if (f) {
        BOOL on = TRUE;
        f(h, 20, &on, sizeof(on));
        COLORREF cap = RGB(18, 20, 26);
        f(h, 35, &cap, sizeof(cap));
    }
}

// ---------------------------------------------------------------------------
// Fenêtres « maison » (même style que la fenêtre du raccourci) : nom d'un preset + confirmations
// ---------------------------------------------------------------------------
struct DlgCtx {
    int mode;                 // 0 = saisie d'un texte, 1 = confirmation
    std::wstring head, msg, okText;
    int okStyle;              // 1 = accent, 2 = danger
    wchar_t text[64];
    bool done, ok;
    int hot, down;
    HWND edit;
    HBRUSH brEdit;
    HFONT font;
};
static const RECT kDlgBox = { 24, 58, 376, 100 }, kDlgOk = { 24, 120, 200, 156 }, kDlgCancel = { 212, 120, 376, 156 };
static const int kDlgW = 400, kDlgH = 176;

static int DlgHit(int px, int py)
{
    int x = (int)(px / g_base), y = (int)(py / g_base);
    if (PtIn(kDlgOk, x, y)) return 1;
    if (PtIn(kDlgCancel, x, y)) return 2;
    return 0;
}

static void DlgBtn(Graphics& g, const DlgCtx* c, int id, const RECT& r, const wchar_t* text, int style)
{
    bool hot = c->hot == id, down = hot && c->down == id;
    Color fill, tc;
    if (style == 1) { fill = down ? Color(255, 214, 138, 18) : hot ? Color(255, 255, 190, 80) : cAccent; tc = Color(255, 255, 255, 255); }
    else            { fill = down ? Color(70, 0, 0, 0) : hot ? Color(80, 255, 255, 255) : cCard; tc = style == 2 ? Color(255, 255, 130, 130) : cText; }
    FillRound(g, RF(r), 10, fill);
    Txt(g, text, 14, true, tc, RF(r), StringAlignmentCenter);
}

static void DlgPaint(HWND h, DlgCtx* c)
{
    PAINTSTRUCT ps;
    HDC dc = BeginPaint(h, &ps);
    RECT rc; GetClientRect(h, &rc);
    HDC m = CreateCompatibleDC(dc);
    HBITMAP bmp = CreateCompatibleBitmap(dc, rc.right, rc.bottom);
    HGDIOBJ old = SelectObject(m, bmp);
    {
        Graphics g(m);
        g.SetSmoothingMode(SmoothingModeAntiAlias);
        g.SetTextRenderingHint(TextRenderingHintClearTypeGridFit);
        SolidBrush full(cBg);
        g.FillRectangle(&full, 0, 0, rc.right, rc.bottom);
        g.ScaleTransform(g_base, g_base);
        Txt(g, c->head.c_str(), 18, true, cText, RectF(24, 18, 352, 28));
        if (c->mode == 0) FillRound(g, RF(kDlgBox), 10, cCard);
        else Txt(g, c->msg.c_str(), 14, false, cText, RectF(24, 58, 352, 52), StringAlignmentNear, StringAlignmentNear, true);
        DlgBtn(g, c, 1, kDlgOk, c->okText.c_str(), c->okStyle);
        DlgBtn(g, c, 2, kDlgCancel, TR(L"Annuler"), 0);
    }
    BitBlt(dc, 0, 0, rc.right, rc.bottom, m, 0, 0, SRCCOPY);
    SelectObject(m, old);
    DeleteObject(bmp);
    DeleteDC(m);
    EndPaint(h, &ps);
}

static void DlgFinish(HWND h, DlgCtx* c, bool ok)
{
    if (ok && c->mode == 0) {
        wchar_t buf[64] = {};
        GetWindowTextW(c->edit, buf, 64);
        std::wstring t = buf;
        size_t a = t.find_first_not_of(L" \t"), b = t.find_last_not_of(L" \t");
        if (a == std::wstring::npos) { MessageBeep(MB_ICONWARNING); return; }   // nom vide : on reste dans la fenêtre
        t = t.substr(a, b - a + 1);
        StringCchCopyW(c->text, 64, t.c_str());
    }
    c->ok = ok;
    DestroyWindow(h);
}

static LRESULT CALLBACK DlgEditSub(HWND h, UINT m, WPARAM w, LPARAM l, UINT_PTR, DWORD_PTR ref)
{
    if (m == WM_KEYDOWN && (w == VK_RETURN || w == VK_ESCAPE)) { PostMessageW((HWND)ref, WM_APP + 20, w == VK_RETURN ? 1 : 0, 0); return 0; }
    if (m == WM_CHAR && (w == VK_RETURN || w == VK_ESCAPE)) return 0;
    return DefSubclassProc(h, m, w, l);
}

static LRESULT CALLBACK DlgProc(HWND h, UINT m, WPARAM w, LPARAM l)
{
    DlgCtx* c = (DlgCtx*)GetWindowLongPtrW(h, GWLP_USERDATA);
    if (m == WM_NCCREATE) {
        SetWindowLongPtrW(h, GWLP_USERDATA, (LONG_PTR)((CREATESTRUCTW*)l)->lpCreateParams);
        return DefWindowProcW(h, m, w, l);
    }
    if (!c) return DefWindowProcW(h, m, w, l);
    switch (m) {
    case WM_ERASEBKGND: return 1;
    case WM_PAINT: DlgPaint(h, c); return 0;
    case WM_CTLCOLOREDIT: {
        HDC dc = (HDC)w;
        SetTextColor(dc, RGB(236, 238, 244));
        SetBkColor(dc, RGB(30, 34, 42));
        return (LRESULT)c->brEdit;
    }
    case WM_SYSCOMMAND:
        if ((w & 0xFFF0) == SC_KEYMENU) return 0;
        break;
    case WM_SETFOCUS:
        if (c->edit) SetFocus(c->edit);
        return 0;
    case WM_KEYDOWN:
        if (w == VK_RETURN) DlgFinish(h, c, true);
        else if (w == VK_ESCAPE) DlgFinish(h, c, false);
        return 0;
    case WM_APP + 20:
        DlgFinish(h, c, w != 0);
        return 0;
    case WM_MOUSEMOVE: {
        int hot = DlgHit((short)LOWORD(l), (short)HIWORD(l));
        if (hot != c->hot) {
            c->hot = hot;
            TRACKMOUSEEVENT te = { sizeof(te), TME_LEAVE, h, 0 };
            TrackMouseEvent(&te);
            InvalidateRect(h, nullptr, FALSE);
        }
        return 0;
    }
    case WM_MOUSELEAVE:
        c->hot = 0; InvalidateRect(h, nullptr, FALSE);
        return 0;
    case WM_SETCURSOR:
        if (LOWORD(l) == HTCLIENT) { SetCursor(LoadCursorW(nullptr, c->hot ? IDC_HAND : IDC_ARROW)); return TRUE; }
        break;
    case WM_LBUTTONDOWN:
        c->down = DlgHit((short)LOWORD(l), (short)HIWORD(l));
        SetCapture(h);
        InvalidateRect(h, nullptr, FALSE);
        return 0;
    case WM_LBUTTONUP: {
        int id = DlgHit((short)LOWORD(l), (short)HIWORD(l)), was = c->down;
        c->down = 0;
        if (GetCapture() == h) ReleaseCapture();
        InvalidateRect(h, nullptr, FALSE);
        if (id && id == was) DlgFinish(h, c, id == 1);
        return 0;
    }
    case WM_CLOSE:
        c->ok = false;
        DestroyWindow(h);
        return 0;
    case WM_DESTROY:
        c->done = true;
        return 0;
    }
    return DefWindowProcW(h, m, w, l);
}

// mode 0 : saisie (text = valeur de départ / résultat) ; mode 1 : confirmation (text ignoré). Renvoie true si « OK ».
static bool DarkDialog(int mode, const wchar_t* head, const wchar_t* msg, const wchar_t* okText, int okStyle, wchar_t* text)
{
    static bool registered = false;
    if (!registered) {
        WNDCLASSEXW wc = { sizeof(wc) };
        wc.lpfnWndProc = DlgProc;
        wc.hInstance = GetModuleHandleW(nullptr);
        wc.hCursor = LoadCursorW(nullptr, IDC_ARROW);
        wc.lpszClassName = L"SpectrAPODarkDlg";
        RegisterClassExW(&wc);
        registered = true;
    }
    DlgCtx ctx = {};
    ctx.mode = mode; ctx.head = head; ctx.msg = msg ? msg : L""; ctx.okText = okText; ctx.okStyle = okStyle;
    if (text) StringCchCopyW(ctx.text, 64, text);
    ctx.brEdit = CreateSolidBrush(RGB(30, 34, 42));

    DWORD style = WS_CAPTION | WS_SYSMENU | WS_POPUP | WS_CLIPCHILDREN;
    RECT r = { 0, 0, (LONG)(kDlgW * g_base), (LONG)(kDlgH * g_base) };
    AdjustWindowRect(&r, style, FALSE);
    int w = r.right - r.left, hgt = r.bottom - r.top;
    RECT pr = {};
    GetWindowRect(g_hwnd, &pr);
    int x = pr.left + ((pr.right - pr.left) - w) / 2, y = pr.top + ((pr.bottom - pr.top) - hgt) / 2;
    if (y < 0) y = 0;
    HWND win = CreateWindowExW(WS_EX_DLGMODALFRAME, L"SpectrAPODarkDlg", L"Preset", style, x, y, w, hgt,
                               g_hwnd, nullptr, GetModuleHandleW(nullptr), &ctx);
    if (!win) { DeleteObject(ctx.brEdit); return false; }
    DarkTitleBar(win);
    if (mode == 0) {
        ctx.font = CreateFontW(-(int)(16 * g_base + 0.5f), 0, 0, 0, FW_NORMAL, FALSE, FALSE, FALSE, DEFAULT_CHARSET, OUT_DEFAULT_PRECIS,
                               CLIP_DEFAULT_PRECIS, CLEARTYPE_QUALITY, DEFAULT_PITCH | FF_DONTCARE, L"Segoe UI");
        ctx.edit = CreateWindowExW(0, L"EDIT", L"", WS_CHILD | WS_VISIBLE | ES_AUTOHSCROLL,
                                   (int)(38 * g_base), (int)(66 * g_base), (int)(324 * g_base), (int)(26 * g_base),
                                   win, nullptr, GetModuleHandleW(nullptr), nullptr);
        SendMessageW(ctx.edit, WM_SETFONT, (WPARAM)ctx.font, TRUE);
        SendMessageW(ctx.edit, EM_SETLIMITTEXT, 40, 0);
        SetWindowTextW(ctx.edit, ctx.text);
        SendMessageW(ctx.edit, EM_SETSEL, 0, -1);
        SetWindowSubclass(ctx.edit, DlgEditSub, 1, (DWORD_PTR)win);
    }
    EnableWindow(g_hwnd, FALSE);
    ShowWindow(win, SW_SHOW);
    UpdateWindow(win);
    SetFocus(ctx.edit ? ctx.edit : win);
    MSG msgl;
    while (!ctx.done && GetMessageW(&msgl, nullptr, 0, 0) > 0) {
        TranslateMessage(&msgl);
        DispatchMessageW(&msgl);
    }
    EnableWindow(g_hwnd, TRUE);
    SetForegroundWindow(g_hwnd);
    DeleteObject(ctx.brEdit);
    if (ctx.font) DeleteObject(ctx.font);
    if (ctx.ok && mode == 0 && text) StringCchCopyW(text, 64, ctx.text);
    return ctx.ok;
}

// ---------------------------------------------------------------------------
// Menu déroulant aux couleurs du logiciel (menu « propriétaire » dessiné à la main)
// ---------------------------------------------------------------------------
struct OwnerItem { std::wstring text; bool checked; bool disabled; Bitmap* icon = nullptr; int iconMode = 0; };   // iconMode : 0 aucune, 1 icône (ou haut-parleur à défaut), 2 place réservée seulement
static std::vector<OwnerItem> g_ownItems;

static HFONT MenuFont()
{
    return CreateFontW(-(int)(14 * g_base + 0.5f), 0, 0, 0, FW_NORMAL, FALSE, FALSE, FALSE, DEFAULT_CHARSET, OUT_DEFAULT_PRECIS,
                       CLIP_DEFAULT_PRECIS, CLEARTYPE_QUALITY, DEFAULT_PITCH | FF_DONTCARE, L"Segoe UI");
}

static void EnableDarkMenus()   // menus système (cadre, bordure) en mode sombre : Windows 10 1903+ / 11
{
    HMODULE ux = LoadLibraryW(L"uxtheme.dll");
    if (!ux) return;
    typedef int (WINAPI* SetPrefFn)(int);
    typedef void (WINAPI* FlushFn)();
    SetPrefFn sp = (SetPrefFn)GetProcAddress(ux, MAKEINTRESOURCEA(135));
    FlushFn fl = (FlushFn)GetProcAddress(ux, MAKEINTRESOURCEA(136));
    if (sp) sp(2);      // ForceDark
    if (fl) fl();
}

static void OwnerMenuMeasure(HWND h, MEASUREITEMSTRUCT* mi)
{
    size_t i = (size_t)mi->itemData;
    if (i >= g_ownItems.size()) return;
    HDC dc = GetDC(h);
    HFONT f = MenuFont();
    HGDIOBJ o = SelectObject(dc, f);
    SIZE sz = {};
    const std::wstring& t = g_ownItems[i].text;
    GetTextExtentPoint32W(dc, t.c_str(), (int)t.size(), &sz);
    SelectObject(dc, o);
    DeleteObject(f);
    ReleaseDC(h, dc);
    mi->itemWidth = (UINT)(sz.cx + 56 * g_base);
    mi->itemHeight = (UINT)(32 * g_base);
}

static void OwnerMenuDraw(DRAWITEMSTRUCT* di)
{
    size_t i = (size_t)di->itemData;
    if (i >= g_ownItems.size()) return;
    const OwnerItem& it = g_ownItems[i];
    bool sel = (di->itemState & ODS_SELECTED) && !it.disabled;
    HBRUSH br = CreateSolidBrush(sel ? RGB(46, 52, 64) : RGB(30, 34, 42));
    FillRect(di->hDC, &di->rcItem, br);
    DeleteObject(br);
    HFONT f = MenuFont();
    HGDIOBJ o = SelectObject(di->hDC, f);
    SetBkMode(di->hDC, TRANSPARENT);
    SetTextColor(di->hDC, it.disabled ? RGB(138, 145, 160) : RGB(236, 238, 244));
    RECT tr = di->rcItem;
    tr.left += (LONG)(30 * g_base);
    DrawTextW(di->hDC, it.text.c_str(), -1, &tr, DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_NOPREFIX);
    if (it.checked) {
        RECT cr = di->rcItem;
        cr.left += (LONG)(8 * g_base); cr.right = cr.left + (LONG)(20 * g_base);
        DrawTextW(di->hDC, L"\u2713", -1, &cr, DT_CENTER | DT_VCENTER | DT_SINGLELINE);
    }
    SelectObject(di->hDC, o);
    DeleteObject(f);
}

// Menu déroulant aux couleurs du logiciel : petite fenêtre dessinée en GDI+ (fond dégradé, coins arrondis, ombre, survol clair, coche jaune).
// Remplace le menu système : utilisé par la langue, le choix du micro, les presets, et le menu de la zone de notification.
struct PopCtx {
    const std::vector<OwnerItem>* items; int rows, cols; float colW, W, H; int hot; int result; bool done; HWND hwnd; POINT pos;
};
static PopCtx* g_pop = nullptr;
static const float kPopM = 12.0f, kPopPad = 8.0f, kPopItemH = 34.0f, kPopGap = 2.0f, kPopColGap = 6.0f;

static RectF PopItemRect(const PopCtx& c, int i)
{
    const int col = i / c.rows, row = i % c.rows;
    return RectF(kPopM + kPopPad + col * (c.colW + kPopColGap), kPopM + kPopPad + row * (kPopItemH + kPopGap), c.colW, kPopItemH);
}
static int PopHit(const PopCtx& c, float lx, float ly)
{
    for (int i = 0; i < (int)c.items->size(); ++i) if (PopItemRect(c, i).Contains(lx, ly)) return i;
    return -1;
}
static void PopRender(PopCtx& c)
{
    const int wpx = (int)(c.W * g_base + 0.5f), hpx = (int)(c.H * g_base + 0.5f);
    BITMAPINFO bi = {};
    bi.bmiHeader.biSize = sizeof(BITMAPINFOHEADER); bi.bmiHeader.biWidth = wpx; bi.bmiHeader.biHeight = -hpx;
    bi.bmiHeader.biPlanes = 1; bi.bmiHeader.biBitCount = 32; bi.bmiHeader.biCompression = BI_RGB;
    HDC sdc = GetDC(nullptr);
    HDC mdc = CreateCompatibleDC(sdc);
    void* bits = nullptr;
    HBITMAP dib = CreateDIBSection(sdc, &bi, DIB_RGB_COLORS, &bits, nullptr, 0);
    if (dib && bits) {
        HGDIOBJ old = SelectObject(mdc, dib);
        {
            Bitmap bm(wpx, hpx, wpx * 4, PixelFormat32bppPARGB, (BYTE*)bits);
            Graphics g(&bm);
            g.SetSmoothingMode(SmoothingModeAntiAlias);
            g.SetTextRenderingHint(TextRenderingHintAntiAlias);
            g.Clear(Color(0, 0, 0, 0));
            g.ScaleTransform(g_base, g_base);
            const RectF panel(kPopM, kPopM, c.W - 2 * kPopM, c.H - 2 * kPopM);
            for (int k = 7; k >= 1; --k) FillRound(g, RectF(panel.X - k, panel.Y - k + 3, panel.Width + 2 * k, panel.Height + 2 * k), 16.0f + k, Color(9, 0, 0, 0));   // ombre douce
            GraphicsPath pp; RoundPath(pp, panel, 16);
            LinearGradientBrush gb(PointF(0, panel.Y), PointF(0, panel.Y + panel.Height), Color(255, 70, 54, 116), Color(255, 46, 54, 116));
            g.FillPath(&gb, &pp);
            Pen bd(Color(80, 255, 255, 255), 1.0f);
            g.DrawPath(&bd, &pp);
            for (int i = 0; i < (int)c.items->size(); ++i) {
                const OwnerItem& it = (*c.items)[i];
                const RectF r = PopItemRect(c, i);
                if (i == c.hot && !it.disabled) FillRound(g, r, 10, Color(52, 255, 255, 255));
                if (it.checked) {
                    Pen ck(cYellow, 2.0f); ck.SetStartCap(LineCapRound); ck.SetEndCap(LineCapRound); ck.SetLineJoin(LineJoinRound);
                    const float my = r.Y + r.Height * 0.5f;
                    PointF pts[3] = { PointF(r.X + 11, my), PointF(r.X + 15, my + 4), PointF(r.X + 22, my - 5) };
                    g.DrawLines(&ck, pts, 3);
                }
                float tx = r.X + 32;
                if (it.iconMode > 0) {   // logo de l'application à gauche du nom
                    tx = r.X + 40;
                    if (it.iconMode == 1) {
                        const float is = 22.0f, ix = r.X + 10.0f, iy = r.Y + (r.Height - is) * 0.5f;
                        if (it.icon) {
                            GraphicsState st = g.Save();
                            g.SetInterpolationMode(InterpolationModeHighQualityBicubic);
                            g.DrawImage(it.icon, Rect((INT)ix, (INT)iy, (INT)is, (INT)is), 0, 0, (INT)it.icon->GetWidth(), (INT)it.icon->GetHeight(), UnitPixel);
                            g.Restore(st);
                        } else DrawSpeakerIcon(g, ix + is * 0.5f - 1.0f, iy + is * 0.5f, cMuted, false);
                    }
                }
                Txt(g, it.text.c_str(), 14, false, it.disabled ? cMuted : it.checked ? cYellow : cText, RectF(tx, r.Y, r.Width - (tx - r.X) - 8, r.Height));
            }
        }
        BLENDFUNCTION bf = { AC_SRC_OVER, 0, 255, AC_SRC_ALPHA };
        SIZE sz = { wpx, hpx }; POINT src = { 0, 0 };
        UpdateLayeredWindow(c.hwnd, sdc, &c.pos, &sz, mdc, &src, 0, &bf, ULW_ALPHA);
        SelectObject(mdc, old);
    }
    if (dib) DeleteObject(dib);
    DeleteDC(mdc);
    ReleaseDC(nullptr, sdc);
}
static void PopMoveHot(PopCtx& c, int dir)
{
    const int n = (int)c.items->size();
    int i = c.hot;
    for (int t = 0; t < n; ++t) {
        i = (i + dir + n) % n;
        if (!(*c.items)[i].disabled) { c.hot = i; break; }
    }
    PopRender(c);
}
static LRESULT CALLBACK PopProc(HWND h, UINT m, WPARAM w, LPARAM l)
{
    PopCtx* c = g_pop;
    if (!c || c->hwnd != h) return DefWindowProcW(h, m, w, l);
    switch (m) {
    case WM_MOUSEMOVE: {
        const int hot = PopHit(*c, (short)LOWORD(l) / g_base, (short)HIWORD(l) / g_base);
        if (hot != c->hot) { c->hot = hot; PopRender(*c); }
        return 0;
    }
    case WM_LBUTTONDOWN: case WM_RBUTTONDOWN: {
        const float lx = (short)LOWORD(l) / g_base, ly = (short)HIWORD(l) / g_base;
        if (!RectF(kPopM, kPopM, c->W - 2 * kPopM, c->H - 2 * kPopM).Contains(lx, ly)) { c->result = -1; c->done = true; }   // clic hors du menu : il se ferme
        return 0;
    }
    case WM_LBUTTONUP: case WM_RBUTTONUP: {
        const int i = PopHit(*c, (short)LOWORD(l) / g_base, (short)HIWORD(l) / g_base);
        if (i >= 0 && !(*c->items)[i].disabled) { c->result = i; c->done = true; }
        return 0;
    }
    case WM_KEYDOWN:
        if (w == VK_ESCAPE) { c->result = -1; c->done = true; }
        else if (w == VK_DOWN) PopMoveHot(*c, 1);
        else if (w == VK_UP) PopMoveHot(*c, -1);
        else if (w == VK_RETURN && c->hot >= 0 && !(*c->items)[c->hot].disabled) { c->result = c->hot; c->done = true; }
        return 0;
    case WM_ACTIVATE:
        if (LOWORD(w) == WA_INACTIVE) { c->result = -1; c->done = true; }
        return 0;
    }
    return DefWindowProcW(h, m, w, l);
}

// Affiche le menu à l'endroit donné (écran). Renvoie l'index choisi ou -1.
static int ShowDarkMenu(const std::vector<OwnerItem>& items, POINT pt, int perColumn = 0)
{
    if (items.empty()) return -1;
    static bool reg = false;
    HINSTANCE hi = GetModuleHandleW(nullptr);
    if (!reg) {
        WNDCLASSEXW wc = { sizeof(wc) };
        wc.lpfnWndProc = PopProc; wc.hInstance = hi; wc.hCursor = LoadCursorW(nullptr, IDC_ARROW); wc.lpszClassName = L"SpectrAPOPopup";
        RegisterClassExW(&wc);
        reg = true;
    }
    PopCtx c = {};
    c.items = &items; c.hot = -1; c.result = -1; c.done = false;
    const int n = (int)items.size();
    c.rows = perColumn > 0 ? std::min(perColumn, n) : n;
    c.cols = (n + c.rows - 1) / c.rows;
    float tw = 0.0f;
    {
        Bitmap tmp(1, 1, PixelFormat32bppARGB);
        Graphics tg(&tmp);
        for (const OwnerItem& it : items) tw = std::max(tw, TextW(tg, it.text.c_str(), 14, false) + (it.iconMode > 0 ? 8.0f : 0.0f));
    }
    c.colW = std::max(150.0f, tw + 32.0f + 24.0f);
    const float panelW = 2 * kPopPad + c.cols * c.colW + (c.cols - 1) * kPopColGap;
    const float panelH = 2 * kPopPad + c.rows * kPopItemH + (c.rows - 1) * kPopGap;
    c.W = panelW + 2 * kPopM; c.H = panelH + 2 * kPopM;
    const int wpx = (int)(c.W * g_base + 0.5f), hpx = (int)(c.H * g_base + 0.5f);
    const int pwpx = (int)(panelW * g_base), phpx = (int)(panelH * g_base), mpx = (int)(kPopM * g_base);
    MONITORINFO mi = { sizeof(mi) };
    GetMonitorInfoW(MonitorFromPoint(pt, MONITOR_DEFAULTTONEAREST), &mi);
    int x = pt.x, y = pt.y;
    if (x + pwpx > mi.rcWork.right) x = mi.rcWork.right - pwpx;
    if (x < mi.rcWork.left) x = mi.rcWork.left;
    if (y + phpx > mi.rcWork.bottom) { y = pt.y - phpx; if (y < mi.rcWork.top) y = mi.rcWork.bottom - phpx; }   // plus de place dessous : le menu s'ouvre vers le haut
    if (y < mi.rcWork.top) y = mi.rcWork.top;
    c.pos.x = x - mpx; c.pos.y = y - mpx;
    HWND hw = CreateWindowExW(WS_EX_TOPMOST | WS_EX_TOOLWINDOW | WS_EX_LAYERED, L"SpectrAPOPopup", L"", WS_POPUP, c.pos.x, c.pos.y, wpx, hpx, nullptr, nullptr, hi, nullptr);
    if (!hw) return -1;
    c.hwnd = hw;
    g_pop = &c;
    PopRender(c);
    ShowWindow(hw, SW_SHOW);
    SetForegroundWindow(hw);
    SetCapture(hw);
    MSG msg;
    while (!c.done) {
        if (GetMessageW(&msg, nullptr, 0, 0) <= 0) { if (msg.message == WM_QUIT) PostQuitMessage((int)msg.wParam); break; }
        TranslateMessage(&msg);
        DispatchMessageW(&msg);
    }
    g_pop = nullptr;
    if (GetCapture() == hw) ReleaseCapture();
    DestroyWindow(hw);
    return c.result;
}

// Menu « Ordre » : choisir N place le plugin (intégré ou ajouté) en N-ième position de la chaîne ; les autres se décalent.
// Appliqué en direct. 'r' = rectangle (logique) du bouton, pour placer le menu juste dessous.
static void ChooseOrderSlot(int from, const RECT& r)
{
    if (!g_sh) return;
    int n = (int)g_sh->slotCount, cur = SlotRank(from);
    if (cur <= 0 || n < 2 || n > (int)g_loaded.size()) return;
    std::vector<OwnerItem> items;
    for (int i = 1; i <= n; ++i) {
        wchar_t t[48];
        if (i == 1)      StringCchPrintfW(t, 48, TR(L"%d  (en premier)"), i);
        else if (i == n) StringCchPrintfW(t, 48, TR(L"%d  (en dernier)"), i);
        else             StringCchPrintfW(t, 48, L"%d", i);
        items.push_back({ t, i == cur, false });
    }
    POINT pt = { (LONG)(g_ox + kSideW * g_s + r.left * g_s), (LONG)(g_oy + ((r.bottom + kShiftY) * g_s) + 4) };
    ClientToScreen(g_hwnd, &pt);
    int idx = ShowDarkMenu(items, pt, 6);   // colonnes de 6 : la liste ne dépasse jamais l'écran, tous les numéros restent accessibles
    if (idx < 0 || idx + 1 == cur) return;
    MoveSlot(from, idx);
    RefreshList();
    SetStatus(L"Ordre des plugins mis à jour.");
}
static void ChooseOrder(int k) { ChooseOrderSlot(*BuiltinSlotVar(k), kRcOrd[k]); }

// Ordre par défaut : 1 Suppression du bruit, 2 Noise Gate, 3 Égaliseur, 4 Compresseur, 5 De-esser, 6 Gain, 7 Delay, 8 Reverb, 9 Pitch, 10 Mégaphone, 11 Vibrato.
// (indices des plugins intégrés : 0 Gain, 1 Égaliseur, 2 Reverb, 3 Delay, 4 Pitch, 5 De-esser, 6 Compresseur, 7 Noise Gate, 8 Suppression du bruit, 9 Mégaphone, 10 Vibrato)
// Les plugins ajoutés à la main passent ensuite (12, 13, ...), dans l'ordre où ils étaient. Les réglages et l'état Actif / Inactif sont conservés.
static void ResetOrder(bool quiet)
{
    if (!g_sh) return;
    const int n = (int)g_sh->slotCount;
    if (n < 2 || n > (int)g_loaded.size()) return;
    static const int kDefaultOrder[11] = { 8, 7, 1, 6, 5, 0, 3, 2, 4, 9, 10 };
    std::vector<int> want;
    std::vector<bool> used(n, false);
    for (int k : kDefaultOrder) {
        const int s = *BuiltinSlotVar(k);
        if (s >= 0 && s < n && !used[s]) { want.push_back(s); used[s] = true; }
    }
    for (int s = 0; s < n; ++s) if (!used[s]) want.push_back(s);
    std::vector<int> cur(n);
    for (int i = 0; i < n; ++i) cur[i] = i;
    for (int t = 0; t < n; ++t) {
        int p = t;
        while (p < n && cur[p] != want[t]) ++p;
        if (p >= n || p == t) continue;
        MoveSlot(p, t);
        const int v = cur[p];
        cur.erase(cur.begin() + p);
        cur.insert(cur.begin() + t, v);
    }
    RefreshList();
    if (!quiet) SetStatus(L"Ordre des plugins réinitialisé.");
}

// ---------------------------------------------------------------------------
// Presets d'égaliseur : interface
// ---------------------------------------------------------------------------
static void SavePresetUi()
{
    if (g_eqSlot < 0) return;
    wchar_t name[64] = {};
    StringCchCopyW(name, 64, g_presetCur.c_str());
    if (!DarkDialog(0, TR(L"Enregistrer le preset"), L"", TR(L"Enregistrer"), 1, name)) return;
    for (const std::wstring& e : ListPresets()) {
        if (lstrcmpiW(e.c_str(), name) == 0) {
            wchar_t q[160];
            StringCchPrintfW(q, 160, TR(L"Un preset « %s » existe déjà. Le remplacer par les réglages actuels ?"), e.c_str());
            if (!DarkDialog(1, TR(L"Remplacer le preset"), q, TR(L"Remplacer"), 1, nullptr)) return;
            DeletePresetValue(e.c_str());   // même nom à la casse près : on garde le nom saisi
            break;
        }
    }
    float gains[EQ_BANDS];
    for (int k = 0; k < EQ_BANDS; ++k) gains[k] = g_eqAnimOn ? g_eqAnimT[k] : BandGain(k);
    if (SavePreset(name, gains)) { g_presetCur = name; SavePresetCurName(name); SetEqNote(L"Preset « %s » enregistré.", name); }
    else SetEqNote(L"Impossible d'enregistrer le preset (lance l'application en administrateur).");
    Redraw();
}

static void PresetMenu()
{
    std::vector<std::wstring> list = ListPresets();
    std::vector<OwnerItem> items;
    if (list.empty()) items.push_back({ TR(L"Aucun preset enregistré"), false, true });
    for (const std::wstring& e : list) items.push_back({ e, lstrcmpiW(e.c_str(), g_presetCur.c_str()) == 0, false });
    POINT pt = { (LONG)(g_ox + kSideW * g_s + kRcPreset.left * g_s), (LONG)(g_oy + ((kRcPreset.bottom + kShiftY) * g_s) + 4) };
    ClientToScreen(g_hwnd, &pt);
    int idx = ShowDarkMenu(items, pt);
    if (list.empty() || idx < 0 || idx >= (int)list.size()) return;
    float gains[EQ_BANDS];
    if (!LoadPresetGains(list[idx].c_str(), gains)) { SetEqNote(L"Preset illisible."); return; }
    g_presetCur = list[idx];
    SavePresetCurName(g_presetCur.c_str());
    StartEqAnim(gains);
    SetEqNote(L"Preset « %s » appliqué.", g_presetCur.c_str());
}

static POINT MenuPtBelow(const RECT& r)
{
    POINT pt = { (LONG)(g_ox + kSideW * g_s + r.left * g_s), (LONG)(g_oy + ((r.bottom + kShiftY) * g_s) + 4) };
    ClientToScreen(g_hwnd, &pt);
    return pt;
}
static void VoiceMenu()   // liste déroulante « Voix »
{
    std::vector<OwnerItem> items;
    for (int i = 0; i < EQ_NVOICES; ++i) items.push_back({ TR(kEqVoiceName[i]), i == g_vox, false });
    const int idx = ShowDarkMenu(items, MenuPtBelow(kRcEqVox));
    if (idx < 0 || idx >= EQ_NVOICES) return;
    g_vox = idx; EqComputeRef(g_vox, g_prof, g_ref); SaveEqPrefs(); Redraw();
}
static void ProfileMenu()   // liste déroulante « Micro »
{
    std::vector<OwnerItem> items;
    for (int i = 0; i < EQ_NPROFILES; ++i) items.push_back({ TR(kEqProfile[i].name), i == g_prof, false });
    const int idx = ShowDarkMenu(items, MenuPtBelow(kRcEqProf));
    if (idx < 0 || idx >= EQ_NPROFILES) return;
    g_prof = idx; EqComputeRef(g_vox, g_prof, g_ref); SaveEqPrefs(); Redraw();
}

static void DeletePresetUi()
{
    if (g_presetCur.empty()) return;
    wchar_t q[160];
    StringCchPrintfW(q, 160, TR(L"Supprimer le preset « %s » ?"), g_presetCur.c_str());
    if (!DarkDialog(1, TR(L"Supprimer le preset"), q, TR(L"Supprimer"), 2, nullptr)) return;
    std::wstring nm = g_presetCur;
    if (DeletePresetValue(nm.c_str())) { g_presetCur.clear(); SavePresetCurName(L""); SetEqNote(L"Preset « %s » supprimé.", nm.c_str()); }
    else SetEqNote(L"Impossible de supprimer le preset.");
    Redraw();
}

static void PickMic()
{
    if (g_devNames.empty()) { SetStatus(L"Aucun micro actif détecté."); return; }
    std::vector<OwnerItem> items;
    for (size_t k = 0; k < g_devNames.size(); ++k) items.push_back({ TR(g_devNames[k].c_str()), (int)k == g_micSel, false });
    POINT pt = { (LONG)(g_ox + kSideW * g_s + kRcMic.left * g_s), (LONG)(g_oy + ((kRcMic.bottom + kShiftY) * g_s) + 4) };
    ClientToScreen(g_hwnd, &pt);
    int idx = ShowDarkMenu(items, pt);
    if (idx >= 0) { g_micSel = idx; UpdateInstalled(); UpdateEqTimer(); }
}

// Bouton « Sortie audio » du mixeur : la sortie par défaut de Windows (suivie si elle change) ou une sortie précise
// Nom affiché d'une application masquée (clé = .exe en minuscules ; l'application peut être fermée)
static std::wstring MixKeyName(const std::wstring& k)
{
    if (k == L"*system*") return TR(L"Sons système");
    if (k == L"*master*") return TR(L"Volume Windows");
    for (const MixApp& a : g_mixApps) if (a.key == k && !a.name.empty()) return a.name;
    { auto hn = g_mixHiddenNames.find(k); if (hn != g_mixHiddenNames.end()) return hn->second; }
    std::wstring f = k;
    const size_t p = f.find_last_of(L"\\/");
    if (p != std::wstring::npos) f = f.substr(p + 1);
    const size_t d = f.rfind(L'.');
    if (d != std::wstring::npos && d > 0) f = f.substr(0, d);
    return f.empty() ? k : f;
}
// Bouton « Applications masquées » : liste des cartes cachées ; un clic sur une application la réaffiche
static void PickHiddenApps()
{
    std::vector<std::wstring> keys(g_mixHidden.begin(), g_mixHidden.end());
    std::vector<OwnerItem> items;
    if (keys.empty()) items.push_back({ TR(L"Aucune application masquée"), false, true });
    else {
        { OwnerItem all{ TR(L"Tout afficher"), false, false }; all.iconMode = 2; items.push_back(all); }   // place réservée pour aligner les noms
        for (const std::wstring& k : keys) {
            OwnerItem oi{ MixKeyName(k), false, false };
            oi.icon = MixIconForKey(k);   // logo de l'application (haut-parleur si elle n'en a pas)
            oi.iconMode = 1;
            items.push_back(oi);
        }
    }
    const RECT hr = MixHiddenRect();
    POINT pt = { (LONG)(g_ox + kSideW * g_s + hr.left * g_s), (LONG)(g_oy + ((hr.bottom + kShiftY) * g_s) + 4) };
    ClientToScreen(g_hwnd, &pt);
    const int idx = ShowDarkMenu(items, pt);
    if (idx < 0 || keys.empty()) return;
    if (idx == 0) MixUnhideAll();
    else if (idx - 1 < (int)keys.size()) MixUnhideKey(keys[idx - 1]);
    MixClampScroll();
    Redraw();
}
static void PickMixOutput()
{
    MixEnumDevices();   // liste à jour (sorties branchées depuis l'ouverture du panneau)
    std::vector<std::wstring> ids;
    std::vector<OwnerItem> items;
    std::wstring def = TR(L"Sortie par défaut de Windows");
    if (!g_mixDefName.empty()) def += L" : " + g_mixDefName;
    items.push_back({ def, g_mixDevId.empty(), false });
    ids.push_back(L"");
    for (const MixDev& d : g_mixDevs) { items.push_back({ d.name, d.id == g_mixDevId, false }); ids.push_back(d.id); }
    const RECT dv = MixDevRect();
    POINT pt = { (LONG)(g_ox + kSideW * g_s + dv.left * g_s), (LONG)(g_oy + ((dv.bottom + kShiftY) * g_s) + 4) };
    ClientToScreen(g_hwnd, &pt);
    const int idx = ShowDarkMenu(items, pt);
    if (idx < 0 || idx >= (int)ids.size() || ids[idx] == g_mixDevId) return;
    g_mixDevId = ids[idx];
    MixSavePrefs();
    g_mixScroll = 0; g_dragMix = -1;
    MixRefresh();
    Redraw();
}
// Clic (relâché) sur un bouton muet de la liste ; le curseur de volume est géré à l'appui de la souris
static void MixActivate(int id)
{
    const int i = (id - B_MIX) >> 2, part = (id - B_MIX) & 3;
    if (part == 0) { MixToggleMute(i); Redraw(); }
    else if (part == 2) { MixHideApp(i); MixClampScroll(); Redraw(); }   // « ^ » : masque la carte
}

// Bouton de langue (en haut à droite) : English / Français / Español / Deutsch. Le choix est mémorisé (HKLM\\SOFTWARE\\SpectrAPO\\Language) ;
// sans choix, SpectrAPO suit la langue de Windows (anglais si elle n'est pas gérée). Les fenêtres des plugins relisent la langue à leur ouverture.
static void PickLanguage()
{
    std::vector<OwnerItem> items;
    const int cur = SpectrLangGet();
    for (int k = 0; k < SPL_COUNT; ++k) items.push_back({ kSpectrLangNames[k], k == cur, false });
    POINT pt = { (LONG)(g_ox + (kSideW + kRcLang.left) * g_s), (LONG)(g_oy + ((kRcLang.top + kShiftY) * g_s) + 4) };
    ClientToScreen(g_hwnd, &pt);
    int idx = ShowDarkMenu(items, pt);
    if (idx < 0 || idx >= SPL_COUNT || idx == cur) return;
    SpectrLangSet(idx);
    g_eqNote.clear();   // le message du panneau de l'égaliseur était écrit dans l'ancienne langue
    SpectrAPOLog(L"APP", L"Langue de l'interface : %s", kSpectrLangNames[idx]);
    Redraw();
}

// ---------------------------------------------------------------------------
// Raccourcis clavier globaux (actifs tant que SpectrAPO est ouvert, même réduit) : activent / désactivent le gain, la reverb ou le delay
// ---------------------------------------------------------------------------
static std::wstring KeyName(UINT vk)
{
    // F1..F24 : GetKeyNameText ne connaît pas F13..F24 (pas de scancode) -> on écrit le nom nous-mêmes
    if (vk >= VK_F1 && vk <= VK_F24) {
        wchar_t f[8];
        StringCchPrintfW(f, 8, L"F%u", vk - VK_F1 + 1);
        return f;
    }
    switch (vk) {   // touches sans scancode (multimédia, navigateur...)
    case VK_MEDIA_NEXT_TRACK:  return TR(L"Piste suivante");
    case VK_MEDIA_PREV_TRACK:  return TR(L"Piste précédente");
    case VK_MEDIA_STOP:        return TR(L"Stop média");
    case VK_MEDIA_PLAY_PAUSE:  return TR(L"Lecture / Pause");
    case VK_VOLUME_MUTE:       return TR(L"Volume muet");
    case VK_VOLUME_DOWN:       return TR(L"Volume -");
    case VK_VOLUME_UP:         return TR(L"Volume +");
    case VK_BROWSER_BACK:      return TR(L"Navigateur précédent");
    case VK_BROWSER_FORWARD:   return TR(L"Navigateur suivant");
    case VK_BROWSER_REFRESH:   return TR(L"Navigateur actualiser");
    case VK_BROWSER_HOME:      return TR(L"Navigateur accueil");
    case VK_LAUNCH_MAIL:       return TR(L"Courrier");
    case VK_LAUNCH_MEDIA_SELECT: return TR(L"Lecteur média");
    case VK_LAUNCH_APP1:       return TR(L"Application 1");
    case VK_LAUNCH_APP2:       return TR(L"Application 2");
    }
    LONG lp = (LONG)(MapVirtualKeyW(vk, MAPVK_VK_TO_VSC) << 16);
    switch (vk) {
    case VK_LEFT: case VK_RIGHT: case VK_UP: case VK_DOWN: case VK_PRIOR: case VK_NEXT: case VK_END:
    case VK_HOME: case VK_INSERT: case VK_DELETE: case VK_DIVIDE: case VK_NUMLOCK: lp |= (1 << 24);
    }
    wchar_t b[64] = L"";
    if (GetKeyNameTextW(lp, b, 64) > 0) return b;
    wchar_t f[16];
    StringCchPrintfW(f, 16, L"0x%02X", vk);
    return f;
}

static std::wstring HotkeyText(UINT mods, UINT vk)
{
    if (!vk) return TR(L"Aucun raccourci");
    std::wstring t;
    if (mods & MOD_CONTROL) t += TR(L"Ctrl + ");
    if (mods & MOD_ALT)     t += L"Alt + ";
    if (mods & MOD_SHIFT)   t += TR(L"Maj + ");
    if (mods & MOD_WIN)     t += L"Win + ";
    return t + KeyName(vk);
}

static int* HkSlotVar(int k) { return k == HK_GAIN ? &g_gainSlot : k == HK_REV ? &g_revSlot : k == HK_DEL ? &g_delSlot : k == HK_MEG ? &g_megSlot : k == HK_VIB ? &g_vibSlot : &g_pitSlot; }

// Raccourcis du Pitch : mode 0 = réglage « voix grave », 1 = réglage « voix aiguë » (paramètre 2 du plugin).
// Appuyer une fois applique ce réglage (et active le plugin) ; appuyer de nouveau le coupe ; appuyer sur l'autre raccourci bascule d'un réglage à l'autre.
static void PitchHotkey(int mode)
{
    if (!g_sh || g_pitSlot < 0 || g_pitSlot >= (int)g_sh->slotCount) return;
    SpectrAPOSlot& sl = g_sh->slots[g_pitSlot];
    const int cur = sl.params[2] >= 0.5f ? 1 : 0;
    if (sl.enabled && cur == mode) { sl.enabled = 0; }
    else { sl.params[2] = (float)mode; sl.enabled = 1; }
    RefreshList();
}

static void HotkeyAction(int k)
{
    if (k >= HK_SND0) {   // son de la soundboard : un 2e appui pendant la lecture l'arrête
        const int s = k - HK_SND0;
        if (SbIsPlaying(s)) SbStop(s); else SbPlay(s);
    }
    else if (k == HK_PITL) PitchHotkey(0);
    else if (k == HK_PITH) PitchHotkey(1);
    else ToggleSlot(*HkSlotVar(k));
}

static void SaveHotkey(int k)
{
    HKEY key = nullptr;
    if (RegCreateKeyExW(HKEY_LOCAL_MACHINE, L"SOFTWARE\\SpectrAPO", 0, nullptr, 0, KEY_ALL_ACCESS, nullptr, &key, nullptr) != ERROR_SUCCESS) return;
    if (g_hk[k].vk) { DWORD v = (g_hk[k].mods << 16) | g_hk[k].vk; RegSetValueExW(key, kHkRegName[k], 0, REG_DWORD, (const BYTE*)&v, sizeof(v)); }
    else            RegDeleteValueW(key, kHkRegName[k]);
    RegCloseKey(key);
}

static void LoadHotkeys()
{
    HKEY key = nullptr;
    for (int k = 0; k < HK_COUNT; ++k) g_hk[k].mods = g_hk[k].vk = 0;
    RegDeleteKeyValueW(HKEY_LOCAL_MACHINE, L"SOFTWARE\\SpectrAPO", kHkRegName[HK_GAIN]);   // le raccourci du gain n'existe plus
    if (RegOpenKeyExW(HKEY_LOCAL_MACHINE, L"SOFTWARE\\SpectrAPO", 0, KEY_READ, &key) != ERROR_SUCCESS) return;
    for (int k = 0; k < HK_COUNT; ++k) {
        DWORD v = 0, cb = sizeof(v), type = 0;
        if (k == HK_GAIN) continue;
        if (RegQueryValueExW(key, kHkRegName[k], nullptr, &type, (BYTE*)&v, &cb) == ERROR_SUCCESS && type == REG_DWORD && (v & 0xFFFF)) {
            g_hk[k].mods = v >> 16; g_hk[k].vk = v & 0xFFFF;
        }
    }
    RegCloseKey(key);
}

// --- Raccourcis « touche seule » (P) ou Maj + touche -------------------------------------------------------------------------------
// RegisterHotKey avale la touche pour tous les programmes : impossible d'écrire un « p » ailleurs. Pour ces raccourcis (sans Ctrl / Alt / Win)
// on les désenregistre donc tant qu'un champ de texte a le focus (détecté par UI Automation), puis on les réenregistre : pendant la saisie la
// lettre s'écrit normalement et le raccourci ne se déclenche pas. Aucun hook clavier : seulement RegisterHotKey.
// Les raccourcis avec Ctrl / Alt / Win ne sont jamais suspendus (ils ne produisent pas de caractère).
#define WM_TYPINGFOCUS (WM_APP + 43)   // wParam : 1 = un champ de texte modifiable a le focus
static bool g_typingNow = false;       // thread principal uniquement

static bool HkBare(UINT mods) { return (mods & (MOD_CONTROL | MOD_ALT | MOD_WIN)) == 0; }

// Suivi du focus par UI Automation (navigateurs, Discord, applications modernes, champs Windows classiques)
class UiaFocusHandler : public IUIAutomationFocusChangedEventHandler {
    LONG m_ref = 1;
public:
    STDMETHODIMP QueryInterface(REFIID riid, void** ppv) override {
        if (riid == IID_IUnknown || riid == __uuidof(IUIAutomationFocusChangedEventHandler)) { *ppv = static_cast<IUIAutomationFocusChangedEventHandler*>(this); AddRef(); return S_OK; }
        *ppv = nullptr; return E_NOINTERFACE;
    }
    STDMETHODIMP_(ULONG) AddRef() override { return (ULONG)InterlockedIncrement(&m_ref); }
    STDMETHODIMP_(ULONG) Release() override { LONG r = InterlockedDecrement(&m_ref); if (r == 0) delete this; return (ULONG)r; }
    STDMETHODIMP HandleFocusChangedEvent(IUIAutomationElement* el) override {
        bool typing = false;
        CONTROLTYPEID t = 0;
        if (el && SUCCEEDED(el->get_CurrentControlType(&t))) {
            // champ de texte (Edit), zone de saisie avec liste (ComboBox : barre d'adresse des navigateurs), ou tout élément modifiable (TextEdit)
            typing = (t == UIA_EditControlTypeId || t == UIA_ComboBoxControlTypeId);
            if (!typing) {
                IUnknown* te = nullptr;
                if (SUCCEEDED(el->GetCurrentPattern(UIA_TextEditPatternId, &te)) && te) { typing = true; te->Release(); }
            }
            if (typing && (t == UIA_EditControlTypeId || t == UIA_ComboBoxControlTypeId)) {
                IUIAutomationValuePattern* vp = nullptr;
                if (SUCCEEDED(el->GetCurrentPatternAs(UIA_ValuePatternId, __uuidof(IUIAutomationValuePattern), (void**)&vp)) && vp) {
                    BOOL ro = FALSE;
                    if (SUCCEEDED(vp->get_CurrentIsReadOnly(&ro)) && ro) typing = false;   // lecture seule (liste déroulante simple) : le raccourci reste actif
                    vp->Release();
                }
            }
        }
        if (g_hwnd) PostMessageW(g_hwnd, WM_TYPINGFOCUS, typing ? 1 : 0, 0);
        return S_OK;
    }
};

static std::atomic<bool> g_uiaStop(false);
static void UiaFocusThread()
{
    if (FAILED(CoInitializeEx(nullptr, COINIT_MULTITHREADED))) return;
    IUIAutomation* ua = nullptr;
    if (SUCCEEDED(CoCreateInstance(__uuidof(CUIAutomation), nullptr, CLSCTX_INPROC_SERVER, __uuidof(IUIAutomation), (void**)&ua)) && ua) {
        UiaFocusHandler* hnd = new UiaFocusHandler();
        if (SUCCEEDED(ua->AddFocusChangedEventHandler(nullptr, hnd))) {
            while (!g_uiaStop.load()) Sleep(250);
            ua->RemoveFocusChangedEventHandler(hnd);
        }
        hnd->Release();
        ua->Release();
    }
    CoUninitialize();
}

static void EnsureUia()
{
    static bool started = false;
    if (!started) { started = true; try { std::thread(UiaFocusThread).detach(); } catch (...) {} }
}

static bool HkRegister(int k)   // enregistre g_hk[k] ; une touche seule est mise en attente si un champ de texte a le focus
{
    g_hk[k].bare = HkBare(g_hk[k].mods);
    g_hk[k].susp = false;
    if (g_hk[k].bare) {
        EnsureUia();
        if (g_typingNow) { g_hk[k].susp = true; g_hk[k].reg = true; return true; }
    }
    g_hk[k].reg = RegisterHotKey(g_hwnd, k + 1, g_hk[k].mods | MOD_NOREPEAT, g_hk[k].vk) != 0;
    return g_hk[k].reg;
}

static void HkUnregister(int k)
{
    if (g_hk[k].reg && !g_hk[k].susp) UnregisterHotKey(g_hwnd, k + 1);
    g_hk[k].reg = false; g_hk[k].bare = false; g_hk[k].susp = false;
}

static void HkTypingChanged(bool typing)   // appelé par le thread principal quand le focus entre ou sort d'un champ de texte
{
    g_typingNow = typing;
    for (int k = 0; k < HK_COUNT; ++k) {
        Hotkey& h = g_hk[k];
        if (!h.reg || !h.bare) continue;
        if (typing && !h.susp) { UnregisterHotKey(g_hwnd, k + 1); h.susp = true; }
        else if (!typing && h.susp) { h.susp = false; h.reg = RegisterHotKey(g_hwnd, k + 1, h.mods | MOD_NOREPEAT, h.vk) != 0; }
    }
}

static bool RegisterHotkeyIdx(int k)
{
    HkUnregister(k);
    if (!g_hk[k].vk) return true;
    return HkRegister(k);
}

static void UnregisterAllHotkeys()
{
    for (int k = 0; k < HK_COUNT; ++k) HkUnregister(k);
}

struct HkCtx {
    int idx;                 // quel raccourci on règle (HK_GAIN / HK_REV / HK_DEL)
    UINT mods, vk;
    bool has, done;
    std::wstring err;
    int hot, down;
};
static const RECT kHkBox = { 24, 58, 376, 104 }, kHkSave = { 24, 152, 124, 188 },
                  kHkDel = { 134, 152, 294, 188 }, kHkCancel = { 304, 152, 376, 188 };
static const int kHkW = 400, kHkH = 208;

static int HkHit(int px, int py)
{
    int x = (int)(px / g_base), y = (int)(py / g_base);
    if (PtIn(kHkSave, x, y)) return 1;
    if (PtIn(kHkDel, x, y)) return 2;
    if (PtIn(kHkCancel, x, y)) return 3;
    return 0;
}
static bool HkEnabled(const HkCtx* c, int id) { return id == 1 ? c->has : id == 2 ? g_hk[c->idx].vk != 0 : true; }

static void HkBtn(Graphics& g, const HkCtx* c, int id, const RECT& r, const wchar_t* text, int style)
{
    bool en = HkEnabled(c, id), hot = en && c->hot == id, down = hot && c->down == id;
    Color fill, tc;
    if (!en)             { fill = Color(24, 255, 255, 255); tc = Color(120, 255, 255, 255); }
    else if (style == 1) { fill = down ? Color(255, 214, 138, 18) : hot ? Color(255, 255, 190, 80) : cAccent; tc = Color(255, 255, 255, 255); }
    else                 { fill = down ? Color(70, 0, 0, 0) : hot ? Color(80, 255, 255, 255) : cCard; tc = cText; }
    FillRound(g, RF(r), 10, fill);
    Txt(g, text, 14, true, tc, RF(r), StringAlignmentCenter);
}

static void HkPaint(HWND h, HkCtx* c)
{
    PAINTSTRUCT ps;
    HDC dc = BeginPaint(h, &ps);
    RECT rc; GetClientRect(h, &rc);
    HDC m = CreateCompatibleDC(dc);
    HBITMAP bmp = CreateCompatibleBitmap(dc, rc.right, rc.bottom);
    HGDIOBJ old = SelectObject(m, bmp);
    {
        Graphics g(m);
        g.SetSmoothingMode(SmoothingModeAntiAlias);
        g.SetTextRenderingHint(TextRenderingHintClearTypeGridFit);
        SolidBrush full(cBg);
        g.FillRectangle(&full, 0, 0, rc.right, rc.bottom);
        g.ScaleTransform(g_base, g_base);
        Txt(g, TR(kHkTitle[c->idx]), 18, true, cText, RectF(24, 18, 352, 28));
        FillRound(g, RF(kHkBox), 10, cCard);
        if (c->has) Txt(g, HotkeyText(c->mods, c->vk).c_str(), 18, true, cText, RF(kHkBox), StringAlignmentCenter);
        else        Txt(g, TR(L"Appuie sur les touches…"), 15, false, Color(255, 176, 172, 208), RF(kHkBox), StringAlignmentCenter);
        if (!c->err.empty())
            Txt(g, c->err.c_str(), 12, false, cRed, RectF(24, 112, 352, 32), StringAlignmentNear, StringAlignmentNear, true);
        else if (g_hk[c->idx].vk) {
            std::wstring cur = TR(L"Raccourci actuel : ") + HotkeyText(g_hk[c->idx].mods, g_hk[c->idx].vk);
            Txt(g, cur.c_str(), 12, false, cMuted, RectF(24, 114, 352, 20));
        }
        HkBtn(g, c, 1, kHkSave, TR(L"Enregistrer"), 1);
        HkBtn(g, c, 2, kHkDel, TR(L"Supprimer le raccourci"), 0);
        HkBtn(g, c, 3, kHkCancel, TR(L"Annuler"), 0);
    }
    BitBlt(dc, 0, 0, rc.right, rc.bottom, m, 0, 0, SRCCOPY);
    SelectObject(m, old);
    DeleteObject(bmp);
    DeleteDC(m);
    EndPaint(h, &ps);
}

static LRESULT CALLBACK HkProc(HWND h, UINT m, WPARAM w, LPARAM l)
{
    HkCtx* c = (HkCtx*)GetWindowLongPtrW(h, GWLP_USERDATA);
    if (m == WM_NCCREATE) {
        SetWindowLongPtrW(h, GWLP_USERDATA, (LONG_PTR)((CREATESTRUCTW*)l)->lpCreateParams);
        return DefWindowProcW(h, m, w, l);
    }
    if (!c) return DefWindowProcW(h, m, w, l);
    switch (m) {
    case WM_ERASEBKGND: return 1;
    case WM_PAINT: HkPaint(h, c); return 0;
    case WM_SYSCOMMAND:
        if ((w & 0xFFF0) == SC_KEYMENU) return 0;   // Alt seul n'ouvre pas le menu système
        break;
    case WM_KEYDOWN:
    case WM_SYSKEYDOWN: {
        UINT vk = (UINT)w;
        if (vk == VK_SHIFT || vk == VK_CONTROL || vk == VK_MENU || vk == VK_LWIN || vk == VK_RWIN) return 0;
        UINT mods = 0;
        if (GetKeyState(VK_CONTROL) & 0x8000) mods |= MOD_CONTROL;
        if (GetKeyState(VK_MENU) & 0x8000)    mods |= MOD_ALT;
        if (GetKeyState(VK_SHIFT) & 0x8000)   mods |= MOD_SHIFT;
        if ((GetKeyState(VK_LWIN) | GetKeyState(VK_RWIN)) & 0x8000) mods |= MOD_WIN;
        if (vk == VK_ESCAPE && !mods) { DestroyWindow(h); return 0; }
        c->mods = mods; c->vk = vk; c->has = true; c->err.clear();
        InvalidateRect(h, nullptr, FALSE);
        return 0;
    }
    case WM_SYSKEYUP:
        return 0;
    case WM_MOUSEMOVE: {
        int hot = HkHit((short)LOWORD(l), (short)HIWORD(l));
        if (hot != c->hot) {
            c->hot = hot;
            TRACKMOUSEEVENT te = { sizeof(te), TME_LEAVE, h, 0 };
            TrackMouseEvent(&te);
            InvalidateRect(h, nullptr, FALSE);
        }
        return 0;
    }
    case WM_MOUSELEAVE:
        c->hot = 0; InvalidateRect(h, nullptr, FALSE);
        return 0;
    case WM_SETCURSOR:
        if (LOWORD(l) == HTCLIENT) { SetCursor(LoadCursorW(nullptr, (c->hot && HkEnabled(c, c->hot)) ? IDC_HAND : IDC_ARROW)); return TRUE; }
        break;
    case WM_LBUTTONDOWN:
        c->down = HkHit((short)LOWORD(l), (short)HIWORD(l));
        SetCapture(h);
        InvalidateRect(h, nullptr, FALSE);
        return 0;
    case WM_LBUTTONUP: {
        int id = HkHit((short)LOWORD(l), (short)HIWORD(l)), was = c->down;
        c->down = 0;
        if (GetCapture() == h) ReleaseCapture();
        InvalidateRect(h, nullptr, FALSE);
        if (!id || id != was || !HkEnabled(c, id)) return 0;
        if (id == 1) {
            for (int k = 0; k < HK_COUNT; ++k) {   // même combinaison déjà prise par un autre plugin intégré ?
                if (k != c->idx && g_hk[k].vk == c->vk && g_hk[k].mods == c->mods) {
                    { wchar_t eb[256]; StringCchPrintfW(eb, 256, TR(L"Ce raccourci est déjà celui %s. Choisis-en un autre."), TR(kHkOf[k])); c->err = eb; }
                    InvalidateRect(h, nullptr, FALSE);
                    return 0;
                }
            }
            g_hk[c->idx].mods = c->mods; g_hk[c->idx].vk = c->vk;
            if (!HkRegister(c->idx)) {
                g_hk[c->idx].mods = 0; g_hk[c->idx].vk = 0;
                c->err = TR(L"Ce raccourci est déjà utilisé par un autre programme. Choisis-en un autre.");
                InvalidateRect(h, nullptr, FALSE);
                return 0;
            }
            SaveHotkey(c->idx);
            DestroyWindow(h);
        } else if (id == 2) {
            g_hk[c->idx].mods = 0; g_hk[c->idx].vk = 0;
            SaveHotkey(c->idx);
            DestroyWindow(h);
        } else {
            DestroyWindow(h);
        }
        return 0;
    }
    case WM_CLOSE:
        DestroyWindow(h);
        return 0;
    case WM_DESTROY:
        c->done = true;
        return 0;
    }
    return DefWindowProcW(h, m, w, l);
}

static void OpenHotkeyDialog(int idx)
{
    UnregisterAllHotkeys();   // sinon un raccourci actuel ne pourrait pas être retapé (et déclencherait son plugin pendant la saisie)

    static bool registered = false;
    if (!registered) {
        WNDCLASSEXW wc = { sizeof(wc) };
        wc.lpfnWndProc = HkProc;
        wc.hInstance = GetModuleHandleW(nullptr);
        wc.hCursor = LoadCursorW(nullptr, IDC_ARROW);
        wc.lpszClassName = L"SpectrAPOHotkeyDlg";
        RegisterClassExW(&wc);
        registered = true;
    }
    HkCtx ctx = {};
    ctx.idx = idx;
    DWORD style = WS_CAPTION | WS_SYSMENU | WS_POPUP;
    RECT r = { 0, 0, (LONG)(kHkW * g_base), (LONG)(kHkH * g_base) };
    AdjustWindowRect(&r, style, FALSE);
    int w = r.right - r.left, hgt = r.bottom - r.top;
    RECT pr = {};
    GetWindowRect(g_hwnd, &pr);
    int x = pr.left + ((pr.right - pr.left) - w) / 2, y = pr.top + ((pr.bottom - pr.top) - hgt) / 2;
    if (y < 0) y = 0;
    HWND win = CreateWindowExW(WS_EX_DLGMODALFRAME, L"SpectrAPOHotkeyDlg", TR(L"Raccourci"), style, x, y, w, hgt,
                               g_hwnd, nullptr, GetModuleHandleW(nullptr), &ctx);
    if (win) {
        DarkTitleBar(win);
        EnableWindow(g_hwnd, FALSE);
        ShowWindow(win, SW_SHOW);
        UpdateWindow(win);
        SetFocus(win);
        MSG msg;
        while (!ctx.done && GetMessageW(&msg, nullptr, 0, 0) > 0) {   // pas de TranslateMessage : on veut les touches brutes
            DispatchMessageW(&msg);
        }
        EnableWindow(g_hwnd, TRUE);
        SetForegroundWindow(g_hwnd);
    }
    for (int k = 0; k < HK_COUNT; ++k)
        if (!g_hk[k].reg && !RegisterHotkeyIdx(k)) SetStatus(L"Raccourci %s indisponible : il est déjà utilisé par un autre programme.", kHkOf[k]);
    Redraw();
}

static void SbPick(int s)
{
    wchar_t file[MAX_PATH] = L"";
    OPENFILENAMEW ofn = {};
    ofn.lStructSize = sizeof(ofn);
    ofn.hwndOwner = g_hwnd;
    ofn.lpstrFilter = L"MP3 / WAV (*.mp3;*.wav)\0*.mp3;*.wav\0";
    ofn.lpstrFile = file;
    ofn.nMaxFile = MAX_PATH;
    ofn.lpstrTitle = TR(L"Importer un son (.mp3 / .wav)");
    ofn.Flags = OFN_FILEMUSTEXIST | OFN_PATHMUSTEXIST | OFN_NOCHANGEDIR | OFN_EXPLORER | OFN_HIDEREADONLY;
    if (GetOpenFileNameW(&ofn)) SbImport(s, file);
    Redraw();
}

static void SbRemoveUi(int s)
{
    SbRemove(s);
    const int k = HK_SND0 + s;   // le raccourci du son disparaît avec lui
    HkUnregister(k);
    g_hk[k].mods = 0; g_hk[k].vk = 0;
    SaveHotkey(k);
    Redraw();
}

static void SbActivate(int id)
{
    if (id == B_SBREC) { SbRecordStart(); return; }
    const int s = (id - B_SB) / 8, part = (id - B_SB) % 8;
    if (s < 0 || s >= SB_MAX_SOUNDS) return;
    switch (part) {
    case 0: if (SbIsPlaying(s)) SbStop(s); else SbPlay(s); break;   // un clic pendant la lecture = Pause (arrêt)
    case 2: OpenHotkeyDialog(HK_SND0 + s); break;
    case 3: SbRemoveUi(s); break;
    case 4: SbPick(s); break;
    case 5: SbToggleVib(s); break;
    case 6: SbTogglePit(s); break;
    }
}

// Change d'onglet : ferme les panneaux dépliés et la vue « paramètres », démarre / arrête le mixeur (niveaux en direct)
static void SetTab(int t)
{
    if (t < 0 || t > 3) return;
    const bool wasDetail = g_detail >= 0;
    g_tab = t;
    g_micOpen = false; g_ordOpen = false; g_ordFrom = -1;
    g_hot = 0; g_down = 0; g_dragSl = -1; g_dragBand = -1;
    if (wasDetail) {
        g_detail = -1;
        if (g_eqOpen) { g_eqOpen = false; g_eqNote.clear(); }
    }
    MixOpenClose(t == TAB_MIX);
    ApplyLayout();
    UpdateEqTimer();
    Redraw();
}

static void Activate(int id)
{
    if (id >= B_MIX) { MixActivate(id); return; }
    if (id >= B_SB) { SbActivate(id); return; }
    if (id >= B_ROW) {   // clic sur une ligne de la liste ou sur un curseur de l'égaliseur (déjà traité à l'appui)
        return;
    }
    switch (id) {
    case B_MICBTN:    if (g_detail < 0) { g_micOpen = !g_micOpen; g_ordOpen = false; } Redraw(); break;
    case B_TAB0: case B_TAB1: case B_TAB2: case B_TAB3: SetTab(id - B_TAB0); break;
    case B_MIXDEV:    PickMixOutput(); break;
    case B_MIXHID:    PickHiddenApps(); break;
    case B_MIC:       PickMic(); break;
    case B_LANG:      PickLanguage(); break;
    case B_BACK:      CloseDetail(); break;
    case B_DTOG:      if (g_detail >= 0) ToggleSlot(*BuiltinSlotVar(g_detail)); break;
    case B_DHK0:      { const int h = DetailHk(g_detail, 0); if (h >= 0) OpenHotkeyDialog(h); } break;
    case B_DHK1:      { const int h = DetailHk(g_detail, 1); if (h >= 0) OpenHotkeyDialog(h); } break;
    case B_DDEF:      ResetDetailDefaults(); break;
    case B_REFRESH:   RefreshDevices(); break;
    case B_INSTALL:   InstallOnSelected(); break;
    case B_UNINSTALL: UninstallFromSelected(); break;
    case B_LISTEN:    ToggleListen(); break;
    case B_GAIN:      OpenDetail(0); break;
    case B_GAINTOG:   ToggleSlot(g_gainSlot); break;
    case B_EQ:        OpenDetail(1); break;
    case B_EQTOG:     ToggleSlot(g_eqSlot); break;
    case B_REV:       OpenDetail(2); break;
    case B_REVTOG:    ToggleSlot(g_revSlot); break;
    case B_REVHK:     OpenHotkeyDialog(HK_REV); break;
    case B_DEL:       OpenDetail(3); break;
    case B_DELTOG:    ToggleSlot(g_delSlot); break;
    case B_DELHK:     OpenHotkeyDialog(HK_DEL); break;
    case B_MEG:       OpenDetail(9); break;
    case B_MEGATOG:   ToggleSlot(g_megSlot); break;
    case B_MEGAHK:    OpenHotkeyDialog(HK_MEG); break;
    case B_VIB:       OpenDetail(10); break;
    case B_VIBTOG:    ToggleSlot(g_vibSlot); break;
    case B_VIBHK:     OpenHotkeyDialog(HK_VIB); break;
    case B_PIT:       OpenDetail(4); break;
    case B_DES:       OpenDetail(5); break;
    case B_DESTOG:    ToggleSlot(g_desSlot); break;
    case B_COMP:      OpenDetail(6); break;
    case B_COMPTOG:   ToggleSlot(g_compSlot); break;
    case B_NG:        OpenDetail(7); break;
    case B_NGTOG:     ToggleSlot(g_ngSlot); break;
    case B_NS:        OpenDetail(8); break;
    case B_NSTOG:     ToggleSlot(g_nsSlot); break;
    case B_PITTOG:    ToggleSlot(g_pitSlot); break;
    case B_PITLOHK:   OpenHotkeyDialog(HK_PITL); break;
    case B_PITHIHK:   OpenHotkeyDialog(HK_PITH); break;
    case B_AUTOEQ:    AutoEq(); break;
    case B_EQRESET:   ResetEq(); break;
    case B_EQFORGET:  ForgetVoice(); break;
    case B_EQVOX:     VoiceMenu(); break;
    case B_EQPROF:    ProfileMenu(); break;
    case B_PRESET:    PresetMenu(); break;
    case B_PRESETSAVE: SavePresetUi(); break;
    case B_PRESETDEL: DeletePresetUi(); break;
    case B_EQCURVE:   ToggleCurve(); break;
    case B_ADD:       AddPluginDialog(); break;
    case B_ORD0: case B_ORD1: case B_ORD2: case B_ORD3: case B_ORD4: case B_ORD5: case B_ORD6: case B_ORD7: case B_ORD8: case B_ORD9: case B_ORD10: ChooseOrder(id - B_ORD0); break;
    case B_ORDRST:    ResetOrder(false); Redraw(); break;
    case B_ORDBTN:    g_ordOpen = !g_ordOpen; g_micOpen = false; g_ordFrom = -1; Redraw(); break;
    case B_OPEN:      if (HasSel()) OpenPlugin(g_manual[g_sel]); break;
    case B_TOGGLE:    if (HasSel()) ToggleSlot(g_manual[g_sel]); break;
    case B_REMOVE:    if (HasSel()) RemovePlugin(g_manual[g_sel]); break;
    }
}

static void EnsureBuiltin(const wchar_t* file, int& slotVar, bool (*isPath)(const wchar_t*), int nKeep)
{
    (void)isPath;
    wchar_t path[MAX_PATH];
    StringCchPrintfW(path, MAX_PATH, L"%s\\%s", g_exeDir, file);
    if (GetFileAttributesW(path) == INVALID_FILE_ATTRIBUTES) return;
    if (slotVar < 0) { AddPlugin(path); return; }
    if (!NeedsUpdate(path, g_sh->slots[slotVar].path)) return;

    int pos = slotVar;
    float keep[SPECTRAPO_MAX_PARAMS] = {};
    for (int i = 0; i < nKeep && i < SPECTRAPO_MAX_PARAMS; ++i) keep[i] = g_sh->slots[pos].params[i];
    LONG en = g_sh->slots[pos].enabled;
    RemovePlugin(pos);
    AddPlugin(path);
    RefreshList();
    if (slotVar >= 0) {
        MoveSlot(slotVar, std::min(pos, (int)g_sh->slotCount - 1));
        RefreshList();
        for (int i = 0; i < nKeep && i < SPECTRAPO_MAX_PARAMS; ++i) g_sh->slots[slotVar].params[i] = keep[i];
        g_sh->slots[slotVar].enabled = en;
    }
}

static bool SetStartup(bool enable);
static bool StartupEnabled();
static bool g_trayLaunch = false;     // lancé par la tâche planifiée (--tray)
static UINT g_msgTaskbar = 0;         // « TaskbarCreated » : la barre des tâches (re)démarre -> il faut remettre l'icône
static void OnCreate(HWND hwnd)
{
    g_hwnd = hwnd;
    DarkTitleBar(hwnd);
    EnableDarkMenus();
    EnsureDataDir();
    if (!OpenShared()) { SetStatus(L"Impossible d'ouvrir la mémoire partagée (lance l'application en administrateur)."); return; }
    g_sh->bypass = 0;   // la case « Contourner » n'existe plus : on s'assure qu'elle ne reste pas activée

    // Recharge les plugins déjà configurés (côté interface).
    for (LONG s = 0; s < g_sh->slotCount; ++s) {
        LoadedPlugin lp = {};
        SpectrAPOInfo info;
        if (g_sh->slots[s].type == SPECTRAPO_SLOT_VST2) {
            lp.type = SPECTRAPO_SLOT_VST2;
            StringCchCopyW(lp.name, 64, g_sh->slots[s].name[0] ? g_sh->slots[s].name : L"(VST)");
        } else if (!LoadGuiPlugin(g_sh->slots[s].path, lp, info)) {
            lp.mod = nullptr; lp.openEditor = nullptr; StringCchCopyW(lp.name, 64, L"(plugin introuvable)");
        }
        g_loaded.push_back(lp);
    }
    RefreshList();
    const bool freshChain = g_sh->slotCount == 0;   // première installation : l'ordre par défaut est appliqué

    // Plugins intégrés (gain.dll, equalizer.dll, reverb.dll, delay.dll, pitch.dll, ..., vibrato.dll à côté de l'exe) : ajoutés s'ils manquent, remplacés si le fichier
    // à côté de l'exe est plus récent que la copie utilisée (réglages, position et état On/Off conservés).
    EnsureBuiltin(L"gain.dll", g_gainSlot, IsGainPath, 1);
    if (g_gainSlot >= 0) {   // l'ancienne plage allait de -60 à +30 dB
        float& p = g_sh->slots[g_gainSlot].params[0];
        if (!(p >= -20.0f)) p = -20.0f;
        if (p > 20.0f) p = 20.0f;
    }
    EnsureBuiltin(L"equalizer.dll", g_eqSlot, IsEqPath, EQ_BANDS);
    {   // Reverb : ajoutée à la fin de la chaîne, DÉSACTIVÉE à la première installation (pour ne pas changer le son sans prévenir)
        const bool revNew = g_revSlot < 0;
        EnsureBuiltin(L"reverb.dll", g_revSlot, IsRevPath, 4);
        if (revNew && g_revSlot >= 0) g_sh->slots[g_revSlot].enabled = 0;
    }
    {   // Delay : DÉSACTIVÉ à la première installation, placé juste avant la reverb (les échos passent ensuite dans la reverb)
        const bool delNew = g_delSlot < 0;
        EnsureBuiltin(L"delay.dll", g_delSlot, IsDelPath, 4);
        if (delNew && g_delSlot >= 0) {
            g_sh->slots[g_delSlot].enabled = 0;
            if (g_revSlot >= 0 && g_revSlot < g_delSlot) { MoveSlot(g_delSlot, g_revSlot); RefreshList(); }
        }
    }
    {   // Pitch : DÉSACTIVÉ à la première installation, placé avant le delay et la reverb (les échos reprennent la voix modifiée)
        const bool pitNew = g_pitSlot < 0;
        EnsureBuiltin(L"pitch.dll", g_pitSlot, IsPitPath, 3);
        if (pitNew && g_pitSlot >= 0) {
            g_sh->slots[g_pitSlot].enabled = 0;
            int target = -1;
            if (g_delSlot >= 0 && g_delSlot < g_pitSlot) target = g_delSlot;
            if (g_revSlot >= 0 && g_revSlot < g_pitSlot && (target < 0 || g_revSlot < target)) target = g_revSlot;
            if (target >= 0) { MoveSlot(g_pitSlot, target); RefreshList(); }
        }
    }
    {   // De-esser : DÉSACTIVÉ à la première installation, placé après l'égaliseur et avant le pitch / delay / reverb
        const bool desNew = g_desSlot < 0;
        EnsureBuiltin(L"deesser.dll", g_desSlot, IsDesPath, 4);
        if (desNew && g_desSlot >= 0) {
            g_sh->slots[g_desSlot].enabled = 0;
            g_sh->slots[g_desSlot].params[0] = -40.0f;     // Seuil
            g_sh->slots[g_desSlot].params[1] = 5300.0f;    // Fréquence de coupure
            g_sh->slots[g_desSlot].params[2] = 12.0f;      // Réduction max
            int target = -1;
            for (int sl : { g_pitSlot, g_delSlot, g_revSlot })
                if (sl >= 0 && sl < g_desSlot && (target < 0 || sl < target)) target = sl;
            if (target >= 0) { MoveSlot(g_desSlot, target); RefreshList(); }
        }
        if (g_desSlot >= 0 && g_sh->slots[g_desSlot].params[2] > 12.0f) g_sh->slots[g_desSlot].params[2] = 12.0f;   // « Réduction max » : 12 dB au maximum
        if (g_desSlot >= 0) g_sh->slots[g_desSlot].params[3] = 0.0f;   // l'écoute de la bande n'est jamais gardée
        if (g_desSlot >= 0) g_sh->slots[g_desSlot].params[4] = 0.0f;   // fenêtre fermée : pas de mesure
    }
    {   // Compresseur : DÉSACTIVÉ à la première installation, placé juste après l'égaliseur (avant le de-esser, le pitch, le delay et la reverb)
        const bool compNew = g_compSlot < 0;
        EnsureBuiltin(L"compressor.dll", g_compSlot, IsCompPath, 5);
        if (compNew && g_compSlot >= 0) {
            g_sh->slots[g_compSlot].enabled = 0;
            int target = -1;
            for (int sl : { g_desSlot, g_pitSlot, g_delSlot, g_revSlot })
                if (sl >= 0 && sl < g_compSlot && (target < 0 || sl < target)) target = sl;
            if (target >= 0) { MoveSlot(g_compSlot, target); RefreshList(); }
        }
        {   // Nouveaux réglages par défaut du compresseur (-22 dB, 3:1, 5 ms, 120 ms, +3 dB) : appliqués UNE seule fois
            // aux installations existantes (ensuite les réglages de l'utilisateur sont respectés)
            DWORD done = 0, cb = sizeof(done);
            if (g_compSlot >= 0 && (RegGetValueW(HKEY_LOCAL_MACHINE, L"SOFTWARE\\SpectrAPO", L"CompDefaults2", RRF_RT_REG_DWORD, nullptr, &done, &cb) != ERROR_SUCCESS || !done)) {
                float* pr = g_sh->slots[g_compSlot].params;
                pr[0] = COMP_DEF_THR; pr[1] = COMP_DEF_RATIO; pr[2] = COMP_DEF_ATT; pr[3] = COMP_DEF_REL; pr[4] = COMP_DEF_MK;
                DWORD one = 1;
                RegSetKeyValueW(HKEY_LOCAL_MACHINE, L"SOFTWARE\\SpectrAPO", L"CompDefaults2", REG_DWORD, &one, sizeof(one));
            }
        }
    }
    {   // Noise Gate : DÉSACTIVÉ à la première installation, placé juste avant l'égaliseur (il coupe le bruit AVANT que
        // l'égaliseur et le compresseur ne le remontent)
        const bool ngNew = g_ngSlot < 0;
        EnsureBuiltin(L"noisegate.dll", g_ngSlot, IsNgPath, 5);
        {   // Nouveaux réglages par défaut (seuil -45 dB, attaque 2 ms, maintien 150 ms, relâchement 500 ms, réduction -30 dB) :
            // appliqués UNE seule fois aux installations existantes (ensuite les réglages de l'utilisateur sont respectés)
            DWORD done = 0, cb = sizeof(done);
            if (g_ngSlot >= 0 && (RegGetValueW(HKEY_LOCAL_MACHINE, L"SOFTWARE\\SpectrAPO", L"NgDefaults2", RRF_RT_REG_DWORD, nullptr, &done, &cb) != ERROR_SUCCESS || !done)) {
                float* pr = g_sh->slots[g_ngSlot].params;
                pr[0] = NG_DEF_THR; pr[1] = NG_DEF_ATT; pr[2] = NG_DEF_HOLD; pr[3] = NG_DEF_REL; pr[4] = NG_DEF_RED;
                DWORD one = 1;
                RegSetKeyValueW(HKEY_LOCAL_MACHINE, L"SOFTWARE\\SpectrAPO", L"NgDefaults2", REG_DWORD, &one, sizeof(one));
            }
        }
        if (ngNew && g_ngSlot >= 0) {
            g_sh->slots[g_ngSlot].enabled = 0;
            int target = -1;
            for (int sl : { g_eqSlot, g_compSlot, g_desSlot, g_pitSlot, g_delSlot, g_revSlot })
                if (sl >= 0 && sl < g_ngSlot && (target < 0 || sl < target)) target = sl;
            if (target >= 0) { MoveSlot(g_ngSlot, target); RefreshList(); }
        }
    }
    {   // Suppression du bruit (RNNoise) : DÉSACTIVÉE à la première installation, placée AVANT tous les autres traitements
        // (hors gain) : le noise gate, l'égaliseur et le compresseur travaillent alors sur une voix déjà nettoyée
        const bool nsNew = g_nsSlot < 0;
        EnsureBuiltin(L"noisesuppression.dll", g_nsSlot, IsNsPath, 3);
        if (nsNew && g_nsSlot >= 0) {
            g_sh->slots[g_nsSlot].enabled = 0;
            int target = -1;
            for (int sl : { g_ngSlot, g_eqSlot, g_compSlot, g_desSlot, g_pitSlot, g_delSlot, g_revSlot })
                if (sl >= 0 && sl < g_nsSlot && (target < 0 || sl < target)) target = sl;
            if (target >= 0) { MoveSlot(g_nsSlot, target); RefreshList(); }
        }
        {   // Les 3 réglages de RNNoise (seuil de voix, grâce, grâce rétroactive) remplacent « Intensité » / « Seuil de voix » :
            // l'ancien paramètre 0 (Intensité, 100 %) serait lu comme un seuil de voix de 100 %. Remis par défaut UNE seule fois
            // (ensuite les réglages de l'utilisateur sont respectés).
            DWORD done = 0, cb = sizeof(done);
            if (g_nsSlot >= 0 && (RegGetValueW(HKEY_LOCAL_MACHINE, L"SOFTWARE\\SpectrAPO", L"NsParams3", RRF_RT_REG_DWORD, nullptr, &done, &cb) != ERROR_SUCCESS || !done)) {
                float* pr = g_sh->slots[g_nsSlot].params;
                pr[0] = NS_VAD_DEF; pr[1] = NS_GRACE_DEF; pr[2] = NS_RETRO_DEF;
                DWORD one = 1;
                RegSetKeyValueW(HKEY_LOCAL_MACHINE, L"SOFTWARE\\SpectrAPO", L"NsParams3", REG_DWORD, &one, sizeof(one));
            }
        }
    }
    {   // Mégaphone : DÉSACTIVÉ à la première installation, ajouté à la fin de la chaîne (l'ordre se règle avec « Ordre N »)
        const bool megNew = g_megSlot < 0;
        EnsureBuiltin(L"megaphone.dll", g_megSlot, IsMegPath, 4);
        if (megNew && g_megSlot >= 0) g_sh->slots[g_megSlot].enabled = 0;
    }
    {   // Vibrato : DÉSACTIVÉ à la première installation, ajouté à la fin de la chaîne (l'ordre se règle avec « Ordre N »)
        const bool vibNew = g_vibSlot < 0;
        EnsureBuiltin(L"vibrato.dll", g_vibSlot, IsVibPath, 2);
        if (vibNew && g_vibSlot >= 0) g_sh->slots[g_vibSlot].enabled = 0;
    }
    {   // Ordre par défaut (Suppression du bruit, Noise Gate, Égaliseur, Compresseur, De-esser, Gain, Delay, Reverb, Pitch) :
        // appliqué à la première installation, et UNE seule fois aux installations existantes (ensuite l'ordre choisi est respecté)
        DWORD done = 0, cb = sizeof(done);
        if (freshChain || RegGetValueW(HKEY_LOCAL_MACHINE, L"SOFTWARE\\SpectrAPO", L"OrderDefaults1", RRF_RT_REG_DWORD, nullptr, &done, &cb) != ERROR_SUCCESS || !done) {
            ResetOrder(true);
            DWORD one = 1;
            RegSetKeyValueW(HKEY_LOCAL_MACHINE, L"SOFTWARE\\SpectrAPO", L"OrderDefaults1", REG_DWORD, &one, sizeof(one));
        }
    }
    if (g_eqSlot >= 0) {
        for (int k = 0; k < EQ_BANDS; ++k) {
            float& p = g_sh->slots[g_eqSlot].params[k];
            if (!(p == p)) p = 0.0f;
            p = std::max(-EQ_GAIN_MAX, std::min(EQ_GAIN_MAX, p));
        }
    }
    RefreshList();
    RefreshDevices();
    if (!OpenEqSpectrum()) SpectrAPOLog(L"APP", L"Spectre de la voix : mémoire partagée indisponible (erreur %lu)", GetLastError());
    LoadVoice();
    LoadEqPrefs();
    RestorePresetCur();
    SbInit();
    LoadHotkeys();
    for (int k = 0; k < SB_MAX_SOUNDS; ++k)   // un raccourci n'a de sens que pour une case occupée
        if (!g_sbe[k].used && g_hk[HK_SND0 + k].vk) { g_hk[HK_SND0 + k].mods = 0; g_hk[HK_SND0 + k].vk = 0; SaveHotkey(HK_SND0 + k); }
    for (int k = 0; k < HK_COUNT; ++k)
        if (!RegisterHotkeyIdx(k)) SetStatus(L"Raccourci %s indisponible : il est déjà utilisé par un autre programme.", kHkOf[k]);
    if (g_devGuids.empty()) SetStatus(L"Aucun micro actif détecté.");

    wchar_t chk[MAX_PATH];
    StringCchPrintfW(chk, MAX_PATH, L"%s\\SpectrAPO_APO.dll", g_exeDir);
    if (GetFileAttributesW(chk) == INVALID_FILE_ATTRIBUTES)
        SetStatus(L"ATTENTION : SpectrAPO_APO.dll est introuvable à côté de SpectrAPO.exe (%s). Garde les 3 fichiers dans le même dossier.", g_exeDir);

    UpdateApoIfNeeded();

    {   // « Lancer au démarrage de Windows » : coché par défaut, une seule fois (ensuite le choix de l'utilisateur est respecté)
        DWORD done = 0, cb = sizeof(done);
        if (RegGetValueW(HKEY_LOCAL_MACHINE, L"SOFTWARE\\SpectrAPO", L"StartupInit", RRF_RT_REG_DWORD, nullptr, &done, &cb) != ERROR_SUCCESS || !done) {
            SetStartup(true);
            DWORD one = 1;
            RegSetKeyValueW(HKEY_LOCAL_MACHINE, L"SOFTWARE\\SpectrAPO", L"StartupInit", REG_DWORD, &one, sizeof(one));
        } else if (!g_trayLaunch && StartupEnabled()) {
            SetStartup(true);   // lancé à la main : la tâche est recréée avec le chemin actuel du .exe (le dossier a pu être déplacé)
        }
    }
}

// ---------------------------------------------------------------------------
// Zone de notification : fermer la fenêtre ne quitte pas le logiciel (les raccourcis restent actifs)
// ---------------------------------------------------------------------------
#define WM_TRAYICON (WM_APP + 1)
#define WM_SHOWME   (WM_APP + 2)
static HICON g_icon = nullptr;
static bool  g_quitting = false, g_balloonShown = false;
static bool  g_balloonIsUpdate = false;   // la bulle affichée est « nouvelle version » (un clic dessus ouvre la page)

static HICON MakeAppIcon()
{
    Bitmap bmp(32, 32, PixelFormat32bppARGB);
    HICON ico = nullptr;
    {
        Graphics g(&bmp);
        g.SetSmoothingMode(SmoothingModeAntiAlias);
        LinearGradientBrush bg(PointF(0.0f, 1.0f), PointF(0.0f, 31.0f), Color(255, 38, 26, 58), Color(255, 20, 24, 66));   // dégradé du fond du logiciel
        g.FillEllipse(&bg, 1.0f, 1.0f, 30.0f, 30.0f);
        Pen rim(Color(70, 255, 255, 255), 1.0f);
        g.DrawEllipse(&rim, 1.5f, 1.5f, 29.0f, 29.0f);
        g.TranslateTransform(16, 16);
        g.ScaleTransform(0.72f, 0.72f);
        Pen pen(cYellow, 2.6f);   // micro jaune #F2C66D
        pen.SetStartCap(LineCapRound); pen.SetEndCap(LineCapRound);
        DrawMicIcon(g, 0, 0, pen);
    }
    bmp.GetHICON(&ico);
    return ico;
}

static void TrayAdd(HWND h)
{
    NOTIFYICONDATAW nid = { sizeof(nid) };
    nid.hWnd = h; nid.uID = 1;
    nid.uFlags = NIF_ICON | NIF_MESSAGE | NIF_TIP;
    nid.uCallbackMessage = WM_TRAYICON;
    nid.hIcon = g_icon ? g_icon : LoadIconW(nullptr, IDI_APPLICATION);
    StringCchCopyW(nid.szTip, ARRAYSIZE(nid.szTip), L"SpectrAPO");
    Shell_NotifyIconW(NIM_ADD, &nid);
}
static void TrayRemove(HWND h)
{
    NOTIFYICONDATAW nid = { sizeof(nid) };
    nid.hWnd = h; nid.uID = 1;
    Shell_NotifyIconW(NIM_DELETE, &nid);
}
static void TrayBalloon(HWND h)
{
    NOTIFYICONDATAW nid = { sizeof(nid) };
    nid.hWnd = h; nid.uID = 1;
    nid.uFlags = NIF_INFO;
    nid.dwInfoFlags = NIIF_INFO;
    StringCchCopyW(nid.szInfoTitle, ARRAYSIZE(nid.szInfoTitle), L"SpectrAPO");
    StringCchCopyW(nid.szInfo, ARRAYSIZE(nid.szInfo), TR(L"Toujours actif en arrière-plan. Clic droit sur l'icône pour quitter."));
    g_balloonIsUpdate = false;
    Shell_NotifyIconW(NIM_MODIFY, &nid);
}
static void ShowMain(HWND h)
{
    ShowWindow(h, SW_SHOW);
    ShowWindow(h, SW_RESTORE);
    SetForegroundWindow(h);
}
// ---------------------------------------------------------------------------
// Mise à jour : demande à GitHub le numéro de la dernière version publiée.
// Seulement quand l'utilisateur le demande (menu de l'icône : « Rechercher une mise à jour »), ou au démarrage si
// « Mise à jour automatique » est cochée (décochée par défaut). Rien n'est téléchargé ni installé : quand une version
// plus récente existe, la page de la release s'ouvre dans le navigateur. Aucune donnée personnelle n'est envoyée.
// ---------------------------------------------------------------------------
#define WM_UPDATERESULT (WM_APP + 42)
enum { UPD_UPTODATE = 0, UPD_AVAILABLE = 1, UPD_ERROR = 2 };
static const wchar_t kUpdHost[]    = L"api.github.com";
static const wchar_t kUpdPath[]    = L"/repos/Kqsper/SpectrAPO/releases/latest";
static const wchar_t kUpdPageFmt[] = L"https://github.com/Kqsper/SpectrAPO/releases/tag/%s";
static const wchar_t kUpdRegName[] = L"AutoUpdate";
static std::atomic<bool> g_updBusy(false);   // une seule vérification à la fois
static wchar_t g_updTag[40] = L"";           // dernière version trouvée (ex. « v1.0.2 »), caractères validés (chiffres, points, v)


static bool ParseVersion(const wchar_t* s, int v[4])   // « v1.2.3 » ou « 1.2.3 » (1 à 4 nombres)
{
    v[0] = v[1] = v[2] = v[3] = 0;
    if (*s == L'v' || *s == L'V') ++s;
    if (*s < L'0' || *s > L'9') return false;
    int n = 0;
    while (*s) {
        int x = 0, digits = 0;
        while (*s >= L'0' && *s <= L'9') { x = x * 10 + (*s - L'0'); if (++digits > 6) return false; ++s; }
        if (digits == 0 || n >= 4) return false;
        v[n++] = x;
        if (*s == L'.') ++s;
        else if (*s) return false;
    }
    return true;
}

static int CmpVersion(const int a[4], const int b[4])
{
    for (int i = 0; i < 4; ++i) if (a[i] != b[i]) return a[i] < b[i] ? -1 : 1;
    return 0;
}

static bool JsonTag(const std::string& j, wchar_t* out, size_t n)   // valeur de "tag_name" dans la réponse de GitHub
{
    size_t p = j.find("\"tag_name\"");
    if (p == std::string::npos) return false;
    p = j.find(':', p);
    if (p == std::string::npos) return false;
    p = j.find('"', p + 1);
    if (p == std::string::npos) return false;
    const size_t e = j.find('"', p + 1);
    if (e == std::string::npos) return false;
    const std::string t = j.substr(p + 1, e - p - 1);
    if (t.empty() || t.size() >= n) return false;
    for (size_t i = 0; i < t.size(); ++i) {
        const char c = t[i];
        if (!((c >= '0' && c <= '9') || c == '.' || c == 'v' || c == 'V')) return false;   // jamais d'autre caractère : l'adresse de la page est construite avec
        out[i] = (wchar_t)c;
    }
    out[t.size()] = 0;
    return true;
}

static bool HttpGetLatestRelease(std::string& body)   // GET https://api.github.com/repos/Kqsper/SpectrAPO/releases/latest
{
    bool ok = false;
    wchar_t ua[64];
    StringCchPrintfW(ua, ARRAYSIZE(ua), L"SpectrAPO/%s", AppVersionW());
    HINTERNET ses = WinHttpOpen(ua, WINHTTP_ACCESS_TYPE_AUTOMATIC_PROXY, WINHTTP_NO_PROXY_NAME, WINHTTP_NO_PROXY_BYPASS, 0);
    if (!ses) return false;
    WinHttpSetTimeouts(ses, 8000, 8000, 8000, 8000);
    HINTERNET con = WinHttpConnect(ses, kUpdHost, INTERNET_DEFAULT_HTTPS_PORT, 0);
    HINTERNET req = con ? WinHttpOpenRequest(con, L"GET", kUpdPath, nullptr, WINHTTP_NO_REFERER, WINHTTP_DEFAULT_ACCEPT_TYPES, WINHTTP_FLAG_SECURE) : nullptr;
    if (req) {
        static const wchar_t hdr[] = L"Accept: application/vnd.github+json\r\nX-GitHub-Api-Version: 2022-11-28\r\n";
        if (WinHttpSendRequest(req, hdr, (DWORD)-1, WINHTTP_NO_REQUEST_DATA, 0, 0, 0) && WinHttpReceiveResponse(req, nullptr)) {
            DWORD code = 0, sz = sizeof(code);
            if (WinHttpQueryHeaders(req, WINHTTP_QUERY_STATUS_CODE | WINHTTP_QUERY_FLAG_NUMBER, WINHTTP_HEADER_NAME_BY_INDEX, &code, &sz, WINHTTP_NO_HEADER_INDEX) && code == 200) {
                ok = true;
                for (;;) {
                    DWORD avail = 0;
                    if (!WinHttpQueryDataAvailable(req, &avail)) { ok = false; break; }
                    if (avail == 0) break;
                    if (body.size() + avail > 262144) { ok = false; break; }   // réponse anormalement grande
                    const size_t old = body.size();
                    body.resize(old + avail);
                    DWORD got = 0;
                    if (!WinHttpReadData(req, &body[old], avail, &got)) { ok = false; break; }
                    body.resize(old + got);
                }
            } else SpectrAPOLog(L"APP", L"Mise à jour : GitHub a répondu %lu", (unsigned long)code);
        }
    }
    if (req) WinHttpCloseHandle(req);
    if (con) WinHttpCloseHandle(con);
    WinHttpCloseHandle(ses);
    return ok;
}

static void UpdateCheckThread(HWND h, bool manual)
{
    std::string body;
    wchar_t tag[40] = L"";
    LPARAM res = UPD_ERROR;
    if (HttpGetLatestRelease(body) && JsonTag(body, tag, ARRAYSIZE(tag))) {
        int cur[4], last[4];
        if (ParseVersion(AppVersionW(), cur) && ParseVersion(tag, last)) {
            res = CmpVersion(cur, last) < 0 ? UPD_AVAILABLE : UPD_UPTODATE;
            StringCchCopyW(g_updTag, ARRAYSIZE(g_updTag), tag);
        }
    }
    SpectrAPOLog(L"APP", L"Mise à jour : version %s, dernière version publiée %s (résultat %d)", AppVersionW(), tag[0] ? tag : L"?", (int)res);
    PostMessageW(h, WM_UPDATERESULT, manual ? 1 : 0, res);   // g_updBusy est remis à zéro par le thread principal (UpdateDone)
}

static void StartUpdateCheck(HWND h, bool manual)
{
    if (g_updBusy.exchange(true)) return;   // une vérification est déjà en cours
    try { std::thread(UpdateCheckThread, h, manual).detach(); } catch (...) { g_updBusy = false; }
}

static bool AutoUpdateEnabled()
{
    DWORD v = 0, cb = sizeof(v), type = 0;
    HKEY key = nullptr;
    if (RegOpenKeyExW(HKEY_LOCAL_MACHINE, L"SOFTWARE\\SpectrAPO", 0, KEY_READ, &key) != ERROR_SUCCESS) return false;   // par défaut : désactivée
    const bool on = RegQueryValueExW(key, kUpdRegName, nullptr, &type, (BYTE*)&v, &cb) == ERROR_SUCCESS && type == REG_DWORD && v != 0;
    RegCloseKey(key);
    return on;
}

static void SetAutoUpdate(bool on)
{
    HKEY key = nullptr;
    if (RegCreateKeyExW(HKEY_LOCAL_MACHINE, L"SOFTWARE\\SpectrAPO", 0, nullptr, 0, KEY_ALL_ACCESS, nullptr, &key, nullptr) != ERROR_SUCCESS) return;
    const DWORD v = on ? 1 : 0;
    RegSetValueExW(key, kUpdRegName, 0, REG_DWORD, (const BYTE*)&v, sizeof(v));
    RegCloseKey(key);
}

static const wchar_t* UpdTagShown() { return (g_updTag[0] == L'v' || g_updTag[0] == L'V') ? g_updTag + 1 : g_updTag; }

static void OpenUpdatePage()
{
    wchar_t url[160];
    StringCchPrintfW(url, ARRAYSIZE(url), kUpdPageFmt, g_updTag);
    ShellExecuteW(nullptr, L"open", url, nullptr, nullptr, SW_SHOWNORMAL);
}

static void TrayUpdateBalloon(HWND h)   // vérification automatique : message discret, un clic sur la bulle ouvre la page
{
    NOTIFYICONDATAW nid = { sizeof(nid) };
    nid.hWnd = h; nid.uID = 1;
    nid.uFlags = NIF_INFO;
    nid.dwInfoFlags = NIIF_INFO;
    StringCchCopyW(nid.szInfoTitle, ARRAYSIZE(nid.szInfoTitle), L"SpectrAPO");
    StringCchPrintfW(nid.szInfo, ARRAYSIZE(nid.szInfo), TR(L"Version %s disponible. Cliquez ici pour ouvrir la page de téléchargement."), UpdTagShown());
    g_balloonIsUpdate = true;
    Shell_NotifyIconW(NIM_MODIFY, &nid);
}

static void UpdateDone(HWND h, bool manual, int res)   // thread principal : résultat de la vérification
{
    g_updBusy = false;
    wchar_t msg[512];
    if (res == UPD_AVAILABLE) {
        if (!manual) { TrayUpdateBalloon(h); return; }
        StringCchPrintfW(msg, ARRAYSIZE(msg), TR(L"La version %s est disponible (vous avez la version %s).\n\nOuvrir la page de téléchargement ?"), UpdTagShown(), AppVersionW());
        if (MessageBoxW(nullptr, msg, L"SpectrAPO", MB_YESNO | MB_ICONINFORMATION | MB_SETFOREGROUND | MB_TOPMOST) == IDYES) OpenUpdatePage();
    }
    else if (manual) {   // à jour / erreur : seulement si l'utilisateur a cliqué (la vérification automatique reste silencieuse)
        if (res == UPD_UPTODATE) {
            StringCchPrintfW(msg, ARRAYSIZE(msg), TR(L"SpectrAPO est à jour (version %s)."), AppVersionW());
            MessageBoxW(nullptr, msg, L"SpectrAPO", MB_OK | MB_ICONINFORMATION | MB_SETFOREGROUND | MB_TOPMOST);
        } else {
            MessageBoxW(nullptr, TR(L"Impossible de vérifier les mises à jour (connexion à GitHub impossible)."), L"SpectrAPO", MB_OK | MB_ICONWARNING | MB_SETFOREGROUND | MB_TOPMOST);
        }
    }
}

// ---------------------------------------------------------------------------
// Lancement au démarrage de Windows
// SpectrAPO demande les droits administrateur : une entrée « Run » du registre serait ignorée par Windows (UAC).
// On crée donc une tâche planifiée « à l'ouverture de session » avec les privilèges maximum (aucune fenêtre UAC).
// Le logiciel démarre alors réduit dans la zone de notification (paramètre --tray).
// ---------------------------------------------------------------------------
static const wchar_t kStartupTask[] = L"SpectrAPO";

static DWORD RunHiddenExit(const wchar_t* cmd)   // lance sans fenêtre et renvoie le code de sortie (-1 si échec)
{
    wchar_t line[1024];
    StringCchCopyW(line, ARRAYSIZE(line), cmd);
    STARTUPINFOW si = { sizeof(si) };
    PROCESS_INFORMATION pi = {};
    if (!CreateProcessW(nullptr, line, nullptr, nullptr, FALSE, CREATE_NO_WINDOW, nullptr, nullptr, &si, &pi))
        return (DWORD)-1;
    WaitForSingleObject(pi.hProcess, 30000);
    DWORD code = (DWORD)-1;
    GetExitCodeProcess(pi.hProcess, &code);
    CloseHandle(pi.hThread);
    CloseHandle(pi.hProcess);
    return code;
}

static bool StartupEnabled()
{
    wchar_t cmd[256];
    StringCchPrintfW(cmd, ARRAYSIZE(cmd), L"schtasks.exe /Query /TN \"%s\"", kStartupTask);
    return RunHiddenExit(cmd) == 0;
}

static std::wstring XmlEscape(const std::wstring& in)
{
    std::wstring o;
    for (wchar_t c : in) {
        switch (c) {
        case L'&': o += L"&amp;"; break;
        case L'<': o += L"&lt;"; break;
        case L'>': o += L"&gt;"; break;
        case L'"': o += L"&quot;"; break;
        default:   o += c;
        }
    }
    return o;
}

static bool SetStartup(bool enable)
{
    wchar_t cmd[512];
    if (!enable) {
        StringCchPrintfW(cmd, ARRAYSIZE(cmd), L"schtasks.exe /Delete /TN \"%s\" /F", kStartupTask);
        return RunHiddenExit(cmd) == 0;
    }
    wchar_t exe[MAX_PATH], dom[256] = L"", usr[256] = L"";
    GetModuleFileNameW(nullptr, exe, MAX_PATH);
    GetEnvironmentVariableW(L"USERDOMAIN", dom, ARRAYSIZE(dom));
    GetEnvironmentVariableW(L"USERNAME", usr, ARRAYSIZE(usr));
    std::wstring user = dom[0] ? std::wstring(dom) + L"\\" + usr : std::wstring(usr);

    std::wstring xml =
        L"<?xml version=\"1.0\" encoding=\"UTF-16\"?>\r\n"
        L"<Task version=\"1.2\" xmlns=\"http://schemas.microsoft.com/windows/2004/02/mit/task\">\r\n"
        L"<Triggers><LogonTrigger><Enabled>true</Enabled><Delay>PT5S</Delay><UserId>" + XmlEscape(user) + L"</UserId></LogonTrigger></Triggers>\r\n"
        L"<Principals><Principal id=\"Author\"><UserId>" + XmlEscape(user) + L"</UserId>"
        L"<LogonType>InteractiveToken</LogonType><RunLevel>HighestAvailable</RunLevel></Principal></Principals>\r\n"
        L"<Settings><MultipleInstancesPolicy>IgnoreNew</MultipleInstancesPolicy>"
        L"<DisallowStartIfOnBatteries>false</DisallowStartIfOnBatteries><StopIfGoingOnBatteries>false</StopIfGoingOnBatteries>"
        L"<ExecutionTimeLimit>PT0S</ExecutionTimeLimit><AllowStartOnDemand>true</AllowStartOnDemand><Enabled>true</Enabled><Priority>4</Priority></Settings>\r\n"
        L"<Actions Context=\"Author\"><Exec><Command>" + XmlEscape(exe) + L"</Command><Arguments>--tray</Arguments>"
        L"<WorkingDirectory>" + XmlEscape(g_exeDir) + L"</WorkingDirectory></Exec></Actions>\r\n"
        L"</Task>\r\n";

    wchar_t tmpDir[MAX_PATH], tmpFile[MAX_PATH];
    GetTempPathW(MAX_PATH, tmpDir);
    StringCchPrintfW(tmpFile, MAX_PATH, L"%sSpectrAPO_task.xml", tmpDir);
    HANDLE fh = CreateFileW(tmpFile, GENERIC_WRITE, 0, nullptr, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (fh == INVALID_HANDLE_VALUE) return false;
    DWORD wr = 0;
    const WORD bom = 0xFEFF;   // schtasks attend de l'UTF-16 avec BOM
    WriteFile(fh, &bom, sizeof(bom), &wr, nullptr);
    WriteFile(fh, xml.c_str(), (DWORD)(xml.size() * sizeof(wchar_t)), &wr, nullptr);
    CloseHandle(fh);

    StringCchPrintfW(cmd, ARRAYSIZE(cmd), L"schtasks.exe /Create /TN \"%s\" /XML \"%s\" /F", kStartupTask, tmpFile);
    bool ok = RunHiddenExit(cmd) == 0;
    DeleteFileW(tmpFile);
    return ok;
}

static void TrayMenu(HWND h)
{
    // Menu aux couleurs du logiciel (même police que l'interface) : Ouvrir / Lancer au démarrage / Quitter
    std::vector<OwnerItem> items;
    items.push_back({ TR(L"Ouvrir SpectrAPO"), false, false });
    items.push_back({ TR(L"Lancer au démarrage de Windows"), StartupEnabled(), false });
    items.push_back({ TR(L"Mise à jour automatique"), AutoUpdateEnabled(), false });
    items.push_back({ TR(L"Rechercher une mise à jour"), false, false });
    items.push_back({ TR(L"Quitter"), false, false });
    POINT pt; GetCursorPos(&pt);
    SetForegroundWindow(h);   // sinon le menu ne se ferme pas quand on clique ailleurs
    int idx = ShowDarkMenu(items, pt);
    PostMessageW(h, WM_NULL, 0, 0);
    if (idx == 0) ShowMain(h);
    else if (idx == 1) {
        bool want = !items[1].checked;
        if (SetStartup(want)) SetStatus(want ? L"SpectrAPO se lancera au démarrage de Windows." : L"SpectrAPO ne se lancera plus au démarrage de Windows.");
        else SetStatus(L"Impossible de %s le lancement au démarrage de Windows.", want ? L"activer" : L"désactiver");
    }
    else if (idx == 2) {   // « Mise à jour automatique » : vérifie au démarrage (décochée par défaut)
        bool want = !items[2].checked;
        SetAutoUpdate(want);
        SetStatus(want ? L"Mise à jour automatique activée : SpectrAPO vérifiera les nouvelles versions au démarrage." : L"Mise à jour automatique désactivée.");
        if (want) StartUpdateCheck(h, false);
    }
    else if (idx == 3) StartUpdateCheck(h, true);   // « Rechercher une mise à jour »
    else if (idx == 4) { g_quitting = true; DestroyWindow(h); }
}

// Fenêtre cachée ou réduite : rend à Windows la mémoire inutilisée (le RAM affiché par le gestionnaire des tâches baisse)
static void TrimMemory() { SetProcessWorkingSetSize(GetCurrentProcess(), (SIZE_T)-1, (SIZE_T)-1); }

static LRESULT CALLBACK WndProc(HWND h, UINT m, WPARAM w, LPARAM l)
{
    switch (m) {
    case WM_CREATE:
        if (g_msgTaskbar) ChangeWindowMessageFilterEx(h, g_msgTaskbar, MSGFLT_ALLOW, nullptr);   // SpectrAPO est administrateur, l'explorateur non : sans cela le message est bloqué
        OnCreate(h);
        TrayAdd(h);
        if (AutoUpdateEnabled()) StartUpdateCheck(h, false);   // « Mise à jour automatique » cochée : vérification au démarrage
        return 0;   // le minuteur (20 images/s) ne démarre que quand le panneau de l'égaliseur est ouvert
    case WM_SBREC: SbRecordDone(); return 0;
    case WM_TYPINGFOCUS: HkTypingChanged(w != 0); return 0;
    case WM_UPDATERESULT: UpdateDone(h, w != 0, (int)l); return 0;
    case WM_ACTIVATE:   // la fenêtre revient au premier plan : on reprend le suivi du logo Play / Pause si un son joue encore
        if (LOWORD(w) != WA_INACTIVE && SbAnyPlaying()) { SetTimer(h, 3, 100, nullptr); Redraw(); }
        break;
    case WM_MIXCHANGED:   // une application démarre / s'arrête, une sortie audio change : la liste est reconstruite (regroupe les rafales de notifications)
        g_mixPending = false;
        if (g_mixTimerOn) SetTimer(h, 6, 150, nullptr);
        return 0;
    case WM_TIMER:
        if (w == 5) { MixReadState(g_dragMix); Redraw(); return 0; }   // niveaux sonores en direct
        if (w == 6) { KillTimer(h, 6); if (g_mixTimerOn) { g_dragMix = -1; MixRefresh(); MixClampScroll(); Redraw(); } return 0; }
        if (w == 4) { if (SbWinFront()) Redraw(); return 0; }   // compte à rebours de l'enregistrement
        if (w == 3) { if (!SbAnyPlaying()) KillTimer(h, 3); if (SbWinFront()) Redraw(); return 0; }
        if (w == 2) { KillTimer(h, 2); g_eqNote.clear(); Redraw(); return 0; }   // le message du panneau s'efface
        if (w == 1) {
            EqTick();
            if (EqActive()) Redraw();
        }
        return 0;
    case WM_CLOSE:
        if (!g_quitting) {   // la croix cache la fenêtre : le logiciel (et les raccourcis) continuent en arrière-plan
            ShowWindow(h, SW_HIDE);
            TrimMemory();
            if (!g_balloonShown) { g_balloonShown = true; TrayBalloon(h); }
            return 0;
        }
        break;
    default:
        if (g_msgTaskbar && m == g_msgTaskbar) { TrayAdd(h); return 0; }   // l'explorateur a redémarré (ou n'était pas prêt à l'ouverture de session)
        break;
    case WM_TRAYICON:
        if (LOWORD(l) == WM_LBUTTONUP || LOWORD(l) == WM_LBUTTONDBLCLK) ShowMain(h);
        else if (LOWORD(l) == WM_RBUTTONUP) TrayMenu(h);
        else if (LOWORD(l) == NIN_BALLOONUSERCLICK && g_balloonIsUpdate && g_updTag[0]) OpenUpdatePage();   // clic sur la bulle « nouvelle version »
        return 0;
    case WM_SHOWME:
        ShowMain(h);
        return 0;
    case WM_HOTKEY:
        if (w >= 1 && w <= HK_COUNT) HotkeyAction((int)w - 1);
        return 0;
    case WM_MEASUREITEM:
        if (((MEASUREITEMSTRUCT*)l)->CtlType == ODT_MENU) { OwnerMenuMeasure(h, (MEASUREITEMSTRUCT*)l); return TRUE; }
        break;
    case WM_DRAWITEM:
        if (((DRAWITEMSTRUCT*)l)->CtlType == ODT_MENU) { OwnerMenuDraw((DRAWITEMSTRUCT*)l); return TRUE; }
        break;
    case WM_ERASEBKGND:
        return 1;
    case WM_SIZE:
        if (w == SIZE_MINIMIZED) TrimMemory();
        ComputeScale(h);
        UpdateEqTimer();     // fenêtre réduite / restaurée
        UpdateMixTimer();
        Redraw();
        return 0;
    case WM_SHOWWINDOW:
        PostMessageW(h, WM_APP + 7, 0, 0);   // la visibilité n'est à jour qu'après ce message
        break;
    case WM_APP + 7:
        UpdateEqTimer();
        UpdateMixTimer();
        return 0;
    case WM_GETMINMAXINFO: {
        MINMAXINFO* mmi = (MINMAXINFO*)l;
        RECT r = { 0, 0, (LONG)(CurClientW() * g_base), (LONG)(CurClientH() * g_base) };   // jamais plus petit que le contenu...
        AdjustWindowRect(&r, WS_OVERLAPPEDWINDOW, FALSE);
        RECT wa;
        WorkAreaOf(h, &wa);
        mmi->ptMinTrackSize.x = std::min((int)(r.right - r.left), (int)(wa.right - wa.left));   // sauf si l'écran est trop étroit
        mmi->ptMinTrackSize.y = std::min((int)(r.bottom - r.top), (int)(wa.bottom - wa.top));   // ...sauf si l'écran est trop bas
        return 0;
    }
    case WM_KEYDOWN:
        if (w == VK_ESCAPE && (g_micOpen || g_ordOpen)) { g_micOpen = false; g_ordOpen = false; g_ordFrom = -1; Redraw(); return 0; }   // Échap : referme le panneau « Micro » / « Mixeur »
        if (w == VK_ESCAPE && g_detail >= 0) { CloseDetail(); return 0; }   // Échap : retour à la vue d'ensemble
        break;
    case WM_PAINT:
        OnPaint(h);
        return 0;
    case WM_MOUSEMOVE: {
        if (g_dragBand >= 0 && (w & MK_LBUTTON)) SetBand(g_dragBand, YToBandGain((short)HIWORD(l)));
        if (g_dragStr && (w & MK_LBUTTON)) SetStrengthFromX((short)LOWORD(l));
        if (g_ordFrom >= 0 && (w & MK_LBUTTON)) {   // glisser-déposer dans le panneau d'ordre
            int lx, ly; ToLogical((short)LOWORD(l), (short)HIWORD(l), &lx, &ly);
            g_ordY = (float)ly; g_ordTo = OrdRowAt((float)ly);
            Redraw();
            return 0;
        }
        if (g_dragSl >= 0 && (w & MK_LBUTTON)) SetSliderFromPx(g_dragSl, (short)LOWORD(l));
        if (g_dragSb >= 0 && (w & MK_LBUTTON)) SbVolFromPx(g_dragSb, (short)LOWORD(l));
        if (g_dragMix >= 0 && (w & MK_LBUTTON)) { MixVolFromPy(g_dragMix, (short)HIWORD(l)); Redraw(); }
        int hot = HitTest((short)LOWORD(l), (short)HIWORD(l));
        if (hot != g_hot) {
            g_hot = hot;
            TRACKMOUSEEVENT te = { sizeof(te), TME_LEAVE, h, 0 };
            TrackMouseEvent(&te);
            Redraw();
        }
        return 0;
    }
    case WM_MOUSELEAVE:
        g_hot = 0; Redraw();
        return 0;
    case WM_SETCURSOR:
        if (LOWORD(l) == HTCLIENT) {
            bool hand = g_hot && (g_hot >= B_ROW || IsEnabled(g_hot));
            SetCursor(LoadCursorW(nullptr, hand ? IDC_HAND : IDC_ARROW));
            return TRUE;
        }
        break;
    case WM_LBUTTONDOWN:
    case WM_LBUTTONDBLCLK: {
        int id = HitTest((short)LOWORD(l), (short)HIWORD(l));
        if (id == B_ORDOUT) { g_ordOpen = false; g_ordFrom = -1; g_down = 0; g_hot = HitTest((short)LOWORD(l), (short)HIWORD(l)); Redraw(); return 0; }   // clic hors du panneau d'ordre : il se referme
        if (id == B_ORDCARD) {   // début du glisser-déposer d'une petite carte
            int lx, ly; ToLogical((short)LOWORD(l), (short)HIWORD(l), &lx, &ly);
            g_ordFrom = g_ordTo = OrdRowAt((float)ly); g_ordY = (float)ly;
            g_down = id; SetCapture(h); Redraw();
            return 0;
        }
        if (id == B_MICOUT) { g_micOpen = false; g_down = 0; g_hot = HitTest((short)LOWORD(l), (short)HIWORD(l)); Redraw(); return 0; }   // clic hors du panneau « Micro » : il se referme
        if (id == B_MIXOUT) { MixOpenClose(false); g_down = 0; g_hot = HitTest((short)LOWORD(l), (short)HIWORD(l)); Redraw(); return 0; }   // clic hors du panneau « Mixeur » : il se referme
        g_down = id;
        SetCapture(h);
        if (id >= B_MIX) {   // mixeur : curseur de volume d'une application (clic = place la valeur, double-clic = 100 %)
            const int mi = (id - B_MIX) >> 2;
            if (((id - B_MIX) & 3) == 1) {
                if (m == WM_LBUTTONDBLCLK) { g_dragMix = -1; MixSetVolume(mi, 1.0f); }
                else { g_dragMix = mi; MixVolFromPy(mi, (short)HIWORD(l)); }
            }
            Redraw();
            return 0;
        }
        if (id >= B_SB) {   // soundboard : curseur de volume d'un son (clic = place la valeur, double-clic = 100 %)
            const int sbs = (id - B_SB) / 8;
            if ((id - B_SB) % 8 == 1 && sbs < SB_MAX_SOUNDS) {
                if (m == WM_LBUTTONDBLCLK) { g_dragSb = -1; SbSetVolume(sbs, 100); SbSaveSlot(sbs); }
                else { g_dragSb = sbs; SbVolFromPx(sbs, (short)LOWORD(l)); }
            }
            Redraw();
            return 0;
        }
        if (id >= B_SLIDER) {   // curseur d'un paramètre : un clic place la valeur, double-clic = valeur par défaut
            const int pi = id - B_SLIDER;
            if (m == WM_LBUTTONDBLCLK) {
                g_dragSl = -1;
                int n = 0; const ParDesc* d = DetailPars(g_detail, &n);
                if (d && pi < n) SetParamValue(g_detail, pi, d[pi].def);
            } else { g_dragSl = pi; SetSliderFromPx(pi, (short)LOWORD(l)); }
        } else if (id >= B_BAND) {   // curseur de l'égaliseur : un clic place le gain, double-clic = 0 dB
            g_eqAnimOn = false;
            if (m == WM_LBUTTONDBLCLK) { g_dragBand = -1; SetBand(id - B_BAND, 0.0f); }
            else { g_dragBand = id - B_BAND; SetBand(g_dragBand, YToBandGain((short)HIWORD(l))); }
        } else if (id == B_EQSTR) { g_dragStr = true; SetStrengthFromX((short)LOWORD(l));
        } else if (id >= B_ROW) { g_sel = id - B_ROW; if (m == WM_LBUTTONDBLCLK) { ReleaseCapture(); g_down = 0; OpenPlugin(g_manual[g_sel]); } }
        Redraw();
        return 0;
    }
    case WM_LBUTTONUP: {
        if (g_ordFrom >= 0) {   // dépôt : applique le nouvel ordre à la chaîne
            const int from = g_ordFrom, to = g_ordTo;
            g_ordFrom = g_ordTo = -1; g_down = 0;
            if (GetCapture() == h) ReleaseCapture();
            if (from != to && to >= 0) { MoveSlot(from, to); RefreshList(); SetStatus(L"Ordre des plugins mis à jour."); }
            Redraw();
            return 0;
        }
        int id = HitTest((short)LOWORD(l), (short)HIWORD(l));
        int was = g_down;
        g_down = 0;
        g_dragBand = -1; g_dragSl = -1; g_dragMix = -1;
        if (g_dragSb >= 0) { SbSaveSlot(g_dragSb); g_dragSb = -1; }
        if (g_dragStr) { g_dragStr = false; SaveEqPrefs(); }
        if (GetCapture() == h) ReleaseCapture();
        Redraw();
        if (id && id == was && (id >= B_ROW || IsEnabled(id))) Activate(id);
        return 0;
    }
    case WM_RBUTTONUP: {   // clic droit sur une carte de plugin : active / désactive le plugin
        int id = HitTest((short)LOWORD(l), (short)HIWORD(l));
        if (g_detail == 4 && g_pitSlot >= 0 && g_sh) {   // Pitch : clic droit sur « Voix grave » / « Voix aiguë » = ce réglage est celui qui sera appliqué (sans activer le plugin)
            int lx, ly; ToLogical((short)LOWORD(l), (short)HIWORD(l), &lx, &ly);
            for (int i = 0; i < 2; ++i)
                if (PtIn(kRcPar[i], lx, ly)) { g_sh->slots[g_pitSlot].params[2] = (float)i; Redraw(); break; }
            return 0;
        }
        if (g_detail < 0 && !g_micOpen)
            for (int k = 0; k < 11; ++k)
                if (id == kCardId[k]) { ToggleSlot(*BuiltinSlotVar(k)); Redraw(); break; }
        return 0;
    }
    case WM_MOUSEWHEEL: {
        POINT pt = { (short)LOWORD(l), (short)HIWORD(l) };
        ScreenToClient(h, &pt);
        int lx, ly; ToLogical(pt.x, pt.y, &lx, &ly);
        int wid = HitTest(pt.x, pt.y);
        if (g_mixOpen && g_detail < 0 && (wid >= B_MIX || wid == B_MIXPANEL || wid == B_MIXDEV)) {   // panneau « Mixeur »
            MixWheel(wid, GET_WHEEL_DELTA_WPARAM(w));
        } else if (wid >= B_SB) {   // molette sur le volume d'un son : pas de 5 %
            const int sbs = (wid - B_SB) / 8;
            if ((wid - B_SB) % 8 == 1 && sbs < SB_MAX_SOUNDS && g_sb) {
                SbSetVolume(sbs, (int)g_sb->slot[sbs].volume + (GET_WHEEL_DELTA_WPARAM(w) > 0 ? 5 : -5));
                SbSaveSlot(sbs);
                Redraw();
            }
        } else if (wid >= B_SLIDER) {   // molette sur un curseur de paramètre : un pas
            StepSlider(wid - B_SLIDER, GET_WHEEL_DELTA_WPARAM(w) > 0 ? 1 : -1);
        } else if (wid >= B_BAND) {   // molette sur un curseur de l'égaliseur : réglage fin (0,5 dB)
            g_eqAnimOn = false;
            SetBand(wid - B_BAND, BandGain(wid - B_BAND) + (GET_WHEEL_DELTA_WPARAM(w) > 0 ? 0.5f : -0.5f));
        } else if (wid == B_EQSTR) {   // molette sur la force de l'Auto-EQ : pas de 10 %
            g_auto = std::max(0, std::min(100, g_auto + (GET_WHEEL_DELTA_WPARAM(w) > 0 ? 10 : -10)));
            SaveEqPrefs();
            Redraw();
        } else if (PtIn(kRcList, lx, ly)) {
            int maxScroll = std::max(0, (int)g_manual.size() - g_rowsVis);
            g_scroll = std::min(maxScroll, std::max(0, g_scroll - (GET_WHEEL_DELTA_WPARAM(w) > 0 ? 1 : -1)));
            Redraw();
        }
        return 0;
    }
    case WM_DESTROY:
        KillTimer(h, 1); KillTimer(h, 5); KillTimer(h, 6);
        MixStop();
        g_timerOn = false;
        if (g_sp) g_sp->appTick = 0;
        KeepAliveStop();
        SaveVoice();
        for (int k = 0; k < HK_COUNT; ++k) UnregisterHotKey(h, k + 1);
        g_uiaStop = true;
        SbShutdown();
        TrayRemove(h);
        if (g_sp) { UnmapViewOfFile(g_sp); g_sp = nullptr; }
        if (g_spMap) CloseHandle(g_spMap);
        if (g_spFile != INVALID_HANDLE_VALUE) CloseHandle(g_spFile);
        for (auto& lp : g_loaded) if (lp.mod) FreeLibrary(lp.mod);
        if (g_sh) UnmapViewOfFile(g_sh);
        if (g_hMap) CloseHandle(g_hMap);
        if (g_hFile != INVALID_HANDLE_VALUE) CloseHandle(g_hFile);
        PostQuitMessage(0);
        return 0;
    }
    return DefWindowProcW(h, m, w, l);
}

int WINAPI wWinMain(HINSTANCE hInst, HINSTANCE, PWSTR cmdLine, int nShow)
{
    SetProcessDPIAware();
    CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED);
    GdiplusStartupInput gsi;
    GdiplusStartup(&g_gdipToken, &gsi, nullptr);

    // Une seule instance : sinon le 2e programme ne pourrait pas enregistrer les raccourcis. On réaffiche la fenêtre existante.
    HANDLE mtx = CreateMutexW(nullptr, TRUE, L"Local\\SpectrAPO_SingleInstance");
    if (mtx && GetLastError() == ERROR_ALREADY_EXISTS) {
        HWND other = FindWindowW(L"SpectrAPOMain", nullptr);
        if (other) PostMessageW(other, WM_SHOWME, 0, 0);
        GdiplusShutdown(g_gdipToken);
        CoUninitialize();
        return 0;
    }
    g_icon = MakeAppIcon();

    HDC sdc = GetDC(nullptr);
    int dpi = sdc ? GetDeviceCaps(sdc, LOGPIXELSX) : 96;
    if (sdc) ReleaseDC(nullptr, sdc);
    g_base = dpi / 96.0f;
    if (g_base < 1.0f) g_base = 1.0f;
    g_s = g_base;

    GetModuleFileNameW(nullptr, g_exeDir, MAX_PATH);
    PathRemoveFileSpecW(g_exeDir);
    g_msgTaskbar = RegisterWindowMessageW(L"TaskbarCreated");
    if (cmdLine && wcsstr(cmdLine, L"--tray")) { nShow = SW_HIDE; g_trayLaunch = true; }   // lancé par Windows au démarrage : reste dans la zone de notification

    WNDCLASSEXW wc = { sizeof(wc) };
    wc.style = CS_DBLCLKS;
    wc.lpfnWndProc = WndProc;
    wc.hInstance = hInst;
    wc.hCursor = LoadCursorW(nullptr, IDC_ARROW);
    wc.hbrBackground = nullptr;
    wc.hIcon = g_icon;
    wc.hIconSm = g_icon;
    wc.lpszClassName = L"SpectrAPOMain";
    RegisterClassExW(&wc);

    DWORD style = WS_OVERLAPPEDWINDOW;   // redimensionnable + agrandir
    RECT r = { 0, 0, (LONG)(CurClientW() * g_base), (LONG)(CurClientH() * g_base) };
    AdjustWindowRect(&r, style, FALSE);
    HWND hwnd = CreateWindowExW(0, L"SpectrAPOMain", L"SpectrAPO", style,
                                CW_USEDEFAULT, CW_USEDEFAULT, r.right - r.left, r.bottom - r.top,
                                nullptr, nullptr, hInst, nullptr);
    if (!hwnd) return 1;
    {   // le contenu est plus haut qu'un écran 1080p : on adapte la fenêtre à la zone de travail (le contenu est mis à l'échelle)
        RECT wa, wr;
        WorkAreaOf(hwnd, &wa);
        GetWindowRect(hwnd, &wr);
        int ww = wr.right - wr.left, wh = wr.bottom - wr.top;
        const int maxW = wa.right - wa.left, maxH = wa.bottom - wa.top;
        if (ww > maxW || wh > maxH) {
            const float k = std::min((float)maxW / (float)ww, (float)maxH / (float)wh);
            ww = (int)(ww * k); wh = (int)(wh * k);
        }
        int wx = std::max((int)wa.left, std::min((int)wr.left, (int)wa.right - ww));
        int wy = std::max((int)wa.top,  std::min((int)wr.top,  (int)wa.bottom - wh));
        SetWindowPos(hwnd, nullptr, wx, wy, ww, wh, SWP_NOZORDER | SWP_NOACTIVATE);
    }
    ShowWindow(hwnd, nShow);
    UpdateWindow(hwnd);

    MSG msg;
    while (GetMessageW(&msg, nullptr, 0, 0) > 0) {
        TranslateMessage(&msg);
        DispatchMessageW(&msg);
    }
    FreeFontCache();
    GdiplusShutdown(g_gdipToken);
    CoUninitialize();
    return (int)msg.wParam;
}
