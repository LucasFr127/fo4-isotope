// SPDX-License-Identifier: LicenseRef-FO4Isotope-GPL-3.0-or-later-with-CommonLibF4-Exceptions

#include "ToneMapperRecommendations.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <span>

namespace fo4hdr {
namespace {

struct ReferencePeak
{
    double nits;
    double acesLookMinimum;
};

// Ascending peaks resolve equal distances toward the lower reference.
constexpr std::array kReferencePeaks{
    ReferencePeak{400.0, 0.0}, ReferencePeak{430.0, 0.0},
    ReferencePeak{600.0, 0.0}, ReferencePeak{800.0, 0.0},
    ReferencePeak{1000.0, 0.0}, ReferencePeak{1200.0, 0.0},
    ReferencePeak{1500.0, 0.97}, ReferencePeak{2000.0, 0.93}};

struct ControlRange
{
    ProductionToneMapperAlgorithm algorithm;
    double ToneMapperParameters::* parameter;
    double minimum, maximum;
};

// Measured independently with other controls at defaults; slider limits may later change.
// Recorded under the former 2.4/4.8 caps; re-measurement under a limit of 3 is pending.
constexpr std::array kControlRanges{
    ControlRange{ProductionToneMapperAlgorithm::aces2,
        &ToneMapperParameters::acesLookStrength, 0.0, 1.0},
    ControlRange{ProductionToneMapperAlgorithm::agX,
        &ToneMapperParameters::agxMiddleGrayEv, -0.5, 0.5},
    ControlRange{ProductionToneMapperAlgorithm::agX,
        &ToneMapperParameters::agxContrast, 2.2, 3.0},
    ControlRange{ProductionToneMapperAlgorithm::agX,
        &ToneMapperParameters::agxHdrPurity, 0.25, 0.6},
    ControlRange{ProductionToneMapperAlgorithm::agX,
        &ToneMapperParameters::agxHdrShoulderPower, 1.75, 2.25},
    ControlRange{ProductionToneMapperAlgorithm::gt7,
        &ToneMapperParameters::gt7ToeStrength, 1.0, 1.5},
    ControlRange{ProductionToneMapperAlgorithm::gt7,
        &ToneMapperParameters::gt7ShoulderStart, 0.35, 0.6},
    ControlRange{ProductionToneMapperAlgorithm::gt7,
        &ToneMapperParameters::gt7ColorBlend, 0.0, 1.0}};

[[nodiscard]] const ControlRange* FindControlRange(std::span<const ControlRange> ranges,
    ProductionToneMapperAlgorithm algorithm, double ToneMapperParameters::* parameter) noexcept
{
    const auto control = std::ranges::find_if(ranges, [=](const auto& range) {
        return range.algorithm == algorithm && range.parameter == parameter;
    });
    return control == ranges.end() ? nullptr : &*control;
}

struct LookControlRange
{
    AgxLook look;
    double AgxLookParameters::* parameter;
    double minimum, maximum;
};

// Each AgX look's recorded sweep, measured like kControlRanges.
constexpr std::array kLookControlRanges{
    LookControlRange{AgxLook::punchy, &AgxLookParameters::intensity, 0.0, 1.0},
    LookControlRange{AgxLook::punchy, &AgxLookParameters::middleGrayEv, -0.5, 0.5},
    LookControlRange{AgxLook::punchy, &AgxLookParameters::contrast, 2.2, 3.0},
    LookControlRange{AgxLook::punchy, &AgxLookParameters::hdrPurity, 0.25, 0.6},
    LookControlRange{AgxLook::punchy, &AgxLookParameters::hdrShoulderPower, 1.75, 2.25}};

// The nearest reference peak, or none outside the tested 400-2000 nits.
[[nodiscard]] const ReferencePeak* NearestReferencePeak(double requestedPeakNits) noexcept
{
    if (!std::isfinite(requestedPeakNits)) return nullptr;
    if (requestedPeakNits < kReferencePeaks.front().nits) return nullptr;
    if (requestedPeakNits > kReferencePeaks.back().nits) return nullptr;
    return &*std::min_element(kReferencePeaks.begin(), kReferencePeaks.end(),
        [=](const auto& left, const auto& right) {
            return std::abs(left.nits - requestedPeakNits) <
                std::abs(right.nits - requestedPeakNits);
        });
}

} // namespace

ToneMapperRecommendedRange GetToneMapperRecommendedRange(
    ProductionToneMapperAlgorithm algorithm, double requestedPeakNits,
    double ToneMapperParameters::* parameter) noexcept
{
    const auto* reference = NearestReferencePeak(requestedPeakNits);
    if (reference == nullptr) return {};
    const auto* control = FindControlRange(kControlRanges, algorithm, parameter);
    if (control == nullptr) return {};
    const auto minimum = algorithm == ProductionToneMapperAlgorithm::aces2 ?
        reference->acesLookMinimum : control->minimum;
    return {true, minimum, control->maximum, reference->nits};
}

ToneMapperRecommendedRange GetAgxLookRecommendedRange(
    AgxLook look, double requestedPeakNits, double AgxLookParameters::* parameter) noexcept
{
    const auto* reference = NearestReferencePeak(requestedPeakNits);
    if (reference == nullptr) return {};
    const auto control = std::ranges::find_if(kLookControlRanges, [=](const auto& range) {
        return range.look == look && range.parameter == parameter;
    });
    if (control == kLookControlRanges.end()) return {};
    return {true, control->minimum, control->maximum, reference->nits};
}

const char* ToneMapperRecommendationStatus(
    double value, const ToneMapperRecommendedRange& range) noexcept
{
    // A control without a measured range shows no recommendation.
    if (!range.available) return nullptr;
    if (!std::isfinite(value)) return "Control value is invalid.";
    // Edits may round through float; include only that endpoint representation.
    const auto minimum = std::min(range.minimum,
        static_cast<double>(static_cast<float>(range.minimum)));
    const auto maximum = std::max(range.maximum,
        static_cast<double>(static_cast<float>(range.maximum)));
    if (value < minimum || value > maximum)
        return "Outside the recommended range: may show banding or color steps.";
    return nullptr;
}

} // namespace fo4hdr
