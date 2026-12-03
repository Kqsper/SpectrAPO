// noisegate.dll - plugin SpectrAPO : Noise Gate (coupe les bruits de fond quand tu ne parles pas : clavier, souffle, ventilateur...).
//
// Paramètres :
//   0 Seuil           : niveau (dBFS) au-dessus duquel le gate s'ouvre (-80..-10 dB)
//   1 Attaque         : durée d'ouverture du gate (0,5..50 ms)
//   2 Maintien        : temps pendant lequel le gate reste ouvert après que le son est retombé (0..500 ms)
//   3 Relâchement     : durée de fermeture du gate (10..1000 ms)
//   4 Réduction       : de combien de dB le son est baissé quand le gate est fermé (0..80 dB)
//
// Détection crête, canaux liés, hystérésis de 4 dB, anticipation de 3 ms (voir common/GateDsp.h).
// SpectrAPO_Process tourne dans audiodg.exe (temps réel) : aucune allocation, aucun verrou, aucune E/S.
// Pas de fenêtre de réglage dans le .dll : les curseurs sont dans l'application (SpectrAPO.exe).
#include "../../common/SpectrAPOPlugin.h"
#include "../../common/GateDsp.h"
#include <math.h>
#include <new>
#include <string.h>
#include <strsafe.h>

#define SPECTRAPO_EXPORT extern "C" __declspec(dllexport)

enum { P_THR = 0, P_ATT, P_HOLD, P_REL, P_RED, P_COUNT };
static const float kDefault[P_COUNT] = { NG_DEF_THR, NG_DEF_ATT, NG_DEF_HOLD, NG_DEF_REL, NG_DEF_RED };

namespace {

struct GateState {
    GateDsp dsp;
};

} // namespace

SPECTRAPO_EXPORT void SpectrAPO_GetInfo(SpectrAPOInfo* info)
{
    ZeroMemory(info, sizeof(*info));
    info->apiVersion = SPECTRAPO_API_VERSION;
    StringCchCopyW(info->name, 64, L"Noise Gate");
    info->numParams = P_COUNT;
    for (int i = 0; i < P_COUNT; ++i) info->defaults[i] = kDefault[i];
}

SPECTRAPO_EXPORT void* SpectrAPO_Create(float sampleRate, uint32_t channels)
{
    GateState* s = new (std::nothrow) GateState();
    if (!s) return nullptr;
    if (!NgInit(&s->dsp, sampleRate, channels)) { delete s; return nullptr; }
    return s;
}

SPECTRAPO_EXPORT void SpectrAPO_Destroy(void* inst)
{
    GateState* s = static_cast<GateState*>(inst);
    if (!s) return;
    NgFree(&s->dsp);
    delete s;
}

SPECTRAPO_EXPORT void SpectrAPO_Process(void* inst, float* buf, uint32_t frames, const float* params)
{
    GateState* s = static_cast<GateState*>(inst);
    if (!s || !buf || !params) return;
    NgProcess(&s->dsp, buf, frames, params[P_THR], params[P_ATT], params[P_HOLD], params[P_REL], params[P_RED]);
}
