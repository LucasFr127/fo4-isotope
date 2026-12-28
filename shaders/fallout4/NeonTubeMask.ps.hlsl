// SPDX-License-Identifier: LicenseRef-FO4Isotope-GPL-3.0-or-later-with-CommonLibF4-Exceptions
// Marks the pixels of one neon draw with its number.

#include "NeonTubeConstants.hlsli"

#ifdef FO4HDR_TEXTURED
Texture2D<float4> NeonTexture : register(t0);
SamplerState NeonSampler : register(s0);

uint main(float4 position : SV_POSITION0, float4 texcoord : TEXCOORD0) : SV_Target0
{
    if (!ShowsTube(NeonTexture.Sample(NeonSampler, texcoord.xy))) discard;
    return NeonDraw;
}
#else
uint main() : SV_Target0
{
    return NeonDraw;
}
#endif
