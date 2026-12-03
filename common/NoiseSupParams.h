// NoiseSupParams.h - bornes des réglages de noisesuppression.dll (partagées par le plugin et l'application ;
// l'application n'a pas besoin de RNNoise : elle n'inclut que ce fichier).
// Ce sont les 3 réglages de RNNoise : seuil de détection de voix (VAD), délai de grâce et grâce rétroactive.
#pragma once
#define NS_VAD_MIN    0.0f      // Sensibilité (%), 0 = désactivé (RNNoise nettoie, rien n'est coupé)
#define NS_VAD_MAX    100.0f
#define NS_VAD_DEF    20.0f
#define NS_GRACE_MIN  0.0f      // Maintien (ms) : le son reste ouvert après la fin de la voix
#define NS_GRACE_MAX  1000.0f
#define NS_GRACE_DEF  200.0f
#define NS_RETRO_MIN  0.0f      // Anticipation vocale (ms) : rouvre aussi le son juste AVANT la voix détectée (ajoute ce retard)
#define NS_RETRO_MAX  50.0f
#define NS_RETRO_DEF  10.0f

// --- Préservation de la voix (réglages internes, fixes : pas de curseur) -------------------------------------------------
// RNNoise d'origine applique un gain par bande (22 bandes) et un « filtre de hauteur » qui peuvent donner une voix étouffée
// (aigus et consonnes trop atténués), métallique (filtre de hauteur sur une hauteur mal estimée) ou hachée (fins de mots
// coupées trop vite). Ces réglages n'allègent la suppression QUE là où la voix masque déjà le bruit (suivi de voix lissé) ;
// sans voix, le bruit reste fortement réduit. Mettre NS_VOICE_PRESERVE à 0 rétablit exactement RNNoise d'origine.
#ifndef NS_VOICE_PRESERVE
#define NS_VOICE_PRESERVE  1
#endif
#ifndef NS_PITCH_AMT
#define NS_PITCH_AMT       0.5f    // part du filtre de hauteur (1 = d'origine, 0 = aucun) : moins de timbre « peigne » / métallique
#endif
#ifndef NS_RELEASE
#define NS_RELEASE         0.75f   // décroissance du gain par trame de 10 ms (0.6 = d'origine) : fins de mots et queues naturelles
#endif
#ifndef NS_GAMMA_VOICE
#define NS_GAMMA_VOICE     0.7f    // exposant du gain en pleine voix (1 = d'origine) : relève les gains moyens (aigus, consonnes)
#endif
#ifndef NS_FLOOR_NOISE
#define NS_FLOOR_NOISE     0.03f   // plancher de gain sans voix (~ -30 dB) : pas de « trous » ni de silence numérique artificiel
#endif
#ifndef NS_FLOOR_VOICE
#define NS_FLOOR_VOICE     0.12f   // plancher de gain en pleine voix (~ -18 dB)
#endif
#ifndef NS_VAD_RELEASE
#define NS_VAD_RELEASE     0.85f   // relâchement du suivi de voix par trame (~ 60 ms)
#endif
#ifndef NS_HI_PROTECT
#define NS_HI_PROTECT      0.9f    // protection des aigus >= 3 kHz : gain minimal d'une bande qui dépasse nettement le bruit de fond (cris, sifflements) ; 0 = désactivée
#endif
#ifndef NS_HI_THRESH_DB
#define NS_HI_THRESH_DB    12.0f   // dB au-dessus du bruit de fond à partir desquels la protection commence (pleine protection 10 dB plus haut)
#endif
