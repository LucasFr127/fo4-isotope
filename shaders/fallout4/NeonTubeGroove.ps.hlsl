// SPDX-License-Identifier: LicenseRef-FO4Isotope-GPL-3.0-or-later-with-CommonLibF4-Exceptions
// Takes the grooves between the strokes of a neon sign out of its mask. Memory Den's strokes are deeper than
// the gaps between them, so from aside the side of one fills the gap to the next.

#include "NeonTubeConstants.hlsli"

Texture2D<float> NeonNearest : register(t9);

// How steep a stroke's side is at least. The facets of a tube are flatter, unless they are too narrow to see.
static const float kSide = 0.6f;
// In game units: how far from the next stroke a groove reaches, and how much nearer and how wide that one is at least,
// its side included. Two thinner tubes are round as one.
static const float kGroove = 0.45f;
static const float kNearer = 0.5f;
static const float kStroke = 1.5f;

// How far away the draw's nearest part is, or very far outside it.
float DepthAt(float2 at)
{
    const float found = NeonNearest.Load(int3(clamp(at, 0.0f, NeonPicture - 1.0f), 0));
    return uint(found) == NeonDraw ? NeonViewDepth(frac(found)) : 1.0e6f;
}

uint main(float4 position : SV_POSITION0) : SV_Target0
{
    const float unit = PixelsPerUnit(position.w);
    const float2 slope = unit * float2(ddx_fine(position.w), ddy_fine(position.w));
    const float steepness = length(slope);
    // The ball that the game layer measures the distance by can be much larger than the sign.
    if (kGroove * unit < 1.0f || steepness < kSide) discard;
    if (IsBehind(position.w, NeonNearest.Load(int3(position.xy, 0)))) discard;
    // The next stroke lies straight down the slope.
    const float2 down = slope * (unit / steepness);
    if (position.w - DepthAt(position.xy + kGroove * down) < kNearer) discard;
    if (DepthAt(position.xy + kStroke * down) >= 1.0e6f) discard;
    return 0u;
}
