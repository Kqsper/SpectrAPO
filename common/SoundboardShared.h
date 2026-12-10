// SoundboardShared.h - bloc de mémoire partagée de la soundboard (fichier C:\ProgramData\SpectrAPO\sounds.bin mappé en mémoire).
// L'application écrit (sons décodés, volumes, déclenchements), l'APO (dans audiodg.exe) lit et mélange les sons dans le micro,
// et l'application les joue aussi sur la sortie audio par défaut (même mémoire, même déclenchement).
#pragma once
#include <stdint.h>
#include <windows.h>
#include <strsafe.h>

#define SB_MAX_SOUNDS   15                    // 15 sons importés au maximum
#define SB_RATE         48000                 // les sons sont stockés en mono, 48 kHz, entiers 16 bits
#define SB_MAX_SECONDS  120                   // durée maximale d'un son (taille du tampon réservé à chaque case)
#define SB_MAX_FRAMES   (SB_RATE * SB_MAX_SECONDS)
#define SB_MAGIC        0x34425350            // 'PSB4' (la disposition de sounds.bin a changé : l'ancien fichier est réinitialisé)

struct SbSlot {
    volatile LONG serial;      // incrémenté à chaque déclenchement : l'APO et l'application repartent alors du début du son
    volatile LONG frames;      // longueur du son (0 = case vide)
    volatile LONG volume;      // 0..100 (%), propre à chaque son
    volatile LONG vib;         // 1 = vibrato actif sur ce son
    volatile LONG pit;         // 1 = pitch actif sur ce son
    volatile LONG stop;        // incrémenté à chaque arrêt demandé : l'APO et l'application coupent alors le son
};

struct SbShared {
    LONG   magic;
    volatile LONG vibSpeed100; // vitesse du vibrato (Hz x 100), recopiée du plugin Vibrato par l'application
    volatile LONG vibDepth;    // puissance du vibrato (0..100 %)
    volatile LONG pitSemi100;  // demi-tons du plugin Pitch (x 100), recopiés par l'application
    SbSlot slot[SB_MAX_SOUNDS];
    int16_t pcm[SB_MAX_SOUNDS][SB_MAX_FRAMES];
};

static inline void SbSharedPath(wchar_t* out, size_t cch, const wchar_t* dataDir)
{
    StringCchPrintfW(out, cch, L"%s\\sounds.bin", dataDir);
}
