// SPDX-License-Identifier: LicenseRef-FO4Isotope-GPL-3.0-or-later-with-CommonLibF4-Exceptions

// Stands in for the game's eye adaptation step: a weighted reading of t0, and t1 moved toward it by a share.

cbuffer Step : register(b2)
{
    float4 Unused;
    float4 Share;
    float4 UnusedToo[5];
    float4 Texel;
    float4 Samples[16];
};

SamplerState MeterSampler : register(s0);
Texture2D<float4> Meter : register(t0);
Texture2D<float4> Kept : register(t1);

float4 main(float4 position : SV_Position, float4 texcoord : TEXCOORD0) : SV_Target0
{
    float reading = 0.0f;
    [loop]
    for (uint index = 0u; index < 16u; ++index)
    {
        const float light = Meter.SampleLevel(MeterSampler, texcoord.xy + Samples[index].xy * Texel.xy, 0.0f).x;
        const bool finite = (asuint(light) & 0x7f800000u) != 0x7f800000u;
        reading += finite ? light * Samples[index].z : 0.0f;
    }
    const float kept = Kept.Load(int3(0, 0, 0)).x;
    return float4((kept + (reading - kept) * Share.z).xxx, Texel.z);
}
