// SPDX-License-Identifier: LicenseRef-FO4Isotope-GPL-3.0-or-later-with-CommonLibF4-Exceptions
#ifndef FO4HDR_SHARED_UI_TRANSFER_INCLUDED
#define FO4HDR_SHARED_UI_TRANSFER_INCLUDED

#include "DisplayMath.hlsli"

// The shared UI image holds signed gamma 2.2 codes, not sRGB ones: the game authored its UI for
// displays that decode at 2.2, and sRGB's linear toe shows a dark code up to three times brighter.
float3 Fo4HdrEncodeSharedUi(float3 light)
{
    const float3 codes = pow(abs(light), 1.0f / 2.2f);
    return light < 0.0f ? -codes : codes;
}

float3 Fo4HdrDecodeSharedUi(float3 codes)
{
    const float3 light = pow(abs(codes), 2.2f);
    return codes < 0.0f ? -light : light;
}

float3 Fo4HdrSceneToSharedUi(float3 scene, float sceneWhite, float uiWhite)
{
    return Fo4HdrEncodeSharedUi(Fo4HdrReducePrimaries(scene) * (sceneWhite / uiWhite));
}

#endif
