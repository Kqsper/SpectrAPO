// SpectrAPO.h - définitions partagées entre l'APO (audiodg.exe), l'application et les plugins.
#pragma once
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#ifndef _WIN64
#error "SpectrAPO doit etre compile en x64 (cmake -A x64) : audiodg.exe est un processus 64 bits."
#endif
#include <windows.h>
#include <strsafe.h>
#include <stdarg.h>
#include <stdint.h>

// CLSID de l'APO : {6A8C7B52-3E41-4F0D-9C25-1D7B8E4A5F90}
static const GUID CLSID_SpectrAPO_APO = { 0x6a8c7b52, 0x3e41, 0x4f0d, { 0x9c, 0x25, 0x1d, 0x7b, 0x8e, 0x4a, 0x5f, 0x90 } };
#define SPECTRAPO_CLSID_STRING L"{6A8C7B52-3E41-4F0D-9C25-1D7B8E4A5F90}"

#define SPECTRAPO_MAX_SLOTS   24   // 11 plugins intégrés + 13 plugins ajoutés à la main (slots ajoutés à la fin : les réglages existants restent valides)
#define SPECTRAPO_MAX_PARAMS  256   // un VST peut avoir beaucoup de paramètres
#define SPECTRAPO_SHARED_MAGIC 0x3258464D   // signature de shared.bin (structure modifiée : l'ancien fichier est réinitialisé)
#define SPECTRAPO_SLOT_NATIVE 0            // plugin .dll SpectrAPO
#define SPECTRAPO_SLOT_VST2   1            // plugin VST2

// Bloc de mémoire partagée (fichier C:\ProgramData\SpectrAPO\shared.bin mappé en mémoire).
// L'application écrit, l'APO (dans audiodg.exe) lit => le curseur agit en temps réel.
struct SpectrAPOSlot {
    wchar_t path[MAX_PATH];             // chemin de la .dll plugin
    wchar_t name[64];                   // nom affiché
    volatile LONG enabled;              // 1 = actif
    LONG type;                          // SPECTRAPO_SLOT_NATIVE / SPECTRAPO_SLOT_VST2
    float params[SPECTRAPO_MAX_PARAMS];     // paramètres (natif : ex. gain en dB ; VST : valeurs 0..1 indexées comme le plugin)
};
struct SpectrAPOShared {
    LONG magic;
    volatile LONG chainGeneration;      // incrémenté à chaque changement de chaîne
    volatile LONG slotCount;
    volatile LONG bypass;               // 1 = son d'origine, sans traitement
    SpectrAPOSlot slots[SPECTRAPO_MAX_SLOTS];
};

static inline void SpectrAPODataDir(wchar_t* out, size_t cch)
{
    wchar_t base[MAX_PATH];
    DWORD n = GetEnvironmentVariableW(L"ProgramData", base, MAX_PATH);
    if (n == 0 || n >= MAX_PATH) StringCchCopyW(base, MAX_PATH, L"C:\\ProgramData");
    StringCchPrintfW(out, cch, L"%s\\SpectrAPO", base);
}

// Journal : C:\ProgramData\SpectrAPO\spectrapo.log (jamais appelé depuis le thread audio temps réel)
static inline void SpectrAPOLog(const wchar_t* tag, const wchar_t* fmt, ...)
{
    wchar_t dir[MAX_PATH], path[MAX_PATH], msg[600], line[760];
    SpectrAPODataDir(dir, MAX_PATH);
    StringCchPrintfW(path, MAX_PATH, L"%s\\spectrapo.log", dir);
    va_list ap; va_start(ap, fmt);
    StringCchVPrintfW(msg, 600, fmt, ap);
    va_end(ap);
    SYSTEMTIME st; GetLocalTime(&st);
    StringCchPrintfW(line, 760, L"%04d-%02d-%02d %02d:%02d:%02d [%s] %s\r\n",
                     st.wYear, st.wMonth, st.wDay, st.wHour, st.wMinute, st.wSecond, tag, msg);
    char utf8[2400];
    int n = WideCharToMultiByte(CP_UTF8, 0, line, -1, utf8, sizeof(utf8), nullptr, nullptr);
    if (n <= 1) return;

    // Rotation : au-delà de 1 Mo, spectrapo.log devient spectrapo.old.log (l'ancien .old est écrasé).
    WIN32_FILE_ATTRIBUTE_DATA fad;
    if (GetFileAttributesExW(path, GetFileExInfoStandard, &fad) && fad.nFileSizeHigh == 0 && fad.nFileSizeLow >= (1u << 20)) {
        wchar_t old[MAX_PATH];
        StringCchPrintfW(old, MAX_PATH, L"%s\\spectrapo.old.log", dir);
        MoveFileExW(path, old, MOVEFILE_REPLACE_EXISTING);   // peut échouer si un autre processus l'écrit : on réessaiera
    }

    HANDLE h = CreateFileW(path, FILE_APPEND_DATA, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, nullptr,
                           OPEN_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (h == INVALID_HANDLE_VALUE) return;
    LARGE_INTEGER sz;
    if (GetFileSizeEx(h, &sz) && sz.QuadPart < (4 << 20)) {   // garde-fou si la rotation a échoué
        DWORD w; WriteFile(h, utf8, (DWORD)(n - 1), &w, nullptr);
    }
    CloseHandle(h);
}
