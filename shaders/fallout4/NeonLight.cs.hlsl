// SPDX-License-Identifier: LicenseRef-FO4Isotope-GPL-3.0-or-later-with-CommonLibF4-Exceptions

// The light that neon tubes cast on what lies right behind them, at an eighth of the picture's size. A tube
// lights a surface at a distance h behind it by its picture spread with h / (2 pi (h^2 + s^2)^1.5), which a sum of ever
// wider Gaussians makes, so ever smaller copies of the tubes' picture do.

#include "HalvedImage.hlsli"
#include "NeonLight.hlsli"

#if defined(FO4HDR_NEON_GATHER)
// The second of NeonTubeMask.ps.hlsl's results, the finished scene and the game's depth.
Texture2D<float> NeonNearest : register(t0);
Texture2D<float4> NeonScene : register(t1);
Texture2D<float> NeonSurfaceDepth : register(t2);
#else
// The tubes' light with its luminance times their distance from the surface, then the luminance times the surface's
// distance from the camera.
Texture2D<float4> NeonCast : register(t0);
Texture2D<float4> NeonAhead : register(t1);
#endif
SamplerState NeonLinearClamp : register(s0);
RWTexture2D<float4> NeonCastResult : register(u0);
RWTexture2D<float> NeonAheadResult : register(u1);

#if defined(FO4HDR_NEON_GATHER)
static const uint kCell = 8u;
// Explosions and the like in front of a tube are not its light.
static const float kBrightest = 20.0f;
// In units, how far behind a tube its light still counts in full; at twice that it is gone.
static const float kReach = 30.0f;

// White strips and dim lamps have the game's neon shaders, too. A lit wall behind a tube makes its color paler.
float CastsLight(float3 color)
{
    const float brightest = Brightest(color);
    const float darkest = min(min(color.r, color.g), color.b);
    return saturate((0.35f - darkest / max(brightest, 1.0e-6f)) / 0.15f) * saturate(brightest / 0.45f - 1.0f);
}

void AddTube(uint2 pixel, float mark, inout float4 cast, inout float ahead)
{
    const uint draw = uint(mark);
    const float share = NeonLightShares[draw >> 2u][draw & 3u];
    const float2 place = (float2(pixel) + 0.5f) * NeonLightScenePerPixel;
    // The game's mist leaves a pixel here and there that is no number, which max() turns into 0.
    const float3 light = min(max(NeonScene.Load(int3(place, 0)).rgb, 0.0f), kBrightest);
    const float surface = NeonSurfaceAhead(NeonSurfaceDepth.Load(int3(place * NeonLightDepthScale, 0)));
    const float behind = max(surface - NeonViewDepth(frac(mark)), 0.0f);
    const float counted = abs(share) * (share < 0.0f ? 1.0f : CastsLight(light)) * saturate(2.0f - behind / kReach);
    const float luminance = counted * dot(light, kNeonLuminance);
    cast += float4(counted * light, luminance * behind);
    ahead += luminance * min(surface, 65504.0f) / kNeonFarUnits;
}

[numthreads(8, 8, 1)]
void mainGather(uint3 thread : SV_DispatchThreadID)
{
    const uint2 cell = NeonLightTubes + thread.xy;
    float4 cast = 0.0f;
    float ahead = 0.0f;
    uint2 size;
    NeonNearest.GetDimensions(size.x, size.y);
    [loop]
    for (uint block = 0u; block < kCell * kCell / 4u; ++block)
    {
        const uint2 corner = cell * kCell + 2u * uint2(block % (kCell / 2u), block / (kCell / 2u));
        const float4 marks = NeonNearest.GatherRed(NeonLinearClamp, (float2(corner) + 1.0f) / size);
        [branch]
        if (any(marks >= 1.0f))
        {
            const uint2 places[4] = {uint2(0u, 1u), uint2(1u, 1u), uint2(1u, 0u), uint2(0u, 0u)};
            [loop]
            for (uint index = 0u; index < 4u; ++index)
            {
                [branch]
                if (marks[index] >= 1.0f) AddTube(corner + places[index], marks[index], cast, ahead);
            }
        }
    }
    NeonCastResult[cell] = cast / (kCell * kCell);
    NeonAheadResult[cell] = ahead / (kCell * kCell);
}

#elif defined(FO4HDR_NEON_HALVE)

[numthreads(8, 8, 1)]
void mainHalve(uint3 texel : SV_DispatchThreadID)
{
    uint2 size;
    NeonCastResult.GetDimensions(size.x, size.y);
    const float2 reach = 1.0f / float2(size);
    const float2 center = (float2(texel.xy) + 0.5f) * reach;
    NeonCastResult[texel.xy] = Fo4HdrHalved(NeonCast, NeonLinearClamp, center, reach, 1.0f);
    NeonAheadResult[texel.xy] = Fo4HdrHalved(NeonAhead, NeonLinearClamp, center, reach, 1.0f).r;
}

#else

static const uint kLevels = 5u;
// How far the reads below spread a cell of each level, in cells of the first one, as a standard deviation.
static const float kSpread[kLevels] = {0.76f, 1.89f, 3.95f, 7.93f, 16.1f};
static const float kCellPixels = 8.0f;
// A tube's middle lies this many units farther from the surface than its face.
static const float kTubeRadius = 0.8f;

// Four reads half a texel off, which hide a small level's texels.
float4 Smoothed(Texture2D<float4> levels, float2 place, uint level)
{
    uint2 size;
    uint count;
    levels.GetDimensions(level, size.x, size.y, count);
    const float2 off = 0.5f / float2(size);
    return 0.25f * (levels.SampleLevel(NeonLinearClamp, place + float2(-off.x, -off.y), level) +
        levels.SampleLevel(NeonLinearClamp, place + float2(off.x, -off.y), level) +
        levels.SampleLevel(NeonLinearClamp, place + float2(-off.x, off.y), level) +
        levels.SampleLevel(NeonLinearClamp, place + float2(off.x, off.y), level));
}

[numthreads(8, 8, 1)]
void mainMix(uint3 thread : SV_DispatchThreadID)
{
    const uint2 cell = NeonLightFirst + thread.xy;
    uint2 size;
    NeonCastResult.GetDimensions(size.x, size.y);
    const float2 place = (float2(cell) + 0.5f) / float2(size);
    float4 mixed = 0.0f;
    [unroll]
    for (uint level = 0u; level < kLevels; ++level)
    {
        const float4 cast = Smoothed(NeonCast, place, level);
        const float luminance = max(dot(cast.rgb, kNeonLuminance), 1.0e-7f);
        const float ahead = Smoothed(NeonAhead, place, level).r;
        const float unitsPerPixel =
            ahead / luminance * kNeonFarUnits * ClipToView[0].x * 2.0f / NeonLightPicture.x;
        const float wide = (cast.a / luminance + kTubeRadius) /
            max(unitsPerPixel * kSpread[level] * kCellPixels, 1.0e-6f);
        // The Gaussians' shares of that spread, for widths that double: ln 2 sqrt(2 / pi) w exp(-w^2 / 2).
        mixed += 0.55305f * wide * exp(-0.5f * wide * wide) * float4(cast.rgb, ahead);
    }
    // A round tube gives a surface half pi of what its picture does.
    NeonCastResult[cell] = 1.5707963f * NeonLightStrength * mixed;
}

#endif
