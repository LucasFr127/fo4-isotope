// SPDX-License-Identifier: LicenseRef-FO4Isotope-GPL-3.0-or-later-with-CommonLibF4-Exceptions
// The game's bloom bright pass with its bindings and arithmetic, with Bloom Threshold and Bloom Saturation and in the
// light's own color as far as Soft Glow is on. The game takes its threshold off each channel, so an orange
// lamp glows redder than it is.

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
// The most that light under the game's own threshold is scaled by. Some places scale their bloom by up to 7, which
// would wash out a picture whose darker parts a low Bloom Threshold lets glow too.
static const float kLowLightScale = 0.4f;

// The light past the threshold, blurred down the picture. `lower` is for a threshold under the game's own, `ownColor`
// for Soft Glow.
float3 BrightLight(float2 texcoord, float threshold, bool lower, bool ownColor)
{
    const float upper = lower ? BrightThreshold.x : threshold;
    float3 sum = 0.0f;
    [unroll]
    for (uint index = 0u; index < 15u; ++index)
    {
        // Infinite light would make the color below NaN, which bloom spreads. Negative light, which some
        // glass over bright light leaves, would divide it by nearly nothing.
        const float3 light =
            clamp(Source.Sample(SourceSampler, texcoord + BrightSamples[index].xy).rgb, 0.0f, 65504.0f);
        float3 bright = max(light - upper, 0.0f) * BrightThreshold.y;
        if (lower)
            bright += max(min(light, upper) - threshold, 0.0f) * min(BrightThreshold.y, kLowLightScale);
        if (ownColor)
        {
            const float3 own =
                light * (dot(bright, kBrightLuminance) / max(dot(light, kBrightLuminance), 1.0e-6f));
            bright = lerp(bright, own, Fo4HdrSoftGlow);
        }
        sum += BrightSamples[index].z * bright;
    }
    return sum;
}

float4 main(float4 position : SV_POSITION0, float2 texcoord : TEXCOORD0) : SV_Target0
{
    const float threshold = BrightThreshold.x * (1.0f + Fo4HdrBloomThresholdChange);
    const bool lower = threshold < BrightThreshold.x;
    const bool ownColor = Fo4HdrSoftGlow > 0.0f;
    // With literals, each arm leaves out what its settings do not need. Branches inside the loop take longer.
    float3 sum;
    [branch] if (lower && ownColor)
        sum = BrightLight(texcoord, threshold, true, true);
    else [branch] if (lower)
        sum = BrightLight(texcoord, threshold, true, false);
    else [branch] if (ownColor)
        sum = BrightLight(texcoord, threshold, false, true);
    else
        sum = BrightLight(texcoord, threshold, false, false);
    // With High Precision HDR's bloom image is FP16, which would store a brighter sum as infinite.
    sum = clamp(sum + Fo4HdrBloomSaturationChange * (sum - dot(sum, kBrightLuminance)), 0.0f, 65504.0f);
    return float4(sum, dot(LuminanceSource.Sample(LuminanceSampler, texcoord).rgb, kBrightLuminance));
}
