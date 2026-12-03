// compressor.dll - plugin SpectrAPO : Compresseur (rend la voix plus régulière : baisse ce qui dépasse le seuil).
//
// Paramètres :
//   0 Seuil           : niveau (dBFS) au-dessus duquel on réduit (-60..0 dB)
//   1 Ratio           : taux de compression (1:1 = rien, 20:1 = presque un limiteur)
//   2 Attaque         : vitesse de la réduction quand le son dépasse le seuil (1..100 ms)
//   3 Relâchement     : vitesse avec laquelle le son retrouve son niveau (20..1000 ms)
//   4 Gain de sortie  : gain ajouté après la compression pour récupérer le volume perdu (0..24 dB)
//
// Détection crête, canaux liés, coude doux de 6 dB (voir common/CompDsp.h).
// SpectrAPO_Process tourne dans audiodg.exe (temps réel) : aucune allocation, aucun verrou, aucune E/S.
// Pas de fenêtre de réglage dans le .dll : les curseurs sont dans l'application (SpectrAPO.exe).
#include "../../common/SpectrAPOPlugin.h"
#include "../../common/CompDsp.h"
#include <math.h>
#include <new>
#include <string.h>
#include <strsafe.h>

#define SPECTRAPO_EXPORT extern "C" __declspec(dllexport)

enum { P_THR = 0, P_RATIO, P_ATT, P_REL, P_MAKEUP, P_COUNT };
static const float kDefault[P_COUNT] = { COMP_DEF_THR, COMP_DEF_RATIO, COMP_DEF_ATT, COMP_DEF_REL, COMP_DEF_MK };

namespace {

struct CompState {
    uint32_t channels;
    CompDsp  dsp;
};

} // namespace

SPECTRAPO_EXPORT void SpectrAPO_GetInfo(SpectrAPOInfo* info)
{
    ZeroMemory(info, sizeof(*info));
    info->apiVersion = SPECTRAPO_API_VERSION;
    StringCchCopyW(info->name, 64, L"Compresseur");
    info->numParams = P_COUNT;
    for (int i = 0; i < P_COUNT; ++i) info->defaults[i] = kDefault[i];
}

SPECTRAPO_EXPORT void* SpectrAPO_Create(float sampleRate, uint32_t channels)
{
    CompState* s = new (std::nothrow) CompState();
    if (!s) return nullptr;
    s->channels = channels ? channels : 1;
    CompInit(&s->dsp, sampleRate);
    return s;
}

SPECTRAPO_EXPORT void SpectrAPO_Destroy(void* inst)
{
    delete static_cast<CompState*>(inst);
}

SPECTRAPO_EXPORT void SpectrAPO_Process(void* inst, float* buf, uint32_t frames, const float* params)
{
    CompState* s = static_cast<CompState*>(inst);
    if (!s || !buf || !params) return;
    CompProcess(&s->dsp, buf, frames, s->channels, params[P_THR], params[P_RATIO], params[P_ATT], params[P_REL], params[P_MAKEUP]);
}
