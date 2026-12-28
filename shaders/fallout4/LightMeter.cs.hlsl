// SPDX-License-Identifier: LicenseRef-FO4Isotope-GPL-3.0-or-later-with-CommonLibF4-Exceptions
// The light in view for Steady Exposure, sorted by its brightness.
#include "LightMeter.hlsli"

// The game's average of every 4 by 4 pixels, from which its own meter goes on.
Texture2D<float4> Average : register(t0);
SamplerState LinearClamp : register(s0);
RWTexture2D<uint> Histogram : register(u0);

[numthreads(8, 8, 1)]
void main(uint3 id : SV_DispatchThreadID)
{
    uint width, height;
    Average.GetDimensions(width, height);
    const uint2 size = uint2(width, height);
    if (any(2u * id.xy >= size))
        return;
    // Where four texels meet, one sample is their mean.
    const float2 place = (2.0f * float2(id.xy) + 1.0f) / float2(size);
    const float seen = dot(Average.SampleLevel(LinearClamp, place, 0.0f).rgb, Fo4HdrMeterLuminance);
    const float light = max(Fo4HdrMeterFinite(seen) ? seen : 0.0f, exp2(Fo4HdrMeterLowest));
    const uint bin = min(uint((log2(light) - Fo4HdrMeterLowest) * Fo4HdrMeterBinsPerStop), Fo4HdrMeterBins - 1u);
    const uint weight = Fo4HdrMeterWeight(place);
    InterlockedAdd(Histogram[uint2(bin, 0u)], weight);
    InterlockedAdd(Histogram[uint2(bin, 1u)],
        uint(float(weight) * light / Fo4HdrMeterBinLight(bin) + 0.5f));
}
