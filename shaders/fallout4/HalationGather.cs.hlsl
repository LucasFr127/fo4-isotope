// SPDX-License-Identifier: LicenseRef-FO4Isotope-GPL-3.0-or-later-with-CommonLibF4-Exceptions
#include "LocalToneMappingPass.hlsli"

// What each guide block gave the corners of its upper edge, then of its lower.
Texture2D<float4> Fo4HdrHalationUpper : register(t0);
Texture2D<float4> Fo4HdrHalationLower : register(t1);
// Local Tone Mapping's fit, null while that is off, then the luminance each block's light has and
// the share of it that takes a local gain.
Texture2D<float2> Fo4HdrCoefficients : register(t2);
Texture2D<float2> Fo4HdrHalationSource : register(t3);
RWTexture2D<float2> Fo4HdrHalationLight : register(u0);

// The part of a grid point's tent that falls inside the picture along one axis: a half at the
// picture's edges, and less where the last block overhangs it.
float TentInside(uint corner, uint pixels)
{
    const float side = Fo4HdrHalationBlock;
    const uint position = corner * Fo4HdrHalationBlock;
    const float before = corner == 0u ? 0.0f : min(side, float(pixels + Fo4HdrHalationBlock - position));
    const float after = position < pixels ? min(side, float(pixels - position)) : 0.0f;
    return (before * before + after * (2.0f * side - after)) / (2.0f * side * side);
}

// The local gain of a block's light.
float GainOf(int2 block)
{
    const float2 coefficients = Fo4HdrCoefficients.Load(int3(block, 0));
    float gain = 1.0f;
    [branch]
    if (any(coefficients != 0.0f))
    {
        const float2 source = Fo4HdrHalationSource.Load(int3(block, 0));
        gain = lerp(1.0f, Fo4HdrLocalToneMappingPixelGain(coefficients, source.x), source.y);
    }
    return gain;
}

[numthreads(8, 8, 1)]
void main(uint3 id : SV_DispatchThreadID)
{
    if (any(id.xy > Fo4HdrHalationLastPoint()))
        return;
    // The four blocks round the corner. A read past them gives zero, also at -1.
    const int2 low = int2(id.xy) - 1;
    const int2 high = int2(id.xy);
    const float2 light = Fo4HdrHalationLower.Load(int3(low, 0)).zw * GainOf(low) +
        Fo4HdrHalationLower.Load(int3(high.x, low.y, 0)).xy * GainOf(int2(high.x, low.y)) +
        Fo4HdrHalationUpper.Load(int3(low.x, high.y, 0)).zw * GainOf(int2(low.x, high.y)) +
        Fo4HdrHalationUpper.Load(int3(high, 0)).xy * GainOf(high);
    const float inside =
        TentInside(id.x, Fo4HdrLocalToneMappingRegion.x) * TentInside(id.y, Fo4HdrLocalToneMappingRegion.y);
    Fo4HdrHalationLight[id.xy] = clamp(light / inside, 0.0f, 65504.0f);
}
