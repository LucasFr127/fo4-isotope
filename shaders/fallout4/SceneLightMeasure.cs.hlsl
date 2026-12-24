// SPDX-License-Identifier: LicenseRef-FO4Isotope-GPL-3.0-or-later-with-CommonLibF4-Exceptions

// Measures the light on the scene's surfaces once a frame, before the tone map reads it. Light
// Contrast turns around the level this finds, the mean in stops over every lit surface alike, so
// that neither a lamp nor a dark corner decides it alone.
Texture2D<float4> Fo4HdrSurfaceDiffuse : register(t0);
RWStructuredBuffer<float4> Fo4HdrSceneLight : register(u0);

cbuffer Fo4HdrSceneLightConstants : register(b0)
{
    // The pixels the game's composites drew, from the textures' top-left corner, and how many of
    // them there are per pixel the tone map draws.
    uint2 Fo4HdrSceneLightRegion;
    float2 Fo4HdrSceneLightScale;
    // How far this frame moves the measurement; 1 replaces it.
    float Fo4HdrSceneLightBlend;
    float3 Fo4HdrSceneLightPadding;
}

// One group of 32 by 32 threads takes 3 by 3 pixels a thread, spread evenly over the picture.
static const uint kSide = 32u;
static const uint kTaps = 3u;
// The sky and unlit surfaces get less light than this.
static const float kUnlit = 0.003f;
// With fewer lit pixels, a hundredth of all, the last measurement stays.
static const float kEnough = 92.0f;

// The sum of the lit pixels' log2 light, then their number.
groupshared float2 gs_light[kSide * kSide];

[numthreads(kSide, kSide, 1)]
void main(uint3 id : SV_GroupThreadID, uint index : SV_GroupIndex)
{
    float2 sum = 0.0f;
    [unroll]
    for (uint tap = 0u; tap < kTaps * kTaps; ++tap)
    {
        const uint2 cell = id.xy * kTaps + uint2(tap % kTaps, tap / kTaps);
        const uint2 texel = (2u * cell + 1u) * Fo4HdrSceneLightRegion / (2u * kSide * kTaps);
        const float level = 3.0f *
            dot(Fo4HdrSurfaceDiffuse.Load(int3(texel, 0)).rgb, float3(0.2126f, 0.7152f, 0.0722f));
        // Infinity and NaN fail the second test.
        sum += level > kUnlit && level < 65504.0f ? float2(log2(level), 1.0f) : 0.0f;
    }
    gs_light[index] = sum;
    GroupMemoryBarrierWithGroupSync();

    [branch]
    if (id.x == 0u)
    {
        for (uint column = 1u; column < kSide; ++column) sum += gs_light[index + column];
        gs_light[index] = sum;
    }
    GroupMemoryBarrierWithGroupSync();

    [branch]
    if (index == 0u)
    {
        for (uint row = 1u; row < kSide; ++row) sum += gs_light[row * kSide];
        const float4 last = Fo4HdrSceneLight[0];
        const float held = last.w != 0.0f ? last.x : log2(0.18f);
        const float level = sum.y >= kEnough ? sum.x / sum.y : held;
        Fo4HdrSceneLight[0] = float4(
            last.w != 0.0f ? lerp(held, level, Fo4HdrSceneLightBlend) : level, Fo4HdrSceneLightScale, 1.0f);
    }
}
