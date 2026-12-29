// SPDX-License-Identifier: LicenseRef-FO4Isotope-GPL-3.0-or-later-with-CommonLibF4-Exceptions
// How deep each pixel of a neon draw lies in its shape, and which way its nearest edge is. Rays
// find the edge, each only as far as the nearest one yet. The four pixels that a graphics card draws together share
// what they find, because next to the narrow end of a gap the few rays of one can all miss it.

#include "NeonTubeConstants.hlsli"

Texture2D<uint> NeonMask : register(t8);

static const uint kRays = 8u;
// In game units, thinner than any gap between the game's tubes.
static const float kStride = 0.2167f;
// Farther away than any edge that is looked for.
static const float kNowhere = -1.0e5f;

// A tube that leaves the picture goes on beside it the way it crosses the border.
bool InTube(float2 at)
{
    return NeonMask.Load(int3(clamp(at, 0.0f, NeonPicture - 1.0f), 0)) == NeonDraw;
}

// The span of a way that starts inside the shape and ends outside it, halved so often with the edge kept in it.
float2 Halved(float2 here, float2 way, float2 span, uint times)
{
    [unroll]
    for (uint index = 0u; index < times; ++index)
    {
        const float middle = 0.5f * (span.x + span.y);
        span = InTube(here + way * middle) ? float2(middle, span.y) : float2(span.x, middle);
    }
    return span;
}

// The value in the other pixel of the row, and of the column, that belongs to the same four.
float2 OtherInRow(float2 here, float2 value)
{
    return value + ((uint(here.x) & 1u) == 0u ? 1.0f : -1.0f) * ddx_fine(value);
}

float2 OtherInColumn(float2 here, float2 value)
{
    return value + ((uint(here.y) & 1u) == 0u ? 1.0f : -1.0f) * ddy_fine(value);
}

float2 Nearer(float2 here, float2 place, float2 other)
{
    return distance(here, other) < distance(here, place) ? other : place;
}

float2 NearestOfFour(float2 here, float2 place)
{
    place = Nearer(here, place, OtherInRow(here, place));
    return Nearer(here, place, OtherInColumn(here, place));
}

// Ways that are 60 degrees or more apart lead to different edges.
float2 Joined(float2 way, float2 other)
{
    return dot(way, other) > 0.5f * length(way) * length(other) ? way + other : way;
}

// The mean of the four, because the staircase of a slanted edge's pixels turns a single one either way.
float2 MeanOfFour(float2 here, float2 way)
{
    way = Joined(way, OtherInRow(here, way));
    return Joined(way, OtherInColumn(here, way));
}

// The draw's number in the top 8 bits, the edge's direction in the next 8 as a share of a full turn, and its
// distance in the rest, in 64ths of a pixel.
uint main(float4 position : SV_POSITION0, float4 texcoord : TEXCOORD0
#ifdef FO4HDR_VERTEX_COLOR
    , float4 vertexColor : COLOR0
#endif
    ) : SV_Target0
{
    const float reach = NeonReach(position.w);
    // Every pixel closer than the first on this way is in the shape, and the second is not.
    float2 edge = reach;
    float turn = 0.0f;
    // Not beside the tubes of a texture, nor in a groove.
    bool tube = InTube(position.xy);
    if (!tube) edge = 0.0f;
#ifndef FO4HDR_TEXTURED
#ifdef FO4HDR_VERTEX_COLOR
    const float4 color = NeonColor(vertexColor);
#else
    const float4 color = BaseColor;
#endif
    // A lamp's dim part keeps its true depth, which the bright part beside it reads.
    tube = tube && IsColored(color.rgb) && Shine(BaseColor.rgb) > 0.0f;
#endif
    float2 place = kNowhere;
    [branch]
    if (tube)
    {
        // Each of the four pixels has directions of its own.
        const uint2 corner = uint2(position.xy) & 1u;
        const float turned = float(corner.x + 2u * corner.y) / (4.0f * kRays);
        const float stride = max(kStride * PixelsPerUnit(position.w), 1.0f);
        [loop]
        for (uint ray = 0u; ray < kRays; ++ray)
        {
            // Far apart one after another, so that a near edge soon keeps the other rays short.
            const float along = (ray * 5u % kRays) / float(kRays) + turned;
            const float2 way = NeonWay(along);
            float beyond = stride;
            [loop]
            while (beyond < edge.y && InTube(position.xy + way * beyond)) beyond += stride;
            const float outside = min(beyond, edge.y);
            [branch]
            if (!InTube(position.xy + way * outside))
            {
                edge = Halved(position.xy, way, float2(beyond - stride, outside), 2u);
                turn = along;
            }
        }
        edge = Halved(position.xy, NeonWay(turn), edge, 4u);
        // The edge's nearest point lies between rays, and a ray beside the best can win while spans are wide, so
        // this starts with the neighbors.
        [loop]
        for (float between = 1.0f / kRays; between > 0.1f / kRays; between *= 0.5f)
        {
            const float start = turn;
            [loop]
            for (int side = -1; side <= 1; side += 2)
            {
                const float2 way = NeonWay(start + side * between);
                [branch]
                if (!InTube(position.xy + way * edge.x))
                {
                    edge = Halved(position.xy, way, float2(0.7f, 1.0f) * edge.x, 4u);
                    turn = start + side * between;
                }
            }
        }
        if (edge.x < reach) place = position.xy + NeonWay(turn) * 0.5f * (edge.x + edge.y);
    }
    place = NearestOfFour(position.xy, place);
    const bool found = tube && place.x > 0.5f * kNowhere;
    const float2 way = MeanOfFour(position.xy, found ? normalize(place - position.xy) : 0.0f);
    const float nearest = found ? distance(position.xy, place) : 0.5f * (edge.x + edge.y);
    if (found) turn = atan2(way.y, way.x) / 6.2831853f;
    // The turn can be negative, which only a signed whole number keeps.
    const uint direction = uint(int(round(turn * 256.0f))) & 255u;
    return NeonDraw << 24u | direction << 16u | min(uint(nearest * 64.0f + 0.5f), 65535u);
}
