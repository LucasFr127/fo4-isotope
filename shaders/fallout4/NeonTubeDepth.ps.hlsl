// SPDX-License-Identifier: LicenseRef-FO4Isotope-GPL-3.0-or-later-with-CommonLibF4-Exceptions
// How deep each pixel of a neon draw lies in its shape, and which way its nearest edge is. Rays
// find the edge, each only as far as the nearest one yet. An edge is also where the view passes from one solid to
// another, so the strokes of a sign are shapes of their own from any angle, even where one covers part of the next. The
// four pixels that a graphics card draws together share what they find, because next to the narrow end of a gap the few
// rays of one can all miss it.
// For wide tubes one pixel of each square of four does that alone, into an image of half the width and height
// (FO4HDR_QUARTER), and every pixel then works its edge out from the nearest four of these looks (FO4HDR_FROM_QUARTER).

#include "NeonTubeConstants.hlsli"

Texture2D<uint> NeonQuarter : register(t8);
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
// Stored by a look for a square that found no edge.
static const uint kNoEdge = 16383u;

struct Search
{
    float2 here;
    float2 span;
    // How far its rays are turned from those of its neighbors, as a share of a full turn.
    float turned;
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
    [loop]
    for (uint ray = 0u; ray < kRays; ++ray)
    {
        // Far apart one after another, so that a near edge soon keeps the other rays short.
        best = NearerOn(search, (ray * 3u % kRays) / float(kRays) + search.turned, best, isCareful);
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

// The place of the nearest edge, or nowhere.
float2 EdgeOf(Search search, float reach)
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
    return ends ? search.here + NeonWay(found.turn) * found.ends.x : kNowhere;
}

// The pixels of a square, of which the first that the draw covers looks for all four.
int2 PixelOf(uint number)
{
    return int2(number + 1u >> 1u & 1u, number & 1u);
}

// The way to the edges right beside this pixel, or zero.
float2 WayBeside(Search search)
{
    float2 way = 0.0f;
    [unroll]
    for (int index = 0; index < 4; ++index)
    {
        const float2 to = index < 2 ? float2(2 * index - 1, 0.0f) : float2(0.0f, 2 * index - 5);
        const float2 next = search.here + to;
        way += IsOneSolid(search, search.span, search.here, SpanAt(next), next) ? 0.0f : to;
    }
    return way;
}

// The place of the nearest edge by the looks for the four squares round this pixel, or nowhere.
float2 EdgeBySquares(Search search)
{
    const int2 here = int2(search.here);
    const int2 side = (here & 1) * 2 - 1;
    // The way to each look's edge, then how far that is.
    float3 edges[4];
    float3 nearest = float3(0.0f, 0.0f, -kNowhere);
    int index;
    [unroll]
    for (index = 0; index < 4; ++index)
    {
        const int2 square = (here >> 1) + side * int2(index & 1, index >> 1);
        const uint texel = NeonQuarter.Load(int3(square, 0));
        const float2 at = square * 2 + PixelOf(texel >> 14u & 3u) + 0.5f;
        const float2 way = NeonWay((texel >> 16u & 255u) / 256.0f);
        const float2 to = at + way * ((texel & kNoEdge) / 16.0f) - search.here;
        // The edge goes on as a line, and this pixel is inside.
        const float across = max(dot(to, way), 0.5f);
        // Past the end of the edge nothing ends on that line. There the place that the look found counts, if it looked
        // in the same solid.
        const bool isThere = !GoesOn(search, search.span, SpanAt(search.here + way * (across + 0.75f)));
        const bool isOne = GoesOn(search, search.span, SpanAt(at));
        const float3 edge = isThere || length(to) < 0.5f ? float3(way, across) : float3(normalize(to), length(to));
        const bool counts = texel >> 24u == NeonDraw && (texel & kNoEdge) != kNoEdge && (isThere || isOne);
        edges[index] = counts ? edge : float3(way, -kNowhere);
        nearest = edges[index].z < nearest.z ? edges[index] : nearest;
    }
    // The mean of those that see the same edge, because the staircase of its pixels puts each a little off.
    float4 sum = 0.0f;
    [unroll]
    for (index = 0; index < 4; ++index)
    {
        const bool isSame = edges[index].z < nearest.z + 2.5f && dot(edges[index].xy, nearest.xy) > 0.8f;
        sum += isSame ? float4(edges[index], 1.0f) : 0.0f;
    }
    // A square whose middle lies outside the shape has no look, so in a thin tube the nearest edge can be missing.
    const float2 beside = WayBeside(search);
    const bool isBeside = nearest.z > 1.0f && any(beside != 0.0f);
    const float2 to = isBeside ? 0.5f * normalize(beside) : normalize(sum.xy) * sum.z / sum.w;
    return isBeside || nearest.z < -0.5f * kNowhere ? search.here + to : kNowhere;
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

Search SearchFrom(float2 here, uint2 neighbor, float viewDepth)
{
    const float unit = PixelsPerUnit(viewDepth);
    Search search;
    search.here = here;
    search.span = SpanAt(here);
    search.turned = float((neighbor.x & 1u) + 2u * (neighbor.y & 1u)) / (4.0f * kRays);
    search.stride = max(kStride * unit, 1.0f);
    search.from = 0.0f;
    // One and a half steps, because the two sides of a thin bar can be stored a step apart.
    search.apart = max(NeonNearnessOf(kApart, viewDepth), 1.5f * kNeonNearnessStep);
    search.isClose = kApart * unit >= 1.0f;
    return search;
}

// Whether a color is a tube's. A texture shows its tubes itself.
bool IsTube(float3 color)
{
#ifdef FO4HDR_TEXTURED
    return true;
#else
    return IsColored(color) && Shine(BaseColor.rgb) > 0.0f;
#endif
}

// As a share of a full turn, in 8 bits. It can be negative, which only a signed whole number keeps.
uint Direction(float2 way)
{
    return uint(int(round(atan2(way.y, way.x) / 6.2831853f * 256.0f))) & 255u;
}

#ifdef FO4HDR_QUARTER

// The draw's number in the top 8 bits, the edge's direction in the next 8, which pixel of the square looked in 2, and
// the distance in the rest, in 16ths of a pixel.
uint main(float4 position : SV_POSITION0) : SV_Target0
{
    const uint2 square = uint2(position.xy);
    uint number = 0u;
    [unroll]
    for (uint next = 4u; next-- > 0u;)
        number = SpanAt(2u * square + PixelOf(next) + 0.5f).x > 0.0f ? next : number;
    const Search search = SearchFrom(2u * square + PixelOf(number) + 0.5f, square, position.w);
    const bool tube = search.span.x > 0.0f && IsTube(BaseColor.rgb);
    float2 place = kNowhere;
    [branch]
    if (tube) place = EdgeOf(search, NeonReach(position.w));
    const bool found = place.x > 0.5f * kNowhere;
    const float2 way = MeanOfFour(position.xy, found ? normalize(place - search.here) : 0.0f);
    const uint away = min(uint(distance(search.here, place) * 16.0f + 0.5f), kNoEdge);
    return tube ? NeonDraw << 24u | (found ? Direction(way) : 0u) << 16u | number << 14u | away : 0u;
}

#else

// The draw's number in the top 8 bits, the edge's direction in the next 8, and its distance in the rest, in 64ths of a
// pixel.
uint main(float4 position : SV_POSITION0, float4 texcoord : TEXCOORD0
#ifdef FO4HDR_VERTEX_COLOR
    , float4 vertexColor : COLOR0
#endif
    ) : SV_Target0
{
    const float reach = NeonReach(position.w);
    const Search search = SearchFrom(position.xy, uint2(position.xy), position.w);
    // Not beside the tubes of a texture.
    const bool isDrawn = search.span.x > 0.0f;
#ifdef FO4HDR_VERTEX_COLOR
    const float3 color = NeonColor(vertexColor).rgb;
#else
    const float3 color = BaseColor.rgb;
#endif
    // A lamp's dim part keeps its true depth, which the bright part beside it reads.
    const bool tube = isDrawn && IsTube(color);
    float2 place = kNowhere;
    [branch]
#ifdef FO4HDR_FROM_QUARTER
    if (tube) place = EdgeBySquares(search);
#else
    if (tube) place = EdgeOf(search, reach);
    place = NearestOfFour(position.xy, place);
#endif
    const bool found = tube && place.x > 0.5f * kNowhere;
    const float2 way = MeanOfFour(position.xy, found ? normalize(place - position.xy) : 0.0f);
    const float depth = found ? min(distance(position.xy, place), reach) : isDrawn ? reach : 0.0f;
    return NeonDraw << 24u | (found ? Direction(way) : 0u) << 16u | min(uint(depth * 64.0f + 0.5f), 65535u);
}

#endif
