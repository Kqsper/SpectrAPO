// SpectrAPOPlugin.h - interface (C pur) que doit exporter une .dll plugin.
//
// Obligatoires : SpectrAPO_GetInfo, SpectrAPO_Create, SpectrAPO_Destroy, SpectrAPO_Process
// Optionnel    : SpectrAPO_OpenEditor (fenêtre avec les curseurs, appelée dans l'application)
//
// SpectrAPO_Process tourne dans audiodg.exe (temps réel : pas d'allocation, pas de verrou, pas d'E/S).
// SpectrAPO_OpenEditor tourne dans l'application ; elle écrit les paramètres via host->setParam.
#pragma once
#include <windows.h>
#include <stdint.h>

#define SPECTRAPO_API_VERSION 1
#define SPECTRAPO_PLUGIN_MAX_PARAMS 32

#ifdef __cplusplus
extern "C" {
#endif

typedef struct SpectrAPOInfo {
    uint32_t apiVersion;
    wchar_t  name[64];
    uint32_t numParams;
    float    defaults[SPECTRAPO_PLUGIN_MAX_PARAMS];
} SpectrAPOInfo;

typedef struct SpectrAPOHost {
    void*  ctx;
    void  (*setParam)(void* ctx, uint32_t index, float value);
    float (*getParam)(void* ctx, uint32_t index);
} SpectrAPOHost;

typedef void  (*SpectrAPO_GetInfo_t)(SpectrAPOInfo* info);
typedef void* (*SpectrAPO_Create_t)(float sampleRate, uint32_t channels);
typedef void  (*SpectrAPO_Destroy_t)(void* instance);
// interleaved = échantillons float32 entrelacés ; params = paramètres courants du slot
typedef void  (*SpectrAPO_Process_t)(void* instance, float* interleaved, uint32_t frames, const float* params);
typedef void  (*SpectrAPO_OpenEditor_t)(HWND parent, const SpectrAPOHost* host);

#ifdef __cplusplus
}
#endif
