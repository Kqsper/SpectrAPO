xiph/rnnoise branche 0.1.x, commit 6cbfd53eb348a8d394e0757b4025c6ded34eb2b6 (BSD-3-Clause, voir COPYING). Modifications : tableaux de longueur variable de pitch.c et celt_lpc.c remplaces par _alloca sous MSVC (macro RNN_VLA dans common.h) ; rnn_reader.c (chargement de modele depuis un fichier) non inclus.

Modification SpectrAPO supplementaire (denoise.c, rnnoise.h) : rnnoise_process_frame_ex() + RNNoiseVoiceOpts (filtre de hauteur dosable, plancher / exposant de gain adaptes a la voix, relachement du gain). rnnoise_process_frame() appelle la variante avec opts == NULL : sortie identique a RNNoise d'origine.
Protection des aigus (v12) : voir NS_HI_PROTECT dans common/NoiseSupParams.h et protect_highs() dans denoise.c.
