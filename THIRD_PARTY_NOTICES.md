# Third-party notices

## CommonLibF4

GPL-3.0-or-later with the Modding and GPL-3.0 Linking (with Corresponding
Source) Exceptions. See [GPL terms](COPYING.GPL-3.0-or-later) and
[additional permissions](COPYING.CommonLib-Exceptions).

CommonLibF4 was originally based on code under this MIT notice, which it
retains in `lib/commonlibf4/res/license/MIT`:

MIT License

Copyright (c) 2019 ryan-rsm-mckenzie

Permission is hereby granted, free of charge, to any person obtaining a copy of this software and associated documentation files (the "Software"), to deal in the Software without restriction, including without limitation the rights to use, copy, modify, merge, publish, distribute, sublicense, and/or sell copies of the Software, and to permit persons to whom the Software is furnished to do so, subject to the following conditions:

The above copyright notice and this permission notice shall be included in all copies or substantial portions of the Software.

THE SOFTWARE IS PROVIDED "AS IS", WITHOUT WARRANTY OF ANY KIND, EXPRESS OR IMPLIED, INCLUDING BUT NOT LIMITED TO THE WARRANTIES OF MERCHANTABILITY, FITNESS FOR A PARTICULAR PURPOSE AND NONINFRINGEMENT. IN NO EVENT SHALL THE AUTHORS OR COPYRIGHT HOLDERS BE LIABLE FOR ANY CLAIM, DAMAGES OR OTHER LIABILITY, WHETHER IN AN ACTION OF CONTRACT, TORT OR OTHERWISE, ARISING FROM, OUT OF OR IN CONNECTION WITH THE SOFTWARE OR THE USE OR OTHER DEALINGS IN THE SOFTWARE.

## commonlib-shared

GPL-3.0-or-later with the Modding and GPL-3.0 Linking (with Corresponding
Source) Exceptions. See [GPL terms](COPYING.GPL-3.0-or-later) and
[additional permissions](COPYING.CommonLib-Exceptions).

## DearModdingUI API

GPL-3.0-only, without the CommonLib exceptions. The pinned API headers are
compiled into the plugin, and the project files that compile them carry the
same GPL-3.0-only license, without the CommonLib exceptions. See
[GPL-3.0-only terms](LICENSES/GPL-3.0-only.txt) and the
complete API license retained with the dependency source in
`lib/commonlibf4/lib/dearmoddingui-api/LICENSE`.

## OpenDRT

OpenDRT v1.1.0, written by Jed Smith,
`https://github.com/jedypod/open-display-transform`, licensed GPLv3 and used as
GPL-3.0-only, without the CommonLib exceptions. FO4Isotope's modified
adaptation in `src/tonemap/OpenDrt.cpp` carries the same license. See
[GPL-3.0-only terms](LICENSES/GPL-3.0-only.txt).

## darktable sigmoid

darktable's sigmoid module, `src/iop/sigmoid.c`, Copyright (C) 2020-2026
darktable developers, and its primaries helpers in
`src/common/custom_primaries.c`, Copyright (C) 2023 darktable developers, and
`src/common/colorspaces.c`, Copyright (C) 2010-2026 darktable developers,
`https://github.com/darktable-org/darktable`, at commit
`71da58bafcb96a4309f6d40055c706daf8af0560`, licensed GPL-3.0-or-later and used as
GPL-3.0-only, without the CommonLib exceptions. FO4Isotope's modified adaptations
in `src/tonemap/Sigmoid.cpp` and `shaders/tonemap/Sigmoid.hlsli` carry the same
license, and so does the shader bytecode compiled from the latter. FO4Isotope is
affiliated with neither darktable nor its developers. See
[GPL-3.0-only terms](LICENSES/GPL-3.0-only.txt).

## flim

flim, a filmic color transform by Hadi Farid (bean-mhm),
`https://github.com/bean-mhm/flim`, tag `v1.2.0` at commit
`e096cb9b2ea18988a323843e6c4a344aa6cb7962`: `flim.py`, `utils.py`,
`super_sigmoid.py` and the presets in `main.py`, licensed under the GNU Affero
General Public License version 3 and used as AGPL-3.0-only, without the CommonLib
exceptions. FO4Isotope's modified adaptations in `src/tonemap/Flim.cpp` and
`shaders/tonemap/Flim.hlsli` carry the same license, and so does the shader
bytecode compiled from the latter. FO4Isotope is affiliated with neither flim nor
its author. See [AGPL-3.0-only terms](LICENSES/AGPL-3.0-only.txt).

## libre-dt-lab

libre-dt-lab, Christian Bouhon's Libre DT-lab Edition of darktable,
`https://github.com/Christian-Bouhon/libre-dt-lab`, at commit
`8da5085f871653571ae31085672624bb909cb83f`: its base curve module,
`src/iop/basecurve.c`, Copyright (C) 2010-2026 darktable developers, Libre DT-lab
Edition (C) 2026 Christian Bouhon; its 3D Colorimetric Film module, `src/iop/3dcf.c`,
Copyright (C) 2026 darktable developers, Libre DT-lab Edition (C) 2026 Christian
Bouhon; the JzAzBz conversions of `src/common/colorspaces_inline_conversions.h`,
Copyright (C) 2017-2023 darktable developers; the base curve's spline of
`src/common/curve_tools.c`, Copyright (C) 2011-2022 darktable developers, part of which
is based on UFRaw's `nikon_curve.c`, Copyright 2004-2008 by Shawn Freeman, Udi Fuchs; and
the curve's extrapolation in `src/develop/imageop_math.h`, Copyright (C) 2016-2024
darktable developers; licensed GPL-3.0-or-later and used as GPL-3.0-only, without the
CommonLib exceptions. FO4Isotope's modified adaptations in `src/tonemap/Basecurve.cpp`,
`src/tonemap/BasecurveCurve.cpp`, `src/tonemap/Dcf.cpp`, `shaders/tonemap/Basecurve.hlsli`
and `shaders/tonemap/Dcf.hlsli` carry the same license, and so does the shader
bytecode compiled from the latter two. FO4Isotope is affiliated with neither
libre-dt-lab, darktable nor their developers. See
[GPL-3.0-only terms](LICENSES/GPL-3.0-only.txt).

As `basecurve.c` credits them, Kinematic follows Krzysztof Narkowicz's 2016 ACES
filmic tone mapping curve, and Dynamic and Cinematic DRT follow Stephen Hill's
`RRTAndODTFit` from BakingLab, `https://github.com/TheRealMJP/BakingLab`,
Copyright (c) 2016 MJP, licensed under the MIT License; see
[MIT terms](LICENSES/MIT.txt).
Cinematic DRT works in Björn Ottosson's Oklab and the base curve workflows in Safdar
et al.'s JzAzBz, both published color-science references. 3DCF's tone scale follows
the Academy's ACES 2.0 tone scale, `lib/Lib.Academy.Tonescale.ctl`, which the
Academy ACES 2.0 notice below covers.

## spektrafilm

spektrafilm by Andrea Volpato, `https://github.com/andreavolpato/spektrafilm`,
at commit `3bb2c2d2801ff68b92019cf1dbcbb133d60832bc`. Its code is licensed GPLv3
and used as GPL-3.0-only, without the CommonLib exceptions: FO4Isotope's
modified adaptations of its film, print and scan chain, its film grain and its halation,
`src/tonemap/Spektrafilm.cpp` and `src/tonemap/film/FilmChain.cpp`, `FilmGamut.cpp`,
`FilmGrain.cpp`, `FilmModel.hpp`, `FilmStocks.cpp`, `FilmStocks.hpp` and `Halation.cpp`, carry
the same license. See [GPL-3.0-only terms](LICENSES/GPL-3.0-only.txt).

Its 16 film and 8 print paper profiles and its neutral print filters, retained
unchanged in `third_party/spektrafilm/upstream/`, and the tables derived from
them in `third_party/spektrafilm/derived/`, `src/tonemap/film/FilmData.generated.hpp`
and `src/tonemap/film/stocks/`, which `FO4Isotope.dll` compiles:

    Derived from spektrafilm by Andrea Volpato
    https://github.com/andreavolpato/spektrafilm
    Licensed CC BY-SA 4.0
    Modified by FO4Isotope.

See [CC BY-SA 4.0 terms](LICENSES/CC-BY-SA-4.0.txt) and the retained profile
license with its author's preamble in
`third_party/spektrafilm/upstream/SPEKTRAFILM_LICENSE.txt`;
`third_party/spektrafilm/CHANGELOG.txt` lists the changes. Binary packages carry
both, with the CC BY-SA 4.0 text, in `LICENSES/spektrafilm/` beside this file.

## SpektraLab

SpektraLab by Hanze Qiu, `https://github.com/JamesQiu2005/SpektraLab`, at commit
`e6fdcdb79c9b1e114e38f2ab12a505152d6e632f`, licensed GPL-3.0-or-later and used
as GPL-3.0-only, without the CommonLib exceptions. FO4Isotope's modified
adaptations of its Enable HDR gain curve and its CAM16-UCS code are
`src/tonemap/film/FilmHdr.cpp` and `src/tonemap/film/FilmGamut.cpp`, and
`src/tonemap/film/FilmGrain.cpp` holds its grain strength for each film. SpektraLab
derives its engine from spektrafilm. See
[GPL-3.0-only terms](LICENSES/GPL-3.0-only.txt). FO4Isotope is unofficial and
affiliated with neither SpektraLab nor spektrafilm.

## spdlog

MIT License

Copyright (c) 2016 Gabi Melman.

Permission is hereby granted, free of charge, to any person obtaining a copy of this software and associated documentation files (the "Software"), to deal in the Software without restriction, including without limitation the rights to use, copy, modify, merge, publish, distribute, sublicense, and/or sell copies of the Software, and to permit persons to whom the Software is furnished to do so, subject to the following conditions:

The above copyright notice and this permission notice shall be included in all copies or substantial portions of the Software.

THE SOFTWARE IS PROVIDED "AS IS", WITHOUT WARRANTY OF ANY KIND, EXPRESS OR IMPLIED, INCLUDING BUT NOT LIMITED TO THE WARRANTIES OF MERCHANTABILITY, FITNESS FOR A PARTICULAR PURPOSE AND NONINFRINGEMENT. IN NO EVENT SHALL THE AUTHORS OR COPYRIGHT HOLDERS BE LIABLE FOR ANY CLAIM, DAMAGES OR OTHER LIABILITY, WHETHER IN AN ACTION OF CONTRACT, TORT OR OTHERWISE, ARISING FROM, OUT OF OR IN CONNECTION WITH THE SOFTWARE OR THE USE OR OTHER DEALINGS IN THE SOFTWARE.

## SimpleIni

The MIT License (MIT)

Copyright (c) 2006-2024 Brodie Thiesfield

Permission is hereby granted, free of charge, to any person obtaining a copy of this software and associated documentation files (the "Software"), to deal in the Software without restriction, including without limitation the rights to use, copy, modify, merge, publish, distribute, sublicense, and/or sell copies of the Software, and to permit persons to whom the Software is furnished to do so, subject to the following conditions:

The above copyright notice and this permission notice shall be included in all copies or substantial portions of the Software.

THE SOFTWARE IS PROVIDED "AS IS", WITHOUT WARRANTY OF ANY KIND, EXPRESS OR IMPLIED, INCLUDING BUT NOT LIMITED TO THE WARRANTIES OF MERCHANTABILITY, FITNESS FOR A PARTICULAR PURPOSE AND NONINFRINGEMENT. IN NO EVENT SHALL THE AUTHORS OR COPYRIGHT HOLDERS BE LIABLE FOR ANY CLAIM, DAMAGES OR OTHER LIABILITY, WHETHER IN AN ACTION OF CONTRACT, TORT OR OTHERWISE, ARISING FROM, OUT OF OR IN CONNECTION WITH THE SOFTWARE OR THE USE OR OTHER DEALINGS IN THE SOFTWARE.

## RenoDX

MIT License

Copyright (C) 2023 Carlos Lopez

Copyright (C) 2024 Carlos Lopez

Copyright (c) 2024 Carlos Lopez Jr.

Copyright (c) 2025 Carlos Lopez Jr.

Permission is hereby granted, free of charge, to any person obtaining a copy of this software and associated documentation files (the "Software"), to deal in the Software without restriction, including without limitation the rights to use, copy, modify, merge, publish, distribute, sublicense, and/or sell copies of the Software, and to permit persons to whom the Software is furnished to do so, subject to the following conditions:

The above copyright notice and this permission notice shall be included in all copies or substantial portions of the Software.

THE SOFTWARE IS PROVIDED "AS IS", WITHOUT WARRANTY OF ANY KIND, EXPRESS OR IMPLIED, INCLUDING BUT NOT LIMITED TO THE WARRANTIES OF MERCHANTABILITY, FITNESS FOR A PARTICULAR PURPOSE AND NONINFRINGEMENT. IN NO EVENT SHALL THE AUTHORS OR COPYRIGHT HOLDERS BE LIABLE FOR ANY CLAIM, DAMAGES OR OTHER LIABILITY, WHETHER IN AN ACTION OF CONTRACT, TORT OR OTHERWISE, ARISING FROM, OUT OF OR IN CONNECTION WITH THE SOFTWARE OR THE USE OR OTHER DEALINGS IN THE SOFTWARE.

## Academy ACES 2.0

Copyright Contributors to the ACES Project.

Licensed under [Apache-2.0](LICENSES/Apache-2.0.txt).

## ACES 2.0 Contrast LMT

Copyright Contributors to the ACES Project.

Licensed under [Apache-2.0](LICENSES/Apache-2.0.txt).

## CustomToneMappingURP AgX

MIT License

Copyright (c) 2025 Akihiro Noguchi

Permission is hereby granted, free of charge, to any person obtaining a copy of this software and associated documentation files (the "Software"), to deal in the Software without restriction, including without limitation the rights to use, copy, modify, merge, publish, distribute, sublicense, and/or sell copies of the Software, and to permit persons to whom the Software is furnished to do so, subject to the following conditions:

The above copyright notice and this permission notice shall be included in all copies or substantial portions of the Software.

THE SOFTWARE IS PROVIDED "AS IS", WITHOUT WARRANTY OF ANY KIND, EXPRESS OR IMPLIED, INCLUDING BUT NOT LIMITED TO THE WARRANTIES OF MERCHANTABILITY, FITNESS FOR A PARTICULAR PURPOSE AND NONINFRINGEMENT. IN NO EVENT SHALL THE AUTHORS OR COPYRIGHT HOLDERS BE LIABLE FOR ANY CLAIM, DAMAGES OR OTHER LIABILITY, WHETHER IN AN ACTION OF CONTRACT, TORT OR OTHERWISE, ARISING FROM, OUT OF OR IN CONNECTION WITH THE SOFTWARE OR THE USE OR OTHER DEALINGS IN THE SOFTWARE.

The Punchy AgX look adapts `Runtime/Baker/AgX/AgXLook.cs` of the same
project under the same notice; its shadow curve also carries the OpenColorIO
notice below.

## OpenColorIO

BSD-3-Clause

Copyright Contributors to the OpenColorIO Project.

Redistribution and use in source and binary forms, with or without modification, are permitted provided that the following conditions are met:

* Redistributions of source code must retain the above copyright notice, this list of conditions and the following disclaimer.
* Redistributions in binary form must reproduce the above copyright notice, this list of conditions and the following disclaimer in the documentation and/or other materials provided with the distribution.
* Neither the name of the copyright holder nor the names of its contributors may be used to endorse or promote products derived from this software without specific prior written permission.

THIS SOFTWARE IS PROVIDED BY THE COPYRIGHT HOLDERS AND CONTRIBUTORS "AS IS" AND ANY EXPRESS OR IMPLIED WARRANTIES, INCLUDING, BUT NOT LIMITED TO, THE IMPLIED WARRANTIES OF MERCHANTABILITY AND FITNESS FOR A PARTICULAR PURPOSE ARE DISCLAIMED. IN NO EVENT SHALL THE COPYRIGHT HOLDER OR CONTRIBUTORS BE LIABLE FOR ANY DIRECT, INDIRECT, INCIDENTAL, SPECIAL, EXEMPLARY, OR CONSEQUENTIAL DAMAGES (INCLUDING, BUT NOT LIMITED TO, PROCUREMENT OF SUBSTITUTE GOODS OR SERVICES; LOSS OF USE, DATA, OR PROFITS; OR BUSINESS INTERRUPTION) HOWEVER CAUSED AND ON ANY THEORY OF LIABILITY, WHETHER IN CONTRACT, STRICT LIABILITY, OR TORT (INCLUDING NEGLIGENCE OR OTHERWISE) ARISING IN ANY WAY OUT OF THE USE OF THIS SOFTWARE, EVEN IF ADVISED OF THE POSSIBILITY OF SUCH DAMAGE.

## Colour

BSD-3-Clause

Copyright 2013 Colour Developers

The spektrafilm tone mapper's colour-matching functions, illuminant spectra and
colour-space matrices come from Colour 0.4.7
(`https://github.com/colour-science/colour`), in
`third_party/spektrafilm/derived/film-constants.json` and
`src/tonemap/film/FilmData.generated.hpp`, which the films and papers in
`src/tonemap/film/stocks/` reference.

Redistribution and use in source and binary forms, with or without modification, are permitted provided that the following conditions are met:

1. Redistributions of source code must retain the above copyright
   notice, this list of conditions and the following disclaimer.
2. Redistributions in binary form must reproduce the above copyright
   notice, this list of conditions and the following disclaimer in the
   documentation and/or other materials provided with the distribution.
3. Neither the name of the copyright holder nor the names of its
   contributors may be used to endorse or promote products derived from
   this software without specific prior written permission.

THIS SOFTWARE IS PROVIDED BY THE COPYRIGHT HOLDERS AND CONTRIBUTORS "AS IS" AND ANY EXPRESS OR IMPLIED WARRANTIES, INCLUDING, BUT NOT LIMITED TO, THE IMPLIED WARRANTIES OF MERCHANTABILITY AND FITNESS FOR A PARTICULAR PURPOSE ARE DISCLAIMED. IN NO EVENT SHALL THE COPYRIGHT HOLDER OR CONTRIBUTORS BE LIABLE FOR ANY DIRECT, INDIRECT, INCIDENTAL, SPECIAL, EXEMPLARY, OR CONSEQUENTIAL DAMAGES (INCLUDING, BUT NOT LIMITED TO, PROCUREMENT OF SUBSTITUTE GOODS OR SERVICES; LOSS OF USE, DATA, OR PROFITS; OR BUSINESS INTERRUPTION) HOWEVER CAUSED AND ON ANY THEORY OF LIABILITY, WHETHER IN CONTRACT, STRICT LIABILITY, OR TORT (INCLUDING NEGLIGENCE OR OTHERWISE) ARISING IN ANY WAY OUT OF THE USE OF THIS SOFTWARE, EVEN IF ADVISED OF THE POSSIBILITY OF SUCH DAMAGE.

## Polyphony Digital GT7

MIT License

Copyright (c) 2025 Polyphony Digital Inc.

Permission is hereby granted, free of charge, to any person obtaining a copy of this software and associated documentation files (the "Software"), to deal in the Software without restriction, including without limitation the rights to use, copy, modify, merge, publish, distribute, sublicense, and/or sell copies of the Software, and to permit persons to whom the Software is furnished to do so, subject to the following conditions:

The above copyright notice and this permission notice shall be included in all copies or substantial portions of the Software.

THE SOFTWARE IS PROVIDED "AS IS", WITHOUT WARRANTY OF ANY KIND, EXPRESS OR IMPLIED, INCLUDING BUT NOT LIMITED TO THE WARRANTIES OF MERCHANTABILITY, FITNESS FOR A PARTICULAR PURPOSE AND NONINFRINGEMENT. IN NO EVENT SHALL THE AUTHORS OR COPYRIGHT HOLDERS BE LIABLE FOR ANY CLAIM, DAMAGES OR OTHER LIABILITY, WHETHER IN AN ACTION OF CONTRACT, TORT OR OTHERWISE, ARISING FROM, OUT OF OR IN CONNECTION WITH THE SOFTWARE OR THE USE OR OTHER DEALINGS IN THE SOFTWARE.

## Smooth Tetra selective color

Includes work attributed to Juan Pablo Zambrano.

MIT License

Copyright (c) 2023 Thatcher Freeman

Permission is hereby granted, free of charge, to any person obtaining a copy of this software and associated documentation files (the "Software"), to deal in the Software without restriction, including without limitation the rights to use, copy, modify, merge, publish, distribute, sublicense, and/or sell copies of the Software, and to permit persons to whom the Software is furnished to do so, subject to the following conditions:

The above copyright notice and this permission notice shall be included in all copies or substantial portions of the Software.

THE SOFTWARE IS PROVIDED "AS IS", WITHOUT WARRANTY OF ANY KIND, EXPRESS OR IMPLIED, INCLUDING BUT NOT LIMITED TO THE WARRANTIES OF MERCHANTABILITY, FITNESS FOR A PARTICULAR PURPOSE AND NONINFRINGEMENT. IN NO EVENT SHALL THE AUTHORS OR COPYRIGHT HOLDERS BE LIABLE FOR ANY CLAIM, DAMAGES OR OTHER LIABILITY, WHETHER IN AN ACTION OF CONTRACT, TORT OR OTHERWISE, ARISING FROM, OUT OF OR IN CONNECTION WITH THE SOFTWARE OR THE USE OR OTHER DEALINGS IN THE SOFTWARE.

Density and Film Saturation adapt `Effects/Subtractive Saturation.dctl`, the range-contrast,
Density Range, Split Tone and Per Hue Value Mask masks adapt
`Operations/Luminance Qualifier.dctl`, and the Split Tone gains follow
`Effects/LGGO Temperature Tint.dctl`, of the same project under the same notice.

## SweetFX

Color Boost adapts SweetFX's `Shaders/SweetFX/Vibrance.fx`.

The MIT License (MIT)

Copyright (c) 2014 CeeJayDK

Permission is hereby granted, free of charge, to any person obtaining a copy of this software and associated documentation files (the "Software"), to deal in the Software without restriction, including without limitation the rights to use, copy, modify, merge, publish, distribute, sublicense, and/or sell copies of the Software, and to permit persons to whom the Software is furnished to do so, subject to the following conditions:

The above copyright notice and this permission notice shall be included in all copies or substantial portions of the Software.

THE SOFTWARE IS PROVIDED "AS IS", WITHOUT WARRANTY OF ANY KIND, EXPRESS OR IMPLIED, INCLUDING BUT NOT LIMITED TO THE WARRANTIES OF MERCHANTABILITY, FITNESS FOR A PARTICULAR PURPOSE AND NONINFRINGEMENT. IN NO EVENT SHALL THE AUTHORS OR COPYRIGHT HOLDERS BE LIABLE FOR ANY CLAIM, DAMAGES OR OTHER LIABILITY, WHETHER IN AN ACTION OF CONTRACT, TORT OR OTHERWISE, ARISING FROM, OUT OF OR IN CONNECTION WITH THE SOFTWARE OR THE USE OR OTHER DEALINGS IN THE SOFTWARE.

## Oklab gamut clipping

Perceptual saturation's BT.709 bound adapts `compute_max_saturation()` and
`gamut_clip_preserve_chroma()`, and Kinematic's, Dynamic's and 3DCF's Preserve Color
`linear_srgb_to_oklab()`, `oklab_to_linear_srgb()`, `compute_max_saturation()`,
`find_cusp()`, `find_gamut_intersection()`, `gamut_clip_preserve_chroma()` and
`gamut_clip_project_to_L_cusp()`, from
Björn Ottosson's "sRGB gamut clipping",
`posts/gamutclipping/index.html` of <https://github.com/bottosson/bottosson.github.io>
at commit `7561fbab5c8b982020ed212aebb0b8620c44b228`, whose source code is provided
under the MIT license.

Copyright (c) 2021 Björn Ottosson

Permission is hereby granted, free of charge, to any person obtaining a copy of this software and associated documentation files (the "Software"), to deal in the Software without restriction, including without limitation the rights to use, copy, modify, merge, publish, distribute, sublicense, and/or sell copies of the Software, and to permit persons to whom the Software is furnished to do so, subject to the following conditions:

The above copyright notice and this permission notice shall be included in all copies or substantial portions of the Software.

THE SOFTWARE IS PROVIDED "AS IS", WITHOUT WARRANTY OF ANY KIND, EXPRESS OR IMPLIED, INCLUDING BUT NOT LIMITED TO THE WARRANTIES OF MERCHANTABILITY, FITNESS FOR A PARTICULAR PURPOSE AND NONINFRINGEMENT. IN NO EVENT SHALL THE AUTHORS OR COPYRIGHT HOLDERS BE LIABLE FOR ANY CLAIM, DAMAGES OR OTHER LIABILITY, WHETHER IN AN ACTION OF CONTRACT, TORT OR OTHERWISE, ARISING FROM, OUT OF OR IN CONNECTION WITH THE SOFTWARE OR THE USE OR OTHER DEALINGS IN THE SOFTWARE.

## NVIDIA RTX Remix local tone mapping

Local Tone Mapping's exposure fusion adapts NVIDIA RTX Remix's local tonemapper from
<https://github.com/NVIDIAGameWorks/dxvk-remix> (NVIDIAGameWorks/dxvk-remix) at commit
`7a96c4d300859651656444a0f3d5650a7076a909`: the synthetic exposures of
`luminance.comp.slang`, the exposure weights of `exposure_weight.comp.slang`, the blend
of `blend.comp.slang`, the Laplacian blend and its boostLocalContrast weighting of
`blend_laplacian.comp.slang`, the
guided-upsampling window and dark-pixel fade of `final_combine.comp.slang`, the mip
kernel of `generate_mipmap.comp.slang`, the legacy ACES approximation of
`tonemapping.slangh` and the option defaults of `rtx_local_tone_mapping.h`. Those files
are provided under the MIT license.

Copyright (c) 2022-2026, NVIDIA CORPORATION. All rights reserved.

Permission is hereby granted, free of charge, to any person obtaining a copy of this software and associated documentation files (the "Software"), to deal in the Software without restriction, including without limitation the rights to use, copy, modify, merge, publish, distribute, sublicense, and/or sell copies of the Software, and to permit persons to whom the Software is furnished to do so, subject to the following conditions:

The above copyright notice and this permission notice shall be included in all copies or substantial portions of the Software.

THE SOFTWARE IS PROVIDED "AS IS", WITHOUT WARRANTY OF ANY KIND, EXPRESS OR IMPLIED, INCLUDING BUT NOT LIMITED TO THE WARRANTIES OF MERCHANTABILITY, FITNESS FOR A PARTICULAR PURPOSE AND NONINFRINGEMENT. IN NO EVENT SHALL THE AUTHORS OR COPYRIGHT HOLDERS BE LIABLE FOR ANY CLAIM, DAMAGES OR OTHER LIABILITY, WHETHER IN AN ACTION OF CONTRACT, TORT OR OTHERWISE, ARISING FROM, OUT OF OR IN CONNECTION WITH THE SOFTWARE OR THE USE OR OTHER DEALINGS IN THE SOFTWARE.

## Filament

Dithering's noise adapts `triangleNoise` and the channel offsets of
`Dither_TriangleNoiseRGB` from `shaders/src/inline_dithering.fs`, and Color Processing's EVILS
adapts `luminanceScaling` from `filament/src/details/ColorGrading.cpp`, of Filament
(<https://github.com/google/filament>) at commits
`57d1760b7e6ec403304fa27baccdbd26be5f12a8` and
`95f846f183181632922ebd81d78c853d46ffa649`. Filament has no NOTICE file, and
`inline_dithering.fs` carries no notice of its own; Filament's sources name The Android
Open Source Project as their copyright holder.

Copyright (C) 2020 The Android Open Source Project

Licensed under [Apache-2.0](LICENSES/Apache-2.0.txt).

## AMD FidelityFX LPM

Color Processing's LPM adapts the mapping step of `LpmMap` from `ffx-lpm/ffx_lpm.h`, LUMA
PRESERVING MAPPER 1.20200225, of FidelityFX LPM
(<https://github.com/GPUOpen-Effects/FidelityFX-LPM>) at commit
`ed6ecd5b8963d2ec24603809b90ecfa00a1c3614`. That file is provided under the MIT license.

Copyright (c) 2017-2019 Advanced Micro Devices, Inc. All rights reserved.

Permission is hereby granted, free of charge, to any person obtaining a copy of this software and associated documentation files (the "Software"), to deal in the Software without restriction, including without limitation the rights to use, copy, modify, merge, publish, distribute, sublicense, and/or sell copies of the Software, and to permit persons to whom the Software is furnished to do so, subject to the following conditions:

The above copyright notice and this permission notice shall be included in all copies or substantial portions of the Software.

THE SOFTWARE IS PROVIDED "AS IS", WITHOUT WARRANTY OF ANY KIND, EXPRESS OR IMPLIED, INCLUDING BUT NOT LIMITED TO THE WARRANTIES OF MERCHANTABILITY, FITNESS FOR A PARTICULAR PURPOSE AND NONINFRINGEMENT. IN NO EVENT SHALL THE AUTHORS OR COPYRIGHT HOLDERS BE LIABLE FOR ANY CLAIM, DAMAGES OR OTHER LIABILITY, WHETHER IN AN ACTION OF CONTRACT, TORT OR OTHERWISE, ARISING FROM, OUT OF OR IN CONNECTION WITH THE SOFTWARE OR THE USE OR OTHER DEALINGS IN THE SOFTWARE.

## Community Shaders API header

Copyright 2026 FO4CommunityShaders. GPL-3.0-or-later with the Community
Shaders Modding Exception and GPL-3.0 Linking Exception (with Corresponding
Source). The public C header
`third_party/community-shaders/upstream/CommunityShadersAPI.h` is retained byte
for byte from Community Shaders for Fallout 4
(<https://github.com/northaxosky/fallout4-community-shaders>), commit
`1993257ca37021e9180e4b173369aecaf0d69b66`, and compiled into the plugin. The
header carries no copyright notice of its own. See the
[combined terms](LICENSES/LicenseRef-CommunityShaders-GPL-3.0-or-later-with-Exceptions.txt).
