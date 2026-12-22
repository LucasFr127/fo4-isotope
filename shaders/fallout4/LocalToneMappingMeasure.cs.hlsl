// SPDX-License-Identifier: LicenseRef-FO4Isotope-GPL-3.0-or-later-with-CommonLibF4-Exceptions
// Local Tone Mapping's scene-adaptive brackets. The shadow exposure reaches as far
// as the darkest 2% of this frame's regions sit beyond Shadow Threshold under mid grey. The
// highlight exposure has one reach per tile of base texels: how far the brightest region near
// the tile sits beyond Highlight Threshold over mid grey, where each tile takes the largest
// reach round it less the whole cap over twelve tiles of distance, so a lamp opens the
// highlight exposure near itself and not across the frame. The settings cap both. The reach
// the next frame uses follows these measurements with a quarter-second time constant, so a
// passing flash barely moves it; a frame inside both thresholds fuses three equal exposures
// and keeps its tone. The shadow reach gives up the stops the game's exposure holds the frame
// dark, so the stage does not lift a night the ImageSpace's exposure ceiling keeps dark.
#include "LocalToneMappingPass.hlsli"
#include "LocalToneMappingStatistics.hlsli"

Texture2D<uint> Fo4HdrStatistics : register(t0);
// Each tile's brightest region, as float bits.
Texture2D<uint> Fo4HdrTiles : register(t1);
// The highlight reach of each tile, then one more row whose first texel holds the shadow
// reach; read and written here.
RWTexture2D<float> Fo4HdrBrackets : register(u0);
// The tone map's 1x1 measured luminance, as the guide pass reads it.
Texture2D<float4> Fo4HdrMeasuredExposure : register(t2);

// The bins read together, and the tiles a row at a time: a loop of single reads waits out the
// latency of each, which is nearly all this pass costs.
static const uint kBatch = 16u;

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
float HeldStops(float frameMean, float midGrey)
{
    const float measured = Fo4HdrLocalToneMappingMeasured(Fo4HdrMeasuredExposure);
    const float exposure = Fo4HdrLocalToneMappingGameExposure(measured);
    const float grey = min(Fo4HdrExposureBounds.z, midGrey);
    const float adapted = log2(grey / (measured * exposure));
    const float own = log2(grey * Fo4HdrLocalToneMappingSceneExposure /
        max(frameMean, Fo4HdrLocalToneMappingLogFloor));
    return max(StopsUnder(adapted), StopsUnder(own));
}

// How far the darkest share of the regions sits beyond Shadow Threshold under mid grey, less
// the stops the game's exposure holds the frame.
float MeasureShadowReach(float midGrey)
{
    uint total = 0u;
    // The regions' luminance over mid grey, each at its bin's centre and weighted as the game's
    // meter weighs the frame.
    uint weights = 0u;
    float sum = 0.0f;
    [loop]
    for (uint first = 0u; first < Fo4HdrLocalToneMappingBins; first += kBatch)
    {
        [unroll]
        for (uint offset = 0u; offset < kBatch; ++offset)
        {
            const uint bin = first + offset;
            total += Fo4HdrStatistics.Load(int3(bin, 0, 0));
            const uint weight = Fo4HdrStatistics.Load(int3(bin, 1, 0));
            weights += weight;
            sum += float(weight) *
                exp2(Fo4HdrLocalToneMappingBinLow + (float(bin) + 0.5f) * Fo4HdrLocalToneMappingBinWidth);
        }
    }
    // The darkest share's upper edge, interpolated within its bin.
    const float target = Fo4HdrLocalToneMappingDarkShare * float(total);
    float dark = Fo4HdrLocalToneMappingBinLow + float(Fo4HdrLocalToneMappingBins) * Fo4HdrLocalToneMappingBinWidth;
    float below = 0.0f;
    bool found = false;
    [loop]
    for (uint start = 0u; start < Fo4HdrLocalToneMappingBins && !found; start += kBatch)
    {
        [unroll]
        for (uint offset = 0u; offset < kBatch; ++offset)
        {
            const uint bin = start + offset;
            const float count = float(Fo4HdrStatistics.Load(int3(bin, 0, 0)));
            const bool edge = !found && count > 0.0f && below + count >= target;
            if (edge)
                dark = Fo4HdrLocalToneMappingBinLow +
                    (float(bin) + (target - below) / count) * Fo4HdrLocalToneMappingBinWidth;
            found = found || edge;
            below += count;
        }
    }
    const float reach =
        clamp(-Fo4HdrLocalToneMappingShadowThresholdEv - dark, 0.0f, Fo4HdrLocalToneMappingShadowExposureEv);
    const float mean = midGrey * sum / max(float(weights), 1.0f);
    return max(reach - HeldStops(mean, midGrey), 0.0f);
}

// The largest highlight reach round a tile, each less the cap over the cone's radius.
float MeasureHighlightReach(int2 tile, float midGrey)
{
    const float cap = Fo4HdrLocalToneMappingHighlightExposureEv;
    float reach = 0.0f;
    [loop]
    for (int dy = -Fo4HdrLocalToneMappingReachTiles; dy <= Fo4HdrLocalToneMappingReachTiles; ++dy)
    {
        [unroll]
        for (int dx = -Fo4HdrLocalToneMappingReachTiles; dx <= Fo4HdrLocalToneMappingReachTiles; ++dx)
        {
            // Load returns 0 past the tiles, which reaches nothing.
            const int3 other = int3(tile + int2(dx, dy), 0);
            const float own = clamp(Fo4HdrLocalToneMappingStops(asfloat(Fo4HdrTiles.Load(other)), midGrey) -
                Fo4HdrLocalToneMappingHighlightThresholdEv, 0.0f, cap);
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
    const bool shadow = id.x == 0u && id.y == height - 1u;
    if (!shadow && (id.x >= width || id.y >= height - 1u))
        return;
    const float midGrey = Fo4HdrLocalToneMappingMidGrey(Fo4HdrLocalToneMappingMeasured(Fo4HdrMeasuredExposure));
    float measured;
    [branch]
    if (shadow)
        measured = MeasureShadowReach(midGrey);
    else
        measured = MeasureHighlightReach(int2(id.xy), midGrey);
    // Weighted rather than interpolated, so a blend of 1 takes the measurement exactly.
    Fo4HdrBrackets[id.xy] = Fo4HdrBrackets[id.xy] * (1.0f - Fo4HdrLocalToneMappingReachBlend) +
        measured * Fo4HdrLocalToneMappingReachBlend;
}
