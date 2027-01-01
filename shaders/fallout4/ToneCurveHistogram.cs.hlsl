// SPDX-License-Identifier: LicenseRef-FO4Isotope-GPL-3.0-or-later-with-CommonLibF4-Exceptions
// The histogram behind the Tone Curve's graph: mainCount sorts the picture that the curve
// gets by the curve's own levels, and mainPaint draws how much of it each level has had lately.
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
    // How far this picture moves the columns, 1 for all the way.
    float Blend;
}

Texture2D<float4> Picture : register(t0);
Texture2D<uint> Levels : register(t1);
RWTexture2D<uint> Counts : register(u0);
RWTexture2D<float> Shares : register(u0);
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

// How much of the picture a column has, 1 where all have the same. Its neighbors count too, in a bell
// that is 1.7 columns wide: a sky in 11 bits has so few levels that they would stand out as needles.
float Fo4HdrHistogramShare(int column)
{
    const float3 channels = Curve == 0u ? 1.0f / 3.0f : float3(Curve.xxx == uint3(1u, 2u, 3u));
    float counted = 0.0f;
    float weights = 0.0f;
    [unroll] for (int offset = -6; offset <= 6; ++offset)
    {
        const int beside = clamp(column + offset, 0, int(kFo4HdrHistogramColumns) - 1);
        const float3 levels = float3(Levels[uint2(beside, 0)], Levels[uint2(beside, 1)], Levels[uint2(beside, 2)]);
        const float weight = exp(-float(offset * offset) / 6.0f);
        counted += weight * dot(levels, channels);
        weights += weight;
    }
    return counted * float(kFo4HdrHistogramColumns) / (weights * Texels);
}

groupshared float ColumnHeight;

// White, for the menu's own tint. The height bends toward the top, so that one level with most of the
// picture, such as a black border, leaves the others visible.
[numthreads(1, kFo4HdrHistogramRows, 1)]
void mainPaint(uint3 id : SV_DispatchThreadID)
{
    if (id.y == 0u)
    {
        const uint2 column = uint2(id.x, 0u);
        float share = Fo4HdrHistogramShare(int(id.x));
        if (Blend < 1.0f)
            share = Shares[column] + Blend * (share - Shares[column]);
        Shares[column] = share;
        ColumnHeight = float(kFo4HdrHistogramRows) * (1.0f - exp(-0.45f * share));
    }
    GroupMemoryBarrierWithGroupSync();
    Columns[id.xy] = float4(1.0f, 1.0f, 1.0f, saturate(ColumnHeight - float(kFo4HdrHistogramRows - 1u - id.y)));
}
