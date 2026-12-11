// SPDX-License-Identifier: LicenseRef-FO4Isotope-GPL-3.0-or-later-with-CommonLibF4-Exceptions
// Writes each source value through the replacements' store dither for one target kind.
#include "../../../shaders/output/Dithering.hlsli"

Texture2D<float4> Source : register(t0);
cbuffer DitherCase : register(b0)
{
    uint Target;
    uint3 Padding;
};

float4 main(float4 position : SV_Position) : SV_Target0
{
    const float3 value = Source.Load(int3(position.xy, 0)).rgb;
    return float4(Fo4HdrDitherStore(value, position.xy, Target), 1.0f);
}
