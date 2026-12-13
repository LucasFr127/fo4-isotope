// SPDX-License-Identifier: MIT
// Copyright (c) 2021 Björn Ottosson
// Upstream: bottosson/bottosson.github.io@7561fbab5c8b982020ed212aebb0b8620c44b228/posts/gamutclipping/index.html
// linear_srgb_to_oklab(), oklab_to_linear_srgb(), compute_max_saturation(), find_cusp(),
// find_gamut_intersection(), gamut_clip_preserve_chroma() and gamut_clip_project_to_L_cusp().
// Modified by FO4Isotope on 2026-12-13: ported to HLSL for linear BT.709 and BT.2020 with white
// at 1, in the steps src/tonemap/OklabGamutClip.cpp takes in double: BT.709 with the post's
// coefficients and two Halley steps, BT.2020 from that estimate with four Halley steps on the
// channel its primaries' hues select, two Halley steps at the intersection, colors within
// [0, 1] unchanged and colors under 1e-5 of Oklab chroma clamped. A color darker than its
// hue's cusp keeps its lightness, as gamut_clip_preserve_chroma() does, a brighter one moves
// toward the cusp's lightness, and the step never moves a color outward.
// See THIRD_PARTY_NOTICES.md for the MIT permission text.
#ifndef FO4ISOTOPE_OKLAB_GAMUT_CLIP_HLSLI
#define FO4ISOTOPE_OKLAB_GAMUT_CLIP_HLSLI

// The post's linear sRGB to LMS and back, and Oklab's cube-rooted LMS to Lab and back.
static const float3x3 kFo4HdrOklabBt709ToLms = {
    0.4122214708f, 0.5363325363f, 0.0514459929f,
    0.2119034982f, 0.6806995451f, 0.1073969566f,
    0.0883024619f, 0.2817188376f, 0.6299787005f
};
static const float3x3 kFo4HdrOklabLmsToBt709 = {
    4.0767416621f, -3.3077115913f, 0.2309699292f,
    -1.2684380046f, 2.6097574011f, -0.3413193965f,
    -0.0041960863f, -0.7034186147f, 1.7076147010f
};
static const float3x3 kFo4HdrOklabLmsToLab = {
    0.2104542553f, 0.7936177850f, -0.0040720468f,
    1.9779984951f, -2.4285922050f, 0.4505937099f,
    0.0259040371f, 0.7827717662f, -0.8086757660f
};
static const float3x3 kFo4HdrOklabLabToLms = {
    1.0f, 0.3963377774f, 0.2158037573f,
    1.0f, -0.1055613458f, -0.0638541728f,
    1.0f, -0.0894841775f, -1.2914855480f
};
// The same through FO4Isotope's BT.2020 primaries, as OklabGamutClip.cpp derives them.
static const float3x3 kFo4HdrOklabBt2020ToLms = {
    0.6167557683f, 0.3601984086f, 0.0230458132f,
    0.2651330575f, 0.6358393623f, 0.0990275720f,
    0.1001026310f, 0.2039065205f, 0.6959908470f
};
static const float3x3 kFo4HdrOklabLmsToBt2020 = {
    2.1399067360f, -1.2463895092f, 0.1064827732f,
    -0.8847358629f, 2.1632309824f, -0.2784951196f,
    -0.0485737578f, -0.4545031431f, 1.5030769009f
};
// The Oklab hues of BT.2020's red, green and blue primaries, as unit directions.
static const float2 kFo4HdrOklabBt2020Red = float2(0.912219239f, 0.409702404f);
static const float2 kFo4HdrOklabBt2020Green = float2(-0.887775625f, 0.460276482f);
static const float2 kFo4HdrOklabBt2020Blue = float2(-0.421562129f, -0.906799521f);
static const float kFo4HdrOklabNoStep = 3.402823466e+38f;

float3 Fo4HdrOklabFromLinear(float3 rgb, bool bt2020)
{
    const float3 lms = mul(bt2020 ? kFo4HdrOklabBt2020ToLms : kFo4HdrOklabBt709ToLms, rgb);
    // The sign-keeping cube root the post's cbrtf takes.
    return mul(kFo4HdrOklabLmsToLab, sign(lms) * pow(abs(lms), 1.0f / 3.0f));
}

float3 Fo4HdrOklabToLinear(float3 lab, bool bt2020)
{
    const float3 lms = mul(kFo4HdrOklabLabToLms, lab);
    return mul(bt2020 ? kFo4HdrOklabLmsToBt2020 : kFo4HdrOklabLmsToBt709, lms * lms * lms);
}

// Halley steps toward the saturation, chroma over lightness at lightness 1, where one
// channel, a row of the LMS-to-RGB matrix, reaches zero; rates are each cone's change per
// unit of chroma along the hue, the post's k_l, k_m and k_s.
float Fo4HdrOklabHalleySaturation(float saturation, float3 rates, float3 channel, uint steps)
{
    [unroll] for (uint step = 0; step < steps; ++step)
    {
        const float3 lms = 1.0f + saturation * rates;
        const float f = dot(channel, lms * lms * lms);
        const float f1 = dot(channel, 3.0f * rates * lms * lms);
        saturation -= f * f1 / (f1 * f1 - 0.5f * f * dot(channel, 6.0f * rates * rates * lms));
    }
    return saturation;
}

// Whether a hue lies counterclockwise from one direction and before the next.
bool Fo4HdrOklabBetween(float2 hue, float2 from, float2 to)
{
    return from.x * hue.y - from.y * hue.x >= 0.0f && hue.x * to.y - hue.y * to.x >= 0.0f;
}

// compute_max_saturation(): the post's polynomial for the BT.709 channel that leaves first
// and two Halley steps; BT.2020 continues with four on the channel at zero between its
// primaries' hues: blue between red and green, red between green and blue, else green.
float Fo4HdrOklabMaxSaturation(float2 hue, bool bt2020)
{
    float k0;
    float k1;
    float k2;
    float k3;
    float k4;
    uint channel;
    if (-1.88170328f * hue.x - 0.80936493f * hue.y > 1.0f)
    {
        k0 = 1.19086277f; k1 = 1.76576728f; k2 = 0.59662641f; k3 = 0.75515197f; k4 = 0.56771245f;
        channel = 0u;
    }
    else if (1.81444104f * hue.x - 1.19445276f * hue.y > 1.0f)
    {
        k0 = 0.73956515f; k1 = -0.45954404f; k2 = 0.08285427f; k3 = 0.12541070f; k4 = 0.14503204f;
        channel = 1u;
    }
    else
    {
        k0 = 1.35733652f; k1 = -0.00915799f; k2 = -1.15130210f; k3 = -0.50559606f; k4 = 0.00692167f;
        channel = 2u;
    }
    const float3 rates = mul(kFo4HdrOklabLabToLms, float3(0.0f, hue));
    float saturation = Fo4HdrOklabHalleySaturation(k0 + k1 * hue.x + k2 * hue.y + k3 * hue.x * hue.x +
        k4 * hue.x * hue.y, rates, kFo4HdrOklabLmsToBt709[channel], 2u);
    if (bt2020)
    {
        uint wide = 1u;
        if (Fo4HdrOklabBetween(hue, kFo4HdrOklabBt2020Red, kFo4HdrOklabBt2020Green)) wide = 2u;
        else if (Fo4HdrOklabBetween(hue, kFo4HdrOklabBt2020Green, kFo4HdrOklabBt2020Blue)) wide = 0u;
        saturation = Fo4HdrOklabHalleySaturation(saturation, rates, kFo4HdrOklabLmsToBt2020[wide], 4u);
    }
    return saturation;
}

// find_cusp(): the lightness and chroma of the most chromatic color at a hue.
float2 Fo4HdrOklabCusp(float2 hue, bool bt2020)
{
    const float saturation = Fo4HdrOklabMaxSaturation(hue, bt2020);
    const float3 rgb = Fo4HdrOklabToLinear(float3(1.0f, saturation * hue), bt2020);
    // The largest channel is positive: max only shows FXC pow's domain.
    const float lightness = pow(max(1.0f / max(rgb.r, max(rgb.g, rgb.b)), 0.0f), 1.0f / 3.0f);
    return float2(lightness, lightness * saturation);
}

// find_gamut_intersection(): how far along the line from (L0, 0) to (L1, C1), given as
// float3(L0, L1, C1), the gamut's edge lies. The lower half, from black to the cusp, is exact;
// the upper half takes two Halley steps from the triangle's edge and skips a step no channel
// takes.
float Fo4HdrOklabGamutIntersection(float2 hue, float3 segment, float2 cusp, bool bt2020)
{
    const float l0 = segment.x;
    const float l1 = segment.y;
    const float c1 = segment.z;
    float t;
    [branch] if ((l1 - l0) * cusp.y - (cusp.x - l0) * c1 <= 0.0f)
    {
        t = cusp.y * l0 / (c1 * cusp.x + cusp.y * (l0 - l1));
    }
    else
    {
        t = cusp.y * (l0 - 1.0f) / (c1 * (cusp.x - 1.0f) + cusp.y * (l0 - l1));
        const float3 rates = mul(kFo4HdrOklabLabToLms, float3(0.0f, hue));
        const float3 rate = (l1 - l0) + c1 * rates;
        const float3x3 toRgb = bt2020 ? kFo4HdrOklabLmsToBt2020 : kFo4HdrOklabLmsToBt709;
        [unroll] for (uint step = 0; step < 2u; ++step)
        {
            const float3 lms = (l0 + t * (l1 - l0)) + t * c1 * rates;
            const float3 f = mul(toRgb, lms * lms * lms) - 1.0f;
            const float3 f1 = mul(toRgb, 3.0f * rate * lms * lms);
            const float3 u = f1 / (f1 * f1 - 0.5f * f * mul(toRgb, 6.0f * rate * rate * lms));
            const float3 steps = u >= 0.0f ? -f * u : kFo4HdrOklabNoStep;
            const float next = min(steps.x, min(steps.y, steps.z));
            t += next < kFo4HdrOklabNoStep ? next : 0.0f;
        }
    }
    return t;
}

// A color within [0, 1], edges included, stays; any other moves at constant Oklab hue to the
// gamut's edge: toward its hue's cusp lightness from above it, gamut_clip_project_to_L_cusp(),
// so a bright saturated color darkens instead of turning white, and at its own lightness from
// below it, gamut_clip_preserve_chroma(), so a dark one keeps its brightness. Near a blue
// primary's hue, where the gamut folds, the result can sit slightly outside the gamut.
float3 Fo4HdrOklabProjectToCusp(float3 rgb, bool bt2020)
{
    float3 result = rgb;
    [branch] if (any(rgb < 0.0f) || any(rgb > 1.0f))
    {
        const float3 lab = Fo4HdrOklabFromLinear(rgb, bt2020);
        const float chroma = length(lab.yz);
        // Without chroma there is no hue to keep: the color clamps, as a neutral clips to black
        // or white, where the post divides by its 1e-5 floor and loses the hue's direction.
        result = saturate(rgb);
        [branch] if (chroma >= 1.0e-5f)
        {
            const float2 hue = lab.yz / chroma;
            const float2 cusp = Fo4HdrOklabCusp(hue, bt2020);
            const float l0 = clamp(lab.x, 0.0f, cusp.x);
            // At most 1: in the fold the estimate can place the edge beyond the color, and the
            // step would then push it further out.
            const float t = min(Fo4HdrOklabGamutIntersection(hue, float3(l0, lab.x, chroma), cusp, bt2020), 1.0f);
            result = Fo4HdrOklabToLinear(float3(lerp(l0, lab.x, t), t * chroma * hue), bt2020);
        }
    }
    return result;
}

#endif
