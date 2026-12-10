// SPDX-License-Identifier: LicenseRef-FO4Isotope-GPL-3.0-or-later-with-CommonLibF4-Exceptions
// Local Tone Mapping's scene-adaptive brackets. The shadow exposure reaches as far
// as the darkest 2% of this frame's regions sit beyond the band, a stop and a quarter, under
// mid grey. The highlight exposure has one reach per tile of base texels: how far the
// brightest region near the tile sits beyond the band over mid grey, where each tile takes the
// largest reach round it less the whole cap over twelve tiles of distance, so a lamp opens the
// highlight exposure near itself and not across the frame. The settings cap both. The reach
// the next frame uses follows these measurements with a quarter-second time constant, so a
// passing flash barely moves it; a frame inside the band fuses three equal exposures and keeps
// its tone. The shadow reach gives up the stops the game's exposure holds the frame dark, so
// the stage does not lift a night the ImageSpace's exposure ceiling keeps dark.
#include "LocalToneMappingPass.hlsli"
#include "LocalToneMappingStatistics.hlsli"

Texture2D<uint> Fo4HdrStatistics : register(t0);
// Each tile's brightest region, as float bits.
Texture2D<uint> Fo4HdrTiles : register(t1);
// The highlight reach of each tile, then one more row whose first texel holds the shadow
// reach; read and written here.
RWTexture2D<float> Fo4HdrBrackets : register(u0);
// The tone map's 1x1 measured luminance and ImageSpace exposure bounds, as the guide pass
// reads them.
Texture2D<float4> Fo4HdrMeasuredExposure : register(t2);

cbuffer Fo4HdrGameExposureConstants : register(b2)
{
    float4 Fo4HdrUnusedGameConstants;
    float4 Fo4HdrExposureBounds;
}

// Stops under a grey, or 0 when they are not a positive finite number.
float StopsUnder(float stops)
{
    return Fo4HdrLocalToneMappingFinite(stops) ? max(stops, 0.0f) : 0.0f;
}

// The stops the game's exposure holds a frame of this mean under the stage's mid grey, or
// under the ImageSpace's Middle Gray where that is lower, so an exposure the game aims lower
// on purpose holds nothing. The larger of two readings: the game's adapted luminance through
// its bounded exposure, which is 0 until the exposure meets a bound, and the frame's own
// mean, which shows a dark frame at once while the game's eye is still adapting to it.
// Exposure EV is Isotope's own and holds nothing.
float HeldStops(float frameMean)
{
    const float measured = 0.00100000005f + Fo4HdrMeasuredExposure.Load(int3(0, 0, 0)).x;
    const float exposure = clamp(Fo4HdrExposureBounds.z / measured, Fo4HdrExposureBounds.y, Fo4HdrExposureBounds.x);
    const float grey = min(Fo4HdrExposureBounds.z, Fo4HdrLocalToneMappingMiddleGray);
    const float adapted = log2(grey / (measured * exposure));
    const float own = log2(grey * Fo4HdrLocalToneMappingSceneExposure /
        max(frameMean, Fo4HdrLocalToneMappingLogFloor));
    return max(StopsUnder(adapted), StopsUnder(own));
}

// How far the darkest share of the regions sits beyond the band under mid grey, less the
// stops the game's exposure holds the frame.
float MeasureShadowReach()
{
    uint total = 0u;
    // The regions' luminance over mid grey, each at its bin's centre and weighted as the game's
    // meter weighs the frame.
    uint weights = 0u;
    float sum = 0.0f;
    [loop]
    for (uint bin = 0u; bin < Fo4HdrLocalToneMappingBins; ++bin)
    {
        total += Fo4HdrStatistics.Load(int3(bin, 0, 0));
        const uint weight = Fo4HdrStatistics.Load(int3(bin, 1, 0));
        weights += weight;
        sum += float(weight) *
            exp2(Fo4HdrLocalToneMappingBinLow + (float(bin) + 0.5f) * Fo4HdrLocalToneMappingBinWidth);
    }
    // The darkest share's upper edge, interpolated within its bin.
    const float target = Fo4HdrLocalToneMappingDarkShare * float(total);
    float dark = Fo4HdrLocalToneMappingBinLow + float(Fo4HdrLocalToneMappingBins) * Fo4HdrLocalToneMappingBinWidth;
    float below = 0.0f;
    [loop]
    for (uint index = 0u; index < Fo4HdrLocalToneMappingBins; ++index)
    {
        const float count = float(Fo4HdrStatistics.Load(int3(index, 0, 0)));
        if (count > 0.0f && below + count >= target)
        {
            dark = Fo4HdrLocalToneMappingBinLow +
                (float(index) + (target - below) / count) * Fo4HdrLocalToneMappingBinWidth;
            break;
        }
        below += count;
    }
    const float reach = clamp(-Fo4HdrLocalToneMappingBand - dark, 0.0f, Fo4HdrLocalToneMappingShadowExposureEv);
    const float mean = Fo4HdrLocalToneMappingMiddleGray * sum / max(float(weights), 1.0f);
    return max(reach - HeldStops(mean), 0.0f);
}

// The largest highlight reach round a tile, each less the cap over the cone's radius.
float MeasureHighlightReach(int2 tile, int2 size)
{
    const float cap = Fo4HdrLocalToneMappingHighlightExposureEv;
    float reach = 0.0f;
    [loop]
    for (int dy = -Fo4HdrLocalToneMappingReachTiles; dy <= Fo4HdrLocalToneMappingReachTiles; ++dy)
    {
        [loop]
        for (int dx = -Fo4HdrLocalToneMappingReachTiles; dx <= Fo4HdrLocalToneMappingReachTiles; ++dx)
        {
            const int2 other = tile + int2(dx, dy);
            if (any(other < 0) || any(other >= size))
                continue;
            const float own = clamp(Fo4HdrLocalToneMappingStops(asfloat(Fo4HdrTiles.Load(int3(other, 0)))) -
                Fo4HdrLocalToneMappingBand, 0.0f, cap);
            reach = max(reach, own - cap * length(float2(dx, dy)) / float(Fo4HdrLocalToneMappingReachTiles));
        }
    }
    return reach;
}

[numthreads(8, 8, 1)]
void main(uint3 id : SV_DispatchThreadID)
{
    uint width, height;
    Fo4HdrBrackets.GetDimensions(width, height);
    const int2 tiles = int2(width, height - 1u);
    const bool shadow = id.x == 0u && id.y == height - 1u;
    if (!shadow && (id.x >= width || id.y >= height - 1u))
        return;
    float measured;
    [branch]
    if (shadow)
        measured = MeasureShadowReach();
    else
        measured = MeasureHighlightReach(int2(id.xy), tiles);
    // Weighted rather than interpolated, so a blend of 1 takes the measurement exactly.
    Fo4HdrBrackets[id.xy] = Fo4HdrBrackets[id.xy] * (1.0f - Fo4HdrLocalToneMappingReachBlend) +
        measured * Fo4HdrLocalToneMappingReachBlend;
}
