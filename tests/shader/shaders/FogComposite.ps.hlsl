// SPDX-License-Identifier: LicenseRef-FO4Isotope-GPL-3.0-or-later-with-CommonLibF4-Exceptions
// Stands in for the game's deferred composites with fog, whose bright surfaces resist it by their mean light. The
// variants form a second mean, or read the game's constants of the frame only up to the fog.

// A surface's light, and in alpha the share of it the fog hides.
Texture2D<float4> Surface : register(t0);

#ifndef FO4HDR_LAST_ROW
#define FO4HDR_LAST_ROW 43
#endif

cbuffer FrameConstants : register(b12)
{
    float4 Frame[FO4HDR_LAST_ROW + 1];
}

float4 main(float4 position : SV_POSITION0) : SV_Target0
{
    const float4 surface = Surface.Load(int3(position.xy, 0));
    const float mean = dot(surface.rgb, 1.0f / 3.0f);
    const float3 color = Frame[FO4HDR_LAST_ROW].rgb;
    const float3 fog = color + mean * (mean - color);
#if FO4HDR_SECOND_MEAN
    const float beside = dot(Surface.Load(int3(position.xy, 0), int2(1, 0)).rgb, 1.0f / 3.0f);
    const float alpha = beside * beside;
#else
    const float alpha = 1.0f;
#endif
    return float4(surface.rgb + surface.a * (fog - surface.rgb), alpha);
}
