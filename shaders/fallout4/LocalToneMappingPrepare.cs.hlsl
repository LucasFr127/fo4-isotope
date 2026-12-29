// SPDX-License-Identifier: MIT
// Copyright (c) 2022-2026, NVIDIA CORPORATION. All rights reserved.
// Upstream: NVIDIAGameWorks/dxvk-remix@7a96c4d300859651656444a0f3d5650a7076a909/src/dxvk/shaders/rtx/pass/local_tonemap/luminance.comp.slang
// and exposure_weight.comp.slang, MIT.
// Modification: one pass takes the mean luminance of the game's exposed scene per block of
// pixels, skipping pixels the tone map leaves unexposed unless a block holds nothing else,
// and makes the three exposures and their weights from it, each exposure reaching only as
// far as the previous frames measured (LocalToneMappingStatistics.hlsli, project code), whose
// region statistics it also records; each block's reads are issued before any is used. A second
// build also collects Halation's light, project code. See THIRD_PARTY_NOTICES.md for the retained
// MIT permission text.
#include "LocalToneMappingPass.hlsli"
#include "LocalToneMappingStatistics.hlsli"

// The side of a guide block in pixels. The build compiles one program per side, and the
// renderer picks the side by the size of the scene, so the stage covers about the same share
// of the picture at every one.
#ifndef FO4HDR_LOCAL_TONE_MAPPING_BLOCK
#define FO4HDR_LOCAL_TONE_MAPPING_BLOCK 4
#endif
static const uint kBlockPixels = FO4HDR_LOCAL_TONE_MAPPING_BLOCK * FO4HDR_LOCAL_TONE_MAPPING_BLOCK;

// The build that draws while Halation is on. It writes the same guide, so Halation needs no read
// of the scene of its own.
#ifndef FO4HDR_HALATION
#define FO4HDR_HALATION 0
#endif

// The build for a scene whose average of every 4 by 4 pixels the game has just made for its bloom. Its
// blocks are one texel of that average, or two by two.
#ifndef FO4HDR_SCENE_AVERAGE
#define FO4HDR_SCENE_AVERAGE 0
#endif

Texture2D<float4> Fo4HdrScene : register(t0);
Texture2D<float4> Fo4HdrMeasuredExposure : register(t1);
Texture2D<float4> Fo4HdrSceneTag : register(t2);
// The highlight reach of each tile of base texels, then the frame's rows, of which the first
// holds its shadow reach.
Texture2D<float> Fo4HdrBrackets : register(t3);
#if FO4HDR_SCENE_AVERAGE
Texture2D<float4> Fo4HdrSceneAverage : register(t4);
#endif
// Clamps, as the single tag reads do; read from a block side of 4 up.
SamplerState Fo4HdrLinearClamp : register(s0);
RWTexture2D<float> Fo4HdrBaseLuminance : register(u0);
RWTexture2D<float4> Fo4HdrExposures : register(u1);
RWTexture2D<float4> Fo4HdrWeights : register(u2);
RWTexture2D<uint> Fo4HdrStatistics : register(u3);
RWTexture2D<uint> Fo4HdrTiles : register(u4);
#if FO4HDR_HALATION
// What a block gives the grid points at its corners, in two film layers each: the left and right
// ends of its upper edge, then of its lower. Every pixel is shared between the four corners by
// its distance, because plain block means make the glow of small lights shimmer as the camera moves.
RWTexture2D<float4> Fo4HdrHalationUpper : register(u5);
RWTexture2D<float4> Fo4HdrHalationLower : register(u6);
// The exposed luminance most of a block's light has, at which that light takes its local gain: a
// lamp smaller than the block gets no lift from the dark round it. Then the share of the light that
// takes one, which is all but the Pip-Boy's screen's.
RWTexture2D<float2> Fo4HdrHalationSource : register(u7);
#endif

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
                    Fo4HdrLinearClamp, (float2(first + uint2(x, y)) + 1.0f) / float2(size)).wzxy;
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

// The guide of a block from its pixels. Every scene and tag read is issued
// before any is used, with selects in place of branches: a tag read that waited on its scene
// read made the pass several times slower on high-latency GPUs. Pixels past the drawn
// region are not counted: under dynamic resolution the scene holds stale pixels there.
float PixelsBase(uint2 texel, uint2 first, float tags[kBlockPixels])
{
    float sum = 0.0f;
    float taggedSum = 0.0f;
    float count = 0.0f;
    float taggedCount = 0.0f;
#if FO4HDR_HALATION
    float4 upper = 0.0f;
    float4 lower = 0.0f;
    float squares = 0.0f;
    // The tone map exposes this light, but shows the tagged pixels unexposed, at Pip-Boy Brightness.
    const float exposure = GameExposure();
    const float unexposed = exposure > 0.0f ? Fo4HdrPipBoyBrightness / exposure : 0.0f;
#endif
    [unroll]
    for (uint dy = 0u; dy < FO4HDR_LOCAL_TONE_MAPPING_BLOCK; ++dy)
    {
        [unroll]
        for (uint dx = 0u; dx < FO4HDR_LOCAL_TONE_MAPPING_BLOCK; ++dx)
        {
            const uint2 pixel = first + uint2(dx, dy);
            const float3 color = Fo4HdrScene.Load(int3(pixel, 0)).rgb;
            const float luminance = Fo4HdrLocalToneMappingLuminance(color);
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
#if FO4HDR_HALATION
            const float3 given = Fo4HdrHalationLimited(color, tagged ? Fo4HdrPipBoyBrightness : exposure);
            const float2 layers = counted ? (tagged ? unexposed : 1.0f) *
                float2(dot(given, Fo4HdrHalationRedLayer), dot(given, Fo4HdrHalationGreenLayer)) : 0.0f;
            const float2 across = (float2(dx, dy) + 0.5f) / FO4HDR_LOCAL_TONE_MAPPING_BLOCK;
            const float4 shares = float4(layers * (1.0f - across.x), layers * across.x) / kBlockPixels;
            upper += shares * (1.0f - across.y);
            lower += shares * across.y;
            squares += exposed * value * value;
#endif
        }
    }
#if FO4HDR_HALATION
    const float light = sum + taggedSum * unexposed;
    Fo4HdrHalationUpper[texel] = upper;
    Fo4HdrHalationLower[texel] = lower;
    Fo4HdrHalationSource[texel] =
        sum > 0.0f ? float2(min(squares / sum * exposure, 65504.0f), sum / light) : 0.0f;
#endif
    // The tone map leaves tagged pixels unexposed, so a block of nothing else reads at their
    // own luminance rather than as black.
    float base = taggedCount > 0.0f ? taggedSum / taggedCount * Fo4HdrPipBoyBrightness : 0.0f;
    if (count > 0.0f)
        base = sum / count * GameExposure();
    return base;
}

#if FO4HDR_SCENE_AVERAGE
// The guide of a block from the game's average, which counts a pixel that is no number as no light, with the three it
// samples beside it.
float AverageBase(uint2 texel)
{
#if FO4HDR_LOCAL_TONE_MAPPING_BLOCK == 4
    const float3 mean = Fo4HdrSceneAverage.Load(int3(texel, 0)).rgb;
#else
    uint width, height;
    Fo4HdrSceneAverage.GetDimensions(width, height);
    // At the corner that the block's four texels share.
    const float3 mean = Fo4HdrSceneAverage.SampleLevel(
        Fo4HdrLinearClamp, (float2(texel) * 2.0f + 1.0f) / float2(width, height), 0.0f).rgb;
#endif
    return max(Fo4HdrLocalToneMappingLuminance(mean), 0.0f) * GameExposure();
}

groupshared uint gFo4HdrTagSeen;

// Whether a part of the Pip-Boy's screen may be in the group. The screen is seldom in view, and reading every pixel's tag
// took most of this build's time, so each thread first looks at one place. The places reach past the group on each side,
// and inside the picture a screen of four by three blocks shows in every group it touches, however it is turned. They lie
// in pairs, at blocks of 4 within one square of 8 by 8 pixels: a Radeon 780M pays for each such square, not for each read.
bool GroupSeesTag(uint2 group, uint2 local, uint index)
{
    uint width, height, tagWidth, tagHeight;
    Fo4HdrScene.GetDimensions(width, height);
    Fo4HdrSceneTag.GetDimensions(tagWidth, tagHeight);
    const uint2 tagSize = uint2(tagWidth, tagHeight);
    if (index == 0u)
        gFo4HdrTagSeen = 0u;
    GroupMemoryBarrierWithGroupSync();
    const int2 place = (int2(group * 2u + local / 2u) - 1) * 4 * FO4HDR_LOCAL_TONE_MAPPING_BLOCK +
        int2(local % 2u) * (2 * FO4HDR_LOCAL_TONE_MAPPING_BLOCK - 1);
    const uint2 pixel = uint2(max(place, 0));
    const float tag = Fo4HdrSceneTag.Load(int3(min(pixel * tagSize / uint2(width, height), tagSize - 1u), 0)).w;
    if (Fo4HdrLocalToneMappingTagged(tag))
        InterlockedOr(gFo4HdrTagSeen, 1u);
    GroupMemoryBarrierWithGroupSync();
    return gFo4HdrTagSeen != 0u;
}
#endif

// The guide of the block of pixels at a base texel.
float BlockBase(uint2 texel)
{
    uint width, height, tagWidth, tagHeight;
    Fo4HdrScene.GetDimensions(width, height);
    Fo4HdrSceneTag.GetDimensions(tagWidth, tagHeight);
    const uint2 first = texel * FO4HDR_LOCAL_TONE_MAPPING_BLOCK;
    float tags[kBlockPixels];
    BlockTags(first, uint2(width, height), uint2(tagWidth, tagHeight), tags);
    return PixelsBase(texel, first, tags);
}

[numthreads(8, 8, 1)]
void main(uint3 id : SV_DispatchThreadID, uint3 local : SV_GroupThreadID, uint index : SV_GroupIndex)
{
    Fo4HdrLocalToneMappingClearRegions(index);
    uint baseWidth, baseHeight;
#if FO4HDR_HALATION
    // Halation can run this pass for itself, with none of Local Tone Mapping's outputs bound.
    Fo4HdrHalationUpper.GetDimensions(baseWidth, baseHeight);
#else
    Fo4HdrBaseLuminance.GetDimensions(baseWidth, baseHeight);
#endif
    const float midGrey = Fo4HdrLocalToneMappingMidGrey(Fo4HdrLocalToneMappingMeasured(Fo4HdrMeasuredExposure));
    float base = 0.0f;
#if FO4HDR_SCENE_AVERAGE
    const bool screen = GroupSeesTag(id.xy / 8u, local.xy, index);
#endif
    [branch]
    if (id.x < baseWidth && id.y < baseHeight)
    {
#if FO4HDR_SCENE_AVERAGE
        // The average holds the Pip-Boy's screen like anything else.
        [branch]
        if (!screen)
            base = AverageBase(id.xy);
        else
#endif
            base = BlockBase(id.xy);
        const float3 lumas = Fo4HdrLocalToneMappingExposures(
            base * Fo4HdrLocalToneMappingAnchoredExposure(midGrey), Fo4HdrLocalToneMappingReach(Fo4HdrBrackets, id.xy));
        Fo4HdrBaseLuminance[id.xy] = base;
        Fo4HdrExposures[id.xy] = float4(lumas, 1.0f);
        Fo4HdrWeights[id.xy] = float4(Fo4HdrLocalToneMappingWeights(lumas), 1.0f);
    }
    const Fo4HdrLocalToneMappingThread thread = {index, local.xy, id.xy, midGrey};
    Fo4HdrLocalToneMappingRecordRegions(Fo4HdrStatistics, Fo4HdrTiles, thread, uint2(baseWidth, baseHeight), base);
}
