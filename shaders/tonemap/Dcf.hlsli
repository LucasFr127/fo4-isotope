// SPDX-License-Identifier: GPL-3.0-only
// SPDX-FileCopyrightText: Christian Bouhon
// Upstream: Christian-Bouhon/libre-dt-lab@8da5085f871653571ae31085672624bb909cb83f/src/iop/3dcf.c
// Modified by FO4Isotope on 2026-12-08: an HLSL adaptation, in float, of 3dcf.c's
// per-pixel path as src/tonemap/Dcf.cpp ports it, from the constants Dcf.cpp folds, with
// the spectral boundary Dcf.cpp computes for darktable's D50 white and upstream's reach
// table. SDR shaders take upstream's sRGB display target.
// Modified by FO4Isotope on 2026-12-13: while Preserve Color is on, Ottosson's gamut clip
// (OklabGamutClip.hlsli) in place of st_gamut_compress and
// st_output_gamut_protect, which run while it is off.
// Modified by FO4Isotope on 2026-12-20: the chromatic boost's mid-tone weight tests
// `stops > 0` where upstream tests `log_rel <= 0`, for the same values.
// The CommonLib exceptions do not apply to this file.
#ifndef FO4ISOTOPE_DCF_HLSLI
#define FO4ISOTOPE_DCF_HLSLI

#include "../output/DisplayMath.hlsli"
#include "DcfConstants.hlsli"
#include "OklabGamutClip.hlsli"

// FO4Isotope's input, 0.7 EV under upstream's.
static const float kFo4HdrDcfInputGain = 0.615572207f;
// darktable's D50 white: its chromaticity ratios X/Y and Z/Y, and its CIE x and z.
static const float kFo4HdrDcfWhiteX = 0.964212f;
static const float kFo4HdrDcfWhiteZ = 0.825188279f;
static const float kFo4HdrDcfWhiteCieX = 0.345670015f;
static const float kFo4HdrDcfWhiteCieZ = 0.295830011f;
// ST_GAMUT_SHAPE_REF.
static const float kFo4HdrDcfShapeReference = 2.090563f;
// dt_st_rec2020_d50_to_xyz in float and its inverse.
static const float3x3 kFo4HdrDcfWorkingToXyz = {
    0.694583654f, 0.1426889f, 0.126939461f,
    0.286466688f, 0.668959141f, 0.0445741601f,
    0.0f, 0.027698433f, 0.797489822f
};
static const float3x3 kFo4HdrDcfXyzToWorking = {
    1.57423055f, -0.326162815f, -0.232345954f,
    -0.675692499f, 1.63832307f, 0.0159816071f,
    0.0234681666f, -0.056902267f, 1.25337946f
};
#if defined(FO4HDR_SDR_OPERATOR_OUTPUT) && FO4HDR_SDR_OPERATOR_OUTPUT
// The sRGB display target's luma.
static const float3 kFo4HdrDcfLuminance = float3(0.2126f, 0.7152f, 0.0722f);
#else
static const float3 kFo4HdrDcfLuminance = float3(0.2627f, 0.6780f, 0.0593f);
#endif

// st_compute_spectral_boundary for darktable's D50 white, as Dcf.cpp computes it in float.
static const float kFo4HdrDcfSpectralBoundary[360] = {
    0.221014231f, 0.221014231f, 0.221014231f, 0.221014231f, 0.221014231f, 0.221014231f,
    0.221014231f, 0.221014231f, 0.221014231f, 0.221014231f, 0.221014231f, 0.221014231f,
    0.221014231f, 0.221014231f, 0.221014231f, 0.221014231f, 0.221014231f, 0.221014231f,
    0.221014231f, 0.221014231f, 0.221014231f, 0.221014231f, 0.221014231f, 0.221014231f,
    0.221014231f, 0.221014231f, 0.221014231f, 0.221014231f, 0.221014231f, 0.221014231f,
    0.221014231f, 0.221014231f, 0.221014231f, 0.221014231f, 0.221014231f, 0.221014231f,
    0.221014231f, 0.221014231f, 0.221014231f, 0.221014231f, 0.221014231f, 0.221014231f,
    0.221014231f, 0.221014231f, 0.221014231f, 0.221014231f, 0.221014231f, 0.221014231f,
    0.221014231f, 0.221014231f, 0.221014231f, 0.221014231f, 0.221014231f, 0.221014231f,
    0.221014231f, 0.221014231f, 0.221014231f, 0.221014231f, 0.221014231f, 0.221014231f,
    0.221014231f, 0.221014231f, 0.221014231f, 0.221014231f, 0.221014231f, 0.221014231f,
    0.221014231f, 0.221014231f, 0.221014231f, 0.221014231f, 0.221014231f, 0.221014231f,
    0.221014231f, 0.221014231f, 0.221014231f, 0.221014231f, 0.221014231f, 0.221014231f,
    0.221014231f, 0.221014231f, 0.221014231f, 0.221014231f, 0.221014231f, 0.221014231f,
    0.221014231f, 0.221014231f, 0.221014231f, 0.221014231f, 0.221014231f, 0.221014231f,
    0.221014231f, 0.221014231f, 0.221014231f, 0.221014231f, 0.221014231f, 0.221014231f,
    0.221014231f, 0.343571931f, 0.343571931f, 0.343571931f, 0.343571931f, 0.404359221f,
    0.404359221f, 0.439661503f, 0.462642729f, 0.49072361f, 0.5180794f, 0.549231708f,
    0.559097171f, 0.562534809f, 0.567560196f, 0.569022775f, 0.567300081f, 0.567300081f,
    0.559932768f, 0.559932768f, 0.559932768f, 0.543391407f, 0.543391407f, 0.543391407f,
    0.543391407f, 0.543391407f, 0.515469491f, 0.515469491f, 0.515469491f, 0.515469491f,
    0.515469491f, 0.515469491f, 0.515469491f, 0.471720368f, 0.471720368f, 0.471720368f,
    0.471720368f, 0.471720368f, 0.471720368f, 0.471720368f, 0.471720368f, 0.471720368f,
    0.471720368f, 0.471720368f, 0.419102609f, 0.419102609f, 0.419102609f, 0.419102609f,
    0.419102609f, 0.419102609f, 0.419102609f, 0.419102609f, 0.419102609f, 0.419102609f,
    0.419102609f, 0.419102609f, 0.419102609f, 0.419102609f, 0.372476518f, 0.372476518f,
    0.372476518f, 0.372476518f, 0.372476518f, 0.372476518f, 0.372476518f, 0.372476518f,
    0.372476518f, 0.372476518f, 0.372476518f, 0.372476518f, 0.372476518f, 0.372476518f,
    0.372476518f, 0.372476518f, 0.372476518f, 0.372476518f, 0.344824463f, 0.344824463f,
    0.344824463f, 0.344824463f, 0.344824463f, 0.344824463f, 0.344824463f, 0.344824463f,
    0.344824463f, 0.344824463f, 0.344824463f, 0.344824463f, 0.344824463f, 0.344824463f,
    0.344824463f, 0.344824463f, 0.344824463f, 0.344824463f, 0.337161064f, 0.337161064f,
    0.337161064f, 0.337161064f, 0.337161064f, 0.337161064f, 0.337161064f, 0.337161064f,
    0.337161064f, 0.337161064f, 0.337161064f, 0.337161064f, 0.337161064f, 0.337161064f,
    0.337161064f, 0.340084672f, 0.340084672f, 0.340084672f, 0.340084672f, 0.340084672f,
    0.340084672f, 0.340084672f, 0.340084672f, 0.340084672f, 0.340084672f, 0.340084672f,
    0.339455605f, 0.339455605f, 0.339455605f, 0.339455605f, 0.339455605f, 0.339455605f,
    0.339455605f, 0.339455605f, 0.339455605f, 0.330735415f, 0.330735415f, 0.330735415f,
    0.330735415f, 0.330735415f, 0.330735415f, 0.330735415f, 0.330735415f, 0.31970343f,
    0.31970343f, 0.31970343f, 0.31970343f, 0.31970343f, 0.31970343f, 0.31970343f,
    0.310527027f, 0.310527027f, 0.310527027f, 0.310527027f, 0.310527027f, 0.310527027f,
    0.310527027f, 0.302892566f, 0.302892566f, 0.302892566f, 0.302892566f, 0.302892566f,
    0.302892566f, 0.302892566f, 0.296881437f, 0.296881437f, 0.296881437f, 0.296881437f,
    0.296881437f, 0.296881437f, 0.296881437f, 0.293073833f, 0.293073833f, 0.293073833f,
    0.293073833f, 0.293073833f, 0.293073833f, 0.293073833f, 0.29215914f, 0.29215914f,
    0.29215914f, 0.29215914f, 0.29215914f, 0.29215914f, 0.29215914f, 0.294662684f,
    0.294662684f, 0.294662684f, 0.294662684f, 0.294662684f, 0.294662684f, 0.294662684f,
    0.300857246f, 0.300857246f, 0.300857246f, 0.300857246f, 0.300857246f, 0.300857246f,
    0.310602158f, 0.310602158f, 0.310602158f, 0.310602158f, 0.310602158f, 0.310602158f,
    0.323462695f, 0.323462695f, 0.323462695f, 0.323462695f, 0.323462695f, 0.338818103f,
    0.338818103f, 0.338818103f, 0.338818103f, 0.338818103f, 0.355953187f, 0.355953187f,
    0.355953187f, 0.373914808f, 0.373914808f, 0.373914808f, 0.373914808f, 0.39161554f,
    0.39161554f, 0.407926142f, 0.407926142f, 0.422894567f, 0.422894567f, 0.435709119f,
    0.446365118f, 0.45500049f, 0.467660606f, 0.479484767f, 0.488724828f, 0.488724828f,
    0.488724828f, 0.488724828f, 0.488724828f, 0.488724828f, 0.488724828f, 0.488724828f,
    0.488724828f, 0.488724828f, 0.488724828f, 0.488724828f, 0.488724828f, 0.488724828f,
    0.488724828f, 0.488724828f, 0.488724828f, 0.488724828f, 0.488724828f, 0.488724828f,
    0.488724828f, 0.488724828f, 0.488724828f, 0.488724828f, 0.488724828f, 0.488724828f,
    0.488724828f, 0.488724828f, 0.488724828f, 0.488724828f, 0.488724828f, 0.488724828f,
    0.488724828f, 0.488724828f, 0.488724828f, 0.488724828f, 0.488724828f, 0.488724828f,
};
// st_gamut_reach as compiled: its 342 listed values, then the 18 zeros C fills in.
static const float kFo4HdrDcfGamutReach[360] = {
    215.33465f, 216.65399f, 217.88428f, 219.05153f, 220.14357f, 221.16588f,
    222.12170f, 223.01161f, 223.83662f, 224.59834f, 225.29921f, 225.93167f,
    226.51031f, 227.04002f, 227.52505f, 227.96997f, 228.37961f, 228.75839f,
    229.10887f, 229.44225f, 223.68723f, 214.16800f, 205.47426f, 197.50737f,
    190.18221f, 183.42755f, 177.40927f, 171.71423f, 166.01921f, 161.26114f,
    156.51205f, 152.09988f, 148.09119f, 144.08249f, 140.61681f, 137.19861f,
    133.96431f, 131.02483f, 128.08536f, 125.48020f, 122.93465f, 120.49192f,
    118.27464f, 116.05737f, 114.05550f, 112.11517f, 110.23206f, 108.52786f,
    106.82366f, 105.26328f, 103.76254f, 102.29211f, 100.96827f, 99.64443f,
    98.41933f, 97.25076f, 96.09600f, 95.06489f, 94.03378f, 93.07201f,
    92.16363f, 91.25852f, 90.46065f, 89.66278f, 88.91450f, 88.21698f,
    87.51945f, 86.91000f, 86.30434f, 85.73459f, 85.21377f, 84.69295f,
    84.24227f, 83.80045f, 83.38480f, 83.01721f, 82.64962f, 82.33952f,
    82.04231f, 81.76405f, 81.53416f, 81.30428f, 81.12289f, 80.95801f,
    80.83521f, 80.72168f, 80.65045f, 80.59034f, 80.57131f, 80.56710f,
    80.60517f, 80.65601f, 80.75144f, 80.85907f, 81.01254f, 81.17904f,
    81.39567f, 81.62642f, 81.90923f, 82.20887f, 82.55980f, 82.93072f,
    83.35113f, 83.79470f, 84.29233f, 84.81635f, 85.39422f, 86.00119f,
    86.66454f, 87.35604f, 88.10696f, 88.88807f, 89.72918f, 90.60318f,
    91.53980f, 92.51119f, 93.54398f, 94.61283f, 95.74192f, 96.90921f,
    98.13804f, 99.40525f, 100.73635f, 102.10578f, 103.54021f, 105.01234f,
    106.55258f, 108.13228f, 109.78187f, 111.47143f, 113.23616f, 115.04231f,
    116.92601f, 118.85246f, 120.86163f, 122.91274f, 125.04886f, 127.22766f,
    129.49422f, 131.80248f, 134.20437f, 136.64542f, 139.18477f, 141.75740f,
    144.42843f, 147.11901f, 149.91091f, 152.71301f, 155.62236f, 158.53839f,
    161.56854f, 164.59702f, 167.74177f, 170.87844f, 174.13757f, 177.38217f,
    180.75291f, 184.09992f, 187.58020f, 191.02417f, 194.61319f, 198.14956f,
    201.86339f, 205.49933f, 209.35075f, 213.10937f, 217.10868f, 220.98853f,
    225.15117f, 229.14913f, 233.51938f, 237.72111f, 242.30969f, 246.71441f,
    251.55396f, 256.19424f, 261.32180f, 266.20905f, 271.65866f, 276.83450f,
    282.62812f, 288.11413f, 294.30017f, 300.15022f, 306.75516f, 313.00060f,
    320.03412f, 326.65935f, 334.14812f, 341.20554f, 349.15821f, 356.62305f,
    365.05924f, 373.00500f, 381.98756f, 390.45261f, 400.03007f, 409.09923f,
    419.36868f, 429.09772f, 440.10982f, 450.60016f, 462.44890f, 473.75378f,
    486.51340f, 498.72287f, 512.51868f, 525.71943f, 540.63986f, 554.90985f,
    570.99998f, 586.35636f, 603.68996f, 620.20696f, 638.99757f, 656.90554f,
    677.15919f, 696.34557f, 718.06863f, 738.60920f, 761.87958f, 783.85566f,
    808.71603f, 832.03886f, 858.63238f, 883.55051f, 911.94378f, 938.53107f,
    969.00048f, 997.36899f, 1029.94947f, 1060.28584f, 1094.99923f, 1127.44384f,
    1164.36269f, 1198.98879f, 1237.19312f, 1273.05128f, 1313.63076f, 1351.65816f,
    1394.65221f, 1434.90942f, 1479.36892f, 1521.29923f, 1568.31051f, 1611.98419f,
    1660.62312f, 1705.85267f, 1756.34372f, 1803.03751f, 1855.55009f, 1903.87186f,
    1958.61575f, 2008.99678f, 2065.34081f, 2116.53174f, 2174.75144f, 2227.24046f,
    2286.71107f, 2334.72467f, 2382.30107f, 2412.86075f, 2440.19453f, 2454.06478f,
    2459.10001f, 2451.71571f, 2434.68372f, 2404.68880f, 2367.15629f, 2312.62957f,
    2255.38400f, 2181.09339f, 2107.34164f, 2016.32946f, 1927.02893f, 1817.55349f,
    1712.68006f, 1587.07577f, 1470.86887f, 1330.42737f, 1206.14536f, 1053.68427f,
    932.34317f, 788.29193f, 696.24225f, 611.53390f, 544.99676f, 492.60999f,
    450.65358f, 416.32756f, 387.83403f, 363.87664f, 343.46013f, 325.87004f,
    310.59306f, 297.22935f, 285.46049f, 275.03443f, 265.75110f, 257.45036f,
    250.00035f, 243.29181f, 237.23430f, 231.75173f, 226.77956f, 222.26262f,
    218.15373f, 214.41231f, 210.99364f, 207.86736f, 204.98974f, 202.32907f,
    199.85763f, 197.55163f, 195.39062f, 193.35700f, 191.43587f, 189.61455f,
    187.88248f, 186.23068f, 184.65166f, 183.13911f, 181.68774f, 180.29310f,
    178.95149f, 177.65981f, 176.41537f, 175.21587f, 174.05930f, 172.94393f,
    171.86825f, 170.83094f, 169.83086f, 168.86699f, 167.93843f, 167.04441f,
    166.18422f, 165.35726f, 164.56299f, 163.80093f, 163.07064f, 162.37175f,
    0.0f, 0.0f, 0.0f, 0.0f, 0.0f, 0.0f,
    0.0f, 0.0f, 0.0f, 0.0f, 0.0f, 0.0f,
    0.0f, 0.0f, 0.0f, 0.0f, 0.0f, 0.0f,
};

// st_desat_weight for a finite level.
float Fo4HdrDcfDesaturationWeight(float level, float strength, float threshold)
{
    if (strength <= 0.0f || level <= threshold) return 0.0f;
    const float x = min(max(level - threshold, 0.0f) / level * strength, 1.0f);
    return x * x;
}

// dt_st_compute_y_tm: the tone scale on Y, encoded by 1/2.4 and clamped at 1, then the
// S-curve about the pivot with its toe and shoulder powers. Every power's exponent is
// positive.
float Fo4HdrDcfMapLuminance(float y, Fo4HdrDcfConstants dcf)
{
    float mapped = 0.0f;
    if (y > 0.0f)
    {
        // The base is never negative: max only shows FXC pow's domain.
        const float f = dcf.toneScale.y * pow(max(y / (y + dcf.toneScale.x), 0.0f), dcf.toneScale.z);
        mapped = f * f / (f + dcf.toneScale.w) * dcf.output.x;
    }
    mapped = min(pow(max(mapped, 0.0f), 1.0f / 2.4f), 1.0f);
    const float contrast = dcf.curve.x;
    const float pivot = dcf.curve.y;
    if (contrast == 1.0f && dcf.curve.z == 1.0f && dcf.curve.w == 1.0f) return mapped;
    if (mapped <= pivot)
    {
        const float t = pivot > 0.0f ? mapped / pivot : 0.0f;
        return pivot * pow(max(mapped / pivot, 0.0f), contrast * (dcf.curve.z + (1.0f - dcf.curve.z) * t));
    }
    const float rest = 1.0f - pivot;
    const float t = rest > 0.0f ? (1.0f - mapped) / rest : 0.0f;
    return 1.0f - rest * pow(max((1.0f - mapped) / rest, 0.0f), contrast * (dcf.curve.w + (1.0f - dcf.curve.w) * t));
}

float Fo4HdrDcfAngle(float2 offset)
{
    float angle = degrees(atan2(offset.y, offset.x));
    if (angle < 0.0f) angle += 360.0f;
    if (angle >= 360.0f) angle -= 360.0f;
    return angle;
}

// A per-degree table read linearly, wrapping at 360.
float Fo4HdrDcfReadDegrees(bool reach, float angle)
{
    const uint bin = (uint)clamp((int)angle, 0, 359);
    const uint next = (bin + 1u) % 360u;
    const float low = reach ? kFo4HdrDcfGamutReach[bin] : kFo4HdrDcfSpectralBoundary[bin];
    const float high = reach ? kFo4HdrDcfGamutReach[next] : kFo4HdrDcfSpectralBoundary[next];
    return low + (angle - (float)bin) * (high - low);
}

// st_chroma_norm: the AP1 cusp's M by hue as a trigonometric polynomial.
float Fo4HdrDcfChromaNorm(float angle)
{
    float b;
    float a;
    sincos(radians(angle), b, a);
    const float a2 = a * a - b * b;
    const float b2 = 2.0f * a * b;
    const float a3 = 4.0f * a * a * a - 3.0f * a;
    const float b3 = 3.0f * b - 4.0f * b * b * b;
    return 11.34072f * a + 16.46899f * a2 + 7.88380f * a3 + 14.66441f * b - 6.37224f * b2 + 9.19364f * b3 + 77.12896f;
}

// CIE xz offsets from white for chroma (ratios times the mapped Y), and back; the way
// back fails where y would not be positive.
float2 Fo4HdrDcfToOffset(float2 chroma, float y)
{
    return chroma / (chroma.x + y + chroma.y) - float2(kFo4HdrDcfWhiteCieX, kFo4HdrDcfWhiteCieZ);
}

bool Fo4HdrDcfFromOffset(float2 offset, float y, inout float2 chroma)
{
    const float2 xz = float2(kFo4HdrDcfWhiteCieX, kFo4HdrDcfWhiteCieZ) + offset;
    const float rest = 1.0f - xz.x - xz.y;
    if (!(rest > 0.0f)) return false;
    chroma = xz * (y / rest);
    return true;
}

// st_hl_hue_rotate_xz: a turn about white faded in over mapped Y 0.55-0.95, capped at the
// CIE triangle's y = 0 edge.
void Fo4HdrDcfRotateHighlights(inout float2 chroma, float y, float rotation)
{
    if (rotation == 0.0f || y <= 0.0f || !(chroma.x + y + chroma.y > 0.0f)) return;
    const float2 offset = Fo4HdrDcfToOffset(chroma, y);
    const float distance = length(offset);
    if (!(distance > 1e-6f)) return;
    const float t = saturate((y - 0.55f) / 0.4f);
    const float weight = t * t * (3.0f - 2.0f * t);
    if (weight <= 0.0f) return;
    float sine;
    float cosine;
    sincos(rotation * 0.4f * weight, sine, cosine);
    float2 rotated = float2(offset.x * cosine - offset.y * sine, offset.x * sine + offset.y * cosine);
    const float direction = (rotated.x + rotated.y) / distance;
    if (direction > 0.0f)
    {
        const float limit = 0.999f * (1.0f - kFo4HdrDcfWhiteCieX - kFo4HdrDcfWhiteCieZ) / direction;
        if (distance > limit) rotated *= limit / distance;
    }
    Fo4HdrDcfFromOffset(rotated, y, chroma);
}

// st_spectral_gamut: a knee at 92% of the spectral locus's radius, then the user knee
// shaped by hue.
void Fo4HdrDcfCompressGamut(inout float2 chroma, float y, Fo4HdrDcfConstants dcf)
{
    if (y <= 0.0f || !(chroma.x + y + chroma.y > 0.0f)) return;
    float2 offset = Fo4HdrDcfToOffset(chroma, y);
    float squared = dot(offset, offset);
    const float limit = Fo4HdrDcfReadDegrees(false, Fo4HdrDcfAngle(offset));
    const float target = limit * 0.92f;
    if (limit > 0.0f && squared > target * target)
    {
        const float distance = sqrt(squared);
        const float excess = distance - target;
        const float scale = (distance - excess / (excess + max(target * 0.05f, 0.001f)) * excess) / distance;
        if (Fo4HdrDcfFromOffset(scale * offset, y, chroma))
        {
            offset *= scale;
            squared = dot(offset, offset);
        }
    }
    const float angle = Fo4HdrDcfAngle(offset);
    const float shape = Fo4HdrDcfReadDegrees(true, angle) / max(Fo4HdrDcfChromaNorm(angle), 1e-6f);
    const float knee = dcf.rollOff.z * sqrt(max(shape / kFo4HdrDcfShapeReference, 0.0f));
    if (!(squared > knee * knee)) return;
    const float distance = sqrt(squared);
    const float excess = distance - knee;
    Fo4HdrDcfFromOffset((distance - excess / (excess + dcf.rollOff.w) * excess) / distance * offset, y, chroma);
}

// Step 8: the blend toward white above the threshold, more for saturated colors.
float3 Fo4HdrDcfRollOffHighlights(float3 rgb, float exposed, Fo4HdrDcfConstants dcf)
{
    const float weight = Fo4HdrDcfDesaturationWeight(exposed, dcf.rollOff.x, dcf.rollOff.y);
    if (!(weight > 0.0f)) return rgb;
    const float maximum = max(rgb.r, max(rgb.g, rgb.b));
    const float saturation = maximum > 0.0f ? (maximum - min(rgb.r, min(rgb.g, rgb.b))) / maximum : 0.0f;
    const float squared = saturation * saturation;
    const float smooth = squared / (squared + (1.0f - saturation) * (1.0f - saturation) + 1e-6f);
    const float vibrance = dcf.rollOff.x * smooth * 0.35f;
    const float blend = min(weight + Fo4HdrDcfDesaturationWeight(exposed, 1.0f, dcf.rollOff.y) * vibrance, 1.0f);
    return rgb * (1.0f - blend) + blend;
}

// The level vibrance and chromatic boost normalize saturation by.
float Fo4HdrDcfLevel(float3 rgb, float luma)
{
    return max(max(rgb.r, max(rgb.g, rgb.b)), max(abs(min(rgb.r, min(rgb.g, rgb.b))), abs(luma)));
}

// Vibrance: saturation about luma, sparing saturated colors when it rises.
float3 Fo4HdrDcfVibrance(float3 rgb, float vibrance)
{
    if (vibrance == 1.0f) return rgb;
    const float luma = dot(rgb, kFo4HdrDcfLuminance);
    const float level = Fo4HdrDcfLevel(rgb, luma);
    const float span = max(rgb.r, max(rgb.g, rgb.b)) - min(rgb.r, min(rgb.g, rgb.b));
    const float spare = 1.0f - min(level > 0.0f ? span / level : 0.0f, 1.0f);
    const float gain = vibrance > 1.0f ? 1.0f + (vibrance - 1.0f) * spare * spare : vibrance;
    return luma + gain * (rgb - luma);
}

// Chromatic boost: mid-tone chroma by scene exposure, a little more for blues than for
// yellows.
float3 Fo4HdrDcfBoostChroma(float3 rgb, float sceneY, float boost)
{
    if (!(boost > 0.0f)) return rgb;
    const float luma = dot(rgb, kFo4HdrDcfLuminance);
    const float maximum = max(rgb.r, max(rgb.g, rgb.b));
    const float span = maximum - min(rgb.r, min(rgb.g, rgb.b));
    const float level = Fo4HdrDcfLevel(rgb, luma);
    const float spare = 1.0f - min(level > 0.0f ? span / level : 0.0f, 1.0f);
    const float stops = log2(max(sceneY / 0.18f, 1e-10f));
    // Tested as `stops > 0`: behind a select on `x <= 0`, FXC marks nearly every instruction
    // of a pass that holds GradeTransfer.hlsli's precise weight sum as precise.
    const float midtones = stops > 0.0f ? 1.328f * exp(-(stops * stops) / (2.0f * 1.85f * 1.85f)) - 0.328f : 1.0f;
    float hue = 0.0f;
    if (span > 0.0f)
    {
        if (maximum == rgb.r) hue = 60.0f * fmod((rgb.g - rgb.b) / span, 6.0f);
        else if (maximum == rgb.g) hue = 60.0f * ((rgb.b - rgb.r) / span + 2.0f);
        else hue = 60.0f * ((rgb.r - rgb.g) / span + 4.0f);
        if (hue < 0.0f) hue += 360.0f;
    }
    const float gain = 1.0f + boost * midtones * spare * spare * (1.0f + 0.1f * cos(radians(hue - 60.0f)));
    return luma + gain * (rgb - luma);
}

// st_gamut_compress: toward the pixel's own luma until every channel fits [0, 1].
float3 Fo4HdrDcfCompressToRange(float3 rgb)
{
    const float luma = dot(rgb, kFo4HdrDcfLuminance);
    const float anchor = luma > 1e-4f ? luma : 1.0f;
    float t = 0.0f;
    [unroll]
    for (int channel = 0; channel < 3; ++channel)
    {
        const float value = rgb[channel];
        if (value < 0.0f)
        {
            const float denominator = anchor - value;
            t = max(t, denominator > 1e-6f ? -value / denominator : 1.0f);
        }
        else if (value > 1.0f)
        {
            const float denominator = value - anchor;
            t = max(t, denominator > 1e-6f ? (value - 1.0f) / denominator : 1.0f);
        }
    }
    if (t <= 0.0f) return rgb;
    const float blend = min(t, 1.0f);
    return (1.0f - blend) * rgb + blend * anchor;
}

// The final step: upstream's st_gamut_compress and, for the sRGB target,
// st_output_gamut_protect, or with Preserve Color Ottosson's gamut clip (OklabGamutClip.hlsli),
// into the sRGB target or into BT.2020 at the peak.
float3 Fo4HdrDcfFit(float3 display, Fo4HdrDcfConstants dcf)
{
#if defined(FO4HDR_SDR_OPERATOR_OUTPUT) && FO4HDR_SDR_OPERATOR_OUTPUT
    [branch]
    if (dcf.output.w > 0.5f)
        display = Fo4HdrExpandPrimaries(Fo4HdrOklabProjectToCusp(Fo4HdrReducePrimaries(display), false));
    else
        display = Fo4HdrExpandPrimaries(max(Fo4HdrReducePrimaries(Fo4HdrDcfCompressToRange(display)), 0.0f));
#else
    [branch]
    if (dcf.output.w > 0.5f)
        display = Fo4HdrOklabProjectToCusp(display, true);
    else
        display = Fo4HdrDcfCompressToRange(display);
#endif
    return display;
}

// 3DCF for sanitized linear Rec.709 scene RGB: working Rec.2020 with white at 1, the SDR
// white or the display peak.
float3 Fo4HdrEvaluateDcf(float3 scene, Fo4HdrDcfConstants dcf)
{
    float3 rgb = Fo4HdrExpandPrimaries(scene * kFo4HdrDcfInputGain);
    // process()'s safety net: a roll-off toward the brightest channel.
    const float brightest = max(rgb.r, max(rgb.g, rgb.b));
    const float preWeight = Fo4HdrDcfDesaturationWeight(brightest, dcf.rollOff.x, dcf.rollOff.y);
    if (preWeight > 0.0f)
    {
        const float t = min(preWeight, 1.0f);
        const float blend = t * t / (t * t + (1.0f - t) * (1.0f - t) + 1e-6f);
        rgb = rgb * (1.0f - blend) + brightest * blend;
    }
    const float3 xyz = mul(kFo4HdrDcfWorkingToXyz, rgb);
    if (!(xyz.y > 1e-10f)) return 0.0f;
    float mapped = Fo4HdrDcfMapLuminance(xyz.y, dcf);
    if (dcf.grade.x != 1.0f) mapped = pow(saturate(mapped), dcf.grade.x);
    float2 chroma = clamp(xyz.xz / xyz.y, -100.0f, 100.0f) * mapped;
    const bool monochrome = dcf.output.z > 0.0f;
    if (!monochrome) Fo4HdrDcfRotateHighlights(chroma, mapped, dcf.grade.w);
    Fo4HdrDcfCompressGamut(chroma, mapped, dcf);
    float3 display;
    if (monochrome)
    {
        // The grey level, with the 1e-5 filter gain upstream's 0 contrast leaves.
        const float offset = 1e-5f * (chroma.x - kFo4HdrDcfWhiteX * mapped + chroma.y - kFo4HdrDcfWhiteZ * mapped);
        const float blend = min(Fo4HdrDcfDesaturationWeight(xyz.y, dcf.rollOff.x, dcf.rollOff.y), 1.0f);
        display = max(mapped + offset, 0.0f) * (1.0f - blend) + blend;
    }
    else
    {
        display = mul(kFo4HdrDcfXyzToWorking, float3(chroma.x, mapped, chroma.y));
        display = Fo4HdrDcfRollOffHighlights(display, xyz.y, dcf);
        display = Fo4HdrDcfBoostChroma(Fo4HdrDcfVibrance(display, dcf.grade.y), xyz.y, dcf.grade.z);
        display = max(Fo4HdrDcfFit(display, dcf), 0.0f);
    }
    // process()'s color look after the pipeline, clamped at 0.
    if (dcf.look[0].w > 0.0f)
        display = max(float3(dot(dcf.look[0].xyz, display), dot(dcf.look[1].xyz, display),
            dot(dcf.look[2].xyz, display)), 0.0f);
    return display;
}

#endif
