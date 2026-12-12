// SPDX-License-Identifier: MIT
// Copyright (c) 2025 Carlos Lopez Jr.
// Upstream: clshortfuse/renodx@9ac0ad2f0e4a7a28fcdd0c0ece912b5ac4772e27/src/games/fallout4/13_gamedof_0x83660755.ps_5_0.hlsl
// Whole-file adaptation for FO4Isotope. Modification: Distance Blur Strength from b13
// scales the blend's weight, which a raised strength takes no further than the blurred
// image or the game's own weight, where the source scales it unbounded; the decompiled
// register steps are named.
// See THIRD_PARTY_NOTICES.md.

#include "LiveSettingsConstants.hlsli"

Texture2D<float4> t2 : register(t2);  // depth

Texture2D<float4> t1 : register(t1);  // blur

Texture2D<float4> t0 : register(t0);  // render

SamplerState s2_s : register(s2);

SamplerState s1_s : register(s1);

SamplerState s0_s : register(s0);

cbuffer cb2 : register(b2) {
  float4 cb2[4];
}

void main(float4 v0 : SV_POSITION0, float2 v1 : TEXCOORD0, out float4 o0 : SV_Target0)
{
    const float inverseDepth = 1.0f - t2.Sample(s2_s, v1.xy).x;
    const float distance = cb2[2].w / (inverseDepth * cb2[2].z + cb2[2].y);
    float amount = cb2[1].x * saturate((distance - cb2[0].z) / cb2[0].y);
    // With cb2[1].w set, the far plane stays sharp.
    if (cb2[1].w != 0.0f && !(inverseDepth > 9.99999975e-06f)) amount = 0.0f;
    const float weight = min(amount * (1.0f + Fo4HdrDistanceBlurChange), max(amount, 1.0f));
    o0 = lerp(t0.Sample(s0_s, v1.xy), t1.Sample(s1_s, cb2[3].zw * v1.xy), weight);
}
