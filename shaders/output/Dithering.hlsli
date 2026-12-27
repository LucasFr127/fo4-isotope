// SPDX-License-Identifier: LicenseRef-FO4Isotope-GPL-3.0-or-later-with-CommonLibF4-Exceptions
// Dither noise sized to the code each store rounds to, applied just before the store.
#ifndef FO4HDR_DITHERING
#define FO4HDR_DITHERING

#include "GradientNoise.hlsli"

// 2^-14, R11G11B10_FLOAT's smallest normal; the format keeps denormals under it at its step.
static const float kFo4HdrFloat11SmallestNormal = 6.103515625e-5f;
// Codes from either end that take no noise, so black and the top store exactly: PQ puts
// 0 nits 0.00075 code above code 0, and a store may round 0.4 code up (§3.2.3.6).
static const float kFo4HdrDitherExactEnd = 1.0f / 256.0f;

// Green, most of what the eye sees as brightness, takes the noise with the other sign, so most of
// the brightness it adds cancels: a halftone looks smoothest where its brightness varies least
// (Shaked and others 1999, "Color diffusion").
static const float3 kFo4HdrDitherSigns = float3(1.0f, -1.0f, 1.0f);

// Triangular noise of one code for a [0, 1] value that a UNORM store with `maximum` codes
// rounds to nearest (Direct3D 11.3 §3.2.3.6), after Gjøl 2016, "Banding in Games". Its tail
// would reach past an end nearer than half a code, where the store's clamp shifts the average,
// so uniform noise of one code takes its place there. At half a code both spread the stored
// code alike, so the change does not show.
float3 Fo4HdrDitherUnorm(float3 value, float maximum, float2 position)
{
    const float3 scaled = value * maximum;
    const float3 edge = min(scaled, maximum - scaled);
    const float uniformNoise = Fo4HdrGradientNoise(position) - 0.5f;
    const float triangularNoise =
        sign(uniformNoise) * (1.0f - sqrt(1.0f - 2.0f * abs(uniformNoise)));
    const float3 noise = kFo4HdrDitherSigns * (edge < 0.5f ? uniformNoise : triangularNoise);
    return (scaled + (edge > kFo4HdrDitherExactEnd ? noise : 0.0f)) / maximum;
}

// Uniform noise of one stored step for a value that an R11G11B10_FLOAT store truncates
// (Direct3D 11.3 §3.2.2), so the stored floor(x + u) averages to x. Red and green keep six
// mantissa bits and blue five, and under 2^-14 the smallest normal's step (§3.1.6). Not
// triangular noise: it biases the average where the step doubles at a power of two.
// Zero, negative, FP32-denormal, infinite and NaN values stay.
float3 Fo4HdrDitherFloat11(float3 value, float2 position)
{
    const uint3 exponent = asuint(value) & 0x7F800000u;
    const float3 step = max(asfloat(exponent), kFo4HdrFloat11SmallestNormal) *
        float3(1.0f / 64.0f, 1.0f / 64.0f, 1.0f / 32.0f);
    const bool3 eligible = value > 0.0f && exponent != 0u && exponent != 0x7F800000u;
    const float3 noise = 0.5f + kFo4HdrDitherSigns * (Fo4HdrGradientNoise(position) - 0.5f);
    return eligible ? value + step * noise : value;
}

// Dithers a replacement's color for the store its target rounds to: 1 is R11G11B10_FLOAT,
// 2 an 8-bit UNORM code in [0, 1], anything else stays exact.
float3 Fo4HdrDitherStore(float3 value, float2 position, uint target)
{
    // One exit: FXC reports an inlined early return as a possibly uninitialized result. Both
    // tests branch: without it FXC flattens the second, and every pixel of a target that stays
    // exact computes the 8-bit noise only to discard it.
    float3 stored = value;
    [branch] if (target == 1u)
        stored = Fo4HdrDitherFloat11(value, position);
    else [branch] if (target == 2u)
        stored = Fo4HdrDitherUnorm(value, 255.0f, position);
    return stored;
}

#endif
