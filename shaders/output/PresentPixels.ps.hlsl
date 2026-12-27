// SPDX-License-Identifier: LicenseRef-FO4Isotope-GPL-3.0-or-later-with-CommonLibF4-Exceptions
#include "SceneLayers.hlsli"
#include "Dithering.hlsli"

// The shared UI image at its own size, which nearly every frame shows.
bool OrdinaryFrame()
{
    uint2 size;
    FrameSource.GetDimensions(size.x, size.y);
    return FrameMode == 3u && SharedUiEncoded != 0u && AssumedContent == 0u && ArmorPeakUiRelative <= 0.0f &&
        Dithering == 1u && all(size == FrameSize);
}

float4 main(float4 position : SV_Position) : SV_Target0
{
    const uint2 pixel = uint2(position.xy);
    // What follows gives this frame the same codes, but its tests for every other kind of frame took
    // 0.03 of 0.18 ms at 1440p on an RTX 5060 Laptop GPU.
    [branch] if (OrdinaryFrame())
    {
        const float3 light = Fo4HdrExpandPrimaries(Fo4HdrDecodeSharedUi(FrameSource.Load(int3(pixel, 0)).rgb));
        return float4(Fo4HdrDitherUnorm(Fo4HdrEncodeAbsoluteLight(light * MenuWhite), 1023.0f,
            position.xy / float2(FrameSize)), 1.0f);
    }
    float3 value = EvaluateFrameLayers(pixel);
    if (FrameMode == 0u)
        value = saturate(value);
    else if (FrameMode == 4u || FrameMode == 5u)
        value = Fo4HdrEncodeSdrLight(value, MenuWhite);
    else
    {
        if (FrameMode == 1u || FrameMode == 2u) value *= ReferenceWhite;
        if (AssumedContent != 0u) value = Fo4HdrBoundLight(value, PeakWhite);
        value = Fo4HdrEncodeAbsoluteLight(value);
        // Only the scene modes: the ramp and calibration patterns stay exact.
        if (Dithering == 1u && (FrameMode == 1u || FrameMode == 3u))
            value = Fo4HdrDitherUnorm(value, 1023.0f, position.xy / float2(FrameSize));
    }
    return float4(value, 1.0f);
}
