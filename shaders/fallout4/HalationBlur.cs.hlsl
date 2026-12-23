// SPDX-License-Identifier: LicenseRef-FO4Isotope-GPL-3.0-or-later-with-CommonLibF4-Exceptions
#include "LocalToneMappingPass.hlsli"

// The build compiles the pass along the rows, then along the columns.
#ifndef FO4HDR_HALATION_COLUMNS
#define FO4HDR_HALATION_COLUMNS 0
#endif

Texture2D<float2> Fo4HdrHalationSource : register(t0);
SamplerState Fo4HdrLinearSampler : register(s0);
RWTexture2D<float2> Fo4HdrHalationLight : register(u0);

// Past its edges the picture is mirrored, as in spektrafilm's own blur, so a light beside one gains
// and loses nothing. Points past a picture smaller than the grid hold an earlier frame's light.
float2 Mirrored(float2 place, float2 last)
{
    return min(abs(last - abs(last - abs(place))), last);
}

[numthreads(8, 8, 1)]
void main(uint3 id : SV_DispatchThreadID)
{
    const uint2 last = Fo4HdrHalationLastPoint();
    if (any(id.xy > last))
        return;
    uint2 size;
    Fo4HdrHalationSource.GetDimensions(size.x, size.y);
#if FO4HDR_HALATION_COLUMNS
    const float2 axis = float2(0.0f, 1.0f);
#else
    const float2 axis = float2(1.0f, 0.0f);
#endif
    const float2 middle = float2(id.xy);
    const float2 texel = 1.0f / float2(size);
    float2 sum = Fo4HdrHalationSource.Load(int3(id.xy, 0)) * Fo4HdrHalationReading(0u).y;
    [unroll]
    for (uint index = 1u; index < FO4HDR_HALATION_READINGS; ++index)
    {
        const float2 reading = Fo4HdrHalationReading(index);
        const float2 before = Mirrored(middle - axis * reading.x, float2(last));
        const float2 after = Mirrored(middle + axis * reading.x, float2(last));
        sum += reading.y * (Fo4HdrHalationSource.SampleLevel(Fo4HdrLinearSampler, (before + 0.5f) * texel, 0.0f) +
            Fo4HdrHalationSource.SampleLevel(Fo4HdrLinearSampler, (after + 0.5f) * texel, 0.0f));
    }
    Fo4HdrHalationLight[id.xy] = sum;
}
