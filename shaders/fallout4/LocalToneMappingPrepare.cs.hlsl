// SPDX-License-Identifier: MIT
// Copyright (c) 2022-2026, NVIDIA CORPORATION. All rights reserved.
// Upstream: NVIDIAGameWorks/dxvk-remix@7a96c4d300859651656444a0f3d5650a7076a909/src/dxvk/shaders/rtx/pass/local_tonemap/luminance.comp.slang
// and exposure_weight.comp.slang, MIT.
// Modification: one pass takes the mean luminance of the game's exposed scene per block of
// pixels, skipping pixels the tone map leaves unexposed unless a block holds nothing else,
// and makes the three exposures and their weights from it, each exposure reaching only as
// far as the previous frames measured (LocalToneMappingStatistics.hlsli, project code), whose
// region statistics it also records; each block's reads are issued before any is used. See
// THIRD_PARTY_NOTICES.md for the retained MIT permission text.
#include "LocalToneMappingPass.hlsli"
#include "LocalToneMappingStatistics.hlsli"

// The side of a guide block in pixels. The build compiles one program per side, and the
// renderer picks the side that gives the base about 360 rows, so the stage covers the same
// share of the picture at every render size.
#ifndef FO4HDR_LOCAL_TONE_MAPPING_BLOCK
#define FO4HDR_LOCAL_TONE_MAPPING_BLOCK 4
#endif
static const uint kBlockPixels = FO4HDR_LOCAL_TONE_MAPPING_BLOCK * FO4HDR_LOCAL_TONE_MAPPING_BLOCK;

Texture2D<float4> Fo4HdrScene : register(t0);
Texture2D<float4> Fo4HdrMeasuredExposure : register(t1);
Texture2D<float4> Fo4HdrSceneTag : register(t2);
// The highlight reach of each tile of base texels, then one more row whose first texel
// holds the frame's shadow reach.
Texture2D<float> Fo4HdrBrackets : register(t3);
// Clamps, as the single tag reads do; read from a block side of 4 up.
SamplerState Fo4HdrTagSampler : register(s0);
RWTexture2D<float> Fo4HdrBaseLuminance : register(u0);
RWTexture2D<float4> Fo4HdrExposures : register(u1);
RWTexture2D<float4> Fo4HdrWeights : register(u2);
RWTexture2D<uint> Fo4HdrStatistics : register(u3);
RWTexture2D<uint> Fo4HdrTiles : register(u4);

// The tone map's bounded exposure with Exposure EV, or 0 when the game's inputs are not usable.
float GameExposure()
{
    const float exposure =
        Fo4HdrLocalToneMappingGameExposure(Fo4HdrLocalToneMappingMeasured(Fo4HdrMeasuredExposure)) *
        Fo4HdrLocalToneMappingSceneExposure;
    return Fo4HdrLocalToneMappingFinite(exposure) && exposure > 0.0f ? exposure : 0.0f;
}

// The tags of a block's pixels, row by row. Four tags a gather take nearly half off the pass
// at a block side of 4 on an RTX 5060 Laptop GPU; under it, single reads are as fast or
// faster. A gather lines up only with tags the size of the scene.
void BlockTags(uint2 first, uint2 size, uint2 tagSize, out float tags[kBlockPixels])
{
#if FO4HDR_LOCAL_TONE_MAPPING_BLOCK >= 4
    [branch]
    if (all(tagSize == size))
    {
        [unroll]
        for (uint y = 0u; y < FO4HDR_LOCAL_TONE_MAPPING_BLOCK; y += 2u)
        {
            [unroll]
            for (uint x = 0u; x < FO4HDR_LOCAL_TONE_MAPPING_BLOCK; x += 2u)
            {
                // At the corner four pixels share, in row order.
                const float4 four = Fo4HdrSceneTag.GatherAlpha(
                    Fo4HdrTagSampler, (float2(first + uint2(x, y)) + 1.0f) / float2(size)).wzxy;
                [unroll]
                for (uint part = 0u; part < 4u; ++part)
                {
                    const uint2 pixel = uint2(x, y) + uint2(part % 2u, part / 2u);
                    // An odd side leaves the last gathers half outside the block.
                    if (all(pixel < FO4HDR_LOCAL_TONE_MAPPING_BLOCK))
                        tags[pixel.y * FO4HDR_LOCAL_TONE_MAPPING_BLOCK + pixel.x] = four[part];
                }
            }
        }
    }
    else
#endif
    {
        [unroll]
        for (uint index = 0u; index < kBlockPixels; ++index)
        {
            const uint2 pixel =
                first + uint2(index % FO4HDR_LOCAL_TONE_MAPPING_BLOCK, index / FO4HDR_LOCAL_TONE_MAPPING_BLOCK);
            tags[index] = Fo4HdrSceneTag.Load(int3(min(pixel * tagSize / size, tagSize - 1u), 0)).w;
        }
    }
}

// The guide of the block of pixels at a base texel. Every scene and tag read is issued
// before any is used, with selects in place of branches: a tag read that waited on its scene
// read made the pass several times slower on high-latency GPUs. Pixels past the drawn
// region are not counted: under dynamic resolution the scene holds stale pixels there.
float BlockBase(uint2 texel)
{
    uint width, height, tagWidth, tagHeight;
    Fo4HdrScene.GetDimensions(width, height);
    Fo4HdrSceneTag.GetDimensions(tagWidth, tagHeight);
    const uint2 first = texel * FO4HDR_LOCAL_TONE_MAPPING_BLOCK;
    float tags[kBlockPixels];
    BlockTags(first, uint2(width, height), uint2(tagWidth, tagHeight), tags);
    float sum = 0.0f;
    float taggedSum = 0.0f;
    float count = 0.0f;
    float taggedCount = 0.0f;
    [unroll]
    for (uint dy = 0u; dy < FO4HDR_LOCAL_TONE_MAPPING_BLOCK; ++dy)
    {
        [unroll]
        for (uint dx = 0u; dx < FO4HDR_LOCAL_TONE_MAPPING_BLOCK; ++dx)
        {
            const uint2 pixel = first + uint2(dx, dy);
            const float luminance = Fo4HdrLocalToneMappingLuminance(Fo4HdrScene.Load(int3(pixel, 0)).rgb);
            const bool tagged = Fo4HdrLocalToneMappingTagged(tags[dy * FO4HDR_LOCAL_TONE_MAPPING_BLOCK + dx]);
            const bool counted =
                all(pixel < Fo4HdrLocalToneMappingRegion) && Fo4HdrLocalToneMappingFinite(luminance);
            const float value = counted ? max(luminance, 0.0f) : 0.0f;
            const float exposed = counted && !tagged ? 1.0f : 0.0f;
            const float kept = counted && tagged ? 1.0f : 0.0f;
            sum += exposed * value;
            count += exposed;
            taggedSum += kept * value;
            taggedCount += kept;
        }
    }
    // The tone map leaves tagged pixels unexposed, so a block of nothing else reads at their
    // own luminance rather than as black.
    float base = taggedCount > 0.0f ? taggedSum / taggedCount : 0.0f;
    if (count > 0.0f)
        base = sum / count * GameExposure();
    return base;
}

// The highlight reach at a base texel, between the centres of its four nearest tiles.
float HighlightReach(uint2 texel)
{
    uint width, height;
    Fo4HdrBrackets.GetDimensions(width, height);
    const float2 position = (float2(texel) + 0.5f) / float(Fo4HdrLocalToneMappingTileTexels) - 0.5f;
    const float2 origin = floor(position);
    const float2 t = position - origin;
    // The last row is the shadow reach's.
    const int2 maximum = int2(width, height) - int2(1, 2);
    const int2 p0 = clamp(int2(origin), 0, maximum);
    const int2 p1 = clamp(int2(origin) + 1, 0, maximum);
    const float top = lerp(Fo4HdrBrackets.Load(int3(p0.x, p0.y, 0)), Fo4HdrBrackets.Load(int3(p1.x, p0.y, 0)), t.x);
    const float bottom = lerp(Fo4HdrBrackets.Load(int3(p0.x, p1.y, 0)), Fo4HdrBrackets.Load(int3(p1.x, p1.y, 0)), t.x);
    return lerp(top, bottom, t.y);
}

// The frame's shadow reach, in the first texel of the brackets' last row.
float ShadowReach()
{
    uint width, height;
    Fo4HdrBrackets.GetDimensions(width, height);
    return Fo4HdrBrackets.Load(int3(0, height - 1u, 0));
}

[numthreads(8, 8, 1)]
void main(uint3 id : SV_DispatchThreadID, uint3 local : SV_GroupThreadID, uint index : SV_GroupIndex)
{
    Fo4HdrLocalToneMappingClearRegions(index);
    uint baseWidth, baseHeight;
    Fo4HdrBaseLuminance.GetDimensions(baseWidth, baseHeight);
    const float midGrey = Fo4HdrLocalToneMappingMidGrey(Fo4HdrLocalToneMappingMeasured(Fo4HdrMeasuredExposure));
    float base = 0.0f;
    [branch]
    if (id.x < baseWidth && id.y < baseHeight)
    {
        base = BlockBase(id.xy);
        // The settings cap the reach the previous frames measured, a lowered one at once.
        const float2 reach = min(float2(ShadowReach(), HighlightReach(id.xy)),
            float2(Fo4HdrLocalToneMappingShadowExposureEv, Fo4HdrLocalToneMappingHighlightExposureEv));
        const float proxyBase = base * Fo4HdrLocalToneMappingAnchoredExposure(midGrey);
        const float3 lumas = float3(
            Fo4HdrLocalToneMappingProxy(proxyBase * exp2(-reach.y)),
            Fo4HdrLocalToneMappingProxy(proxyBase),
            Fo4HdrLocalToneMappingProxy(proxyBase * exp2(reach.x)));
        Fo4HdrBaseLuminance[id.xy] = base;
        Fo4HdrExposures[id.xy] = float4(lumas, 1.0f);
        Fo4HdrWeights[id.xy] = float4(Fo4HdrLocalToneMappingWeights(lumas), 1.0f);
    }
    const Fo4HdrLocalToneMappingThread thread = {index, local.xy, id.xy, midGrey};
    Fo4HdrLocalToneMappingRecordRegions(Fo4HdrStatistics, Fo4HdrTiles, thread, uint2(baseWidth, baseHeight), base);
}
