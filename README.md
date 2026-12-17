<!-- SPDX-FileCopyrightText: FO4Isotope contributors -->
<!-- SPDX-License-Identifier: LicenseRef-FO4Isotope-GPL-3.0-or-later-with-CommonLibF4-Exceptions -->

# FO4Isotope (Isotope)

Isotope adds modern tone mapping, local tone mapping, and color grading to
Fallout 4, in HDR and SDR. On an HDR display, it optionally adds native HDR10
output. On an SDR display, you get the same tone mappers and color tools. The
default settings ship GT7 and local tone mapping. You can adjust everything in
the in-game Dear Modding UI menu.

Download and compatibility notes: [Nexus Mods](https://www.nexusmods.com/fallout4/mods/109207)

## Features

Everything works in HDR and SDR unless marked HDR only.

### Display

- **Output:** Native HDR10 output, with separate Peak Brightness, Menu & HUD
  White, and Video White. All HDR only.
- **Precision:** Render Precision (HDR only: FP16 or vanilla's 11-bit), and
  optional Dithering to reduce color banding.
- **Compatibility modes:** Optional Hosted Presentation, which makes Community
  Shaders the host, letting its Upscaling and Frame Generation run beside
  Isotope. The game keeps using Isotope's tone mapping and color settings.

### Tone Mapping

- **Global Tone Mapping:** GT7, 3DCF, ACES 2.0, AgX, Bouhon BaseCurve
  (Cinematic DRT, Dynamic, Kinematic), flim, OpenDRT, Sigmoid, and spektrafilm,
  each with their own customizable settings. Most tone mappers also include
  Looks, variations which change their image.
- **Color Processing:** Optionally replaces the tone mapper's color handling
  with EVILS, AMD FidelityFX LPM, or MaxRGB (ITU-R BT.2408, with Lottes' path to
  white), keeping only how the tone mapper renders gray.
- **Local Tone Mapping:** Compresses the scene's dynamic range area by area,
  before the tone mapper. Based on exposure fusion, in the real time form of
  NVIDIA's RTX Remix, with Isotope's own extensions for exposure anchoring,
  adaptive tonal range, HDR headroom, and performance.

### Color Management

- **Luminance:** Exposure, Contrast (around a movable Contrast Midpoint, with
  Preserve Color), Highlight Contrast, Shadow Contrast, Highlights, Shadows, and
  Blacks.
- **Colors:** White Balance (CAT16 along the daylight locus), Saturation
  (Luminance or Perceptual, in Oklab), Highlight and Shadow Saturation, Color
  Boost (vibrance), Density (film dye model), Split Tone, and Color Balance (ASC
  CDL).
- **Per Hue:** Hue, Saturation and Brightness for red, orange, yellow, green,
  cyan, blue, and magenta, with Hue Range and Saturation and Value masks.
- **Effects:** Vanilla Bloom and Distance Blur strength.

### Game Grading

- **Grade:** How much of the game's color grading applies, with brightness and
  color set separately. In HDR, two methods for extending the original grading
  into HDR (RGB Ratio and Affine), with a Gamma 2.2 or sRGB grading curve.
- **Weather Response:** Sets grading strength automatically from the game's
  weather data.

HDR and SDR keep separate settings, so switching modes never mixes them up.

## Requirements

- Fallout 4 AE/NG/OG (1.11.240, 1.10.984, or 1.10.163)
- [F4SE](https://www.nexusmods.com/fallout4/mods/42147),
  [Address Library for F4SE Plugins](https://www.nexusmods.com/fallout4/mods/47327),
  and [Dear Modding UI](https://www.nexusmods.com/fallout4/mods/108874)
- For HDR, enable HDR in Windows. Isotope uses HDR whenever Windows HDR is on
  (not Auto HDR) and SDR otherwise

## Building from source

FO4Isotope uses C++23, XMake, and Dear-Modding-FO4 CommonLibF4 on Windows x64.
The required tool versions are in `versions.lock.json`. PowerShell can be a
newer 7.x release, Git any version, and Visual Studio a newer 2026 release
that has the locked MSVC toolset and Windows SDK installed.

Open the x64 Native Tools Command Prompt for VS 2026, start `pwsh`, and run:

```powershell
git submodule update --init --recursive -- lib/commonlibf4
.\scripts\bootstrap.ps1
.\scripts\build.ps1 -Mode debug
```

Build output goes to `build/`. The plugin is staged in
`dist/universal/Data/F4SE/Plugins/` as one DLL for OG, NG, and AE, with its
license texts and notices in `FO4Isotope/` beside it. XMake downloads the
pinned packages on the first build.

## Tests

After the Debug build, run the full suite, then build and test ReleaseDbg:

```powershell
.\scripts\test.ps1 -Runtime '1.10.163' -Mode debug -SkipConfigure -Scope all
.\scripts\build.ps1 -Mode releasedbg
.\scripts\test.ps1 -Runtime '1.10.163' -Mode releasedbg -SkipConfigure -Scope compiled
.\scripts\license-audit.ps1 -Scope fast
```

`-Runtime` selects the runtime profile under test: `1.10.163`, `1.10.984`, or
`1.11.240`. The license check requires REUSE on `PATH` or in `FO4HDR_REUSE`.

## License

Licensed under **GPL-3.0-or-later with the CommonLibF4
exceptions**. See the
[combined license](LICENSES/LicenseRef-FO4Isotope-GPL-3.0-or-later-with-CommonLibF4-Exceptions.txt).
The files that compile the DearModdingUI API headers, and the OpenDRT, Sigmoid,
Bouhon BaseCurve, 3DCF, and spektrafilm adaptations, are GPL-3.0-only, without
the CommonLib exceptions. The flim adaptation is AGPL-3.0-only, without the
CommonLib exceptions.
The spektrafilm film and paper data carries CC BY-SA 4.0. License texts are
collected in `LICENSES/`. Third-party files retain their own
notices and licenses; attributions are in
[THIRD_PARTY_NOTICES.md](THIRD_PARTY_NOTICES.md).
