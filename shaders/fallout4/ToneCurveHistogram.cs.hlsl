// SPDX-License-Identifier: LicenseRef-FO4Isotope-GPL-3.0-or-later-with-CommonLibF4-Exceptions
// The histogram behind the Tone Curve's graph: mainCount sorts the picture that the curve
// gets by the curve's own levels, and mainPaint draws how much of it each level has.
#include "../tonemap/ToneCurve.hlsli"

cbuffer ToneCurveHistogramConstants : register(b0)
{
    // The picture, of which every RowStep-th strip of eight rows is counted.
    uint2 PictureSize;
    uint RowStep;
    // 0 for all channels together, 1 for red, 2 for green and 3 for blue.
    uint Curve;
    // What the picture holds: 0 for BT.709 light, 1 for BT.2020 light and 2 for a host's scene format.
    uint Coding;
    // What 1 is there, where white is 1.
    float White;
    // The level at the graph's right end.
    float Top;
    // How many texels are counted.
    float Texels;
}

Texture2D<float4> Picture : register(t0);
Texture2D<uint> Levels : register(t1);
RWTexture2D<uint> Counts : register(u0);
RWTexture2D<unorm float4> Columns : register(u1);

static const uint kFo4HdrHistogramColumns = 256u;
static const uint kFo4HdrHistogramRows = 128u;

[numthreads(8, 8, 1)]
void mainCount(uint3 id : SV_DispatchThreadID)
{
    const uint2 place = uint2(id.x, (id.y / 8u) * RowStep * 8u + id.y % 8u);
    if (any(place >= PictureSize))
        return;
    float3 light = Picture[place].rgb;
    if (Coding == 2u)
        light = pow(max(light, 0.0f), 2.2f);
    light *= White;
    if (Coding == 1u)
        light = Fo4HdrReducePrimaries(light);
    const float3 share = Fo4HdrToneCurveLevel(max(light, 0.0f)) / Top;
    const uint3 column = min(uint3(share * float(kFo4HdrHistogramColumns)), kFo4HdrHistogramColumns - 1u);
    [unroll] for (uint channel = 0u; channel < 3u; ++channel)
        InterlockedAdd(Counts[uint2(column[channel], channel)], 1u);
}

// How much of the picture a column has, 1 where all have the same. Its neighbors count too, since a
// picture with few codes leaves columns out.
float Fo4HdrHistogramShare(int column)
{
    static const float weights[5] = {0.0625f, 0.25f, 0.375f, 0.25f, 0.0625f};
    const float3 channels = Curve == 0u ? 1.0f / 3.0f : float3(Curve.xxx == uint3(1u, 2u, 3u));
    float counted = 0.0f;
    [unroll] for (int offset = -2; offset <= 2; ++offset)
    {
        const int beside = clamp(column + offset, 0, int(kFo4HdrHistogramColumns) - 1);
        const float3 levels = float3(Levels[uint2(beside, 0)], Levels[uint2(beside, 1)], Levels[uint2(beside, 2)]);
        counted += weights[offset + 2] * dot(levels, channels);
    }
    return counted * float(kFo4HdrHistogramColumns) / Texels;
}

// White, for the menu's own tint. The height bends toward the top, so that one level with most of the
// picture, such as a black border, leaves the others visible.
[numthreads(8, 8, 1)]
void mainPaint(uint3 id : SV_DispatchThreadID)
{
    const float height = float(kFo4HdrHistogramRows) * (1.0f - exp(-0.45f * Fo4HdrHistogramShare(int(id.x))));
    Columns[id.xy] = float4(1.0f, 1.0f, 1.0f, saturate(height - float(kFo4HdrHistogramRows - 1u - id.y)));
}
