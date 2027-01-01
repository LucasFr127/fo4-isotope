// SPDX-License-Identifier: LicenseRef-FO4Isotope-GPL-3.0-or-later-with-CommonLibF4-Exceptions
#ifndef FO4HDR_SURFACE_PAINT_HLSLI
#define FO4HDR_SURFACE_PAINT_HLSLI

static const float3 kFo4HdrPaintLuminance = float3(0.2126f, 0.7152f, 0.0722f);
// Below this luminance the paint is too dark to tell the light on it. Metal has none at all.
static const float kFo4HdrDarkestPaint = 0.02f;

// Community Shaders' True PBR gives its surfaces the material tags 128 to 131. The light textures hold the light on
// them times their paint, where the game keeps the two apart. `tag` is the pixel's, 0 to 1.
bool Fo4HdrLightHoldsPaint(float tag)
{
    return abs(tag * 255.0f - 129.5f) < 2.0f;
}

// The luminance of the light on a surface, from that of the textures' light.
float Fo4HdrLightOnPaint(float luminance, float3 paint, bool holdsPaint)
{
    return holdsPaint ? luminance / max(dot(paint, kFo4HdrPaintLuminance), kFo4HdrDarkestPaint) : luminance;
}

#endif
