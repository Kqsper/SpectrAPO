// MicLevelShared.h - niveau du micro APRÈS le traitement SpectrAPO, écrit par l'APO (audiodg.exe), lu par le mixeur de l'application.
// Fichier C:\ProgramData\SpectrAPO\level.bin mappé en mémoire (même principe que le spectre de l'égaliseur).
#pragma once
#include "SpectrAPO.h"

#define MICLEVEL_MAGIC 0x4C564C4D   // "MLVL"

struct MicLevel {
    volatile LONG  magic;
    volatile LONG  tick;    // GetTickCount() de la dernière écriture par l'APO (0 = jamais) : l'APO est vivant et traite ce micro
    volatile float peak;    // crête (0..1) depuis la dernière lecture : l'APO garde le maximum, l'application remet à 0 après chaque lecture
};

static inline void MicLevelPath(wchar_t* out, size_t cch)
{
    wchar_t dir[MAX_PATH];
    SpectrAPODataDir(dir, MAX_PATH);
    StringCchPrintfW(out, cch, L"%s\\level.bin", dir);
}

// Ouvre (et crée si besoin) le fichier ; les deux côtés (APO et application) appellent la même fonction.
static inline MicLevel* MicLevelOpen(HANDLE* hf, HANDLE* hm)
{
    wchar_t path[MAX_PATH];
    MicLevelPath(path, MAX_PATH);
    HANDLE f = CreateFileW(path, GENERIC_READ | GENERIC_WRITE, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE,
                           nullptr, OPEN_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (f == INVALID_HANDLE_VALUE) return nullptr;
    LARGE_INTEGER sz = {};
    GetFileSizeEx(f, &sz);
    if (sz.QuadPart < (LONGLONG)sizeof(MicLevel)) {
        LARGE_INTEGER n; n.QuadPart = sizeof(MicLevel);
        SetFilePointerEx(f, n, nullptr, FILE_BEGIN);
        SetEndOfFile(f);
    }
    HANDLE m = CreateFileMappingW(f, nullptr, PAGE_READWRITE, 0, sizeof(MicLevel), nullptr);
    if (!m) { CloseHandle(f); return nullptr; }
    MicLevel* p = (MicLevel*)MapViewOfFile(m, FILE_MAP_READ | FILE_MAP_WRITE, 0, 0, sizeof(MicLevel));
    if (!p) { CloseHandle(m); CloseHandle(f); return nullptr; }
    if (p->magic != MICLEVEL_MAGIC) {
        p->tick = 0; p->peak = 0.0f;
        p->magic = MICLEVEL_MAGIC;
    }
    *hf = f; *hm = m;
    return p;
}
