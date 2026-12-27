// SPDX-License-Identifier: Apache-2.0
// SPDX-FileCopyrightText: Copyright The Android Open Source Project
//
// Upstream: google/filament@57d1760b7e6ec403304fa27baccdbd26be5f12a8/shaders/src/common_math.glsl
// Source SHA-256:
// f15caab377d3af920707f24df5647b6bcfab42b8b08a090186841c5003d8e788.
// The source file has no header; Filament's sources name this copyright holder.
// Modified by FO4Isotope: interleavedGradientNoise, ported from GLSL to HLSL with the
// source constants.
#ifndef FO4HDR_GRADIENT_NOISE
#define FO4HDR_GRADIENT_NOISE

// Jorge Jimenez's interleaved gradient noise (2014), in [0, 1). The position is in pixels,
// not normalized.
float Fo4HdrGradientNoise(float2 position)
{
    const float3 magic = float3(0.06711056f, 0.00583715f, 52.9829189f);
    return frac(magic.z * frac(dot(position, magic.xy)));
}

#endif
