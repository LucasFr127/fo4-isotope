// SPDX-License-Identifier: LicenseRef-FO4Isotope-GPL-3.0-or-later-with-CommonLibF4-Exceptions
// The light meter behind the game's auto exposure, for Steady Exposure and Local Tone Mapping.
#ifndef FO4HDR_LIGHT_METER_HLSLI
#define FO4HDR_LIGHT_METER_HLSLI

// The meter's uneven steps count some parts of the picture more. These are the shares of each tenth of the width and
// sixth of the height at its 10x6 stage, in whole numbers.
static const uint Fo4HdrMeterColumns[10] = {4u, 3u, 3u, 4u, 2u, 2u, 4u, 3u, 3u, 4u};
static const uint Fo4HdrMeterRows[6] = {3u, 2u, 3u, 3u, 2u, 3u};
// How it weighs colors.
static const float3 Fo4HdrMeterLuminance = float3(0.212500006f, 0.715399981f, 0.0720999986f);

// The weight of a place in the picture, which runs from 0 to 1 each way.
uint Fo4HdrMeterWeight(float2 place)
{
    return Fo4HdrMeterColumns[min(uint(place.x * 10.0f), 9u)] * Fo4HdrMeterRows[min(uint(place.y * 6.0f), 5u)];
}

bool Fo4HdrMeterFinite(float value)
{
    // An exponent test survives FXC's optimizer, where isfinite can be folded away.
    return (asuint(value) & 0x7f800000u) != 0x7f800000u;
}

// Steady Exposure's histogram has quarter-stop bins, from 16 stops under 1 to 16 over, which is the most that the
// game's textures hold. The first row has the weight of what is in a bin and the second its light, as a multiple of
// Fo4HdrMeterBinLight: a whole number, so that other threads can add to it. Mirrors EyeAdaptationPass.cpp.
static const uint Fo4HdrMeterBins = 128u;
static const float Fo4HdrMeterBinsPerStop = 4.0f;
static const float Fo4HdrMeterLowest = -16.0f;

float Fo4HdrMeterBinLight(uint bin)
{
    // The lower edge of the bin, in 256ths.
    return exp2(Fo4HdrMeterLowest - 8.0f + float(bin) / Fo4HdrMeterBinsPerStop);
}

// In the texture that takes the place of the game's level, this in w says that y holds the light that the level heads
// for. The game's has 0 or 1 there.
static const float Fo4HdrSteadyLevel = 2.0f;

#endif
