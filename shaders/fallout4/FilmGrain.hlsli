// SPDX-License-Identifier: LicenseRef-FO4Isotope-GPL-3.0-or-later-with-CommonLibF4-Exceptions
#ifndef FO4HDR_FILM_GRAIN_HLSLI
#define FO4HDR_FILM_GRAIN_HLSLI

// Grain for gamma 2.2 display codes in [0, 1], from a sheet that include/FO4Isotope/tonemap/
// FilmGrain.hpp describes. Black and codes past the film print's white have no strength, so they
// stay exact.
float3 Fo4HdrGrainCodes(Texture2D<float4> sheet, float3 codes, uint2 pixel, uint2 offset, float scale)
{
    const float3 noise = sheet.Load(int3((pixel + offset) & 255u, 0)).rgb;
    const int3 entry = int3(codes * 255.0f + 0.5f);
    const float3 strength = float3(sheet.Load(int3(entry.r, 256, 0)).r,
        sheet.Load(int3(entry.g, 256, 0)).g, sheet.Load(int3(entry.b, 256, 0)).b);
    return saturate(codes + noise * strength * scale);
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
