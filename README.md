<div align="center">

# SpectrAPO

**Real-time microphone processing for Windows, applied system-wide before any app hears your voice. Includes noise suppression, a 20-band EQ, effects, a soundboard and an audio mixer.**

[![Build](https://github.com/Kqsper/SpectrAPO/actions/workflows/build.yml/badge.svg)](https://github.com/Kqsper/SpectrAPO/actions/workflows/build.yml)
[![License: MIT](https://img.shields.io/badge/license-MIT-blue.svg)](LICENSE)
![Platform](https://img.shields.io/badge/platform-Windows%2010%20%2F%2011%20x64-0078D6)
[![Latest release](https://img.shields.io/github/v/release/Kqsper/SpectrAPO?label=download)](../../releases/latest)

[Download](../../releases/latest)

</div>

---

## What is it?

SpectrAPO is a Windows **Audio Processing Object (APO)**, a component loaded by the Windows audio engine into your microphone's signal chain. Your voice is processed **before** it reaches any application, so there is **nothing to configure in Discord, OBS, Teams, games...** and no virtual microphone to select.

SpectrAPO also includes a **Soundboard**, and an **audio Mixer** to control the volume, mute and live level of your microphone and of each application.

```
Microphone > Windows audio engine > [ SpectrAPO ] > Discord / Games / ...
```

<img src="docs/interface.png" alt="SpectrAPO interface" width="700">

## Features

**Voice processing**
- **Noise suppression** based on [RNNoise](https://github.com/xiph/rnnoise) (neural network, voice-preserving tuning)
- **Noise gate** with hysteresis and look-ahead
- **20-band equalizer** (linear-phase FIR) with live voice analysis, target curves and **Auto-EQ**
- **Compressor**, **De-esser** (split-band) and **Gain**
- **VST2 plugins** (64-bit): add your own effects

<img src="docs/equalizer.png" alt="Equalizer" width="500">

**Effects**
- **Pitch** (formants follow), **Vibrato**, **Megaphone**
- **Delay** and **Reverb**
- Each effect can be turned on and off with its own **hotkey**

**And more**
- **Soundboard**: up to 15 sounds (.mp3 / .wav, up to 120 s each), one hotkey and one volume per sound, played into your microphone *and* your speakers. Effects can be applied to the sounds

  <img src="docs/soundboard.png" alt="Soundboard" width="600">

- **Record 5 seconds of your PC's audio** and add it to the soundboard as a new sound
- **Mixer**: volume, mute and live level for each application; hide the ones you don't need

  <img src="docs/mixer.png" alt="Mixer" width="500">

## Installation

Requirements: **Windows 10 or 11, 64-bit**, and microphone "audio enhancements" enabled (*Settings → Sound → your microphone → Properties*).

1. Download **`SpectrAPO-Setup.exe`** from the [latest release](../../releases/latest) and run it.
   *(Prefer a portable version? Download `SpectrAPO-<version>-x64.zip`, unzip it and run `SpectrAPO.exe`, keeping the 13 files in the same folder.)*
2. Open **SpectrAPO**, choose your microphone and click **Install on this microphone** (the Windows audio service restarts for ~2 seconds).

> Windows may show a SmartScreen warning until the release is signed (see [Code signing policy](#code-signing-policy)). Click *More info → Run anyway*.

> **Do I have to keep SpectrAPO open?** No. Once installed on your microphone, the voice processing keeps working even when the SpectrAPO window is closed or the program is not running at all (it is the Windows audio engine that applies it). However, the **hotkeys** (effects on/off, soundboard) only work while SpectrAPO is running, so keep it running in the background (tray icon) if you use them.

### Uninstall

1. Open SpectrAPO and click **Uninstall** on each microphone where it is installed. This restores the original microphone settings.
2. Remove SpectrAPO from Windows *Apps*.

Your settings (`HKLM\SOFTWARE\SpectrAPO`, `C:\ProgramData\SpectrAPO`) and the APO copy in `C:\Program Files\SpectrAPO` are kept; the APO is harmless once no microphone uses it.

## Troubleshooting

- **Nothing happens**: check that audio enhancements are enabled for the microphone, and that an application is capturing it.
- **Windows 11 with Memory Integrity (HVCI) / strict Secure Boot**: an unsigned APO can be refused.
- **Discord**: disable its automatic gain control if you want your own level to be respected.

## Why does it need administrator rights?

An APO is loaded by the Windows audio engine (`audiodg.exe`) so that it can process the microphone for all applications. Registering it requires writing to protected places (`HKLM` registry, `Program Files`) and restarting the audio service, which only administrators can do. SpectrAPO only uses the internet to check for updates, and only when you ask for it; see the privacy policy below.

## License

SpectrAPO is released under the [MIT License](LICENSE).

Third-party components:

| Component | License | Where |
|---|---|---|
| [RNNoise](https://github.com/xiph/rnnoise) (Xiph.Org, Mozilla, J.-M. Valin) | BSD-3-Clause | `third_party/rnnoise/` (built into `noisesuppression.dll`) |

Full license texts: [`THIRD-PARTY-NOTICES.txt`](THIRD-PARTY-NOTICES.txt), also shipped with every release.

## Code signing policy

**Status:** code signing is planned. Releases are currently **unsigned**. Once it is set up, releases will be signed as described below.

Once set up, releases will use free code signing provided by [SignPath.io](https://signpath.io), certificate by [SignPath Foundation](https://signpath.org).

* **Which files will be signed**: only the binaries built from this repository (`SpectrAPO.exe`, `SpectrAPO_APO.dll`, the 11 plugin `.dll` files and the installer `SpectrAPO-Setup.exe`), produced by the GitHub Actions workflow [`build.yml`](.github/workflows/build.yml) from a tagged commit. No third-party binary will be signed.
* **Roles**:
  * Committers and reviewers: [@Kqsper](https://github.com/Kqsper) and the repository contributors
  * Approvers: [@Kqsper](https://github.com/Kqsper)
* **Why admin rights and an APO**: see [above](#why-does-it-need-administrator-rights). **Uninstall** restores the original microphone configuration.

### Privacy policy

This program will not transfer any information to other networked systems unless specifically requested by the user or the person installing or operating it.

The only network access in SpectrAPO is the **update check**. It runs when you click **Check for updates** in the menu of the tray icon, or at startup if you turned on **Automatic update** in that same menu (off by default). It sends one HTTPS request to GitHub's public API (`api.github.com`) to read the version number of the latest release. No personal data, identifier or telemetry is sent; as with any web request, GitHub receives your IP address and the user agent `SpectrAPO/<version>`. Nothing is downloaded or installed automatically: when a newer version exists, the release page opens in your browser.

Settings, logs and sounds stay on your computer (`HKLM\SOFTWARE\SpectrAPO`, `C:\ProgramData\SpectrAPO`).

## Contact

Suggestions, ideas or feedback? Send me a DM on Discord: **Kaspeerrrr**

I hope this software will be useful to you.
