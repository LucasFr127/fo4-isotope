// SPDX-License-Identifier: LicenseRef-FO4Isotope-GPL-3.0-or-later-with-CommonLibF4-Exceptions

#include "AgxLooks.hpp"

#include <algorithm>
#include <cmath>

namespace fo4hdr {
namespace {

constexpr double kSmallestNormal{1.17549435e-38};

// SPDX-SnippetBegin
// SPDX-License-Identifier: BSD-3-Clause
// SPDX-SnippetCopyrightText: Copyright Contributors to the OpenColorIO Project.
// SPDX-SnippetComment: the GradingTone shadow curve (OpenColorIO ComputeHSFwd) as aki-null/CustomToneMappingURP@ba6c68b5deafe4896115500d12cf976169d402ff/Runtime/Baker/AgX/AgXLook.cs (Git blob 056c7c3ae44329f4c3885a566c1ea626c9717815) carries it; translated from Unity C# float3 to dependency-free C++ double, one channel at a time. See THIRD_PARTY_NOTICES.md.
// Knots from start 0.4 and pivot 0.1.
constexpr double kShadowPivot{0.1};
constexpr double kShadowMidpoint{0.25};
constexpr double kShadowStart{0.4};
constexpr double kShadowSpan{0.15};

struct ShadowCurve
{
    double midpointValue;
    double pivotSlope;
};

// Piecewise cubic on [pivot, start] with linear extensions.
[[nodiscard]] double ApplyShadows(double t, ShadowCurve curve) noexcept
{
    const auto [midpointValue, pivotSlope] = curve;
    if (t < kShadowPivot) return kShadowPivot + (t - kShadowPivot) * pivotSlope;
    if (t >= kShadowStart) return kShadowStart + (t - kShadowStart);
    if (t < kShadowMidpoint)
    {
        const auto left = (t - kShadowPivot) / kShadowSpan;
        return kShadowPivot * (1.0 - left * left) + midpointValue * left * left +
            pivotSlope * kShadowSpan * (1.0 - left) * left;
    }
    const auto right = (t - kShadowMidpoint) / kShadowSpan;
    return midpointValue * (1.0 - right) * (1.0 - right) + kShadowStart * (2.0 - right) * right +
        kShadowSpan * (right - 1.0) * right;
}
// SPDX-SnippetEnd

// What a full shadow fade keeps of the shadow curves.
constexpr double kFadedShadowCurves{0.1};

// SPDX-SnippetBegin
// SPDX-License-Identifier: MIT
// SPDX-SnippetCopyrightText: Copyright (c) 2025 Akihiro Noguchi
// SPDX-SnippetComment: the Punchy look of aki-null/CustomToneMappingURP@ba6c68b5deafe4896115500d12cf976169d402ff/Runtime/Baker/AgX/AgXLook.cs (Git blob 056c7c3ae44329f4c3885a566c1ea626c9717815), Blender's AgX Punchy, with that file's look intensity blend; translated from Unity C# float3 to dependency-free C++ double. Modification: an optional shadow fade keeps less of the shadow curves before the power. See THIRD_PARTY_NOTICES.md.
// The AgX Log encoding the look works in.
constexpr double kPunchyLogMinimum{-12.47393};
constexpr double kPunchyLogMaximum{12.5260688117};
// Punchy Shadows: { rgb: 0.2, master: 0.35, start: 0.4, pivot: 0.1 }.
constexpr ShadowCurve kPunchyRgbShadows{0.22, 0.2};
constexpr ShadowCurve kPunchyMasterShadows{0.225625, 0.35};
constexpr double kPunchyPower{1.0912};

[[nodiscard]] double ApplyPunchyChannel(double linear, double intensity, double shadowFade) noexcept
{
    const auto span = kPunchyLogMaximum - kPunchyLogMinimum;
    const auto encoded = std::clamp(
        (std::log2(std::max(linear, kSmallestNormal)) - kPunchyLogMinimum) / span, 0.0, 1.0);
    auto graded = ApplyShadows(ApplyShadows(encoded, kPunchyRgbShadows), kPunchyMasterShadows);
    if (shadowFade > 0.0)
        graded = encoded + (1.0 - shadowFade * (1.0 - kFadedShadowCurves)) * (graded - encoded);
    // The CDL power leaves negative values alone.
    if (graded > 0.0) graded = std::pow(graded, kPunchyPower);
    return std::exp2((encoded + intensity * (graded - encoded)) * span + kPunchyLogMinimum);
}
// SPDX-SnippetEnd

}  // namespace

LinearRgb ApplyPunchyLook(LinearRgb formation, double intensity, double shadowFade) noexcept
{
    return {ApplyPunchyChannel(formation.red, intensity, shadowFade),
        ApplyPunchyChannel(formation.green, intensity, shadowFade),
        ApplyPunchyChannel(formation.blue, intensity, shadowFade)};
}

}  // namespace fo4hdr
