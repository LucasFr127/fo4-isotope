// SPDX-License-Identifier: LicenseRef-FO4Isotope-GPL-3.0-or-later-with-CommonLibF4-Exceptions
// Local Tone Mapping's scene-adaptive brackets. The guide pass records the frame's
// regions, 2x2 base texels each, as a histogram of stops from mid grey and as the brightest
// region of each tile of base texels. LocalToneMappingMeasure.cs.hlsl turns the histogram
// into how far the shadow exposure reaches in the next frame, and the tiles into how far the
// highlight exposure reaches round each, so a frame whose range fits is left alone and a
// lamp opens the highlight exposure only near itself.
#ifndef FO4HDR_LOCAL_TONE_MAPPING_STATISTICS_HLSLI
#define FO4HDR_LOCAL_TONE_MAPPING_STATISTICS_HLSLI

#include "LocalToneMapping.hlsli"

// Eighth-stop bins from 16 stops under mid grey to 16 over. Mirrors
// LocalToneMappingResources.hpp.
static const uint Fo4HdrLocalToneMappingBins = 256u;
// The side of a tile in base texels, two of the guide pass's thread groups, and the tiles
// over which a tile's highlight reach falls to nothing.
static const uint Fo4HdrLocalToneMappingTileTexels = 16u;
static const int Fo4HdrLocalToneMappingReachTiles = 12;
static const float Fo4HdrLocalToneMappingBinLow = -16.0f;
static const float Fo4HdrLocalToneMappingBinWidth = 0.125f;
static const float Fo4HdrLocalToneMappingMidGrey = 0.18f;
// A bracket opens only for regions more than this many stops from mid grey.
static const float Fo4HdrLocalToneMappingBand = 0.75f;
// The darkest share of the regions that sets the shadow reach.
static const float Fo4HdrLocalToneMappingDarkShare = 0.02f;

float Fo4HdrLocalToneMappingStops(float value)
{
    return log2(max(value, Fo4HdrLocalToneMappingLogFloor)) - log2(Fo4HdrLocalToneMappingMidGrey);
}

uint Fo4HdrLocalToneMappingBin(float region)
{
    const float position =
        (Fo4HdrLocalToneMappingStops(region) - Fo4HdrLocalToneMappingBinLow) / Fo4HdrLocalToneMappingBinWidth;
    return uint(clamp(floor(position), 0.0f, float(Fo4HdrLocalToneMappingBins - 1u)));
}

groupshared float gFo4HdrLocalToneMappingTexels[64];
groupshared uint gFo4HdrLocalToneMappingCounts[Fo4HdrLocalToneMappingBins];
groupshared uint gFo4HdrLocalToneMappingBrightest;

// Before anything else in the guide pass's 8x8 group: each thread owns four bins.
void Fo4HdrLocalToneMappingClearRegions(uint index)
{
    [unroll]
    for (uint part = 0u; part < Fo4HdrLocalToneMappingBins / 64u; ++part)
        gFo4HdrLocalToneMappingCounts[index + part * 64u] = 0u;
    if (index == 0u)
        gFo4HdrLocalToneMappingBrightest = 0u;
}

// Adds the group's 2x2 blocks of base texels to the frame's histogram and brightest region.
// Every thread of the group calls it, inside the base or not.
// A guide-pass thread: its index and place in its 8x8 group, and its base texel.
struct Fo4HdrLocalToneMappingThread
{
    uint index;
    uint2 local;
    uint2 texel;
};

void Fo4HdrLocalToneMappingRecordRegions(RWTexture2D<uint> statistics, RWTexture2D<uint> tiles,
    Fo4HdrLocalToneMappingThread thread, uint2 size, float base)
{
    const uint index = thread.index;
    const uint2 local = thread.local;
    const uint2 texel = thread.texel;
    gFo4HdrLocalToneMappingTexels[index] = base;
    GroupMemoryBarrierWithGroupSync();
    if (all((local & 1u) == 0u) && all(texel < size))
    {
        float sum = 0.0f;
        float count = 0.0f;
        [unroll]
        for (uint dy = 0u; dy < 2u; ++dy)
        {
            [unroll]
            for (uint dx = 0u; dx < 2u; ++dx)
            {
                if (texel.x + dx < size.x && texel.y + dy < size.y)
                {
                    sum += gFo4HdrLocalToneMappingTexels[(local.y + dy) * 8u + local.x + dx];
                    count += 1.0f;
                }
            }
        }
        const float region = sum / count;
        InterlockedAdd(gFo4HdrLocalToneMappingCounts[Fo4HdrLocalToneMappingBin(region)], 1u);
        InterlockedMax(gFo4HdrLocalToneMappingBrightest, asuint(region));
    }
    GroupMemoryBarrierWithGroupSync();
    [unroll]
    for (uint part = 0u; part < Fo4HdrLocalToneMappingBins / 64u; ++part)
    {
        const uint bin = index + part * 64u;
        if (gFo4HdrLocalToneMappingCounts[bin] != 0u)
            InterlockedAdd(statistics[uint2(bin, 0u)], gFo4HdrLocalToneMappingCounts[bin]);
    }
    // Non-negative floats order as their bits do.
    if (index == 0u)
        InterlockedMax(tiles[texel / Fo4HdrLocalToneMappingTileTexels], gFo4HdrLocalToneMappingBrightest);
}

#endif
