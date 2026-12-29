// SPDX-License-Identifier: LicenseRef-FO4Isotope-GPL-3.0-or-later-with-CommonLibF4-Exceptions
// Takes the grooves between the strokes of a neon sign out of its mask. Memory Den's strokes are deeper than
// the gaps between them, so from aside the side of one fills the gap to the next.

#include "NeonTubeConstants.hlsli"

Texture2D<float> NeonNearest : register(t9);

// How steep a stroke's side is at least. The facets of a tube are flatter, unless they are too narrow to see.
static const float kSide = 0.6f;
// In game units: how far from the next stroke a groove reaches, and how much nearer that one is at least.
static const float kGroove = 0.45f;
static const float kNearer = 0.5f;
// No tube shows a side so many game units behind the next front.
static const float kDeep = 1.5f;
// In game units: how far up the side its own stroke's front surely lies, and how far the next one's is followed.
static const float kUp = 0.7f;
static const float kInto = 0.3f;
// With fewer pixels for a game unit than this the angle of a side cannot be told. The next stroke, with its own side,
// then has to be so many units wide, which two tubes that cross are not.
static const float kFine = 16.0f;
static const float kWide = 1.5f;
// The view depth outside the draw.
static const float kOutside = 1.0e6f;

// A pixel's place in view space, with y down.
float3 PlaceAt(float2 pixel, float viewDepth)
{
    return float3((pixel - 0.5f * NeonPicture) / PixelsPerUnit(1.0f), 1.0f) * viewDepth;
}

// The place of the draw's nearest part on a pixel.
float3 NearestAt(float2 at)
{
    const float2 pixel = floor(clamp(at, 0.0f, NeonPicture - 1.0f)) + 0.5f;
    const float found = NeonNearest.Load(int3(pixel, 0));
    return PlaceAt(pixel, uint(found) == NeonDraw ? NeonViewDepth(frac(found)) : kOutside);
}

// Whether the front that this place lies on goes on that way.
bool GoesOn(float3 place, float3 way, float tolerance)
{
    const float3 end = place + way;
    const float2 pixel = end.xy / end.z * PixelsPerUnit(1.0f) + 0.5f * NeonPicture;
    return place.z < kOutside && abs(NearestAt(pixel).z - end.z) < tolerance;
}

uint main(float4 position : SV_POSITION0) : SV_Target0
{
    const float unit = PixelsPerUnit(position.w);
    const float2 slope = unit * float2(ddx_fine(position.w), ddy_fine(position.w));
    const float steepness = length(slope);
    const float3 here = PlaceAt(position.xy, position.w);
    const float3 outward = normalize(cross(ddy_fine(here), ddx_fine(here)));
    // The ball that the game layer measures the distance by can be much larger than the sign.
    if (kGroove * unit < 1.0f || steepness < kSide) discard;
    if (IsBehind(position.w, NeonNearest.Load(int3(position.xy, 0)))) discard;
    // The next stroke lies straight down the slope.
    const float2 down = slope * (unit / steepness);
    const float3 next = NearestAt(position.xy + kGroove * down);
    const float behind = position.w - next.z;
    if (behind < kNearer) discard;
    [branch]
    if (behind < kDeep)
    {
        // The side of a letter is at a right angle to its own front and to the next one's. Where the three-sided tubes
        // of the Third Rail's lightning cross, nothing is. One of the two fronts can be too narrow to tell. From a
        // place up the side, half the way back to its plane is still on the front. A side that reaches that far up
        // itself passes, too: no tube has one. A pixel puts the depth on a slanted front off by its slope.
        const float3 own = NearestAt(position.xy - kUp * down);
        const float tolerance = 0.08f + 1.0f / (steepness * unit);
        if (!GoesOn(next, kInto * outward, tolerance) &&
            !GoesOn(own, -0.5f * dot(own - here, outward) * outward, tolerance)) discard;
        if (unit < kFine && NearestAt(position.xy + kWide * down).z >= kOutside) discard;
    }
    return 0u;
}
