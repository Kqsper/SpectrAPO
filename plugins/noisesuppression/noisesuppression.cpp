// noisesuppression.dll - plugin SpectrAPO : Suppression du bruit (RNNoise, réseau de neurones de Xiph.Org / Mozilla).
//
// Retire le souffle, le ventilateur, la rue, le bruit de fond continu... en gardant la voix. RNNoise est compilé DANS ce .dll
// (third_party/rnnoise, licence BSD-3) : aucun autre fichier n'est nécessaire.
//
// Paramètres (les 3 réglages de RNNoise) :
//   0 Seuil de voix (VAD)  : 0 = désactivé ; sinon (1..100 %), le son est coupé quand RNNoise n'entend pas de voix
//                            (clavier, souris...)
//   1 Délai de grâce       : 0..1000 ms, le son reste ouvert ce temps après la fin de la voix (ne coupe pas les fins de mot)
//   2 Grâce rétroactive    : 0..50 ms, quand de la voix est détectée, les ms qui la précèdent sont aussi rouvertes
//                            (le début des mots n'est pas mangé) ; ajoute ce retard à la latence, seulement si le seuil de voix est actif
//
// Voix préservée : réglages internes de RNNoise (voir NS_* dans common/NoiseSupParams.h) pour garder timbre, aigus et fins de mots.
// SpectrAPO_Process tourne dans audiodg.exe (temps réel) : aucune allocation, aucun verrou, aucune E/S.
// Latence : 10 ms à 48 kHz (une trame RNNoise), plus une trame de réserve si les blocs de Windows ne sont pas un
// multiple de 480 échantillons ou si le micro n'est pas à 48 kHz (voir common/NoiseSupDsp.h).
// Pas de fenêtre de réglage dans le .dll : les curseurs sont dans l'application (SpectrAPO.exe).
#include "../../common/SpectrAPOPlugin.h"
#include "../../common/NoiseSupDsp.h"
#include <math.h>
#include <new>
#include <string.h>
#include <strsafe.h>

#define SPECTRAPO_EXPORT extern "C" __declspec(dllexport)

enum { P_VAD = 0, P_GRACE, P_RETRO, P_COUNT };
static const float kDefault[P_COUNT] = { NS_VAD_DEF, NS_GRACE_DEF, NS_RETRO_DEF };

// ms -> trames de 10 ms (arrondi au-dessus) ; NaN et valeurs hors bornes sont ramenés dans la plage
static int MsToFrames(float ms, float maxMs)
{
    if (!(ms >= 0.0f)) ms = 0.0f;
    if (ms > maxMs) ms = maxMs;
    return (int)((ms + 9.0f) / 10.0f);
}

SPECTRAPO_EXPORT void SpectrAPO_GetInfo(SpectrAPOInfo* info)
{
    ZeroMemory(info, sizeof(*info));
    info->apiVersion = SPECTRAPO_API_VERSION;
    StringCchCopyW(info->name, 64, L"Suppression du bruit");
    info->numParams = P_COUNT;
    for (int i = 0; i < P_COUNT; ++i) info->defaults[i] = kDefault[i];
}

SPECTRAPO_EXPORT void* SpectrAPO_Create(float sampleRate, uint32_t channels)
{
    NsDsp* s = new (std::nothrow) NsDsp();
    if (!s) return nullptr;
    if (!NsInit(s, sampleRate, channels)) { delete s; return nullptr; }
    return s;
}

SPECTRAPO_EXPORT void SpectrAPO_Destroy(void* inst)
{
    NsDsp* s = static_cast<NsDsp*>(inst);
    if (!s) return;
    NsFree(s);
    delete s;
}

SPECTRAPO_EXPORT void SpectrAPO_Process(void* inst, float* buf, uint32_t frames, const float* params)
{
    NsDsp* s = static_cast<NsDsp*>(inst);
    if (!s || !buf || !params) return;
    NsProcess(s, buf, frames, params[P_VAD] * 0.01f,
              MsToFrames(params[P_GRACE], NS_GRACE_MAX), MsToFrames(params[P_RETRO], NS_RETRO_MAX));
}
