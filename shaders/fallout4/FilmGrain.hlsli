// SPDX-License-Identifier: LicenseRef-FO4Isotope-GPL-3.0-or-later-with-CommonLibF4-Exceptions
#ifndef FO4HDR_FILM_GRAIN_HLSLI
#define FO4HDR_FILM_GRAIN_HLSLI

// The pixels over which one copy of the noise tile fades into the next.
static const uint kFo4HdrGrainFade = 8u;

// The noise tile covers the picture in copies. This is one of them, moved by a hash of its place.
float3 Fo4HdrGrainCopy(Texture2D<float4> sheet, uint2 position, uint2 copy)
{
    uint mixed = copy.x * 0x9E3779B1u + copy.y * 0x85EBCA77u;
    mixed = (mixed ^ (mixed >> 15u)) * 0xC2B2AE3Du;
    return sheet.Load(int3((position + uint2(mixed >> 24u, mixed >> 16u)) & 255u, 0)).rgb;
}

// Copies that are all alike would show large grain repeating every 256 pixels, and a straight edge
// between two that are not would show as well.
float3 Fo4HdrGrainNoise(Texture2D<float4> sheet, uint2 position)
{
    const uint2 copy = position >> 8u;
    const uint2 inside = position & 255u;
    float3 noise = Fo4HdrGrainCopy(sheet, position, copy);
    [branch] if (any(inside < kFo4HdrGrainFade))
    {
        // A sine and a cosine keep the grain as strong where two copies mix.
        float2 here, before;
        sincos(min((inside + 0.5f) / kFo4HdrGrainFade, 1.0f) * 1.57079633f, here, before);
        noise = here.y * (here.x * noise + before.x * Fo4HdrGrainCopy(sheet, position, copy - uint2(1u, 0u))) +
            before.y * (here.x * Fo4HdrGrainCopy(sheet, position, copy - uint2(0u, 1u)) +
                before.x * Fo4HdrGrainCopy(sheet, position, copy - 1u));
    }
    return noise;
}

float3 Fo4HdrGrainStrength(Texture2D<float4> sheet, float3 codes)
{
    const int3 entry = int3(codes * 255.0f + 0.5f);
    return float3(sheet.Load(int3(entry.r, 256, 0)).r,
        sheet.Load(int3(entry.g, 256, 0)).g, sheet.Load(int3(entry.b, 256, 0)).b);
}

// Grain for gamma 2.2 display codes in [0, 1], from a sheet that include/FO4Isotope/tonemap/
// FilmGrain.hpp describes. Black and codes past the film print's white have no strength, so they
// stay exact.
float3 Fo4HdrGrainCodes(Texture2D<float4> sheet, float3 codes, uint2 pixel, uint2 offset, float scale)
{
    const float3 noise = Fo4HdrGrainNoise(sheet, pixel + offset);
    return saturate(codes + noise * Fo4HdrGrainStrength(sheet, codes) * scale);
}

// The same grain on linear light, whose codes are relative to `peak`. An upscaler can leave light
// past the peak or below zero, which no code holds, so only the grain's ratio reaches the light.
float3 Fo4HdrGrainLight(
    Texture2D<float4> sheet, float3 light, float peak, uint2 pixel, uint2 offset, float scale)
{
    const float3 codes = pow(saturate(light / peak), 1.0f / 2.2f);
    const float3 grained = Fo4HdrGrainCodes(sheet, codes, pixel, offset, scale);
    return codes > 0.0f ? light * pow(grained / max(codes, 1.0e-6f), 2.2f) : light;
}

#endif
