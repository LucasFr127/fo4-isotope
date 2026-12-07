// SPDX-License-Identifier: LicenseRef-FO4Isotope-GPL-3.0-or-later-with-CommonLibF4-Exceptions
#ifndef FO4ISOTOPE_OPERATOR_INPUT_HLSLI
#define FO4ISOTOPE_OPERATOR_INPUT_HLSLI

// The operators' scene input domain: NaN to zero, then [0, 65504].
float Fo4HdrSanitizeOperatorInput(float value)
{
    // A bit test retains the NaN policy under FXC's optimized arithmetic;
    // the clamp takes positive infinity to the upper endpoint.
    if ((asuint(value) & 0x7fffffffu) > 0x7f800000u) return 0.0f;
    return clamp(value, 0.0f, 65504.0f);
}

#endif
