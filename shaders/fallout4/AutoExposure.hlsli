// SPDX-License-Identifier: LicenseRef-FO4Isotope-GPL-3.0-or-later-with-CommonLibF4-Exceptions
// Auto Exposure's Dark Places and Bright Places. The tone maps and Local Tone Mapping share it, because
// the stage judges the picture at the exposure the tone map applies.
#ifndef FO4HDR_AUTO_EXPOSURE_HLSLI
#define FO4HDR_AUTO_EXPOSURE_HLSLI

// The game's exposure, whose distance in stops from the middle of the ImageSpace's limits is scaled by 1 + places: x
// counts over the middle, as in dark places, and y under it. Zero keeps the game's. limits holds Auto Exposure Max,
// then Min. Where Max is not the larger, the game always takes Max, and so does this.
float Fo4HdrAutoExposure(float exposure, float2 limits, float2 places)
{
    [branch]
    if (any(places != 0.0f) && exposure > 0.0f)
    {
        // No ImageSpace of the game goes lower than 0.1. A mod's 0 would leave no middle.
        const float lowest = min(max(limits.y, 0.1f), limits.x);
        const float stops = log2(exposure / sqrt(lowest * limits.x));
        exposure *= exp2(stops * (stops > 0.0f ? places.x : places.y));
    }
    return exposure;
}

#endif
