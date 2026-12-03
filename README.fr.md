<div align="center">

# 🎙️ SpectrAPO

**Traitement du micro en temps réel pour Windows : suppression du bruit, égaliseur, compresseur, effets et soundboard, appliqués avant que Discord, OBS ou n'importe quelle application n'entende ta voix.**

[![Build](https://github.com/Kqsper/SpectrAPO/actions/workflows/build.yml/badge.svg)](https://github.com/Kqsper/SpectrAPO/actions/workflows/build.yml)
[![Licence : MIT](https://img.shields.io/badge/licence-MIT-blue.svg)](LICENSE)
![Plateforme](https://img.shields.io/badge/plateforme-Windows%2010%20%2F%2011%20x64-0078D6)

[Télécharger](../../releases/latest) · [English](README.md) · [Documentation complète](docs/DOCUMENTATION.fr.md)

</div>

---

## C'est quoi ?

SpectrAPO fonctionne comme [Equalizer APO](https://sourceforge.net/projects/equalizerapo/) : c'est un **APO** (*Audio Processing Object*), un composant que le moteur audio de Windows charge dans la chaîne de ton micro. Ta voix est traitée **avant** d'arriver aux applications : **rien à régler dans Discord, OBS, Teams, les jeux...** et aucun micro virtuel à choisir.

```
Micro ─► moteur audio Windows ─► [ SpectrAPO : anti-bruit ─► gate ─► EQ ─► compresseur ─► ... ─► effets ] ─► Discord / OBS / ...
                                                      ▲
                         SpectrAPO.exe ── réglages en direct ── interface moderne
```

## Fonctionnalités

**Traitement de la voix**
- 🔇 **Suppression du bruit** basée sur [RNNoise](https://github.com/xiph/rnnoise) (réseau de neurones, réglages qui préservent la voix)
- 🚪 **Noise gate** avec hystérésis et anticipation
- 🎚️ **Égaliseur 20 bandes** (FIR à phase linéaire) avec analyse de ta voix en direct, courbes cibles et **Auto-EQ**
- 📉 **Compresseur**, **De-esser** (split-band) et **Gain**

**Effets**
- 🧑‍🎤 **Pitch** (voix grave / aiguë, le timbre suit), **Vibrato**, **Mégaphone**
- 🔁 **Delay** (écho) et **Reverb**

**Et aussi**
- 🔊 **Soundboard** : 10 sons (.mp3, 10 s max), un raccourci et un volume par son, joués dans ton micro *et* tes haut-parleurs
- 🔌 **Plugins VST2** (64 bits) : ajoute tes propres effets
- 🧩 **API de plugins** : écris le tien ([`common/SpectrAPOPlugin.h`](common/SpectrAPOPlugin.h))
- ⌨️ Raccourcis clavier globaux, **ordre** de traitement réglable, zone de notification, lancement au démarrage
- 🌍 Interface en **English, Français, Español et Deutsch** (suit la langue de Windows)

## Installation

Prérequis : **Windows 10 ou 11, 64 bits**, et « améliorations audio » activées sur le micro (*Paramètres → Son → ton micro → Propriétés*).

1. Télécharge **`SpectrAPO-Setup.exe`** depuis la [dernière release](../../releases/latest) et lance-le.
   *(Tu préfères une version portable ? Télécharge `SpectrAPO-<version>-x64.zip`, décompresse-le et lance `SpectrAPO.exe`, en gardant les 13 fichiers dans le même dossier.)*
2. Ouvre **SpectrAPO**, choisis ton micro et clique sur **Installer sur ce micro** (le service audio redémarre ~2 s).
3. Clique sur une carte pour régler un plugin. Tout est appliqué en direct.

> Windows peut afficher un avertissement SmartScreen tant que la release n'est pas signée. Clique sur *Informations complémentaires → Exécuter quand même*.

### Désinstaller

1. Ouvre SpectrAPO et clique sur **Désinstaller** pour chaque micro sur lequel il est installé : cela restaure les réglages d'origine du micro.
2. Supprime SpectrAPO dans *Applications* de Windows.

Tes réglages (`HKLM\SOFTWARE\SpectrAPO`, `C:\ProgramData\SpectrAPO`) et la copie de l'APO dans `C:\Program Files\SpectrAPO` sont conservés ; l'APO est sans effet quand aucun micro ne l'utilise.

## En cas de problème

- **Journal** : `C:\ProgramData\SpectrAPO\spectrapo.log`, à regarder en premier (et à joindre à un rapport de bug).
- **Rien ne se passe** : vérifie que les améliorations audio sont activées sur le micro et qu'une application le capture.
- **Windows 11 avec « intégrité de la mémoire » (HVCI) / Secure Boot strict** : un APO non signé peut être refusé. Utilise une release signée.
- **Discord** : désactive son « contrôle automatique du gain » pour que ton réglage soit respecté.

Plus de détails (chaque plugin et réglage, raccourcis, presets, VST2, fichiers partagés) : [documentation complète](docs/DOCUMENTATION.fr.md).

## Pourquoi les droits administrateur ?

Un APO est chargé par le moteur audio de Windows (`audiodg.exe`) pour traiter le micro de toutes les applications. L'enregistrer demande d'écrire dans des endroits protégés (registre `HKLM`, `Program Files`) et de redémarrer le service audio, ce que seuls les administrateurs peuvent faire. SpectrAPO ne contient aucun code réseau : voir la politique de confidentialité dans le [README anglais](README.md#privacy-policy).

## Pour les développeurs : compiler le code

> **Tu n'as pas besoin de ça pour utiliser SpectrAPO.** Il suffit de télécharger `SpectrAPO-Setup.exe` sur la page des [Releases](../../releases/latest). Cette section est réservée à ceux qui veulent modifier le code.

Prérequis : Visual Studio 2022 (charge de travail C++), SDK Windows 10/11, CMake 3.20+. **x64 uniquement** (`audiodg.exe` est en 64 bits).

```
cmake -B build -A x64
cmake --build build --config Release
```

Les 13 fichiers (`SpectrAPO.exe`, `SpectrAPO_APO.dll` et 11 plugins) sont dans `build\bin` : garde-les ensemble. L'installateur est construit avec [Inno Setup](https://jrsoftware.org/isinfo.php) depuis [`installer/SpectrAPO.iss`](installer/SpectrAPO.iss) ; les releases sont produites par [GitHub Actions](.github/workflows/build.yml) quand un tag `v*` est poussé.

## Licence

SpectrAPO est distribué sous [licence MIT](LICENSE). Composants tiers : [RNNoise](https://github.com/xiph/rnnoise) (BSD-3-Clause), voir [`THIRD-PARTY-NOTICES.txt`](THIRD-PARTY-NOTICES.txt). Politique de signature du code : [README anglais](README.md#code-signing-policy).
