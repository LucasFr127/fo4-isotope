// SPDX-License-Identifier: LicenseRef-FO4Isotope-GPL-3.0-or-later-with-CommonLibF4-Exceptions
// Local Tone Mapping's scene-adaptive brackets. The guide pass records the frame's
// 8x8-pixel regions, 2x2 base texels each, as a histogram of stops from mid grey and their
// brightest mean; LocalToneMappingMeasure.cs.hlsl turns that into how far the shadow and
// highlight exposures reach in the next frame, so a frame whose range fits is left alone.
#ifndef FO4HDR_LOCAL_TONE_MAPPING_STATISTICS_HLSLI
#define FO4HDR_LOCAL_TONE_MAPPING_STATISTICS_HLSLI

#include "LocalToneMapping.hlsli"

// Eighth-stop bins from 16 stops under mid grey to 16 over; the last texel holds the
// brightest region's float bits. Mirrors LocalToneMappingResources.hpp.
static const uint Fo4HdrLocalToneMappingBins = 256u;
static const float Fo4HdrLocalToneMappingBinLow = -16.0f;
static const float Fo4HdrLocalToneMappingBinWidth = 0.125f;
static const float Fo4HdrLocalToneMappingMidGrey = 0.18f;
// A bracket opens only for regions more than this many stops from mid grey.
static const float Fo4HdrLocalToneMappingBand = 0.5f;
// The darkest share of the regions that sets the shadow reach.
static const float Fo4HdrLocalToneMappingDarkShare = 0.02f;
// The stored reach stays within the settings' ranges, which cap it each frame.
static const float2 Fo4HdrLocalToneMappingMaxReach = float2(4.0f, 6.0f);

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
void Fo4HdrLocalToneMappingRecordRegions(
    RWTexture2D<uint> statistics, uint index, uint2 local, uint2 texel, uint2 size, float base)
{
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
    if (index == 0u)
        InterlockedMax(statistics[uint2(Fo4HdrLocalToneMappingBins, 0u)], gFo4HdrLocalToneMappingBrightest);
}

#endif
