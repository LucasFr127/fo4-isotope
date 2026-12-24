// SPDX-License-Identifier: LicenseRef-FO4Isotope-GPL-3.0-or-later-with-CommonLibF4-Exceptions
// The game's bloom bright pass with its bindings and arithmetic, in the light's own color as far as Soft
// Glow is on. The game takes its threshold off each channel, so an orange lamp glows redder
// than it is.

#include "LiveSettingsConstants.hlsli"

Texture2D<float4> Source : register(t0);
Texture2D<float4> LuminanceSource : register(t1);
SamplerState SourceSampler : register(s0);
SamplerState LuminanceSampler : register(s1);

cbuffer BrightPassConstants : register(b2)
{
    // x is what each channel loses, y the scale of what is left.
    float4 BrightThreshold;
    float4 BrightPassUnused;
    // xy is a sample's place from the pixel, z its weight.
    float4 BrightSamples[16];
};

static const float3 kBrightLuminance = float3(0.2125f, 0.7154f, 0.0721f);

float4 main(float4 position : SV_POSITION0, float2 texcoord : TEXCOORD0) : SV_Target0
{
    float3 sum = 0.0f;
    [unroll]
    for (uint index = 0u; index < 15u; ++index)
    {
        // Infinite light would make the color below NaN, which bloom spreads. Negative light, which some
        // glass over bright light leaves, would divide it by nearly nothing.
        const float3 light =
            clamp(Source.Sample(SourceSampler, texcoord + BrightSamples[index].xy).rgb, 0.0f, 65504.0f);
        const float3 bright = max(light - BrightThreshold.x, 0.0f) * BrightThreshold.y;
        const float3 own =
            light * (dot(bright, kBrightLuminance) / max(dot(light, kBrightLuminance), 1.0e-6f));
        sum += BrightSamples[index].z * lerp(bright, own, Fo4HdrSoftGlow);
    }
    return float4(sum, dot(LuminanceSource.Sample(LuminanceSampler, texcoord).rgb, kBrightLuminance));
}
