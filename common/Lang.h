// Lang.h - langue de l'interface (English / Français / Español / Deutsch), utilisée par l'application (les plugins n'ont plus d'interface).
//
// * Langue par défaut : celle de Windows (langue d'affichage). Si elle n'est pas gérée -> anglais.
// * Le choix fait avec le bouton de langue (en haut à droite de SpectrAPO.exe) est mémorisé dans
//   HKLM\SOFTWARE\SpectrAPO, valeur « Language » (DWORD : 0 = EN, 1 = FR, 2 = ES, 3 = DE).
// * Les textes du code source sont écrits en français : le texte français sert de CLÉ de traduction.
//   Chaque fichier a son tableau de lignes { fr, en, es, de } ; un texte absent du tableau reste en français.
// * Les messages du journal spectrapo.log ne sont pas traduits (ils restent en français : c'est le fichier à envoyer pour le support).
#pragma once
#include <windows.h>
#include <string.h>

#pragma comment(lib, "advapi32.lib")

enum SpectrLangId { SPL_EN = 0, SPL_FR = 1, SPL_ES = 2, SPL_DE = 3, SPL_COUNT = 4 };

struct SpectrTrRow { const wchar_t* fr; const wchar_t* en; const wchar_t* es; const wchar_t* de; };

// Nom de chaque langue, dans sa propre langue (menu du bouton de langue). Ordre = SpectrLangId.
static const wchar_t* const kSpectrLangNames[SPL_COUNT] = { L"English", L"Fran\u00e7ais", L"Espa\u00f1ol", L"Deutsch" };

static inline int& SpectrLangVar() { static int v = -1; return v; }   // -1 = pas encore lu

// Langue d'affichage de Windows -> langue de SpectrAPO (anglais si non gérée)
static inline int SpectrLangFromWindows()
{
    switch (PRIMARYLANGID(GetUserDefaultUILanguage())) {
    case LANG_FRENCH:  return SPL_FR;
    case LANG_SPANISH: return SPL_ES;
    case LANG_GERMAN:  return SPL_DE;
    default:           return SPL_EN;
    }
}

// Choix mémorisé (registre) ou, à défaut, langue de Windows
static inline int SpectrLangLoad()
{
    DWORD v = 0, cb = sizeof(v);
    if (RegGetValueW(HKEY_LOCAL_MACHINE, L"SOFTWARE\\SpectrAPO", L"Language", RRF_RT_REG_DWORD, nullptr, &v, &cb) == ERROR_SUCCESS && v < (DWORD)SPL_COUNT)
        return (int)v;
    return SpectrLangFromWindows();
}

static inline int SpectrLangGet()
{
    int& v = SpectrLangVar();
    if (v < 0 || v >= SPL_COUNT) v = SpectrLangLoad();
    return v;
}

// Change la langue et la mémorise (application seulement)
static inline void SpectrLangSet(int lang)
{
    if (lang < 0 || lang >= SPL_COUNT) return;
    SpectrLangVar() = lang;
    HKEY k;
    if (RegCreateKeyExW(HKEY_LOCAL_MACHINE, L"SOFTWARE\\SpectrAPO", 0, nullptr, 0, KEY_ALL_ACCESS, nullptr, &k, nullptr) == ERROR_SUCCESS) {
        DWORD v = (DWORD)lang;
        RegSetValueExW(k, L"Language", 0, REG_DWORD, (const BYTE*)&v, sizeof(v));
        RegCloseKey(k);
    }
}

// Traduit 'fr' (texte français = clé) avec le tableau 'rows' ; renvoie 'fr' si la langue est le français ou si le texte n'est pas dans le tableau.
static inline const wchar_t* SpectrTr(const SpectrTrRow* rows, size_t n, const wchar_t* fr)
{
    if (!fr) return L"";
    const int l = SpectrLangGet();
    if (l == SPL_FR) return fr;
    for (size_t i = 0; i < n; ++i) {
        if (rows[i].fr == fr || wcscmp(rows[i].fr, fr) == 0) {
            const wchar_t* t = (l == SPL_EN) ? rows[i].en : (l == SPL_ES) ? rows[i].es : rows[i].de;
            return (t && *t) ? t : fr;
        }
    }
    return fr;
}
