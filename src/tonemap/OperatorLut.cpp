// SPDX-License-Identifier: LicenseRef-FO4Isotope-GPL-3.0-or-later-with-CommonLibF4-Exceptions

#include "FO4Isotope/tonemap/OperatorLut.hpp"

#include "OperatorLutLattice.hpp"

#include "FO4Isotope/tonemap/Aces2.hpp"
#include "FO4Isotope/tonemap/Agx.hpp"
#include "FO4Isotope/tonemap/Spektrafilm.hpp"
#include "FO4Isotope/output/Hdr10Color.hpp"
#include "FO4Isotope/tonemap/Gt7.hpp"
#include "FO4Isotope/tonemap/OpenDrt.hpp"
#include "FO4Isotope/tonemap/Sigmoid.hpp"

#include <Windows.h>

#include <algorithm>
#include <array>
#include <atomic>
#include <bit>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <limits>
#include <new>
#include <system_error>
#include <thread>
#include <vector>
#include <utility>

namespace fo4hdr {
namespace {

[[nodiscard]] bool RoundMantissaUp(
    std::uint32_t remainder, std::uint32_t halfway,
    std::uint32_t mantissa) noexcept
{
    return remainder > halfway ||
        (remainder == halfway && (mantissa & 1U) != 0U);
}

[[nodiscard]] std::uint16_t SubnormalHalfMantissa(
    int exponent, std::uint32_t mantissa) noexcept
{
    mantissa |= 0x00800000U;
    const auto shift = static_cast<unsigned>(-exponent - 14);
    const auto roundShift = shift + 13U;
    auto halfMantissa = mantissa >> roundShift;
    const auto remainderMask = (std::uint32_t{1} << roundShift) - 1U;
    const auto remainder = mantissa & remainderMask;
    const auto halfway = std::uint32_t{1} << (roundShift - 1U);
    if (RoundMantissaUp(remainder, halfway, halfMantissa)) ++halfMantissa;
    return static_cast<std::uint16_t>(halfMantissa);
}

[[nodiscard]] std::uint16_t NormalHalfMagnitude(
    int exponent, std::uint32_t mantissa) noexcept
{
    auto halfExponent = static_cast<std::uint32_t>(exponent + 15);
    auto halfMantissa = mantissa >> 13U;
    const auto remainder = mantissa & 0x1FFFU;
    if (RoundMantissaUp(remainder, 0x1000U, halfMantissa))
    {
        ++halfMantissa;
        if (halfMantissa == 0x400U)
        {
            halfMantissa = 0U;
            ++halfExponent;
            if (halfExponent >= 31U) return 0x7C00U;
        }
    }
    return static_cast<std::uint16_t>((halfExponent << 10U) | halfMantissa);
}

[[nodiscard]] std::uint16_t FloatToHalf(float value) noexcept
{
    // IEEE-754 round-to-nearest-even conversion, including signed gamut-fit
    // excursions. The generator rejects nonfinite or FP16-overflow outputs.
    const auto bits = std::bit_cast<std::uint32_t>(value);
    const auto sign = static_cast<std::uint16_t>((bits >> 16U) & 0x8000U);
    const auto exponent = static_cast<int>((bits >> 23U) & 0xFFU) - 127;
    const auto mantissa = bits & 0x007FFFFFU;

    if (exponent == 128)
        return static_cast<std::uint16_t>(
            sign | (mantissa == 0U ? 0x7C00U : 0x7E00U));
    if (exponent > 15)
        return static_cast<std::uint16_t>(sign | 0x7C00U);
    if (exponent < -25) return sign;
    const auto magnitude = exponent < -14 ?
        SubnormalHalfMantissa(exponent, mantissa) :
        NormalHalfMagnitude(exponent, mantissa);
    return static_cast<std::uint16_t>(sign | magnitude);
}

// SDR tables bake each operator's SDR configuration at its fixed white.
[[nodiscard]] Aces2TransformHandle PrepareAces2(const OperatorLutData& data) noexcept
{
    return data.target == OperatorLutTarget::sdr ?
        CreateSdrAces2Transform() : CreateAces2Transform(data.displayPeakNits);
}

[[nodiscard]] std::optional<AgxTransform> PrepareAgx(const OperatorLutData& data) noexcept
{
    return data.target == OperatorLutTarget::sdr ?
        CreateSdrAgxTransform(data.toneMapperParameters) :
        CreateAgxTransform(data.displayPeakNits, data.toneMapperParameters);
}

[[nodiscard]] Gt7TransformHandle PrepareGt7(const OperatorLutData& data) noexcept
{
    return data.target == OperatorLutTarget::sdr ?
        CreateSdrGt7Transform(data.toneMapperParameters) :
        CreateGt7Transform(data.displayPeakNits, data.toneMapperParameters);
}

[[nodiscard]] OpenDrtTransformHandle PrepareOpenDrt(const OperatorLutData& data) noexcept
{
    return data.target == OperatorLutTarget::sdr ?
        CreateSdrOpenDrtTransform(data.toneMapperParameters) :
        CreateOpenDrtTransform(data.displayPeakNits, data.toneMapperParameters);
}

[[nodiscard]] SpektrafilmTransformHandle PrepareSpektrafilm(const OperatorLutData& data) noexcept
{
    return data.target == OperatorLutTarget::sdr ?
        CreateSdrSpektrafilmTransform(data.toneMapperParameters) :
        CreateSpektrafilmTransform(data.displayPeakNits, data.toneMapperParameters);
}

[[nodiscard]] SigmoidTransformHandle PrepareSigmoid(const OperatorLutData& data) noexcept
{
    return data.target == OperatorLutTarget::sdr ?
        CreateSdrSigmoidTransform(data.toneMapperParameters) :
        CreateSigmoidTransform(data.displayPeakNits, data.toneMapperParameters);
}

struct PreparedOperator
{
    explicit PreparedOperator(const OperatorLutData& data) noexcept :
        algorithm(data.algorithm), target(data.target),
        parameters(data.toneMapperParameters),
        aces2(algorithm == ProductionToneMapperAlgorithm::aces2 ?
            PrepareAces2(data) : Aces2TransformHandle{}),
        agx(algorithm == ProductionToneMapperAlgorithm::agX ?
            PrepareAgx(data) : std::optional<AgxTransform>{}),
        gt7(algorithm == ProductionToneMapperAlgorithm::gt7 ?
            PrepareGt7(data) : Gt7TransformHandle{}),
        openDrt(algorithm == ProductionToneMapperAlgorithm::openDrt ?
            PrepareOpenDrt(data) : OpenDrtTransformHandle{}),
        spektrafilm(algorithm == ProductionToneMapperAlgorithm::spektrafilm ?
            PrepareSpektrafilm(data) : SpektrafilmTransformHandle{}),
        sigmoid(algorithm == ProductionToneMapperAlgorithm::sigmoid ?
            PrepareSigmoid(data) : SigmoidTransformHandle{})
    {}

    ProductionToneMapperAlgorithm algorithm;
    OperatorLutTarget target;
    const ToneMapperParameters& parameters;
    Aces2TransformHandle aces2;
    std::optional<AgxTransform> agx;
    Gt7TransformHandle gt7;
    OpenDrtTransformHandle openDrt;
    SpektrafilmTransformHandle spektrafilm;
    SigmoidTransformHandle sigmoid;

    [[nodiscard]] bool IsValid() const noexcept
    {
        switch (algorithm)
        {
        case ProductionToneMapperAlgorithm::aces2: return aces2 != nullptr;
        case ProductionToneMapperAlgorithm::agX: return agx.has_value();
        case ProductionToneMapperAlgorithm::gt7: return gt7 != nullptr;
        case ProductionToneMapperAlgorithm::openDrt: return openDrt != nullptr;
        case ProductionToneMapperAlgorithm::spektrafilm: return spektrafilm != nullptr;
        case ProductionToneMapperAlgorithm::sigmoid: return sigmoid != nullptr;
        }
        return false;
    }

    // Only the selected algorithm's transform exists, so its handle selects it.
    [[nodiscard]] LinearRgb EvaluateNits(LinearRgb sceneLinear) const noexcept
    {
        if (aces2 != nullptr)
            return EvaluateAdaptedAces2LutNits(*aces2, sceneLinear,
                parameters.acesLookIntensity, parameters.acesShadowLift);
        if (agx.has_value()) return EvaluateAgxLutNits(*agx, sceneLinear);
        if (gt7 != nullptr) return EvaluateGt7LutNits(*gt7, sceneLinear);
        if (openDrt != nullptr) return EvaluateOpenDrtLutNits(*openDrt, sceneLinear);
        if (spektrafilm != nullptr) return EvaluateSpektrafilmLutNits(*spektrafilm, sceneLinear);
        if (sigmoid != nullptr) return EvaluateSigmoidLutNits(*sigmoid, sceneLinear);
        return {};
    }

    // ACES2's, OpenDRT's and spektrafilm's SDR transforms already emit Rec.709; AgX,
    // GT7 and sigmoid emit BT.2020.
    [[nodiscard]] LinearRgb Evaluate(LinearRgb sceneLinear) const noexcept
    {
        const auto nits = EvaluateNits(sceneLinear);
        if (target != OperatorLutTarget::sdr) return nits;
        const auto bt709 = algorithm == ProductionToneMapperAlgorithm::aces2 ||
                algorithm == ProductionToneMapperAlgorithm::openDrt ||
                algorithm == ProductionToneMapperAlgorithm::spektrafilm ?
            nits : ConvertBt2020ToBt709(nits);
        const auto white = SdrOperatorWhiteNits(algorithm);
        return {bt709.red / white, bt709.green / white, bt709.blue / white};
    }
};

[[nodiscard]] bool IsAces2Algorithm(
    ProductionToneMapperAlgorithm algorithm) noexcept
{
    return algorithm == ProductionToneMapperAlgorithm::aces2;
}

[[nodiscard]] bool IsLutAlgorithm(
    ProductionToneMapperAlgorithm algorithm) noexcept
{
    return algorithm == ProductionToneMapperAlgorithm::aces2 ||
        algorithm == ProductionToneMapperAlgorithm::agX ||
        algorithm == ProductionToneMapperAlgorithm::gt7 ||
        algorithm == ProductionToneMapperAlgorithm::openDrt ||
        algorithm == ProductionToneMapperAlgorithm::spektrafilm ||
        algorithm == ProductionToneMapperAlgorithm::sigmoid;
}

[[nodiscard]] bool IsValidPeak(double peak) noexcept
{
    return std::isfinite(peak) && peak >= kMinimumDisplayPeakNits &&
        peak <= kMaximumDisplayPeakNits;
}

// The shaper also serves the SDR whites, the lowest of which is ACES2's.
[[nodiscard]] bool IsValidShaperPeak(double peak) noexcept
{
    return std::isfinite(peak) && peak >= kAces2SdrPeakNits &&
        peak <= kMaximumDisplayPeakNits;
}

[[nodiscard]] bool IsSupportedLatticeEdge(std::uint32_t edge) noexcept
{
    return edge >= kMinimumOperatorLutEdge && edge <= kMaximumOperatorLutEdge;
}

[[nodiscard]] bool MatchesTargetPeak(const OperatorLutData& data) noexcept
{
    if (data.target == OperatorLutTarget::sdr)
        return data.displayPeakNits == SdrOperatorWhiteNits(data.algorithm);
    return data.target == OperatorLutTarget::hdr10 && IsValidPeak(data.displayPeakNits);
}

[[nodiscard]] bool IsFiniteRgb(LinearRgb value) noexcept
{
    return std::isfinite(value.red) && std::isfinite(value.green) &&
        std::isfinite(value.blue);
}

[[nodiscard]] bool FitsHalfChannels(LinearRgb value) noexcept
{
    return std::abs(value.red) <= kOperatorLutSceneMaximum &&
        std::abs(value.green) <= kOperatorLutSceneMaximum &&
        std::abs(value.blue) <= kOperatorLutSceneMaximum;
}

[[nodiscard]] bool MatchesShaper(const OperatorLutData& data) noexcept
{
    return data.inputShaperMinimum ==
            OperatorLutInputShaperMinimum(data.algorithm, data.displayPeakNits) &&
        data.inputShaperMaximum ==
            OperatorLutInputShaperMaximum(data.algorithm, data.displayPeakNits) &&
        data.inputOffset == OperatorLutInputOffset(data.algorithm);
}

[[nodiscard]] bool MatchesAlgorithm(const OperatorLutData& data) noexcept
{
    const auto validParameters = data.target == OperatorLutTarget::sdr ?
        ValidateSdrToneMapperParameters(data.algorithm, data.toneMapperParameters) :
        ValidateToneMapperParameters(data.algorithm, data.toneMapperParameters);
    return IsLutAlgorithm(data.algorithm) && validParameters &&
        data.toneMapperParameters == ActiveToneMapperParameters(
            data.algorithm, data.toneMapperParameters);
}

// Each table's center, width and logarithmic weight are those that qualified it at
// the smallest edge in the shaper searches.
[[nodiscard]] double ShaperCenter(
    ProductionToneMapperAlgorithm algorithm, double peak) noexcept
{
    // HDR ACES2's bright blues cross its gamut cusp higher as the peak rises, so
    // its knots follow the peak above 1000 nits: 68 knots qualify where the fixed
    // 2.4 needed 88.
    if (algorithm == ProductionToneMapperAlgorithm::aces2)
        return peak == kAces2SdrPeakNits ? 1.4 :
            2.4 + 0.5 * std::max(0.0, std::log2(peak / 1000.0));
    // spektrafilm's knots favor its dark mid-tones, where its film curves bend hardest.
    if (algorithm == ProductionToneMapperAlgorithm::spektrafilm) return 1.0;
    if (algorithm == ProductionToneMapperAlgorithm::sigmoid) return 2.0;
    return algorithm == ProductionToneMapperAlgorithm::gt7 ?
        std::log2(8.0 * peak / kSceneReferenceWhiteNits) : 4.0;
}

[[nodiscard]] double ShaperWidth(
    ProductionToneMapperAlgorithm algorithm, double peak) noexcept
{
    // HDR ACES2 narrows the arctangent onto the bright saturated colors near its
    // center; its SDR table keeps the width its SDR edges were measured with.
    if (IsAces2Algorithm(algorithm) && peak != kAces2SdrPeakNits) return 2.0;
    return algorithm == ProductionToneMapperAlgorithm::gt7 ? 2.5 : 3.0;
}

[[nodiscard]] double LogarithmicWeight(
    ProductionToneMapperAlgorithm algorithm, double peak) noexcept
{
    // Logarithmic knots reach the shadows and highlights the arctangent leaves
    // sparse. AgX, GT7 and OpenDRT qualify 10-24 knots smaller with these weights
    // than with 0.4; HDR ACES2 and spektrafilm's HDR pairs lose ticks above 0.25.
    const bool sdr = peak == SdrOperatorWhiteNits(algorithm);
    if (algorithm == ProductionToneMapperAlgorithm::agX) return 0.9;
    if (algorithm == ProductionToneMapperAlgorithm::openDrt) return 0.8;
    if (algorithm == ProductionToneMapperAlgorithm::gt7) return 0.6;
    if (algorithm == ProductionToneMapperAlgorithm::sigmoid) return 0.5;
    if (algorithm == ProductionToneMapperAlgorithm::spektrafilm) return sdr ? 0.45 : 0.25;
    return sdr ? 0.35 : 0.25;
}

struct ShaperBounds
{
    double minimum;
    double maximum;
};

[[nodiscard]] double ShapeLogarithm(double logarithm,
    ProductionToneMapperAlgorithm algorithm, double peak,
    ShaperBounds bounds) noexcept
{
    const auto angle = std::atan((logarithm - ShaperCenter(algorithm, peak)) /
        ShaperWidth(algorithm, peak));
    const auto normalizedAngle = (angle - bounds.minimum) / (bounds.maximum - bounds.minimum);
    const auto logSpan = std::log2(kOperatorLutSceneMaximum +
        OperatorLutInputOffset(algorithm)) + 16.0;
    return std::lerp(normalizedAngle, (logarithm + 16.0) / logSpan,
        LogarithmicWeight(algorithm, peak));
}

[[nodiscard]] LinearRgb Add(LinearRgb left, LinearRgb right) noexcept
{
    return {left.red + right.red, left.green + right.green,
        left.blue + right.blue};
}

[[nodiscard]] LinearRgb Scale(LinearRgb value, double scale) noexcept
{
    return {value.red * scale, value.green * scale, value.blue * scale};
}

[[nodiscard]] LinearRgb Subtract(LinearRgb left, LinearRgb right) noexcept
{
    return Add(left, Scale(right, -1.0));
}

// One bake's shared settings: its control and its stored-value offset.
struct BakeRun
{
    OperatorLutBakeControl control;
    double valueOffset{};
};

// The helper threads that share `items` among `threads`, the caller included.
[[nodiscard]] std::size_t HelperCount(std::size_t items, std::uint32_t threads) noexcept
{
    return items > 1U ? std::min<std::size_t>(std::max(threads, 1U), items) - 1U : 0U;
}

// Starts helpers that each run drain below normal priority. When a thread
// cannot start or its slot cannot be allocated, fewer run and the caller drains
// what they would have taken, so neither failure leaves partial work.
template <class Drain>
void StartHelpers(std::vector<std::thread>& helpers, std::size_t count, const Drain& drain) noexcept
{
    try
    {
        helpers.reserve(count);
        for (std::size_t helper = 0; helper < count; ++helper)
            helpers.emplace_back([&drain] {
                (void)SetThreadPriority(GetCurrentThread(), THREAD_PRIORITY_BELOW_NORMAL);
                drain();
            });
    }
    catch (const std::system_error&)
    {
        return;
    }
    catch (const std::bad_alloc&)
    {
        return;
    }
}

// Runs work(item) for every item in [0, count) on up to `threads` threads,
// this one included, each taking the next item until none is left, so a
// starved helper only leaves this thread more items. Items must be independent:
// the result then does not depend on the thread count. False when any item
// fails or throws.
template <class Work>
[[nodiscard]] bool ForEachItem(std::size_t count, std::uint32_t threads, const Work& work) noexcept
{
    std::atomic<std::size_t> next{};
    std::atomic<bool> failed{};
    const auto drain = [&]() noexcept {
        try
        {
            for (auto item = next.fetch_add(1U); item < count && !failed.load(); item = next.fetch_add(1U))
                if (!work(item)) failed.store(true);
        }
        catch (...)
        {
            failed.store(true);
        }
    };
    std::vector<std::thread> helpers;
    StartHelpers(helpers, HelperCount(count, threads), drain);
    drain();
    for (auto& helper : helpers) helper.join();
    return !failed.load();
}

struct CoefficientWorkspace
{
    explicit CoefficientWorkspace(std::size_t count) :
        factors(count), inverseDiagonal(count), upper(count, 1.0),
        right(count), coefficients(count), padded(count + 2U)
    {
        upper.front() = 2.0;
        upper.back() = 0.0;
        double diagonal = 4.0;
        inverseDiagonal.front() = 1.0 / diagonal;
        for (std::size_t index = 1; index < count; ++index)
        {
            factors[index] = (index + 1U == count ? 2.0 : 1.0) / diagonal;
            diagonal = 4.0 - factors[index] * upper[index - 1U];
            inverseDiagonal[index] = 1.0 / diagonal;
        }
    }

    std::vector<double> factors;
    std::vector<double> inverseDiagonal;
    std::vector<double> upper;
    std::vector<LinearRgb> right;
    std::vector<LinearRgb> coefficients;
    std::vector<LinearRgb> padded;
};

// Direct separable solve for uniform interpolating cubic B-spline
// coefficients. The endpoint slopes use the four-point cubic formula; the
// returned line includes one coefficient ghost at each end.
[[nodiscard]] const std::vector<LinearRgb>& FilterCoefficientLine(
    const std::vector<LinearRgb>& samples, CoefficientWorkspace& work)
{
    const auto count = samples.size();
    auto& right = work.right;
    auto& coefficients = work.coefficients;
    auto& padded = work.padded;
    for (std::size_t index = 0; index < count; ++index)
        right[index] = Scale(samples[index], 6.0);

    const auto lowSlope = Scale(Add(
        Add(Scale(samples[0], -11.0), Scale(samples[1], 18.0)),
        Add(Scale(samples[2], -9.0), Scale(samples[3], 2.0))), 1.0 / 6.0);
    const auto highSlope = Scale(Add(
        Add(Scale(samples[count - 1U], 11.0),
            Scale(samples[count - 2U], -18.0)),
        Add(Scale(samples[count - 3U], 9.0),
            Scale(samples[count - 4U], -2.0))), 1.0 / 6.0);
    right.front() = Add(Scale(samples.front(), 6.0), Scale(lowSlope, 2.0));
    right.back() = Subtract(Scale(samples.back(), 6.0), Scale(highSlope, 2.0));

    for (std::size_t index = 1; index < count; ++index)
    {
        right[index] = Subtract(right[index],
            Scale(right[index - 1U], work.factors[index]));
    }
    coefficients.back() = Scale(right.back(), work.inverseDiagonal.back());
    for (std::size_t index = count - 1U; index-- > 0U;)
        coefficients[index] = Scale(Subtract(right[index],
            Scale(coefficients[index + 1U], work.upper[index])),
            work.inverseDiagonal[index]);

    std::copy(coefficients.begin(), coefficients.end(), padded.begin() + 1U);
    padded.front() = Subtract(coefficients[1U], Scale(lowSlope, 2.0));
    padded.back() = Add(coefficients[count - 2U], Scale(highSlope, 2.0));
    return padded;
}

[[nodiscard]] std::size_t CoefficientIndex(
    std::uint32_t x, std::uint32_t y, std::uint32_t z,
    const std::array<std::uint32_t, 3>& size) noexcept
{
    return (static_cast<std::size_t>(z) * size[1] + y) * size[0] + x;
}

struct CoefficientAxisFilter
{
    const std::vector<LinearRgb>& samples;
    std::vector<LinearRgb>& next;
    const std::array<std::uint32_t, 3>& size;
    const std::array<std::uint32_t, 3>& nextSize;
    std::size_t axis;
    std::vector<LinearRgb>& line;
    CoefficientWorkspace& work;

    void FilterLine(std::array<std::uint32_t, 3> point) const
    {
        for (std::uint32_t index = 0; index < size[axis]; ++index)
        {
            point[axis] = index;
            line[index] = samples[CoefficientIndex(
                point[0], point[1], point[2], size)];
        }
        const auto& padded = FilterCoefficientLine(line, work);
        for (std::uint32_t index = 0; index < nextSize[axis]; ++index)
        {
            point[axis] = index;
            next[CoefficientIndex(point[0], point[1], point[2],
                nextSize)] = padded[index];
        }
    }

    // The axis whose index names a plane of this filter's lines: the last of the
    // two axes besides the filtered one.
    [[nodiscard]] std::size_t PlaneAxis() const noexcept { return axis == 2U ? 1U : 2U; }

    // Filters every line in one plane; no other plane reads or writes its lines.
    [[nodiscard]] bool ApplyPlane(std::uint32_t plane, OperatorLutCancellation cancellation) const
    {
        if (cancellation.IsCancelled()) return false;
        const auto rowAxis = axis == 0U ? 1U : 0U;
        std::array<std::uint32_t, 3> point{};
        point[PlaneAxis()] = plane;
        for (std::uint32_t row = 0; row < size[rowAxis]; ++row)
        {
            point[rowAxis] = row;
            FilterLine(point);
        }
        return true;
    }
};

[[nodiscard]] std::vector<LinearRgb> PrefilterCoefficients(
    std::vector<LinearRgb> samples, std::uint32_t logicalEdge,
    OperatorLutBakeControl control = {})
{
    std::array<std::uint32_t, 3> size{logicalEdge, logicalEdge, logicalEdge};
    for (std::size_t axis = 0; axis < 3U; ++axis)
    {
        if (control.cancellation.IsCancelled()) return {};
        auto nextSize = size;
        nextSize[axis] += kOperatorLutCoefficientPadding;
        std::vector<LinearRgb> next(static_cast<std::size_t>(nextSize[0]) *
            nextSize[1] * nextSize[2]);
        const auto planes = size[axis == 2U ? 1U : 2U];
        // Each plane filters with its own line workspace.
        const auto filtered = ForEachItem(planes, control.threads, [&](std::size_t plane) {
            CoefficientWorkspace work(logicalEdge);
            std::vector<LinearRgb> line(logicalEdge);
            const CoefficientAxisFilter filter{samples, next, size, nextSize, axis, line, work};
            return filter.ApplyPlane(static_cast<std::uint32_t>(plane), control.cancellation);
        });
        if (!filtered) return {};
        samples = std::move(next);
        size = nextSize;
    }
    return samples;
}

template <class NodeFunction>
struct LatticeSampler
{
    std::vector<LinearRgb>& nodes;
    NodeFunction node;
    const std::vector<double>& coordinates;
    OperatorLutCancellation cancellation;
    double valueOffset{};
    std::size_t nodeIndex{};

    [[nodiscard]] bool SampleRow(double green, double blue) noexcept
    {
        for (const auto red : coordinates)
        {
            const auto mapped = node({red, green, blue});
            if (!IsFiniteRgb(mapped) || !FitsHalfChannels(mapped)) return false;
            nodes[nodeIndex++] = EncodeOperatorLutValue(mapped, valueOffset);
        }
        return true;
    }

    // The nodes of one blue slab, which no other slab's sampling touches.
    [[nodiscard]] bool SampleSlab(std::size_t slab) noexcept
    {
        nodeIndex = slab * coordinates.size() * coordinates.size();
        for (const auto green : coordinates)
        {
            if (cancellation.IsCancelled()) return false;
            if (!SampleRow(green, coordinates[slab])) return false;
        }
        return true;
    }

    [[nodiscard]] bool Sample() noexcept
    {
        for (std::size_t slab = 0; slab < coordinates.size(); ++slab)
            if (!SampleSlab(slab)) return false;
        return true;
    }
};

[[nodiscard]] std::vector<double> BuildCoordinates(const OperatorLutData& data)
{
    const auto denominator = static_cast<double>(data.edge - 1U);
    std::vector<double> coordinates(data.edge);
    for (std::uint32_t index = 0; index < data.edge; ++index)
        coordinates[index] = DecodeOperatorLutCoordinate(
            index / denominator, data.algorithm, data.displayPeakNits);
    return coordinates;
}

[[nodiscard]] bool IsValidOperator(ProductionToneMapperAlgorithm algorithm,
    const ToneMapperParameters& parameters) noexcept
{
    return IsLutAlgorithm(algorithm) && ValidateToneMapperParameters(algorithm, parameters);
}

[[nodiscard]] bool IsValidBuildRequest(ProductionToneMapperAlgorithm algorithm,
    double peak, const ToneMapperParameters& parameters) noexcept
{
    return IsValidOperator(algorithm, parameters) && IsValidPeak(peak);
}

[[nodiscard]] bool IsValidSdrOperator(ProductionToneMapperAlgorithm algorithm,
    const ToneMapperParameters& parameters) noexcept
{
    return IsLutAlgorithm(algorithm) && ValidateSdrToneMapperParameters(algorithm, parameters);
}

// Whether the table's response lifts black, as a Punchy look, OpenDRT's offset,
// spektrafilm's paper black and sigmoid's target black above zero do.
[[nodiscard]] bool LiftsBlack(const OperatorLutData& table) noexcept
{
    using enum ProductionToneMapperAlgorithm;
    constexpr std::array lifted{openDrt, spektrafilm};
    if (std::ranges::find(lifted, table.algorithm) != lifted.end()) return true;
    if (table.algorithm == sigmoid) return table.toneMapperParameters.sigmoid.targetBlack > 0.0;
    return table.algorithm == agX && AgxLookLiftsBlack(table.toneMapperParameters);
}

[[nodiscard]] bool EncodeCoefficients(const std::vector<LinearRgb>& nodes,
    OperatorLutData& result, OperatorLutCancellation cancellation)
{
    constexpr std::size_t channels{4};
    result.textureEdge = result.edge + kOperatorLutCoefficientPadding;
    result.rgba16.reserve(nodes.size() * channels);
    // Alpha is the shader's black endpoint switch: 0 for a lifted black.
    const auto alpha = FloatToHalf(LiftsBlack(result) ? 0.0F : 1.0F);
    for (const auto value : nodes)
    {
        if ((result.rgba16.size() % (result.textureEdge * channels)) == 0U &&
            cancellation.IsCancelled()) return false;
        if (!IsFiniteRgb(value) ||
            std::max({std::abs(value.red), std::abs(value.green),
                std::abs(value.blue)}) > kOperatorLutSceneMaximum)
            return false;
        result.rgba16.push_back(FloatToHalf(static_cast<float>(value.red)));
        result.rgba16.push_back(FloatToHalf(static_cast<float>(value.green)));
        result.rgba16.push_back(FloatToHalf(static_cast<float>(value.blue)));
        result.rgba16.push_back(alpha);
    }
    return true;
}

// The slabs of constant blue are independent, so threads share them.
[[nodiscard]] bool SampleLattice(const PreparedOperator& prepared,
    const std::vector<double>& coordinates, std::vector<LinearRgb>& nodes,
    const BakeRun& run) noexcept
{
    const auto evaluate = [&prepared](LinearRgb scene) noexcept { return prepared.Evaluate(scene); };
    return ForEachItem(coordinates.size(), run.control.threads, [&](std::size_t slab) {
        LatticeSampler<decltype(evaluate)> sampler{
            nodes, evaluate, coordinates, run.control.cancellation, run.valueOffset};
        return sampler.SampleSlab(slab);
    });
}

// The cached prints scaled to this table's display, which is what sampling the
// lattice computes for each node, with the sampler's checks.
[[nodiscard]] bool ScalePrints(const std::vector<LinearRgb>& prints,
    const SpektrafilmTransform& transform, std::vector<LinearRgb>& nodes,
    const BakeRun& run) noexcept
{
    constexpr std::size_t nodesPerItem{4096};
    const auto items = (prints.size() + nodesPerItem - 1U) / nodesPerItem;
    return ForEachItem(items, run.control.threads, [&](std::size_t item) {
        if (run.control.cancellation.IsCancelled()) return false;
        const auto last = std::min(prints.size(), (item + 1U) * nodesPerItem);
        for (auto index = item * nodesPerItem; index < last; ++index)
        {
            const auto mapped = ScaleSpektrafilmPrint(transform, prints[index]);
            if (!IsFiniteRgb(mapped) || !FitsHalfChannels(mapped)) return false;
            nodes[index] = EncodeOperatorLutValue(mapped, run.valueOffset);
        }
        return true;
    });
}

[[nodiscard]] bool BakeOperatorLut(OperatorLutData& result,
    OperatorLutBakeControl control, const OperatorLutPeakCache* cache)
{
    const auto nodeCount = static_cast<std::size_t>(result.edge) *
        result.edge * result.edge;
    std::vector<LinearRgb> nodes;
    nodes.resize(nodeCount);
    const PreparedOperator prepared(result);
    if (!prepared.IsValid()) return false;
    const auto coordinates = BuildCoordinates(result);
    const auto* prints = cache != nullptr ? cache->PrintsFor(result, coordinates) : nullptr;
    const BakeRun run{control, OperatorLutValueOffset(result.algorithm, result.target)};
    const bool sampled = prints != nullptr ?
        ScalePrints(*prints, *prepared.spektrafilm, nodes, run) :
        SampleLattice(prepared, coordinates, nodes, run);
    if (!sampled) return false;
    nodes = PrefilterCoefficients(std::move(nodes), result.edge, control);
    if (nodes.empty()) return false;
    if (!EncodeCoefficients(nodes, result, control.cancellation)) return false;
    return true;
}

}  // namespace

double OperatorLutInputOffset(ProductionToneMapperAlgorithm algorithm) noexcept
{
    switch (algorithm)
    {
    case ProductionToneMapperAlgorithm::aces2:
    case ProductionToneMapperAlgorithm::agX:
    case ProductionToneMapperAlgorithm::gt7:
    case ProductionToneMapperAlgorithm::openDrt:
    case ProductionToneMapperAlgorithm::spektrafilm:
    case ProductionToneMapperAlgorithm::sigmoid: return 1.0 / 65536.0;
    }
    return 0.0;
}

std::uint32_t OperatorLutEdge(
    ProductionToneMapperAlgorithm algorithm) noexcept
{
    if (!IsLutAlgorithm(algorithm)) return 0U;
    if (algorithm == ProductionToneMapperAlgorithm::openDrt) return kOpenDrtOperatorLutEdge;
    if (algorithm == ProductionToneMapperAlgorithm::spektrafilm) return kSpektrafilmOperatorLutEdge;
    if (algorithm == ProductionToneMapperAlgorithm::sigmoid) return kSigmoidOperatorLutEdge;
    return IsAces2Algorithm(algorithm) ? kAces2OperatorLutEdge :
        (algorithm == ProductionToneMapperAlgorithm::agX ?
            kAgxOperatorLutEdge : kGt7OperatorLutEdge);
}

std::uint32_t SdrOperatorLutEdge(
    ProductionToneMapperAlgorithm algorithm) noexcept
{
    if (!IsLutAlgorithm(algorithm)) return 0U;
    if (algorithm == ProductionToneMapperAlgorithm::openDrt) return kSdrOpenDrtOperatorLutEdge;
    if (algorithm == ProductionToneMapperAlgorithm::spektrafilm)
        return kSdrSpektrafilmOperatorLutEdge;
    if (algorithm == ProductionToneMapperAlgorithm::sigmoid) return kSdrSigmoidOperatorLutEdge;
    return IsAces2Algorithm(algorithm) ? kSdrAces2OperatorLutEdge :
        (algorithm == ProductionToneMapperAlgorithm::agX ?
            kSdrAgxOperatorLutEdge : kSdrGt7OperatorLutEdge);
}

namespace {

// A look's measured edge, or zero for a look outside the table.
template <std::size_t Count>
[[nodiscard]] std::uint32_t LookEdge(const std::array<std::array<std::uint32_t, 2>, Count>& edges,
    std::size_t look, bool sdr) noexcept
{
    return look < edges.size() ? edges[look][sdr ? 1U : 0U] : 0U;
}

}  // namespace

std::uint32_t QualifiedOperatorLutEdge(
    ProductionToneMapperAlgorithm algorithm, OperatorLutTarget target,
    AgxLook look, OpenDrtLook openDrtLook) noexcept
{
    const auto sdr = target == OperatorLutTarget::sdr;
    if (algorithm == ProductionToneMapperAlgorithm::agX)
        return LookEdge(kAgxLookOperatorLutEdges, static_cast<std::size_t>(look), sdr);
    if (algorithm == ProductionToneMapperAlgorithm::openDrt)
        return LookEdge(kOpenDrtLookOperatorLutEdges, static_cast<std::size_t>(openDrtLook), sdr);
    return sdr ? SdrOperatorLutEdge(algorithm) : OperatorLutEdge(algorithm);
}

std::uint32_t QualifiedOperatorLutEdge(ProductionToneMapperAlgorithm algorithm,
    OperatorLutTarget target, const ToneMapperParameters& parameters) noexcept
{
    if (algorithm == ProductionToneMapperAlgorithm::sigmoid)
        return LookEdge(kSigmoidColorProcessingOperatorLutEdges,
            static_cast<std::size_t>(parameters.sigmoid.colorProcessing), target == OperatorLutTarget::sdr);
    if (algorithm != ProductionToneMapperAlgorithm::spektrafilm)
        return QualifiedOperatorLutEdge(algorithm, target, parameters.agxLook, parameters.openDrtLook);
    const auto film = static_cast<std::size_t>(parameters.spektrafilm.film);
    if (film >= kSpektrafilmPairOperatorLutEdges.size()) return 0U;
    return LookEdge(kSpektrafilmPairOperatorLutEdges[film],
        static_cast<std::size_t>(parameters.spektrafilm.print), target == OperatorLutTarget::sdr);
}

bool OperatorLutData::IsValid() const noexcept
{
    constexpr std::size_t channels{4};
    const auto expected = static_cast<std::size_t>(textureEdge) * textureEdge * textureEdge *
        channels;
    return MatchesAlgorithm(*this) &&
        IsSupportedLatticeEdge(edge) &&
        textureEdge == edge + kOperatorLutCoefficientPadding &&
        MatchesTargetPeak(*this) &&
        MatchesShaper(*this) &&
        rgba16.size() == expected;
}

double OperatorLutInputShaperMinimum(
    ProductionToneMapperAlgorithm algorithm,
    double displayPeakNits) noexcept
{
    if (!IsLutAlgorithm(algorithm) || !IsValidShaperPeak(displayPeakNits))
        return 0.0;
    const double minimum = std::log2(OperatorLutInputOffset(algorithm));
    return std::atan((minimum - ShaperCenter(algorithm, displayPeakNits)) /
        ShaperWidth(algorithm, displayPeakNits));
}

double OperatorLutInputShaperMaximum(
    ProductionToneMapperAlgorithm algorithm,
    double displayPeakNits) noexcept
{
    if (!IsLutAlgorithm(algorithm) || !IsValidShaperPeak(displayPeakNits))
        return 0.0;
    const double maximum = kOperatorLutSceneMaximum;
    const double logarithm = std::log2(maximum + OperatorLutInputOffset(algorithm));
    return std::atan((logarithm - ShaperCenter(algorithm, displayPeakNits)) /
        ShaperWidth(algorithm, displayPeakNits));
}

double DecodeOperatorLutCoordinate(
    double coordinate,
    ProductionToneMapperAlgorithm algorithm,
    double displayPeakNits) noexcept
{
    if (!std::isfinite(coordinate)) return 0.0;
    coordinate = std::clamp(coordinate, 0.0, 1.0);
    const auto minimum =
        OperatorLutInputShaperMinimum(algorithm, displayPeakNits);
    const auto maximum =
        OperatorLutInputShaperMaximum(algorithm, displayPeakNits);
    if (!(maximum > minimum)) return 0.0;
    if (coordinate == 0.0) return 0.0;
    if (coordinate == 1.0) return kOperatorLutSceneMaximum;
    double low = -16.0;
    double high = std::log2(kOperatorLutSceneMaximum + OperatorLutInputOffset(algorithm));
    // Inversion runs only once per axis knot during a bake. The forward map
    // is smooth over the whole domain, avoiding a dark-cell splice.
    for (unsigned iteration = 0; iteration < 48; ++iteration)
    {
        const auto middle = (low + high) * 0.5;
        if (ShapeLogarithm(middle, algorithm, displayPeakNits, {minimum, maximum}) < coordinate)
            low = middle;
        else
            high = middle;
    }
    return std::max(0.0, std::exp2((low + high) * 0.5) - OperatorLutInputOffset(algorithm));
}

double EncodeOperatorLutCoordinate(
    double value,
    ProductionToneMapperAlgorithm algorithm,
    double displayPeakNits) noexcept
{
    // Every operator maps NaN and negatives to 0 and positive infinity, like
    // finite values above the FP16 input contract, to the last endpoint.
    if (std::isnan(value) || value <= 0.0) value = 0.0;
    value = std::min(value, kOperatorLutSceneMaximum);
    const auto minimum =
        OperatorLutInputShaperMinimum(algorithm, displayPeakNits);
    const auto maximum =
        OperatorLutInputShaperMaximum(algorithm, displayPeakNits);
    if (!(maximum > minimum)) return 0.0;
    const auto logarithm = std::log2(value + OperatorLutInputOffset(algorithm));
    return std::clamp(ShapeLogarithm(logarithm, algorithm, displayPeakNits,
        {minimum, maximum}), 0.0, 1.0);
}

std::array<float, 4> OperatorLutShaperParameters(
    ProductionToneMapperAlgorithm algorithm, double peak) noexcept
{
    const auto minimum = OperatorLutInputShaperMinimum(algorithm, peak);
    const auto maximum = OperatorLutInputShaperMaximum(algorithm, peak);
    if (!(maximum > minimum)) return {};
    const auto weight = LogarithmicWeight(algorithm, peak);
    const auto angleGain = (1.0 - weight) / (maximum - minimum);
    const auto logGain = weight / (std::log2(kOperatorLutSceneMaximum +
        OperatorLutInputOffset(algorithm)) + 16.0);
    return {static_cast<float>(angleGain),
        static_cast<float>(-minimum * angleGain + 16.0 * logGain),
        static_cast<float>(ShaperCenter(algorithm, peak)),
        static_cast<float>(logGain)};
}

namespace {

[[nodiscard]] OperatorLutData PrepareTable(const OperatorLutLatticeRequest& request) noexcept
{
    const auto [algorithm, target, displayPeakNits, parameters, edge] = request;
    OperatorLutData result;
    result.edge = edge != 0U ? edge : QualifiedOperatorLutEdge(algorithm, target, parameters);
    result.textureEdge = result.edge;
    result.inputShaperMinimum =
        OperatorLutInputShaperMinimum(algorithm, displayPeakNits);
    result.inputShaperMaximum =
        OperatorLutInputShaperMaximum(algorithm, displayPeakNits);
    result.inputOffset = OperatorLutInputOffset(algorithm);
    result.displayPeakNits = displayPeakNits;
    result.algorithm = algorithm;
    result.target = target;
    result.toneMapperParameters = ActiveToneMapperParameters(algorithm, parameters);
    return result;
}

[[nodiscard]] OperatorLutData BakeTable(OperatorLutData result,
    OperatorLutBakeControl control, const OperatorLutPeakCache* cache) noexcept
{
    try
    {
        if (!BakeOperatorLut(result, control, cache)) return {};
    }
    catch (...)
    {
        return {};
    }
    return result.IsValid() ? std::move(result) : OperatorLutData{};
}

constexpr double kSdrGamutScaleKnee{0.05};

[[nodiscard]] double SmoothMinimum(double first, double second, double knee) noexcept
{
    const auto blend = std::clamp(1.0 - std::abs(first - second) / knee, 0.0, 1.0);
    return std::min(first, second) - 0.25 * knee * blend * blend;
}

[[nodiscard]] LinearRgb ClampToWhite(LinearRgb value) noexcept
{
    return {std::clamp(value.red, 0.0, 1.0), std::clamp(value.green, 0.0, 1.0),
        std::clamp(value.blue, 0.0, 1.0)};
}

[[nodiscard]] double Bt709Luminance(LinearRgb value) noexcept
{
    return 0.2126 * value.red + 0.7152 * value.green + 0.0722 * value.blue;
}

// BT.709 luminance floored at black, each channel's chroma about the unfloored
// luminance, and the knee'd chroma scale that lifts negative channels to zero.
struct LuminanceChroma
{
    double center;
    std::array<double, 3> chroma;
    double lowerScale;
};

[[nodiscard]] LuminanceChroma SplitAboutLuminance(LinearRgb value) noexcept
{
    const auto luminance = Bt709Luminance(value);
    const auto center = std::max(luminance, 0.0);
    const std::array chroma{value.red - luminance, value.green - luminance,
        value.blue - luminance};
    const auto minimumChroma = std::min({chroma[0], chroma[1], chroma[2]});
    return {center, chroma, minimumChroma < 0.0 ? std::clamp(SmoothMinimum(
        1.0, center / -minimumChroma, kSdrGamutScaleKnee), 0.0, 1.0) : 1.0};
}

// The knee'd chroma scale about the luminance center that brings the brightest
// channel to white.
[[nodiscard]] double WhiteChromaScale(double center, const std::array<double, 3>& chroma) noexcept
{
    const auto maximumChroma = std::max({chroma[0], chroma[1], chroma[2]});
    return maximumChroma > 0.0 ? std::clamp(SmoothMinimum(
        1.0, (1.0 - center) / maximumChroma, kSdrGamutScaleKnee), 0.0, 1.0) : 1.0;
}

// GT7's BT.709 fit after its BT.2020 clip: chroma also contracts toward
// luminance, with the same knee, until the brightest channel fits, so the color
// keeps its BT.709 luminance and chroma direction instead of losing a channel.
[[nodiscard]] LinearRgb FitSdrLuminance(LinearRgb value) noexcept
{
    const auto [center, chroma, lowerScale] = SplitAboutLuminance(value);
    if (center >= 1.0) return {1.0, 1.0, 1.0};
    const auto scale = std::min(lowerScale, WhiteChromaScale(center, chroma));
    return ClampToWhite({center + scale * chroma[0], center + scale * chroma[1],
        center + scale * chroma[2]});
}

// AgX's project-authored BT.709 gamut. Contracting chroma toward luminance to
// lift a negative channel would cost a dark saturated blue much of its chroma,
// so each channel instead soft-clips at zero, with a knee 5% of luminance wide,
// and the result scales back to that luminance. Chroma then contracts toward it
// until the brightest channel fits, as in GT7's fit.
[[nodiscard]] LinearRgb ContainSdrDisplayGamut(LinearRgb value) noexcept
{
    const auto luminance = Bt709Luminance(value);
    const auto knee = kSdrGamutScaleKnee * luminance;
    if (!(knee > 0.0)) return {};
    if (luminance >= 1.0) return {1.0, 1.0, 1.0};
    // Smooth maximum with zero.
    const auto lift = [knee](double channel) noexcept {
        return -SmoothMinimum(-channel, 0.0, knee);
    };
    const LinearRgb lifted{lift(value.red), lift(value.green), lift(value.blue)};
    const auto restore = luminance / Bt709Luminance(lifted);
    const std::array chroma{restore * lifted.red - luminance,
        restore * lifted.green - luminance, restore * lifted.blue - luminance};
    const auto scale = WhiteChromaScale(luminance, chroma);
    return ClampToWhite({luminance + scale * chroma[0], luminance + scale * chroma[1],
        luminance + scale * chroma[2]});
}

[[nodiscard]] OperatorLutData BuildAtEdge(const OperatorLutLatticeRequest& request,
    const OperatorLutPeakCache* cache, OperatorLutBakeControl control) noexcept
{
    auto table = request;
    // SDR tables use the operator's fixed white instead of an HDR display peak.
    const auto sdr = table.target == OperatorLutTarget::sdr;
    if (sdr) table.displayPeakNits = SdrOperatorWhiteNits(table.algorithm);
    const auto validOperator = sdr ?
        IsValidSdrOperator(table.algorithm, table.parameters) :
        IsValidBuildRequest(table.algorithm, table.displayPeakNits, table.parameters);
    // Edge 0 asks for the measured edge.
    if (table.edge != 0U && !IsSupportedLatticeEdge(table.edge)) return {};
    if (control.cancellation.IsCancelled() || !validOperator) return {};
    return BakeTable(PrepareTable(table), control, cache);
}

// A valid HDR spektrafilm request at a supported edge, whose prints a peak cache
// can hold.
[[nodiscard]] bool CachesPrints(const OperatorLutLatticeRequest& request) noexcept
{
    if (request.algorithm != ProductionToneMapperAlgorithm::spektrafilm) return false;
    if (request.target != OperatorLutTarget::hdr10) return false;
    if (request.edge != 0U && !IsSupportedLatticeEdge(request.edge)) return false;
    return IsValidBuildRequest(request.algorithm, request.displayPeakNits, request.parameters);
}

}  // namespace

bool OperatorLutPeakCache::Prepare(const OperatorLutLatticeRequest& request,
    OperatorLutBakeControl control) noexcept
{
    coordinates_.clear();
    prints_.clear();
    if (control.cancellation.IsCancelled() || !CachesPrints(request)) return false;
    try
    {
        const auto table = PrepareTable(request);
        const PreparedOperator prepared(table);
        if (!prepared.IsValid()) return false;
        auto coordinates = BuildCoordinates(table);
        std::vector<LinearRgb> prints(static_cast<std::size_t>(table.edge) * table.edge * table.edge);
        // Any peak's transform holds the same film model; only the scaling differs.
        const auto print = [&prepared](LinearRgb scene) noexcept {
            return EvaluateSpektrafilmPrint(*prepared.spektrafilm, scene);
        };
        if (!ForEachItem(coordinates.size(), control.threads, [&](std::size_t slab) {
                LatticeSampler<decltype(print)> sampler{prints, print, coordinates, control.cancellation};
                return sampler.SampleSlab(slab);
            })) return false;
        edge_ = table.edge;
        parameters_ = table.toneMapperParameters;
        coordinates_ = std::move(coordinates);
        prints_ = std::move(prints);
        return true;
    }
    catch (...)
    {
        coordinates_.clear();
        prints_.clear();
        return false;
    }
}

const std::vector<LinearRgb>* OperatorLutPeakCache::PrintsFor(
    const OperatorLutData& table, const std::vector<double>& coordinates) const noexcept
{
    const bool serves = !prints_.empty() &&
        table.algorithm == ProductionToneMapperAlgorithm::spektrafilm &&
        table.target == OperatorLutTarget::hdr10 && table.edge == edge_ &&
        table.toneMapperParameters == parameters_ && coordinates == coordinates_;
    return serves ? &prints_ : nullptr;
}

OperatorLutData BuildOperatorLutAtEdge(
    const OperatorLutLatticeRequest& request,
    OperatorLutBakeControl control) noexcept
{
    return BuildAtEdge(request, nullptr, control);
}

OperatorLutData BuildOperatorLutAtEdge(const OperatorLutLatticeRequest& request,
    const OperatorLutPeakCache& cache, OperatorLutBakeControl control) noexcept
{
    return BuildAtEdge(request, &cache, control);
}

OperatorLutData BuildOperatorLut(
    ProductionToneMapperAlgorithm algorithm,
    double displayPeakNits,
    const ToneMapperParameters& parameters,
    OperatorLutBakeControl control) noexcept
{
    return BuildAtEdge({.algorithm = algorithm, .target = OperatorLutTarget::hdr10,
        .displayPeakNits = displayPeakNits, .parameters = parameters}, nullptr, control);
}

OperatorLutData BuildSdrOperatorLut(
    ProductionToneMapperAlgorithm algorithm,
    const ToneMapperParameters& parameters,
    OperatorLutBakeControl control) noexcept
{
    return BuildAtEdge({.algorithm = algorithm, .target = OperatorLutTarget::sdr,
        .parameters = parameters}, nullptr, control);
}

std::uint32_t OperatorLutBakeThreadCount() noexcept
{
    return std::clamp(std::thread::hardware_concurrency() / 4U, 1U, 4U);
}

double OperatorLutValueOffset(
    ProductionToneMapperAlgorithm algorithm, OperatorLutTarget target) noexcept
{
    constexpr double offsetNits{0.01};
    if (algorithm != ProductionToneMapperAlgorithm::openDrt &&
        algorithm != ProductionToneMapperAlgorithm::spektrafilm) return 0.0;
    return target == OperatorLutTarget::sdr ? offsetNits / SdrOperatorWhiteNits(algorithm) : offsetNits;
}

LinearRgb EncodeOperatorLutValue(LinearRgb value, double offset) noexcept
{
    if (offset == 0.0) return value;
    const auto encode = [offset](double channel) noexcept { return std::log2(std::max(channel, 0.0) + offset); };
    return {encode(value.red), encode(value.green), encode(value.blue)};
}

LinearRgb DecodeOperatorLutValue(LinearRgb stored, double offset) noexcept
{
    if (offset == 0.0) return stored;
    const auto decode = [offset](double channel) noexcept { return std::exp2(channel) - offset; };
    return {decode(stored.red), decode(stored.green), decode(stored.blue)};
}

double SdrOperatorWhiteNits(ProductionToneMapperAlgorithm algorithm) noexcept
{
    switch (algorithm)
    {
    case ProductionToneMapperAlgorithm::aces2: return kAces2SdrPeakNits;
    case ProductionToneMapperAlgorithm::agX: return kAgxSdrPeakNits;
    case ProductionToneMapperAlgorithm::gt7: return kGt7SdrPaperWhiteNits;
    case ProductionToneMapperAlgorithm::openDrt: return kOpenDrtSdrPeakNits;
    case ProductionToneMapperAlgorithm::spektrafilm: return kSpektrafilmSdrPeakNits;
    case ProductionToneMapperAlgorithm::sigmoid: return kSigmoidSdrPeakNits;
    default: return 0.0;
    }
}

LinearRgb ContainSdrOperatorOutput(
    ProductionToneMapperAlgorithm algorithm, LinearRgb relativeBt709) noexcept
{
    if (!IsFiniteRgb(relativeBt709)) return {};
    switch (algorithm)
    {
    case ProductionToneMapperAlgorithm::agX: return ContainSdrDisplayGamut(relativeBt709);
    // GT7 keeps its official per-channel clip at white in its BT.2020 working
    // space, then fits BT.709 by luminance.
    case ProductionToneMapperAlgorithm::gt7:
        return FitSdrLuminance(ConvertBt2020ToBt709(
            ClampToWhite(ConvertBt709ToBt2020(relativeBt709))));
    default: return ClampToWhite(relativeBt709);
    }
}

}  // namespace fo4hdr
