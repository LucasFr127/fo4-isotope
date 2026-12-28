// SPDX-License-Identifier: LicenseRef-FO4Isotope-GPL-3.0-or-later-with-CommonLibF4-Exceptions
// Marks the pixels of one neon draw with its number.

#include "NeonTubeConstants.hlsli"

struct NeonMark
{
    uint number : SV_Target0;
    // Bound only while something reads it. The highest value stays, which is the last draw's nearest part.
    float nearest : SV_Target1;
};

NeonMark Mark(float viewDepth)
{
    NeonMark mark;
    mark.number = NeonDraw;
    mark.nearest = NeonDraw + NeonNearness(viewDepth);
    return mark;
}

#ifdef FO4HDR_TEXTURED
Texture2D<float4> NeonTexture : register(t0);
SamplerState NeonSampler : register(s0);

NeonMark main(float4 position : SV_POSITION0, float4 texcoord : TEXCOORD0)
{
    if (!ShowsTube(NeonTexture.Sample(NeonSampler, texcoord.xy))) discard;
    return Mark(position.w);
}
#else
NeonMark main(float4 position : SV_POSITION0)
{
    return Mark(position.w);
}
#endif
