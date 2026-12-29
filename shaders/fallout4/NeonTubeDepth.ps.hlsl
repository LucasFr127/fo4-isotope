// SPDX-License-Identifier: LicenseRef-FO4Isotope-GPL-3.0-or-later-with-CommonLibF4-Exceptions
// How deep each pixel of a neon draw lies in its shape, and which way its nearest edge is. Rays
// find the edge, each only as far as the nearest one yet. An edge is also where the view passes from one solid to
// another, so the strokes of a sign are shapes of their own from any angle, even where one covers part of the next. The
// four pixels that a graphics card draws together share what they find, because next to the narrow end of a gap the few
// rays of one can all miss it.

#include "NeonTubeConstants.hlsli"

Texture2D<float2> NeonSpans : register(t9);

// Whether solids are told apart, which takes the far sides that only signs have in the image. Everything else ends at its
// outline alone, and asking for more there would take longer for the same picture.
#ifdef FO4HDR_SOLID
static const bool kTellsSolids = true;
#else
static const bool kTellsSolids = false;
#endif

static const uint kRays = 10u;
// Of one ray. No sign needs as many, but a ray without an end would hang the graphics card.
static const uint kMostSteps = 1024u;
// In game units, thinner than any gap between the game's tubes.
static const float kStride = 0.2167f;
// In game units, less than half of the narrowest gap between a sign's strokes. The twisted bars of some signs are
// thinner than paper in places, where two pixels beside each other can seem to be this far apart.
static const float kApart = 0.15f;
// Times that, how thin a bar is that can show a rim.
static const float kThin = 4.0f;
// How far off a nearness reckoned from two stored ones can be. The stored ones themselves keep their order.
static const float kBlur = 2.5f * kNeonNearnessStep;
// In pixels, how far from the border between two pixels a place surely lies in one of them, also at a flat angle and on
// the largest screens.
static const float kBeside = 0.02f;
// Farther away than any edge that is looked for.
static const float kNowhere = -1.0e5f;

struct Search
{
    float2 here;
    float2 span;
    float stride;
    // The solid goes on at least this far to every side.
    float from;
    // kApart as a nearness.
    float apart;
    // Whether two pixels are less than the narrowest gap between strokes.
    bool isClose;
};

// A stretch of a way: the solid goes on to `ends.x`, where its span is `last`, and seems to end before `ends.y`.
struct Stretch
{
    float2 ends;
    float2 last;
    // The way, as a share of a full turn.
    float turn;
};

// Where the view enters the nearest solid of this draw and where it leaves it. Both are 0 outside, because what an
// earlier draw left lies below this one's number. A tube that leaves the picture goes on beside it the way it crosses
// the border.
float2 SpanAt(float2 at)
{
    return max(NeonSpans.Load(int3(clamp(at, 0.0f, NeonPicture - 1.0f), 0)) - float(NeonDraw), 0.0f);
}

bool Overlap(float2 span, float2 other, float apart)
{
    return other.x >= span.y - apart && other.y <= span.x + apart;
}

// Whether a solid seems to go on from one place to the next. Twisted bars are inside out in places, where the view
// leaves before it enters, and no far side tells where they end.
bool GoesOn(Search search, float2 last, float2 next)
{
    // Never more than the tolerance, or a pixel would seem to end in itself and each ray would creep through it.
    const bool isInsideOut = max(last.y - last.x, next.y - next.x) > min(kBlur, search.apart);
    const bool isOne = !kTellsSolids || isInsideOut || Overlap(last, next, search.apart);
    return next.x > 0.0f && isOne;
}

// Whether the solid that the next pixel shows runs on into the one that the last pixel shows: its face and its far side
// do, or its second pixel is as deep already, as behind the rim of a twisted bar. The fronts of a sign's strokes lie in
// one plane, so that where the gap between two is narrower than a pixel, only the far sides tell them apart.
bool RunsOn(Search search, float2 last, float2 lastAt, float2 next, float2 nextAt)
{
    const float2 after = SpanAt(2.0f * nextAt - lastAt);
    const float2 there = 2.0f * next - after;
    const float off = max(search.apart, kBlur);
    // Without these limits single pixels of letters would pass as well. That hardly shows, but each keeps all that a
    // graphics card computes together with it waiting for its closer look.
    const bool isThin = max(last.x - last.y, next.x - next.y) < kThin * search.apart;
    const bool isRim = search.isClose && isThin && Overlap(last, after, 0.0f);
    const bool runs = Overlap(last, there.xx, off) &&
        abs(there.y - last.y) < max(0.5f * abs(next.x - last.x), off);
    return isRim || runs;
}

// Whether two pixels beside each other show one solid. A thin bar seen lengthwise can run away from the view by more
// than its thickness from one to the other.
bool IsOneSolid(Search search, float2 last, float2 lastAt, float2 next, float2 nextAt)
{
    bool isOne = GoesOn(search, last, next);
    [branch]
    if (kTellsSolids && !isOne && next.x > 0.0f)
        isOne = RunsOn(search, last, lastAt, next, nextAt) || RunsOn(search, next, nextAt, last, lastAt);
    return isOne;
}

// Halfway back, again and again, to the two pixels beside each other between which the solid seems to end, then to just
// round the place where the way passes from the one into the other. That costs no read, and by rough places a way could
// win that is not the nearest.
Stretch Narrowed(Search search, Stretch stretch)
{
    const float2 way = NeonWay(stretch.turn);
    [loop]
    for (uint step = 0u; step < 16u && stretch.ends.y - stretch.ends.x > 1.0f; ++step)
    {
        const float middle = 0.5f * (stretch.ends.x + stretch.ends.y);
        const float2 span = SpanAt(search.here + way * middle);
        const bool goesOn = GoesOn(search, stretch.last, span);
        stretch.ends = goesOn ? float2(middle, stretch.ends.y) : float2(stretch.ends.x, middle);
        stretch.last = goesOn ? span : stretch.last;
    }
    const float2 lastAt = floor(search.here + way * stretch.ends.x);
    const float2 nextAt = floor(search.here + way * stretch.ends.y);
    // Into the next column, and into the next row.
    const float2 border = (max(lastAt, nextAt) - search.here) / way;
    const float2 first = lastAt != nextAt ? border : stretch.ends.y;
    const float2 second = lastAt != nextAt ? border : stretch.ends.x;
    stretch.ends = float2(min(first.x, first.y) - kBeside, max(second.x, second.y) + kBeside);
    return stretch;
}

// Whether the solid does end in this stretch: two pixels beside each other decide. A long stride can also seem to lead out
// of it where it runs away from the view.
bool Ends(Search search, inout Stretch stretch)
{
    stretch = Narrowed(search, stretch);
    const float2 way = NeonWay(stretch.turn);
    float2 lastAt = floor(search.here + way * stretch.ends.x) + 0.5f;
    float2 nextAt = floor(search.here + way * stretch.ends.y) + 0.5f;
    const float2 border = (0.5f * (lastAt + nextAt) - search.here) / way;
    float2 last = stretch.last;
    [branch]
    if (lastAt.x != nextAt.x && lastAt.y != nextAt.y)
    {
        // Past a corner a steep face makes two steps at once, so the pixel between them comes first.
        const float2 cornerAt = border.x < border.y ? float2(nextAt.x, lastAt.y) : float2(lastAt.x, nextAt.y);
        const float2 corner = SpanAt(cornerAt);
        const bool goesOn = IsOneSolid(search, last, lastAt, corner, cornerAt);
        last = goesOn ? corner : last;
        lastAt = goesOn ? cornerAt : lastAt;
        nextAt = goesOn ? nextAt : cornerAt;
    }
    const bool ends = !IsOneSolid(search, last, lastAt, SpanAt(nextAt), nextAt);
    if (ends) stretch.ends = lastAt.x != nextAt.x ? border.x : border.y;
    return ends;
}

// The nearer one of the best end yet and the first on a way, looked for in strides. A careful look goes on where the
// solid only seems to end.
Stretch NearerOn(Search search, float turn, Stretch best, bool isCareful)
{
    const float2 to = NeonWay(turn);
    float stride = search.stride;
    Stretch way;
    way.ends = search.from;
    way.last = search.span;
    way.turn = turn;
    [branch]
    if (isCareful) way.last = SpanAt(search.here + to * search.from);
    // Between the ways of the quick look an edge can be a little nearer than what that found.
    bool goesOn = way.last.x > 0.0f;
    [loop]
    for (uint step = 0u; step < kMostSteps && way.ends.y < best.ends.y && goesOn; ++step)
    {
        way.ends = float2(way.ends.y, min(way.ends.y + stride, best.ends.y));
        float2 next = SpanAt(search.here + to * way.ends.y);
        goesOn = GoesOn(search, way.last, next);
        [branch]
        if (isCareful && !goesOn)
        {
            goesOn = !Ends(search, way);
            next = SpanAt(search.here + to * way.ends.y);
            // A face that needed this goes on the same way, and a long stride would only be taken back.
            stride = 1.0f;
        }
        way.last = goesOn ? next : way.last;
    }
    [branch]
    if (!goesOn) best = way;
    [branch]
    if (!goesOn && !isCareful) best = Narrowed(search, way);
    return best;
}

// Where the solid ends nearest, or seems to.
Stretch NearestEnd(Search search, float reach, bool isCareful)
{
    Stretch best;
    best.ends = reach;
    best.last = search.span;
    best.turn = 0.0f;
    // Each of the four pixels has directions of its own.
    const uint2 corner = uint2(search.here) & 1u;
    const float turned = float(corner.x + 2u * corner.y) / (4.0f * kRays);
    [loop]
    for (uint ray = 0u; ray < kRays; ++ray)
    {
        // Far apart one after another, so that a near edge soon keeps the other rays short.
        best = NearerOn(search, (ray * 3u % kRays) / float(kRays) + turned, best, isCareful);
    }
    // The edge's nearest point lies between rays.
    [loop]
    for (float between = 0.5f / kRays; between > 0.1f / kRays && best.ends.x < reach; between *= 0.5f)
    {
        const float start = best.turn;
        [loop]
        for (int side = -1; side <= 1; side += 2)
        {
            // Over a place between, because near its rim a solid is thin and can lie all before or behind the middle.
            Stretch way;
            way.turn = start + side * between;
            const float2 to = NeonWay(way.turn) * best.ends.x;
            const float2 middle = SpanAt(search.here + 0.7f * to);
            const bool goesOn = GoesOn(search, search.span, middle);
            way.ends = (goesOn ? float2(0.7f, 1.0f) : float2(0.0f, 0.7f)) * best.ends.x;
            way.last = goesOn ? middle : search.span;
            [branch]
            if (!goesOn || !GoesOn(search, middle, SpanAt(search.here + to)))
            {
                [branch]
                if (isCareful) best = NearerOn(search, way.turn, best, true);
                else best = Narrowed(search, way);
            }
        }
    }
    return best;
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
    const float unit = PixelsPerUnit(position.w);
    Search search;
    search.here = position.xy;
    search.span = SpanAt(position.xy);
    search.stride = max(kStride * unit, 1.0f);
    search.from = 0.0f;
    // One and a half steps, because the two sides of a thin bar can be stored a step apart.
    search.apart = max(NeonNearnessOf(kApart, position.w), 1.5f * kNeonNearnessStep);
    search.isClose = kApart * unit >= 1.0f;
    // Not beside the tubes of a texture.
    bool tube = search.span.x > 0.0f;
    float depth = tube ? reach : 0.0f;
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
        // Looking closely at each edge would cost twice as much, and nearly always the nearest one is real.
        Stretch found = NearestEnd(search, reach, false);
        bool ends = found.ends.x < reach;
        const bool isReal = Ends(search, found);
        [branch]
        if (kTellsSolids && ends && !isReal)
        {
            search.from = found.ends.x;
            found = NearestEnd(search, reach, true);
            ends = found.ends.x < reach;
        }
        if (ends) place = position.xy + NeonWay(found.turn) * found.ends.x;
    }
    place = NearestOfFour(position.xy, place);
    const bool found = tube && place.x > 0.5f * kNowhere;
    const float2 way = MeanOfFour(position.xy, found ? normalize(place - position.xy) : 0.0f);
    float turn = 0.0f;
    if (found)
    {
        depth = min(distance(position.xy, place), reach);
        turn = atan2(way.y, way.x) / 6.2831853f;
    }
    // The turn can be negative, which only a signed whole number keeps.
    const uint direction = uint(int(round(turn * 256.0f))) & 255u;
    return NeonDraw << 24u | direction << 16u | min(uint(depth * 64.0f + 0.5f), 65535u);
}
