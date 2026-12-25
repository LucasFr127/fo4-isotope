// SPDX-License-Identifier: LicenseRef-FO4Isotope-GPL-3.0-or-later-with-CommonLibF4-Exceptions
// The averaging steps of the game's blurs, with their bindings, for the picture between its tone map and its
// LUT: one blur direction, or without FO4HDR_BLUR_SAMPLES the quarter-size average before it. The
// game's tone map leaves that picture within 0 to 1. FO4Isotope's leaves it as bright as the scene, where a
// glint of one pixel would outweigh everything round it and blink as a large spot.

Texture2D<float4> Source : register(t0);
SamplerState SourceSampler : register(s0);

// Weighted so, light has its mean in the scale light / (1 + brightest / 1.4). That scale follows the game's
// curve within 0.15 stops from 0.02 to 100.
float WeightOf(float3 light)
{
    return 1.0f / (1.4f + max(max(max(light.r, light.g), light.b), 0.0f));
}

#ifdef FO4HDR_BLUR_SAMPLES
cbuffer BlurConstants : register(b2)
{
    float4 BlurUnused[2];
    // xy is a sample's place from the pixel, z its weight.
    float4 Samples[FO4HDR_BLUR_SAMPLES];
};

float4 main(float4 position : SV_POSITION0, float2 texcoord : TEXCOORD0) : SV_Target0
{
    float3 sum = 0.0f;
    float total = 0.0f;
    float alpha = 0.0f;
    [unroll]
    for (uint index = 0u; index < FO4HDR_BLUR_SAMPLES; ++index)
    {
        const float4 light = Source.Sample(SourceSampler, texcoord + Samples[index].xy);
        const float weight = Samples[index].z * WeightOf(light.rgb);
        sum += weight * light.rgb;
        total += weight;
        alpha += Samples[index].z * light.a;
    }
    return float4(sum / max(total, 1.0e-6f), alpha);
}
#else
cbuffer DownsampleConstants : register(b2)
{
    float4 DownsampleUnused[4];
    // xy is the share of the source that is drawn.
    float4 SourceShare;
    float4 SourceUnused[2];
    // xy is one texel of the source, z the result's alpha.
    float4 SourceTexel;
    // xy is a sample's place from the pixel in texels, z its weight.
    float4 Samples[4];
};

// The game counts a texel that is no finite number as no light.
float3 Finite(float3 light)
{
    return (asuint(light) & 0x7f800000u) == 0x7f800000u ? 0.0f : light;
}

float4 main(float4 position : SV_POSITION0, float2 texcoord : TEXCOORD0) : SV_Target0
{
    float2 size;
    Source.GetDimensions(size.x, size.y);
    float3 sum = 0.0f;
    float total = 0.0f;
    [unroll]
    for (uint index = 0u; index < 4u; ++index)
    {
        // The game samples between four texels. Each needs its own weight, so they are read one by one.
        const float2 place =
            (Samples[index].xy * SourceTexel.xy + texcoord) * SourceShare.xy * size - 0.5f;
        const float2 part = frac(place);
        [unroll]
        for (uint corner = 0u; corner < 4u; ++corner)
        {
            const float2 step = float2(corner & 1u, corner >> 1u);
            const float2 texel = clamp(floor(place) + step, 0.0f, size - 1.0f);
            const float3 light = Finite(Source.Load(int3(texel, 0)).rgb);
            const float2 share = lerp(1.0f - part, part, step);
            const float weight = Samples[index].z * share.x * share.y * WeightOf(light);
            sum += weight * light;
            total += weight;
        }
    }
    return float4(sum / max(total, 1.0e-6f), SourceTexel.z);
}
#endif
