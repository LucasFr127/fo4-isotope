// SPDX-License-Identifier: LicenseRef-FO4Isotope-GPL-3.0-or-later-with-CommonLibF4-Exceptions
#include "LocalToneMappingPass.hlsli"

// The build compiles the pass along the rows, then along the columns.
#ifndef FO4HDR_HALATION_COLUMNS
#define FO4HDR_HALATION_COLUMNS 0
#endif
static const float2 kAxis = float2(1 - FO4HDR_HALATION_COLUMNS, FO4HDR_HALATION_COLUMNS);

Texture2D<float2> Fo4HdrHalationSource : register(t0);
SamplerState Fo4HdrLinearSampler : register(s0);
RWTexture2D<float2> Fo4HdrHalationLight : register(u0);

// The light so many grid points along the axis from a point. Past its edges the picture is mirrored, as in
// spektrafilm's own blur, so a light beside one gains and loses next to nothing. The last block may
// overhang the picture, whose edge then lies before the last point. Points further out hold an earlier
// frame's light.
float2 LightAt(float2 origin, float offset, float2 texel)
{
    const float middle = dot(origin, kAxis);
    const float edge = dot(float2(Fo4HdrLocalToneMappingRegion), kAxis) / float(Fo4HdrHalationBlock);
    const float place = min(abs(edge - abs(edge - abs(middle + offset))), edge);
    return Fo4HdrHalationSource.SampleLevel(
        Fo4HdrLinearSampler, (origin + kAxis * (place - middle) + 0.5f) * texel, 0.0f);
}

[numthreads(8, 8, 1)]
void main(uint3 id : SV_DispatchThreadID)
{
    if (any(id.xy > Fo4HdrHalationLastPoint))
        return;
    uint2 size;
    Fo4HdrHalationSource.GetDimensions(size.x, size.y);
    const float2 origin = float2(id.xy);
    const float2 texel = 1.0f / float2(size);
    float2 sum = LightAt(origin, 0.0f, texel) * Fo4HdrHalationReading(0u).y;
    [unroll]
    for (uint index = 1u; index < FO4HDR_HALATION_READINGS; ++index)
    {
        const float2 reading = Fo4HdrHalationReading(index);
        sum += reading.y * (LightAt(origin, -reading.x, texel) + LightAt(origin, reading.x, texel));
    }
    Fo4HdrHalationLight[id.xy] = sum;
}
