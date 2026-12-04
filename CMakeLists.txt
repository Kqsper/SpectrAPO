cmake_minimum_required(VERSION 3.20)
project(SpectrAPO LANGUAGES C CXX)   # C : RNNoise (third_party/rnnoise)
if(WIN32)
  enable_language(RC)
endif()

# audiodg.exe est 64 bits : un build 32 bits ne fonctionnerait pas (APO + plugins doivent être x64).
if(NOT CMAKE_SIZEOF_VOID_P EQUAL 8)
  message(FATAL_ERROR "SpectrAPO doit etre compile en x64 :  cmake -B build -A x64")
endif()

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
# CRT statique : les DLL chargées dans audiodg.exe ne dépendent d'aucun runtime Visual C++ installé
set(CMAKE_MSVC_RUNTIME_LIBRARY "MultiThreaded$<$<CONFIG:Debug>:Debug>")
add_compile_options(/utf-8 /W3)
add_compile_definitions(UNICODE _UNICODE WIN32_LEAN_AND_MEAN NOMINMAX)

set(CMAKE_RUNTIME_OUTPUT_DIRECTORY         ${CMAKE_BINARY_DIR}/bin)
set(CMAKE_RUNTIME_OUTPUT_DIRECTORY_RELEASE ${CMAKE_BINARY_DIR}/bin)
set(CMAKE_RUNTIME_OUTPUT_DIRECTORY_DEBUG   ${CMAKE_BINARY_DIR}/bin)

# 1) L'APO (chargé par Windows dans audiodg.exe)
add_library(SpectrAPO_APO SHARED apo/SpectrAPO_APO.cpp apo/SpectrAPO_APO.def)
target_link_libraries(SpectrAPO_APO PRIVATE ole32 advapi32)

# 2) Plugin de gain (.dll ; l'interface est dans l'application : les plugins n'ont besoin d'aucune bibliothèque d'interface user32 / gdi32)
add_library(gain SHARED plugins/gain/gain.cpp)
set_target_properties(gain PROPERTIES PREFIX "")

# 3) Plugin égaliseur 20 bandes (+ analyse de la voix pour le graphique et l'Auto-EQ)
add_library(equalizer SHARED plugins/equalizer/equalizer.cpp)
set_target_properties(equalizer PROPERTIES PREFIX "")

# 4) Plugin Reverb (réverbération, interface à 4 curseurs)
add_library(reverb SHARED plugins/reverb/reverb.cpp)
set_target_properties(reverb PROPERTIES PREFIX "")

# 5) Plugin Delay (écho, interface à 4 curseurs)
add_library(delay SHARED plugins/delay/delay.cpp)
set_target_properties(delay PROPERTIES PREFIX "")

# 5b) Plugin Mégaphone (voix de porte-voix : bande étroite, nasillarde, saturée)
add_library(megaphone SHARED plugins/megaphone/megaphone.cpp)
set_target_properties(megaphone PROPERTIES PREFIX "")

# 5c) Plugin Vibrato (la hauteur de la voix oscille ; réglages : vitesse et puissance du formant)
add_library(vibrato SHARED plugins/vibrato/vibrato.cpp)
set_target_properties(vibrato PROPERTIES PREFIX "")

# 6) Plugin Pitch (changement de voix : grave / aiguë, hauteur + timbre)
add_library(pitch SHARED plugins/pitch/pitch.cpp)
set_target_properties(pitch PROPERTIES PREFIX "")

# 7) Plugin De-esser (réduit les « s » trop forts ; interface avec graphique des sifflantes réduites)
add_library(deesser SHARED plugins/deesser/deesser.cpp)
set_target_properties(deesser PROPERTIES PREFIX "")

# 8) Plugin Compresseur (régularise le volume de la voix ; interface avec courbe d'entrée / sortie)
add_library(compressor SHARED plugins/compressor/compressor.cpp)
set_target_properties(compressor PROPERTIES PREFIX "")

# 9) Plugin Noise Gate (coupe les bruits de fond ; interface avec courbe d'entrée / sortie)
add_library(noisegate SHARED plugins/noisegate/noisegate.cpp)
set_target_properties(noisegate PROPERTIES PREFIX "")

# 10) Plugin Suppression du bruit (RNNoise, réseau de neurones ; la bibliothèque est liée en statique : un seul .dll)
add_library(rnnoise STATIC
  third_party/rnnoise/src/denoise.c third_party/rnnoise/src/rnn.c third_party/rnnoise/src/rnn_data.c
  third_party/rnnoise/src/pitch.c third_party/rnnoise/src/kiss_fft.c third_party/rnnoise/src/celt_lpc.c)
target_include_directories(rnnoise PUBLIC third_party/rnnoise/include PRIVATE third_party/rnnoise/src)
target_compile_definitions(rnnoise PRIVATE _USE_MATH_DEFINES _CRT_SECURE_NO_WARNINGS)
if(MSVC)   # code tiers : conversions double -> float sans conséquence (C4244, C4305), on les masque
  target_compile_options(rnnoise PRIVATE /wd4244 /wd4305)
endif()
add_library(noisesuppression SHARED plugins/noisesuppression/noisesuppression.cpp)
set_target_properties(noisesuppression PROPERTIES PREFIX "")
target_link_libraries(noisesuppression PRIVATE rnnoise)

# Version du logiciel (comparée à la dernière release GitHub par « Rechercher une mise à jour »).
# Le workflow GitHub la remplace par le numéro du tag (v1.0.5 -> 1.0.5) : cmake -DSPECTRAPO_RELEASE_VERSION=1.0.5
# (variable normale, pas du cache : un ancien CMakeCache.txt ne peut plus garder une vieille version et faire croire à une mise à jour)
set(SPECTRAPO_VERSION "1.0.5")
if(SPECTRAPO_RELEASE_VERSION)
  set(SPECTRAPO_VERSION "${SPECTRAPO_RELEASE_VERSION}")
endif()
# Même version pour les propriétés du fichier .exe (onglet Détails) : 1.0.3 -> 1,0,3,0
string(REPLACE "." ";" _spv "${SPECTRAPO_VERSION}")
list(LENGTH _spv _spv_len)
while(_spv_len LESS 4)
  list(APPEND _spv 0)
  list(LENGTH _spv _spv_len)
endwhile()
list(GET _spv 0 SPECTRAPO_V1)
list(GET _spv 1 SPECTRAPO_V2)
list(GET _spv 2 SPECTRAPO_V3)
list(GET _spv 3 SPECTRAPO_V4)
configure_file(app/SpectrAPOVersion.h.in ${CMAKE_BINARY_DIR}/generated/SpectrAPOVersion.h @ONLY)

# 11) Application (interface) - demande les droits administrateur
add_executable(SpectrAPOApp WIN32 app/main.cpp app/app.rc)
target_include_directories(SpectrAPOApp PRIVATE ${CMAKE_BINARY_DIR}/generated)
set_target_properties(SpectrAPOApp PROPERTIES OUTPUT_NAME "SpectrAPO")
target_link_libraries(SpectrAPOApp PRIVATE ole32 oleaut32 uuid advapi32 comctl32 comdlg32 shlwapi user32 gdi32 gdiplus mfplat mfreadwrite mfuuid propsys winhttp version)   # mf* : décodage des .mp3 de la soundboard ; version : nom des applications du mixeur
target_link_options(SpectrAPOApp PRIVATE "/MANIFESTUAC:level='requireAdministrator' uiAccess='false'")

# Compiler l'application compile aussi l'APO et les plugins : les 13 fichiers sont toujours produits ensemble dans bin/
add_dependencies(SpectrAPOApp SpectrAPO_APO gain equalizer reverb delay megaphone vibrato pitch deesser compressor noisegate noisesuppression)
