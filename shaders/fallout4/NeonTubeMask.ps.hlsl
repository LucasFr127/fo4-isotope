// SPDX-License-Identifier: LicenseRef-FO4Isotope-GPL-3.0-or-later-with-CommonLibF4-Exceptions
// Marks the pixels of one neon draw with its number, and with where the view enters its nearest solid and where it
// leaves it.

#include "NeonTubeConstants.hlsli"

// The highest value of either number stays, which is the last draw's nearest one.
float2 Mark(float viewDepth, bool enters)
{
    const float mark = NeonDraw + NeonNearness(viewDepth);
    return enters ? float2(mark, 0.0f) : float2(0.0f, mark);
}

#ifdef FO4HDR_TEXTURED
Texture2D<float4> NeonTexture : register(t0);
SamplerState NeonSampler : register(s0);

float2 main(float4 position : SV_POSITION0, float4 texcoord : TEXCOORD0) : SV_Target0
{
    if (!ShowsTube(NeonTexture.Sample(NeonSampler, texcoord.xy))) discard;
    return Mark(position.w, true);
}
#else
float2 main(float4 position : SV_POSITION0, bool isFront : SV_IsFrontFace) : SV_Target0
{
    return Mark(position.w, isFront || NeonIsSolid == 0u);
}
#endif
