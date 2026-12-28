// SPDX-License-Identifier: LicenseRef-FO4Isotope-GPL-3.0-or-later-with-CommonLibF4-Exceptions
#ifndef FO4HDR_HALVED_IMAGE_HLSLI
#define FO4HDR_HALVED_IMAGE_HLSLI

// A texel of an image of half the size, by Jimenez' filter (Next Generation Post Processing in Call of Duty: Advanced
// Warfare, SIGGRAPH 2014): 13 bilinear reads, which keep small lights from shimmering. `center` and `reach` are the
// texel's middle and size as places in the finer image, and no read goes past `last`.
float4 Fo4HdrHalved(Texture2D<float4> finer, SamplerState linearClamp, float2 center, float2 reach, float2 last)
{
    float4 inner = 0.0f, edges = 0.0f, corners = 0.0f;
    [unroll]
    for (int index = 0; index < 4; ++index)
    {
        const float2 corner = float2(index % 2, index / 2) * 2.0f - 1.0f;
        const float2 edge = index < 2 ? float2(corner.x, 0.0f) : float2(0.0f, index == 2 ? -1.0f : 1.0f);
        inner += finer.SampleLevel(linearClamp, min(center + 0.5f * corner * reach, last), 0.0f);
        corners += finer.SampleLevel(linearClamp, min(center + corner * reach, last), 0.0f);
        edges += finer.SampleLevel(linearClamp, min(center + edge * reach, last), 0.0f);
    }
    return 0.125f * (finer.SampleLevel(linearClamp, center, 0.0f) + inner) + 0.0625f * edges + 0.03125f * corners;
}

#endif
