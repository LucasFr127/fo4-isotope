// SPDX-License-Identifier: LicenseRef-FO4Isotope-GPL-3.0-or-later-with-CommonLibF4-Exceptions
// Local Tone Mapping's scene-adaptive brackets. The shadow exposure reaches as far
// as the darkest 2% of this frame's regions sit beyond Shadow Threshold under mid grey. The
// highlight exposure has one reach per tile of base texels: how far the brightest region near
// the tile sits beyond Highlight Threshold over mid grey, where each tile takes the largest
// reach round it less the whole cap over twelve tiles of distance, so a lamp opens the
// highlight exposure near itself and not across the frame. The settings cap both. The reach
// the next frame uses follows these measurements with a quarter-second time constant, so a
// passing flash barely moves it; a frame inside both thresholds fuses three equal exposures
// and keeps its tone. The shadow reach gives up the stops the limits of the game's exposure
// hold the view dark, so the stage does not lift a night the ImageSpace's exposure ceiling
// keeps dark. It gives them up in step with the exposure.
#include "LocalToneMappingPass.hlsli"
#include "LocalToneMappingStatistics.hlsli"

Texture2D<uint> Fo4HdrStatistics : register(t0);
// Each tile's brightest region, as float bits.
Texture2D<uint> Fo4HdrTiles : register(t1);
// The highlight reach of each tile, then the frame's rows; read and written here.
RWTexture2D<float> Fo4HdrBrackets : register(u0);
// The tone map's 1x1 measured luminance, as the guide pass reads it.
Texture2D<float4> Fo4HdrMeasuredExposure : register(t2);

// The bins read together, and the tiles a row at a time: a loop of single reads waits out the
// latency of each, which is nearly all this pass costs.
static const uint kBatch = 16u;

// The frame's rows under those of the tiles: the shadow reach, what the view's darkness asks of it,
// the stops held back from that, and the exposure's stops as they were last frame.
static const uint kReachRow = 0u;
static const uint kDarknessRow = 1u;
static const uint kHeldRow = 2u;
static const uint kExposureRow = 3u;
// An exposure within this many stops of its end counts as there.
static const float kArrived = 0.05f;

// Stops under a grey, or 0 when they are not a positive finite number.
float StopsUnder(float stops)
{
    return Fo4HdrLocalToneMappingFinite(stops) ? max(stops, 0.0f) : 0.0f;
}

// The stops the limits of the game's exposure hold a view of this light under the stage's mid
// grey, or under the ImageSpace's Middle Gray where that is lower, so an exposure the game aims
// lower on purpose holds nothing. Neither do Exposure EV, Dark Places and Bright Places, which are
// Isotope's own: they change the picture, and the stage judges it as it is shown. The held stops take
// the lift away where the exposure has risen instead, so what Dark Places keeps it from rising comes off.
float HeldStops(float light)
{
    const float plain = Fo4HdrLocalToneMappingPlainExposure(light);
    const float key = light * plain;
    const float grey = min(Fo4HdrExposureBounds.z, Fo4HdrLocalToneMappingGreyForKey(key));
    const float risen = min(Fo4HdrLocalToneMappingGameExposure(light) / plain, 1.0f);
    return StopsUnder(log2(grey / key * risen));
}

// What the frame's regions show.
struct FrameMeasure
{
    // How far the darkest share of them sits beyond Shadow Threshold under mid grey.
    float darkness;
    // Their mean as the game's meter weighs the frame.
    float mean;
};

FrameMeasure MeasureFrame(float midGrey)
{
    uint total = 0u;
    // The regions' luminance over mid grey, each at its bin's centre.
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
    FrameMeasure frame;
    frame.darkness =
        clamp(-Fo4HdrLocalToneMappingShadowThresholdEv - dark, 0.0f, Fo4HdrLocalToneMappingShadowExposureEv);
    frame.mean = midGrey * sum / max(float(weights), 1.0f);
    return frame;
}

float ExposureStops(float exposure)
{
    return log2(max(exposure, Fo4HdrLocalToneMappingLogFloor));
}

// Moves a stored number a share of the way to a measurement, and returns it. Weighted rather than
// interpolated, so a share of 1 takes the measurement exactly.
float Follow(uint2 texel, float measured, float share)
{
    const float followed = Fo4HdrBrackets[texel] * (1.0f - share) + measured * share;
    Fo4HdrBrackets[texel] = followed;
    return followed;
}

// A darker view brings lift and exposure. Where a limit will hold the exposure, the lift goes again,
// and it must not go before the exposure has come, or what stays in view would first turn darker. So
// the held stops cover the share of their way that the exposure covers of its own. Where that stops
// short, as in a menu, they arrive over seconds. An exposure with little way to go covers it in a
// frame, and the lift would jump. So they move by no more stops than the exposure does, or at the pace
// of the darkness.
void FollowShadowReach(uint firstRow, float midGrey)
{
    const float exposure =
        Fo4HdrLocalToneMappingGameExposure(Fo4HdrLocalToneMappingMeasured(Fo4HdrMeasuredExposure));
    const FrameMeasure frame = MeasureFrame(midGrey);
    // The light of this view, which the exposure heads for: what the game's meter reads of it, or what
    // Steady Exposure has read.
    const float4 level = Fo4HdrMeasuredExposure.Load(int3(0, 0, 0));
    const float metered = level.w == Fo4HdrSteadyLevel ? level.y : frame.mean /
        max(exposure * Fo4HdrLocalToneMappingSceneExposure, Fo4HdrLocalToneMappingLogFloor);
    // As the tone map divides by it.
    const float light = 0.00100000005f + metered;
    const float now = ExposureStops(exposure);
    const float before = Fo4HdrBrackets[uint2(0u, firstRow + kExposureRow)];
    const float way = ExposureStops(Fo4HdrLocalToneMappingGameExposure(light)) - before;
    const float blend = Fo4HdrLocalToneMappingReachBlend;
    float share = blend;
    if (blend < 1.0f && abs(way) > kArrived)
        share = max(saturate((now - before) / way), 1.0f - exp2(log2(1.0f - blend) / 16.0f));
    const uint2 heldTexel = uint2(0u, firstRow + kHeldRow);
    const float holds = min(HeldStops(light), Fo4HdrLocalToneMappingShadowExposureEv);
    const float change = holds - Fo4HdrBrackets[heldTexel];
    if (change != 0.0f)
        share = min(share, max((now - before) / change, blend));

    const float darkness = Follow(uint2(0u, firstRow + kDarknessRow), frame.darkness, blend);
    const float held = Follow(heldTexel, holds, share);
    Fo4HdrBrackets[uint2(0u, firstRow + kExposureRow)] = now;
    Fo4HdrBrackets[uint2(0u, firstRow + kReachRow)] = max(darkness - held, 0.0f);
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
    const uint tileRows = height - Fo4HdrLocalToneMappingFrameRows;
    const bool shadow = id.x == 0u && id.y == tileRows;
    if (!shadow && (id.x >= width || id.y >= tileRows))
        return;
    const float midGrey = Fo4HdrLocalToneMappingMidGrey(Fo4HdrLocalToneMappingMeasured(Fo4HdrMeasuredExposure));
    [branch]
    if (shadow)
        FollowShadowReach(tileRows, midGrey);
    else
        Follow(id.xy, MeasureHighlightReach(int2(id.xy), midGrey), Fo4HdrLocalToneMappingReachBlend);
}
