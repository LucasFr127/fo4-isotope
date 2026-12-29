// SPDX-License-Identifier: MIT
// Copyright (c) 2022-2026, NVIDIA CORPORATION. All rights reserved.
// Upstream: NVIDIAGameWorks/dxvk-remix@7a96c4d300859651656444a0f3d5650a7076a909/src/dxvk/shaders/rtx/pass/local_tonemap
// (luminance, exposure_weight, blend, blend_laplacian, final_combine), image_utils/generate_mipmap
// and tonemap/tonemapping.slangh, MIT.
// Modification: Local Tone Mapping fuses three synthetic exposures of the scene's luminance
// at the base's resolution through Remix's legacy ACES approximation, inverts the same curve
// into a scene-linear log2 gain, fits log2 guided-upsampling coefficients, fades a lift
// out on bright pixels as Remix fades the gain near black, and keeps a pull-down off dark ones.
// See THIRD_PARTY_NOTICES.md for the retained MIT permission text.
#ifndef FO4HDR_LOCAL_TONE_MAPPING_HLSLI
#define FO4HDR_LOCAL_TONE_MAPPING_HLSLI

// Remix's default exposure, which also puts a 0.18 scene grey near display 0.47.
static const float Fo4HdrLocalToneMappingProxyExposure = 0.75f;
static const float Fo4HdrLocalToneMappingSigma = 4.0f;
static const float Fo4HdrLocalToneMappingMaxEv = 4.0f;
static const float Fo4HdrLocalToneMappingDarkThreshold = 0.007f;
// The proxy display values over which a lift fades out on bright pixels.
static const float Fo4HdrLocalToneMappingBrightFadeStart = 0.5f;
static const float Fo4HdrLocalToneMappingBrightFadeEnd = 0.9f;
// The scene luminance from which down no pixel is pulled down: two stops under 0.18.
static const float Fo4HdrLocalToneMappingDarkestPulled = 0.045f;
static const float Fo4HdrLocalToneMappingCoefficientEpsilon = 0.1f;
static const float Fo4HdrLocalToneMappingLogFloor = 5.9604644775390625e-08f;

float Fo4HdrLocalToneMappingLuminance(float3 color)
{
    return dot(color, float3(0.2126f, 0.7152f, 0.0722f));
}

// The raw alpha tag 4/255 marks pixels the tone map returns unexposed.
bool Fo4HdrLocalToneMappingTagged(float tag)
{
    return abs(tag * 255.0f - 4.0f) < 0.25f;
}

bool Fo4HdrLocalToneMappingFinite(float value)
{
    // An exponent test survives FXC's optimizer, where isfinite can be folded away.
    return (asuint(value) & 0x7f800000u) != 0x7f800000u;
}

float Fo4HdrLocalToneMappingAces(float x)
{
    return saturate((x * (2.51f * x + 0.03f)) / (x * (2.43f * x + 0.59f) + 0.14f));
}

// The fixed SDR proxy every exposure is judged in: Remix's curve, then gamma 2.2.
float Fo4HdrLocalToneMappingProxy(float sceneValue)
{
    return pow(Fo4HdrLocalToneMappingAces(max(sceneValue, 0.0f)), 1.0f / 2.2f);
}

// Positive root of (2.51 - 2.43v)x^2 + (0.03 - 0.59v)x - 0.14v = 0 for v = y^2.2, in the
// form that does not cancel near black. The proxy reaches 1 at x of about 7.24.
float Fo4HdrLocalToneMappingInverseProxy(float display)
{
    const float v = pow(saturate(display), 2.2f);
    const float a = 2.51f - 2.43f * v;
    const float b = 0.03f - 0.59f * v;
    const float root = sqrt(max(b * b + 0.56f * v * a, 0.0f));
    if (b >= 0.0f)
        return root + b > 0.0f ? 0.28f * v / (root + b) : 0.0f;
    return (root - b) / (2.0f * a);
}

// A proxy input's display values in the highlight, mid and shadow exposures, which reach
// `reach.y` stops under it and `reach.x` over it.
float3 Fo4HdrLocalToneMappingExposures(float proxyValue, float2 reach)
{
    return float3(
        Fo4HdrLocalToneMappingProxy(proxyValue * exp2(-reach.y)),
        Fo4HdrLocalToneMappingProxy(proxyValue),
        Fo4HdrLocalToneMappingProxy(proxyValue * exp2(reach.x)));
}

float3 Fo4HdrLocalToneMappingWeights(float3 lumas)
{
    const float3 difference = lumas - 0.5f;
    float3 weights = exp(-0.5f * difference * difference *
        (Fo4HdrLocalToneMappingSigma * Fo4HdrLocalToneMappingSigma));
    return weights / (dot(weights, 1.0f) + 0.00001f);
}

// The side in pixels of the guide blocks that cover a scene: ceil(scene / blocks), for any scene
// wider than the block squared. A GPU may divide through a reciprocal, which puts 1440 / 480 a hair
// above 3, so a little comes off before the ceiling. An integer division took longer.
float Fo4HdrLocalToneMappingBlockSide(uint sceneWidth, uint blocksWide)
{
    return ceil(float(sceneWidth) / float(blocksWide) - 1.0f / 256.0f);
}

// The scene light a pixel gives Halation: at most a hundred times white. The game's glints pass a thousand
// and come and go with every frame, and each would blink as a red spot.
float3 Fo4HdrHalationLimited(float3 scene, float exposure)
{
    const float brightest = max(scene.r, max(scene.g, scene.b)) * exposure;
    return scene * (100.0f / max(brightest, 100.0f));
}

// The scalar gain for a pixel of exposed scene luminance, given its fitted (a, b).
float Fo4HdrLocalToneMappingPixelGain(float2 coefficients, float luminance)
{
    const float clamped = max(luminance, Fo4HdrLocalToneMappingLogFloor);
    const float light = log2(clamped);
    const float display = Fo4HdrLocalToneMappingProxy(clamped * Fo4HdrLocalToneMappingProxyExposure);
    float stops = clamp(coefficients.x * light + coefficients.y,
        -Fo4HdrLocalToneMappingMaxEv, Fo4HdrLocalToneMappingMaxEv);
    // A lift fades out on pixels that are already bright: fusion stacks a small highlight's
    // contrast on the lifted area around it, which would brighten the highlight too.
    if (stops > 0.0f)
        stops *= 1.0f - smoothstep(Fo4HdrLocalToneMappingBrightFadeStart, Fo4HdrLocalToneMappingBrightFadeEnd,
            display);
    // In an area pulled down the same contrast would make a dark fence before the sky darker still.
    // At most half of what a pixel stands over the limit goes, so that no lighter pixel ends up
    // under a darker one, however far the pull-down reaches.
    stops = max(stops, -0.5f * max(light - log2(Fo4HdrLocalToneMappingDarkestPulled), 0.0f));
    const float gain = exp2(stops);
    // Remix's fade toward unity keeps near-black noise from being lifted.
    if (display > Fo4HdrLocalToneMappingDarkThreshold)
        return gain;
    const float fade = display / Fo4HdrLocalToneMappingDarkThreshold;
    return lerp(1.0f, gain, fade * fade);
}

// Bilinear read of the next coarser level at a fine texel. Coarse texel i averages fine
// texels 2i-1..2i+2, so its centre sits at fine index 2i + 0.5.
float4 Fo4HdrLocalToneMappingUpsample(Texture2D<float4> coarse, uint2 fineTexel)
{
    uint width, height;
    coarse.GetDimensions(width, height);
    const float2 position = float2(fineTexel) * 0.5f - 0.25f;
    const float2 origin = floor(position);
    const float2 t = position - origin;
    const int2 maximum = int2(width, height) - 1;
    const int2 p0 = clamp(int2(origin), 0, maximum);
    const int2 p1 = clamp(int2(origin) + 1, 0, maximum);
    const float4 top = lerp(coarse.Load(int3(p0.x, p0.y, 0)), coarse.Load(int3(p1.x, p0.y, 0)), t.x);
    const float4 bottom = lerp(coarse.Load(int3(p0.x, p1.y, 0)), coarse.Load(int3(p1.x, p1.y, 0)), t.x);
    return lerp(top, bottom, t.y);
}

#endif
