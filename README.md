<div align="center">

# 🎙️ SpectrAPO

**Real-time microphone processing for Windows: noise suppression, EQ, compressor, effects and a soundboard, applied system-wide before Discord, OBS or any app hears your voice.**

[![Build](https://github.com/Kqsper/SpectrAPO/actions/workflows/build.yml/badge.svg)](https://github.com/Kqsper/SpectrAPO/actions/workflows/build.yml)
[![License: MIT](https://img.shields.io/badge/license-MIT-blue.svg)](LICENSE)
![Platform](https://img.shields.io/badge/platform-Windows%2010%20%2F%2011%20x64-0078D6)
[![Latest release](https://img.shields.io/github/v/release/Kqsper/SpectrAPO?label=download)](../../releases/latest)

[Download](../../releases/latest) · [Français](README.fr.md) · [Full documentation (FR)](docs/DOCUMENTATION.fr.md)

</div>

---

## What is it?

SpectrAPO works like [Equalizer APO](https://sourceforge.net/projects/equalizerapo/): it is a Windows **Audio Processing Object (APO)**, a component loaded by the Windows audio engine into your microphone's signal chain. Your voice is processed **before** it reaches any application, so there is **nothing to configure in Discord, OBS, Teams, games...** and no virtual microphone to select.

```
Microphone ─► Windows audio engine ─► [ SpectrAPO: noise suppression ─► gate ─► EQ ─► compressor ─► ... ─► effects ] ─► Discord / OBS / ...
                                                          ▲
                              SpectrAPO.exe ── live settings ── modern interface
```

## Features

**Voice processing**
- 🔇 **Noise suppression** based on [RNNoise](https://github.com/xiph/rnnoise) (neural network, voice-preserving tuning)
- 🚪 **Noise gate** with hysteresis and look-ahead
- 🎚️ **20-band equalizer** (linear-phase FIR) with live voice analysis, target curves and **Auto-EQ**
- 📉 **Compressor**, **De-esser** (split-band) and **Gain**

**Effects**
- 🧑‍🎤 **Pitch** (deeper / higher voice, formants follow), **Vibrato**, **Megaphone**
- 🔁 **Delay** (echo) and **Reverb**

**And more**
- 🔊 **Soundboard**: 10 sounds (.mp3, 10 s max), one hotkey and one volume per sound, played into your microphone *and* your speakers
- 🔌 **VST2 plugins** (64-bit): add your own effects
- 🧩 **Plugin API**: write your own plugin ([`common/SpectrAPOPlugin.h`](common/SpectrAPOPlugin.h))
- ⌨️ Global hotkeys, drag-free processing **order** for every plugin, tray icon, start with Windows
- 🌍 Interface in **English, Français, Español and Deutsch** (follows the Windows language)

## Installation

Requirements: **Windows 10 or 11, 64-bit**, and microphone "audio enhancements" enabled (*Settings → Sound → your microphone → Properties*).

1. Download **`SpectrAPO-Setup.exe`** from the [latest release](../../releases/latest) and run it.
   *(Prefer a portable version? Download `SpectrAPO-<version>-x64.zip`, unzip it and run `SpectrAPO.exe`, keeping the 13 files in the same folder.)*
2. Open **SpectrAPO**, choose your microphone and click **Install on this microphone** (the Windows audio service restarts for ~2 seconds).
3. Click a card to adjust a plugin. Everything is applied live.

> Windows may show a SmartScreen warning until the release is signed (see [Code signing policy](#code-signing-policy)). Click *More info → Run anyway*.

### Uninstall

1. Open SpectrAPO and click **Uninstall** on each microphone where it is installed. This restores the original microphone settings.
2. Remove SpectrAPO from Windows *Apps*.

Your settings (`HKLM\SOFTWARE\SpectrAPO`, `C:\ProgramData\SpectrAPO`) and the APO copy in `C:\Program Files\SpectrAPO` are kept; the APO is harmless once no microphone uses it.

## Troubleshooting

- **Log file**: `C:\ProgramData\SpectrAPO\spectrapo.log`. It is the first thing to look at (and to attach to a bug report).
- **Nothing happens**: check that audio enhancements are enabled for the microphone, and that an application is capturing it.
- **Windows 11 with Memory Integrity (HVCI) / strict Secure Boot**: an unsigned APO can be refused. Use a signed release.
- **Discord**: disable its automatic gain control if you want your own level to be respected.

More details (every plugin and setting, hotkeys, presets, VST2, shared files): [full documentation](docs/DOCUMENTATION.fr.md) *(French)*.

## Why does it need administrator rights?

An APO is loaded by the Windows audio engine (`audiodg.exe`) so that it can process the microphone for all applications. Registering it requires writing to protected places (`HKLM` registry, `Program Files`) and restarting the audio service, which only administrators can do. SpectrAPO contains no network code; see the privacy policy below.

## For developers: build from source

> **You do not need this to use SpectrAPO.** Users just download `SpectrAPO-Setup.exe` from the [Releases](../../releases/latest) page. This section is only for people who want to modify the code.

Requirements: Visual Studio 2022 (C++ workload), Windows 10/11 SDK, CMake 3.20+. **x64 only** (`audiodg.exe` is 64-bit).

```
cmake -B build -A x64
cmake --build build --config Release
```

The 13 files (`SpectrAPO.exe`, `SpectrAPO_APO.dll` and 11 plugin DLLs) end up in `build\bin`. Keep them together. The installer is built with [Inno Setup](https://jrsoftware.org/isinfo.php) from [`installer/SpectrAPO.iss`](installer/SpectrAPO.iss), and releases are built by [GitHub Actions](.github/workflows/build.yml) when a `v*` tag is pushed.

## License

SpectrAPO is released under the [MIT License](LICENSE).

Third-party components:

| Component | License | Where |
|---|---|---|
| [RNNoise](https://github.com/xiph/rnnoise) (Xiph.Org, Mozilla, J.-M. Valin) | BSD-3-Clause | `third_party/rnnoise/` (built into `noisesuppression.dll`) |

Full license texts: [`THIRD-PARTY-NOTICES.txt`](THIRD-PARTY-NOTICES.txt), also shipped with every release.

## Code signing policy

Free code signing provided by [SignPath.io](https://signpath.io), certificate by [SignPath Foundation](https://signpath.org).

* **Which files are signed**: only the binaries built from this repository (`SpectrAPO.exe`, `SpectrAPO_APO.dll`, the 11 plugin `.dll` files and the installer `SpectrAPO-Setup.exe`), produced by the GitHub Actions workflow [`build.yml`](.github/workflows/build.yml) from a tagged commit. No third-party binary is signed.
* **Roles**:
  * Committers and reviewers: [@Kqsper](https://github.com/Kqsper) and the repository contributors
  * Approvers: [@Kqsper](https://github.com/Kqsper)
* **Why admin rights and an APO**: see [above](#why-does-it-need-administrator-rights). **Uninstall** restores the original microphone configuration.

### Privacy policy

This program will not transfer any information to other networked systems unless specifically requested by the user or the person installing or operating it. SpectrAPO does not contain any network code: it does not collect, send or receive any data, and has no telemetry. Settings, logs and sounds stay on your computer (`HKLM\SOFTWARE\SpectrAPO`, `C:\ProgramData\SpectrAPO`).

## Releases

Pushing a tag such as `v22` runs the workflow: it builds the 13 files in x64 Release, signs them with SignPath (once the project is approved and configured), builds the installer from the signed files, signs it too, and publishes a GitHub release containing `SpectrAPO-Setup.exe`, `SpectrAPO-<tag>-x64.zip`, `THIRD-PARTY-NOTICES.txt` and `LICENSE`.
