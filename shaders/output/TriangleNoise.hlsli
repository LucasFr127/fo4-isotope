// SPDX-License-Identifier: Apache-2.0
// SPDX-FileCopyrightText: Copyright The Android Open Source Project
//
// Upstream: google/filament@57d1760b7e6ec403304fa27baccdbd26be5f12a8/shaders/src/inline_dithering.fs
// Source SHA-256:
// 508df201537e952829f7830e3e2328ea6d75dfdbcadbc8c1beae3a9ae6f49549.
// The source file has no header; Filament's sources name this copyright holder.
// Modified by FO4Isotope: triangleNoise and the channel offsets of
// Dither_TriangleNoiseRGB, ported from GLSL to HLSL with the source constants and
// without the temporal offset, plus a uniform noise that keeps the first of the two
// hash terms.
#ifndef FO4HDR_TRIANGLE_NOISE
#define FO4HDR_TRIANGLE_NOISE

// The hash both noises share; n is a coordinate normalized to [0, 1].
float Fo4HdrNoiseHash(float2 n)
{
    n = frac(n * float2(5.3987f, 5.4421f));
    n += dot(n.yx, n.xy + float2(21.5351f, 14.3137f));
    return n.x * n.y;
}

// Triangular noise in [-1, 1).
float Fo4HdrTriangleNoise(float2 n)
{
    const float xy = Fo4HdrNoiseHash(n);
    return frac(xy * 95.4307f) + frac(xy * 75.04961f) - 1.0f;
}

float3 Fo4HdrTriangleNoiseRgb(float2 n)
{
    return float3(Fo4HdrTriangleNoise(n), Fo4HdrTriangleNoise(n + 0.1337f),
        Fo4HdrTriangleNoise(n + 0.3141f));
}

// Uniform noise in [0, 1), with the same channel offsets.
float3 Fo4HdrUniformNoiseRgb(float2 n)
{
    return frac(float3(Fo4HdrNoiseHash(n), Fo4HdrNoiseHash(n + 0.1337f),
        Fo4HdrNoiseHash(n + 0.3141f)) * 95.4307f);
}

#endif
