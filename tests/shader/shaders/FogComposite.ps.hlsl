// SPDX-License-Identifier: LicenseRef-FO4Isotope-GPL-3.0-or-later-with-CommonLibF4-Exceptions
// Stands in for the game's deferred composites with fog, whose bright surfaces resist it by their mean light.

// A surface's light, and in alpha the share of it the fog hides.
Texture2D<float4> Surface : register(t0);

cbuffer FogConstants : register(b0)
{
    float4 FogColor;
}

float4 main(float4 position : SV_POSITION0) : SV_Target0
{
    const float4 surface = Surface.Load(int3(position.xy, 0));
    const float mean = dot(surface.rgb, 1.0f / 3.0f);
    const float3 fog = FogColor.rgb + mean * (mean - FogColor.rgb);
#if FO4HDR_SECOND_MEAN
    const float beside = dot(Surface.Load(int3(position.xy, 0), int2(1, 0)).rgb, 1.0f / 3.0f);
    const float alpha = beside * beside;
#else
    const float alpha = 1.0f;
#endif
    return float4(surface.rgb + surface.a * (fog - surface.rgb), alpha);
}
