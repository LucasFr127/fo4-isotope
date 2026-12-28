// SPDX-License-Identifier: LicenseRef-FO4Isotope-GPL-3.0-or-later-with-CommonLibF4-Exceptions
// Film grain on the picture of an upscaler that ran after SDR's LUT pass: main writes the picture with its grain, and
// mainLayer the grain alone, as a layer whose color the upscaler adds to its picture and whose alpha it takes away.

#include "../fallout4/LiveSettingsConstants.hlsli"
#include "../fallout4/FilmGrain.hlsli"

// The upscaler's picture or, for the layer, the smaller one that it took.
Texture2D<float4> Picture : register(t7);
Texture2D<float4> Fo4HdrFilmGrainSheet : register(t17);
SamplerState PictureSampler : register(s7);

float4 main(float4 position : SV_Position) : SV_Target0
{
    const float4 picture = Picture.Load(int3(position.xy, 0));
    return float4(Fo4HdrGrainCodes(Fo4HdrFilmGrainSheet, picture.rgb, uint2(position.xy),
        Fo4HdrFilmGrainOffset, Fo4HdrFilmGrainScale), picture.a);
}

float Largest(float3 value)
{
    return max(value.r, max(value.g, value.b));
}

float4 mainLayer(float4 position : SV_Position, float2 texcoord : TEXCOORD0) : SV_Target0
{
    const float3 codes = Picture.SampleLevel(PictureSampler, texcoord, 0.0f).rgb;
    const float3 strength = Fo4HdrGrainStrength(Fo4HdrFilmGrainSheet, codes) * Fo4HdrFilmGrainScale;
    const float3 noise = Fo4HdrGrainNoise(Fo4HdrFilmGrainSheet, uint2(position.xy) + Fo4HdrFilmGrainOffset);
    // One alpha darkens all three channels, and the color gives the brighter ones back from the smaller picture,
    // without its finest detail. So a channel that is much darker than the brightest gets no larger share of grain.
    const float3 limit = codes * (Largest(strength) / max(Largest(codes), 1.0f / 255.0f));
    const float3 grain = clamp(noise * strength, -limit, limit);
    // The 8-bit target holds this alpha exactly, and the color makes up for rounding it up.
    const float alpha = ceil(saturate(Largest(-grain / max(codes, 1.0e-6f))) * 255.0f - 0.01f) / 255.0f;
    return float4(grain + codes * alpha, alpha);
}
