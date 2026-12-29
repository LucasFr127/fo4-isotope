// SPDX-License-Identifier: LicenseRef-FO4Isotope-GPL-3.0-or-later-with-CommonLibF4-Exceptions

#include "LocalToneMappingTests.hpp"
#include "ShaderTestSuite.hpp"
#include "reference/LocalToneMappingBrackets.hpp"
#include "reference/LocalToneMappingReference.hpp"
#include "reference/LocalToneMappingSourceOracle.hpp"
#include "resources/LocalToneMappingResources.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <iostream>
#include <limits>
#include <tuple>
#include <utility>
#include <vector>

namespace fo4hdr::tests::gpu {
namespace {

// The proxy's inverse recovers the scene value below the curve's white, near 7.24.
void CheckInverseProxy()
{
    Worst roundTrip{"inverse round trip (stops)", 1.0e-9};
    for (int step = -400; step <= 56; ++step)
    {
        const double scene = std::exp2(step / 20.0);
        roundTrip.Add(std::log2(LocalToneMappingInverseProxy(LocalToneMappingProxy(scene)) / scene), 0.0);
    }
    FO4HDR_WARP_CHECK(roundTrip.Within());
    const double white = LocalToneMappingInverseProxy(1.0);
    FO4HDR_WARP_CHECK(LocalToneMappingInverseProxy(0.0) == 0.0 && white > 7.2 && white < 7.3);
    FO4HDR_WARP_CHECK(LocalToneMappingInverseProxy(2.0) == white && LocalToneMappingInverseProxy(-1.0) == 0.0);
}

// A 4x4 block drops tagged and non-finite pixels and counts negative ones as black; a block
// of tagged pixels alone reads at their own luminance, unexposed.
void CheckBase()
{
    constexpr double kTag = 4.0 / 255.0;
    std::vector<LocalToneMappingInputPixel> scene(8 * 4, {0.5, 0.5, 0.5, kTag});
    for (int y = 0; y < 4; ++y)
        for (int x = 0; x < 4; ++x) scene[static_cast<std::size_t>(y * 8 + x)].tag = 1.0;
    scene[0] = {100.0, 100.0, 100.0, kTag};
    scene[1] = {std::numeric_limits<double>::quiet_NaN(), 0.5, 0.5, 1.0};
    scene[2] = {std::numeric_limits<double>::infinity(), 0.5, 0.5, 1.0};
    scene[3] = {-1.0, -1.0, -1.0, 1.0};
    const auto base = LocalToneMappingBase({scene, {8, 4}}, 2.0);
    FO4HDR_WARP_CHECK(base.width == 2 && base.height == 1);
    FO4HDR_WARP_CHECK(std::abs(base.At({0, 0}) - 12.0 / 13.0) < 1.0e-12 && std::abs(base.At({1, 0}) - 0.5) < 1.0e-12);
}

// A flat field fuses to its coarsest blend everywhere: one gain, in the dark the blend's own less
// the one the shadow exposure alone gives mid grey, and no slope in the fit. Mid grey itself
// keeps its tone.
void CheckFlatField()
{
    constexpr double kDark = 0.05;
    const auto constants = CpuConstants{};
    const CpuSettings settings;
    const auto blendOf = [&](double level, const CpuSettings& open) {
        const auto exposures = LocalToneMappingExposures(LocalToneMappingPlane({1, 1}, level), open, constants);
        const auto weights = LocalToneMappingWeights(exposures, constants);
        return RemixBlend({exposures[0].At({0, 0}), exposures[1].At({0, 0}), exposures[2].At({0, 0})},
            {weights[0].At({0, 0}), weights[1].At({0, 0}), weights[2].At({0, 0})});
    };
    const auto stopsOf = [&](double level, const CpuSettings& open) {
        return std::log2(LocalToneMappingInverseProxy(blendOf(level, open)) / constants.proxyExposure / level);
    };
    const auto frame = EvaluateLocalToneMapping(LocalToneMappingPlane({64, 48}, kDark), settings, constants);
    const double blend = blendOf(kDark, settings);
    const double gain = stopsOf(kDark, settings) - stopsOf(0.18, {settings.shadowExposureEv, 0.0});
    Worst fused{"flat fused value", 1.0e-9};
    Worst logGain{"flat log gain", 1.0e-9};
    Worst slope{"flat slope", 1.0e-9};
    for (std::size_t index = 0; index < frame.fused.values.size(); ++index)
    {
        fused.Add(frame.fused.values[index], blend);
        logGain.Add(frame.logGain.values[index], gain);
        logGain.Add(frame.coefficients.b.values[index], gain);
        slope.Add(frame.coefficients.a.values[index], 0.0);
    }
    FO4HDR_WARP_CHECK(fused.Within() && logGain.Within() && slope.Within());
    FO4HDR_WARP_CHECK(gain > 0.3);
    const auto grey = EvaluateLocalToneMapping(LocalToneMappingPlane({64, 48}, 0.18), settings, constants);
    FO4HDR_WARP_CHECK(LargestMove(grey.logGain) < 1.0e-9);
}

// With both exposures at 0 the fusion blends three equal exposures and changes nothing, past
// the proxy's white as well, and a zero fit leaves a pixel exactly as it was.
void CheckZeroExposures(const LocalToneMappingPlane& base)
{
    const auto frame = EvaluateLocalToneMapping(base, {0.0, 0.0}, CpuConstants{});
    Worst slope{"slope with both exposures at 0", 1.0e-9};
    Worst offset{"offset with both exposures at 0 (EV)", 1.0e-9};
    for (std::size_t index = 0; index < frame.coefficients.a.values.size(); ++index)
    {
        slope.Add(frame.coefficients.a.values[index], 0.0);
        offset.Add(frame.coefficients.b.values[index], 0.0);
    }
    FO4HDR_WARP_CHECK(slope.Within() && offset.Within());
    FO4HDR_WARP_CHECK(LocalToneMappingPixelGain(0.18, {0.0, 0.0}, CpuConstants{}) == 1.0);
}

// An isolated step: the dark side is lifted, the bright side pulled down, and the gain
// falls from one to the other without rising anywhere.
void CheckStep()
{
    LocalToneMappingPlane base({64, 48}, 0.01);
    for (int y = 0; y < base.height; ++y)
        for (int x = base.width / 2; x < base.width; ++x) base[{x, y}] = 4.0;
    const auto frame = EvaluateLocalToneMapping(base, CpuSettings{}, CpuConstants{});
    const int row = base.height / 2;
    FO4HDR_WARP_CHECK(frame.logGain.At({0, row}) > 0.25 && frame.logGain.At({base.width - 1, row}) < -0.25);
    Worst rise{"rise across a step (EV)", 1.0e-6};
    for (int x = 1; x < base.width; ++x)
        rise.Add(std::max(frame.logGain.At({x, row}) - frame.logGain.At({x - 1, row}), 0.0), 0.0);
    FO4HDR_WARP_CHECK(rise.Within());
    CheckZeroExposures(base);
    for (int y = 0; y < base.height; ++y) base[{base.width - 1, y}] = 1000.0;
    CheckZeroExposures(base);
}

// Near black the gain fades toward 1, as RTX Remix fades it. On bright pixels a lift fades
// out and a pull-down stays whole. On dark ones a pull-down takes half a stop for each stop over
// the darkest it reaches, so even the furthest leaves lighter pixels lighter.
void CheckFades()
{
    const CpuConstants constants;
    FO4HDR_WARP_CHECK(LocalToneMappingPixelGain(0.18, {0.0, 1.0}, constants) == 2.0);
    FO4HDR_WARP_CHECK(std::abs(LocalToneMappingPixelGain(0.0, {0.0, 1.0}, constants) - 1.0) < 0.01);
    const double faded = LocalToneMappingPixelGain(1.0e-4, {0.0, 1.0}, constants);
    FO4HDR_WARP_CHECK(faded > 1.0 && faded < 2.0);
    const double halfLift = LocalToneMappingPixelGain(0.4, {0.0, 1.0}, constants);
    FO4HDR_WARP_CHECK(halfLift > 1.2 && halfLift < 1.6);
    FO4HDR_WARP_CHECK(LocalToneMappingPixelGain(8.0, {0.0, 1.0}, constants) == 1.0);
    FO4HDR_WARP_CHECK(LocalToneMappingPixelGain(8.0, {0.0, -1.0}, constants) == 0.5);
    FO4HDR_WARP_CHECK(LocalToneMappingPixelGain(0.045, {0.0, -4.0}, constants) == 1.0);
    FO4HDR_WARP_CHECK(std::abs(LocalToneMappingPixelGain(0.09, {0.0, -4.0}, constants) - std::exp2(-0.5)) < 1.0e-12);
    // Also where the area's contrast is raised or lowered with it.
    for (const auto& area : {LocalToneMappingCoefficient{0.0, -4.0}, {0.5, -3.0}, {-0.5, -2.0}})
    {
        double darker{};
        for (double light = 0.03; light < 64.0; light *= 1.01)
        {
            const double shown = light * LocalToneMappingPixelGain(light, area, constants);
            FO4HDR_WARP_CHECK(shown > darker);
            darker = shown;
        }
    }
}

// The renderer and the model blend at the same depth: one whole level without the boost at
// 0%, two at 50%, three at 100% with all of it, a fraction of a level between, and the most
// the renderer's images hold at 100%. RTX Remix's Laplacian with and without boostLocalContrast
// is the model's at an exponent of 1 and 0.
void CheckDepth()
{
    Worst share{"Regional Contrast share", 1.0e-6};
    Worst boost{"Regional Contrast boost", 1.0e-6};
    for (const double percent : {-5.0, 0.0, 1.0e-3, 10.0, 25.0, 50.0, 50.5, 75.0, 99.0, 100.0, 140.0})
    {
        const auto renderer = fo4hdr::LocalToneMappingDepth(percent);
        const auto model = LocalToneMappingBlendDepth(percent);
        FO4HDR_WARP_CHECK(static_cast<int>(renderer.levels) == model.levels);
        share.Add(renderer.share, model.share);
        boost.Add(renderer.boost, model.boost);
    }
    FO4HDR_WARP_CHECK(share.Within());
    FO4HDR_WARP_CHECK(boost.Within());
    const auto depth = [](double percent) {
        const auto model = LocalToneMappingBlendDepth(percent);
        return std::tuple{model.levels, model.share, model.boost};
    };
    const int deepest = static_cast<int>(fo4hdr::kLocalToneMappingMaximumLevels);
    FO4HDR_WARP_CHECK((depth(0.0) == std::tuple{1, 1.0, 0.0}));
    FO4HDR_WARP_CHECK((depth(25.0) == std::tuple{2, 0.5, 0.25}));
    FO4HDR_WARP_CHECK((depth(100.0) == std::tuple{deepest, 1.0, 1.0}));
    const LocalToneMappingLaplacianTexelInputs texel{0.4, {0.2, 0.55, 0.9}, {0.3, 0.5, 0.7}, {0.1, 0.6, 0.3}};
    FO4HDR_WARP_CHECK(std::abs(LocalToneMappingLaplacianTexel(texel, 0.0) -
        RemixLaplacianBlend(texel.accumulated, texel.lumas, texel.coarser, texel.weights)) < 1.0e-15);
    FO4HDR_WARP_CHECK(std::abs(LocalToneMappingLaplacianTexel(texel, 1.0) -
        RemixBoostedLaplacianBlend(texel.accumulated, texel.lumas, texel.coarser, texel.weights)) < 1.0e-15);
}

// A square of `texels` base texels at `luminance` in an even field at 2560x1440, and the gain it
// gets at its centre at a Regional Contrast and a shadow reach, with the field's own gain.
struct SquareInField
{
    double field;
    double luminance;
    int texels;
    double regionalContrastPercent{};
    double shadowReachEv{CpuSettings{}.shadowExposureEv};
};

struct SquareGain
{
    double square;
    double field;
};

[[nodiscard]] SquareGain GainOfSquare(const SquareInField& scene)
{
    const auto [field, luminance, texels, contrast, shadowReach] = scene;
    LocalToneMappingPlane base({640, 360}, field);
    const int left = (base.width - texels) / 2;
    const int top = (base.height - texels) / 2;
    for (int y = top; y < top + texels; ++y)
        for (int x = left; x < left + texels; ++x) base[{x, y}] = luminance;
    const CpuConstants constants;
    CpuSettings settings;
    settings.regionalContrastPercent = contrast;
    settings.shadowExposureEv = shadowReach;
    const auto frame = EvaluateLocalToneMapping(base, settings, constants);
    const auto stops = [&](LocalToneMappingTexel texel, double pixel) {
        const LocalToneMappingCoefficient fit{frame.coefficients.a.At(texel), frame.coefficients.b.At(texel)};
        return std::log2(LocalToneMappingPixelGain(pixel, fit, constants));
    };
    return {stops({left + texels / 2, top + texels / 2}, luminance), stops({8, 8}, field)};
}

// A highlight in a dark room is pulled down, or left within an eighth of a stop when small,
// while the room is lifted. At full Regional Contrast none rises past an eighth of a stop or
// is pulled further, and one of 16 texels, two of the coarsest level's there, keeps a quarter
// of a stop more of its contrast.
void CheckDarkRoomHighlight(const SquareInField& highlight)
{
    const auto gain = GainOfSquare(highlight);
    auto deeper = highlight;
    deeper.regionalContrastPercent = 100.0;
    const auto deep = GainOfSquare(deeper);
    const double luminance = highlight.luminance;
    const int texels = highlight.texels;
    const double limit = texels >= 4 && luminance < 4.0 ? -0.1 : 0.15;
    if (gain.square > limit || deep.square > 0.15)
        std::cerr << "Local Tone Mapping highlight " << luminance << " over " << texels << " texels: "
                  << gain.square << " EV, " << deep.square << " EV at full Regional Contrast\n";
    FO4HDR_WARP_CHECK(gain.square <= limit && gain.field > 0.5);
    FO4HDR_WARP_CHECK(deep.square <= 0.15 && deep.field > 0.5);
    FO4HDR_WARP_CHECK(deep.square >= gain.square - 1.0e-9);
    if (texels == 16) FO4HDR_WARP_CHECK(deep.square > gain.square + 0.25);
}

void CheckHighlightInDarkRoom()
{
    for (const double luminance : {2.0, 8.0})
        for (const int texels : {1, 2, 4, 16, 64}) CheckDarkRoomHighlight({0.05, luminance, texels});
}

// A dark thing before a bright field, too small to open the shadow exposure, gets no darker while the
// field is pulled down. The fusion alone takes up to 0.65 stops from it.
void CheckDarkBeforeBright()
{
    for (const double field : {2.0, 8.0})
        for (const int texels : {1, 2, 4, 16, 64})
            for (const double contrast : {0.0, 100.0})
            {
                const auto gain = GainOfSquare({field, 0.02, texels, contrast, 0.0});
                if (gain.square < 0.0)
                    std::cerr << "Local Tone Mapping dark square of " << texels << " texels before " << field
                              << ": " << gain.square << " EV at " << contrast << "% Regional Contrast\n";
                FO4HDR_WARP_CHECK(gain.square >= 0.0 && gain.field < -0.25);
            }
}

// A rectangle of texels, right and bottom exclusive.
struct TexelRect
{
    int left, top, right, bottom;
};

void Fill(LocalToneMappingPlane& plane, TexelRect rect, double value)
{
    for (int y = rect.top; y < rect.bottom; ++y)
        for (int x = rect.left; x < rect.right; ++x) plane[{x, y}] = value;
}

// The reach: the darkest 2% of the regions, interpolated in its bin, past Shadow Threshold
// under mid grey, and per tile the brightest region near it past Highlight Threshold over mid
// grey, each threshold on its own side.
void CheckBracketReach()
{
    const LocalToneMappingBracketConstants constants;
    LocalToneMappingPlane base({64, 48}, 0.18);
    // Three of the 24 region rows sit 3.1 stops under mid grey; one region 2.6 stops over.
    Fill(base, {0, 0, base.width, 6}, 0.18 * std::exp2(-3.1));
    Fill(base, {40, 20, 42, 22}, 0.18 * std::exp2(2.6));
    const auto regions = LocalToneMappingRecordRegions(base, constants);
    const double darkBin = std::floor((-3.1 - constants.binLow) / constants.binWidth);
    const double dark = constants.binLow + (darkBin + 0.02 * 768.0 / 96.0) * constants.binWidth;
    const CpuSettings widest{constants.maxShadowEv, constants.maxHighlightEv};
    const auto brackets = LocalToneMappingMeasure(regions, widest, constants);
    FO4HDR_WARP_CHECK(std::abs(brackets.shadowEv - (-widest.shadowThresholdEv - dark)) < 1.0e-9);
    // The bright region's tile reaches its 1.35 EV, and the tile beside it a twelfth of the cap less.
    const double bright = 2.6 - widest.highlightThresholdEv;
    FO4HDR_WARP_CHECK(std::abs(brackets.highlightEv.At({2, 1}) - bright) < 1.0e-9);
    FO4HDR_WARP_CHECK(std::abs(brackets.highlightEv.At({3, 1}) - (bright - constants.maxHighlightEv / 12.0)) < 1.0e-9);
    auto swapped = widest;
    std::swap(swapped.shadowThresholdEv, swapped.highlightThresholdEv);
    const auto moved = LocalToneMappingMeasure(regions, swapped, constants);
    FO4HDR_WARP_CHECK(std::abs(moved.shadowEv - (brackets.shadowEv - 0.25)) < 1.0e-9);
    FO4HDR_WARP_CHECK(std::abs(moved.highlightEv.At({2, 1}) - (bright + 0.25)) < 1.0e-9);

    // A black frame opens the shadow reach fully, as far as its setting, and leaves the
    // highlight one closed.
    const auto blackRegions = LocalToneMappingRecordRegions(LocalToneMappingPlane({8, 8}), constants);
    const auto black = LocalToneMappingMeasure(blackRegions, widest, constants);
    FO4HDR_WARP_CHECK(black.shadowEv == constants.maxShadowEv && LargestMove(black.highlightEv) == 0.0);
    FO4HDR_WARP_CHECK(LocalToneMappingMeasure(blackRegions, CpuSettings{}, constants).shadowEv ==
        CpuSettings{}.shadowExposureEv);

    // Dark regions over two bins: 8 at 3.6 stops under mid grey, 56 at 2.9, so the 2% point
    // lies in the second bin past the first one's 8. A region 8 stops over meets the 4 EV limit.
    // The stops sit well inside their bins, so float and double agree on them.
    LocalToneMappingPlane spread({64, 48}, 0.18);
    Fill(spread, {0, 0, 16, 2}, 0.18 * std::exp2(-3.6));
    Fill(spread, {16, 0, spread.width, 4}, 0.18 * std::exp2(-2.9));
    Fill(spread, {0, 2, 16, 4}, 0.18 * std::exp2(-2.9));
    Fill(spread, {40, 20, 42, 22}, 0.18 * std::exp2(8.0));
    const auto split = LocalToneMappingMeasure(LocalToneMappingRecordRegions(spread, constants), widest, constants);
    const double secondBin = std::floor((-2.9 - constants.binLow) / constants.binWidth);
    const double past = constants.binLow + (secondBin + (0.02 * 768.0 - 8.0) / 56.0) * constants.binWidth;
    FO4HDR_WARP_CHECK(std::abs(split.shadowEv - (-widest.shadowThresholdEv - past)) < 1.0e-9);
    FO4HDR_WARP_CHECK(split.highlightEv.At({2, 1}) == constants.maxHighlightEv);
}

// The log gain of a frame at the reach its own regions measure.
[[nodiscard]] LocalToneMappingPlane GainAtOwnReach(const LocalToneMappingPlane& base)
{
    return AtReach(base, CpuSettings{}, MeasuredReach(base)).logGain;
}

[[nodiscard]] LocalToneMappingPlane TwoTones(double dark, double bright)
{
    LocalToneMappingPlane base({640, 360}, dark);
    Fill(base, {base.width / 2, 0, base.width, base.height}, bright);
    return base;
}

// A frame whose range fits keeps it: no texel of a two-stop frame round mid grey moves 0.1
// of a stop, where fixed brackets moved it about a third of a stop. A six-stop
// frame keeps the full effect. A frame inside the band, a gentle gradient, fuses three
// equal exposures.
void CheckLowRangeFrames()
{
    const double narrow = LargestMove(GainAtOwnReach(TwoTones(0.0875, 0.37)));
    if (narrow > 0.1) std::cerr << "Local Tone Mapping two-stop frame moved " << narrow << " EV\n";
    FO4HDR_WARP_CHECK(narrow <= 0.1);
    const auto wide = GainAtOwnReach(TwoTones(0.03, 2.0));
    FO4HDR_WARP_CHECK(wide.At({8, 180}) > 0.5 && wide.At({wide.width - 9, 180}) < -0.5);
    LocalToneMappingPlane band({64, 48});
    for (int y = 0; y < band.height; ++y)
        for (int x = 0; x < band.width; ++x) band[{x, y}] = 0.15 + 0.07 * x / (band.width - 1.0);
    const auto closed = MeasuredReach(band);
    FO4HDR_WARP_CHECK(closed.shadowEv == 0.0 && LargestMove(closed.highlightEv) == 0.0);
    FO4HDR_WARP_CHECK(LargestMove(GainAtOwnReach(band)) < 1.0e-3);
}

// The least and the most stops a frame of a mid-grey wall and one more area gets at its own
// reach, and those of the wall alone, `clear` texels or more from both sides of that area.
struct WallGain
{
    std::pair<double, double> frame, wall;
    LocalToneMappingBrackets reach;
};

[[nodiscard]] WallGain GainOfWall(const LocalToneMappingPlane& base, TexelRect area, double regionalContrastPercent)
{
    constexpr double kGrey = 0.18;
    constexpr int kClear = 24;
    CpuSettings settings;
    settings.regionalContrastPercent = regionalContrastPercent;
    WallGain result{{0.0, 0.0}, {0.0, 0.0}, MeasuredReach(base, settings)};
    const auto gain = AtReach(base, settings, result.reach).logGain;
    const auto add = [](std::pair<double, double>& range, double stops) {
        range = {std::min(range.first, stops), std::max(range.second, stops)};
    };
    for (int y = 0; y < base.height; ++y)
        for (int x = 0; x < base.width; ++x)
        {
            const double stops = gain.At({x, y});
            add(result.frame, stops);
            const bool apart = x < area.left - kClear || x >= area.right + kClear;
            if (apart && base.At({x, y}) == kGrey) add(result.wall, stops);
        }
    return result;
}

// Mid grey keeps its tone whichever exposure is open, and an area moves only the way an open
// exposure moves it. A dark doorway over 4% of the frame opens the shadow exposure alone, which
// lifted a wall across the frame a third of a stop; a lamp opens the highlight exposure alone,
// which darkened the wall round it a quarter.
void CheckMidGreyHolds()
{
    for (const double contrast : {0.0, 100.0})
    {
        LocalToneMappingPlane base({640, 360}, 0.18);
        constexpr TexelRect doorway{0, 100, 96, 196};
        Fill(base, doorway, 0.18 * std::exp2(-5.0));
        // Brighter than mid grey, but not by the threshold.
        Fill(base, {400, 100, 460, 160}, 0.18 * std::exp2(1.2));
        const auto lifted = GainOfWall(base, doorway, contrast);
        FO4HDR_WARP_CHECK(lifted.reach.shadowEv > 1.0 && LargestMove(lifted.reach.highlightEv) == 0.0);
        FO4HDR_WARP_CHECK(lifted.wall.first >= 0.0 && lifted.wall.second < 0.01);
        FO4HDR_WARP_CHECK(lifted.frame.first >= 0.0 && lifted.frame.second > 0.5);

        LocalToneMappingPlane lit({640, 360}, 0.18);
        constexpr TexelRect lamp{310, 170, 330, 190};
        Fill(lit, lamp, 3.8);
        // Darker than mid grey, but not by the threshold.
        Fill(lit, {360, 100, 420, 160}, 0.18 * std::exp2(-0.9));
        const auto dimmed = GainOfWall(lit, lamp, contrast);
        FO4HDR_WARP_CHECK(dimmed.reach.shadowEv == 0.0 && LargestMove(dimmed.reach.highlightEv) > 1.0);
        FO4HDR_WARP_CHECK(dimmed.wall.first > -0.01 && dimmed.wall.second <= 0.0);
        FO4HDR_WARP_CHECK(dimmed.frame.first < -0.25 && dimmed.frame.second <= 0.0);
    }
}

// The gain along a row through a lamp in the middle of a room, from 24 texels off its edge,
// against the same room without the lamp.
void CompareWithLamp(const LocalToneMappingPlane& room, const CpuSettings& settings, Worst& rise, Worst& fall)
{
    constexpr TexelRect lamp{150, 80, 170, 100};
    auto lit = room;
    Fill(lit, lamp, 8.0);
    const auto reach = MeasuredReach(lit, settings);
    FO4HDR_WARP_CHECK(reach.shadowEv == settings.shadowExposureEv);
    FO4HDR_WARP_CHECK(LargestMove(reach.highlightEv) > 1.0);
    const auto without = AtReach(room, settings, MeasuredReach(room, settings)).logGain;
    const auto with = AtReach(lit, settings, reach).logGain;
    for (int x = lamp.right + 24; x < room.width; ++x)
    {
        const double change = with.At({x, 90}) - without.At({x, 90});
        rise.Add(std::max(change, 0.0), 0.0);
        fall.Add(std::max(-change, 0.0), 0.0);
    }
}

// A lamp opens the highlight exposure for the dark round it, which must not lift that dark more.
void CheckLampInDarkRoom()
{
    Worst rise{"a lamp's lift of the dark round it (EV)", 0.01};
    Worst fall{"a lamp's pull on the dark round it (EV)", 0.125};
    for (const double contrast : {0.0, 100.0})
        for (const double level : {-1.5, -3.0, -4.5})
        {
            LocalToneMappingPlane room({320, 180}, 0.18 * std::exp2(level));
            // Shadow deep enough to open the shadow exposure fully at every level.
            Fill(room, {0, 0, room.width, 8}, 0.18 * std::exp2(-6.0));
            CpuSettings settings;
            settings.regionalContrastPercent = contrast;
            CompareWithLamp(room, settings, rise, fall);
        }
    FO4HDR_WARP_CHECK(rise.Within());
    FO4HDR_WARP_CHECK(fall.Within());
}

// The highlight reach is local: a lamp in the dark half of a two-stop frame, more than the
// cone's twelve tiles from the bright half, leaves that half's gain as it was, but for the
// few regions it takes out of the shadow reach's darkest share.
void CheckLocalReach()
{
    const auto still = TwoTones(0.0875, 0.37);
    auto lit = still;
    Fill(lit, {70, 290, 80, 300}, 3.8);
    const CpuSettings settings;
    const auto before = AtReach(still, settings, MeasuredReach(still, settings)).logGain;
    const auto after = AtReach(still, settings, MeasuredReach(lit, settings)).logGain;
    double bright = 0.0;
    for (int y = 0; y < still.height; ++y)
        for (int x = still.width / 2; x < still.width; ++x)
            bright = std::max(bright, std::abs(after.At({x, y}) - before.At({x, y})));
    if (bright > 1.0e-4) std::cerr << "Local Tone Mapping far lamp moved the bright half " << bright << " EV\n";
    FO4HDR_WARP_CHECK(bright <= 1.0e-4);
}

// The reach follows its measurements over a quarter second at any frame rate. A lamp shown
// for two frames in the bright half of a two-stop frame then moves the gain near it a few
// hundredths of a stop, where taking each frame's reach at once moves it past 0.15 EV.
void CheckReachAverage()
{
    const LocalToneMappingBracketConstants constants;
    const double frame = LocalToneMappingReachBlend(1.0 / 60.0, constants);
    const double halfFrame = LocalToneMappingReachBlend(1.0 / 120.0, constants);
    FO4HDR_WARP_CHECK(std::abs((1.0 - halfFrame) * (1.0 - halfFrame) - (1.0 - frame)) < 1.0e-12);
    FO4HDR_WARP_CHECK(std::abs(LocalToneMappingReachBlend(0.25, constants) - (1.0 - std::exp(-1.0))) < 1.0e-12);
    FO4HDR_WARP_CHECK(LocalToneMappingReachBlend(0.0, constants) == 1.0);
    const auto still = TwoTones(0.0875, 0.37);
    auto lit = still;
    Fill(lit, {400, 290, 410, 300}, 3.8);
    const CpuSettings settings;
    const auto quiet = MeasuredReach(still, settings);
    const auto lamp = MeasuredReach(lit, settings);
    // Each lamp frame's measurement moves the reach the frame after it uses.
    const auto moved = LocalToneMappingFollowReach(LocalToneMappingFollowReach(quiet, lamp, frame), lamp, frame);
    const auto gain = [&](const LocalToneMappingBrackets& reach) {
        return AtReach(still, settings, reach).logGain.values;
    };
    const auto before = gain(quiet);
    const double instant = LargestChange(before, gain(lamp));
    const double followed = LargestChange(before, gain(moved));
    if (followed >= 0.06 || instant <= 0.15)
        std::cerr << "Local Tone Mapping two-frame lamp: " << followed << " EV, at once " << instant << " EV\n";
    FO4HDR_WARP_CHECK(followed < 0.06 && instant > 0.15);
}

// The light before the exposure of a flat view `stops` under its mid grey on screen. At a bin's centre, which lies a
// sixteenth of a stop past every eighth, the view's own reading is exact.
[[nodiscard]] double LightUnderGrey(double stops, const LocalToneMappingGameExposure& game)
{
    return LocalToneMappingMidGrey(game) * std::exp2(-stops) / (ToneMapExposure(game) * game.sceneExposure);
}

// The hold of that view.
[[nodiscard]] LocalToneMappingHold HoldUnderGrey(double stops, const LocalToneMappingGameExposure& game)
{
    LocalToneMappingBracketConstants constants;
    constants.midGrey = LocalToneMappingMidGrey(game);
    const LocalToneMappingPlane view({8, 8}, constants.midGrey * std::exp2(-stops));
    return LocalToneMappingHoldOf(LocalToneMappingRecordRegions(view, constants), game, constants);
}

// How far under mid grey on screen the held views lie, in stops.
constexpr double kUnder = 2.0625;
// The stops that an exposure of `held` keeps such a view under 0.18.
[[nodiscard]] double StopsHeld(const LocalToneMappingGameExposure& game, double held)
{
    return std::log2(0.18 / ((0.00100000005 + LightUnderGrey(kUnder, game)) * held));
}

// Only the limits of the game's exposure hold a view, wherever the exposure stands as it comes into sight. A view it
// has yet to rise for is dark for the moment, and that is not held.
void CheckHeldStops()
{
    using Game = LocalToneMappingGameExposure;
    const Game inside{};
    const auto rising = HoldUnderGrey(kUnder, inside);
    FO4HDR_WARP_CHECK(rising.heldEv < 1.0e-12 && std::abs(rising.exposureEv - std::log2(ToneMapExposure(inside))) < 1.0e-12);
    FO4HDR_WARP_CHECK(std::abs(rising.endEv - std::log2(0.18 / (0.00100000005 + LightUnderGrey(kUnder, inside)))) < 1.0e-9);
    // A ceiling of 1.5 holds it, whether the exposure stands there already or under it. Exposure EV and Bright Places
    // count for nothing, and neither does Dark Places over 100%.
    for (const Game& game : {Game{0.25, 0.18, 0.25, 1.5}, Game{0.02, 0.18, 0.25, 1.5}, Game{0.25, 0.18, 0.25, 1.5, 2.0},
             Game{0.02, 0.18, 0.25, 1.5, 1.0, 2.0, 0.5}})
    {
        const auto hold = HoldUnderGrey(kUnder, game);
        const double held = StopsHeld(game, 1.5);
        FO4HDR_WARP_CHECK(held > 0.5 && std::abs(hold.heldEv - held) < 1.0e-9);
        FO4HDR_WARP_CHECK(std::abs(hold.endEv - std::log2(ToneMapExposure({LightUnderGrey(kUnder, game), 0.18, 0.25, 1.5,
            1.0, game.darkPlaces}))) < 1.0e-9);
    }
    // A Middle Gray over 0.18 whose ceiling leaves the view at 0.303: mid grey follows it there, so it is not held.
    // One under 0.18 that the exposure meets inside its bounds holds nothing.
    FO4HDR_WARP_CHECK(HoldUnderGrey(0.0625, {0.1, 0.625, 0.5, 3.0}).heldEv < 1.0e-12);
    FO4HDR_WARP_CHECK(HoldUnderGrey(0.0625, {0.06, 0.12, 1.5, 3.5}).heldEv < 1.0e-12);
    // A Middle Gray of 30 with a Max under its Min pins the exposure at the Max, not the Min.
    const Game pinned{0.1, 30.0, 1.0, 0.3};
    FO4HDR_WARP_CHECK(std::abs(HoldUnderGrey(kUnder, pinned).heldEv - StopsHeld(pinned, 0.3)) < 1.0e-9);
    // A ceiling the tone map could not use holds nothing; one that is not a number leaves the exposure inside its
    // other bound. A measurement that is none leaves the view's own light.
    const double nan = std::numeric_limits<double>::quiet_NaN();
    for (const double ceiling : {0.0, -1.0, nan})
        FO4HDR_WARP_CHECK(HoldUnderGrey(kUnder, {0.01, 0.18, 0.25, ceiling}).heldEv < 1.0e-12);
    FO4HDR_WARP_CHECK(HoldUnderGrey(kUnder, {nan, 0.18, 0.25, 4.0}).heldEv < 1.0e-12);
    FO4HDR_WARP_CHECK(HoldUnderGrey(kUnder, {0.01, 0.0, 0.25, 4.0}).heldEv == 0.0);
    // A Middle Gray that is not a number: the shader's min and clamp take 0.18 and the Min.
    const Game floored{0.25, nan, 0.25, 4.0};
    FO4HDR_WARP_CHECK(std::abs(HoldUnderGrey(kUnder, floored).heldEv - StopsHeld(floored, 0.25)) < 1.0e-9);

    // The view's light is what the game's meter reads: a bright strip down the left tenth counts an eighth of a dark
    // frame, and a strip in the middle tenths a sixteenth, where a plain mean counts a tenth. Both levels sit at their
    // bins' centres.
    const LocalToneMappingBracketConstants constants;
    const Game still{0.25, 0.18, 0.5, 0.5};
    const double dark = 0.18 * std::exp2(-3.0625);
    const double bright = 0.18 * std::exp2(1.0625);
    for (const auto& [left, share] : {std::pair{0, 0.125}, std::pair{320, 0.0625}})
    {
        LocalToneMappingPlane strip({640, 360}, dark);
        Fill(strip, {left, 0, left + 64, 360}, bright);
        const double light = (share * bright + (1.0 - share) * dark) / 0.5;
        const auto hold = LocalToneMappingHoldOf(LocalToneMappingRecordRegions(strip, constants), still, constants);
        FO4HDR_WARP_CHECK(std::abs(hold.heldEv - std::log2(0.18 / ((0.00100000005 + light) * 0.5))) < 1.0e-9);
    }
}

// The stops that Dark Places keeps the exposure from rising come off the held ones. Where the Max is no larger limit
// the setting moves nothing, and nothing comes off.
void CheckHeldDarkPlaces()
{
    for (const double strength : {0.75, 0.25, 0.0})
    {
        const LocalToneMappingGameExposure dim{0.02, 0.18, 0.25, 1.5, 1.0, strength};
        const double kept = (1.0 - strength) * std::log2(1.5 / std::sqrt(0.25 * 1.5));
        const double held = std::max(StopsHeld(dim, 1.5) - kept, 0.0);
        FO4HDR_WARP_CHECK(std::abs(HoldUnderGrey(kUnder, dim).heldEv - held) < 1.0e-9);
        const LocalToneMappingGameExposure pinned{0.02, 30.0, 1.0, 0.3, 1.0, strength};
        FO4HDR_WARP_CHECK(std::abs(HoldUnderGrey(kUnder, pinned).heldEv - StopsHeld(pinned, 0.3)) < 1.0e-9);
    }
}

// The held stops cover the share of their way that the exposure covers of its own, while the darkness they are taken
// off follows as fast as ever, but by no more stops than the exposure goes unless that is slower than the darkness. An
// exposure that stands still or goes the other way lets them follow sixteen times as slowly, one near its end as fast
// as the rest, and a restart takes them at once.
void CheckHeldInStep()
{
    const double blend = LocalToneMappingReachBlend(1.0 / 60.0, LocalToneMappingBracketConstants{});
    const auto view = [](double darkness, const LocalToneMappingHold& hold) {
        return LocalToneMappingBrackets{
            std::max(darkness - hold.heldEv, 0.0), LocalToneMappingPlane({1, 1}), darkness, hold};
    };
    const auto follows = [&](double from, const LocalToneMappingHold& hold, double share) {
        const auto after = LocalToneMappingFollowReach(view(1.0, {from}), view(1.5, hold), blend);
        const double darkness = 1.0 + 0.5 * blend;
        const double held = from + (hold.heldEv - from) * share;
        FO4HDR_WARP_CHECK(std::abs(after.darknessEv - darkness) < 1.0e-12);
        FO4HDR_WARP_CHECK(std::abs(after.hold.heldEv - held) < 1.0e-12);
        FO4HDR_WARP_CHECK(std::abs(after.shadowEv - std::max(darkness - held, 0.0)) < 1.0e-12);
        FO4HDR_WARP_CHECK(after.hold.exposureEv == hold.exposureEv);
    };
    const double slow = 1.0 - std::pow(1.0 - blend, 1.0 / 16.0);
    follows(0.2, {1.2, 0.06, 2.0}, 0.03);
    for (const auto& [from, to, stop] : {std::tuple{0.2, 1.2, 1.0}, std::tuple{1.2, 0.2, -1.0}})
    {
        follows(from, {to, 0.5 * stop, 2.0 * stop}, 0.25);
        follows(from, {to, 2.0 * stop, 2.0 * stop}, 1.0);
        follows(from, {to, 0.5 * stop, 0.5 * stop}, 0.5);
        follows(from, {to, 0.06 * stop, 0.06 * stop}, blend);
    }
    for (const auto& [from, to, end] : {std::tuple{0.2, 1.2, 2.0}, std::tuple{1.2, 0.2, -2.0}})
    {
        follows(from, {to, 0.0, end}, slow);
        follows(from, {to, -0.15 * end, end}, slow);
        follows(from, {to, 0.005 * end, 0.02 * end}, blend);
    }
    const auto restarted = LocalToneMappingFollowReach(view(1.0, {}), view(1.5, {1.2, 0.0, 2.0}), 1.0);
    FO4HDR_WARP_CHECK(restarted.hold.heldEv == 1.2);
}

[[nodiscard]] LocalToneMappingPlane Exposed(LocalToneMappingPlane view, const LocalToneMappingGameExposure& game)
{
    for (auto& value : view.values) value *= GameExposure(game);
    return view;
}

// The light that the game's meter reads in a view.
[[nodiscard]] double MeteredLight(const LocalToneMappingPlane& view)
{
    const LocalToneMappingBracketConstants constants;
    const LocalToneMappingGameExposure open{.measured = 0.179, .minimum = 1.0e-6, .maximum = 1.0e6};
    const auto hold = LocalToneMappingHoldOf(LocalToneMappingRecordRegions(view, constants), open, constants);
    return 0.18 / std::exp2(hold.endEv) - 0.00100000005;
}

// A view with ground in it, and a shadow on that.
constexpr LocalToneMappingSize kView{96, 54};
constexpr LocalToneMappingTexel kGround{20, 50};
[[nodiscard]] LocalToneMappingPlane WithGround(LocalToneMappingPlane view)
{
    Fill(view, {0, 40, 96, 54}, 0.012);
    Fill(view, {60, 46, 96, 54}, 0.003);
    return view;
}

// How bright that ground is on screen, exposure and lift together, in stops.
[[nodiscard]] double GroundShown(const LocalToneMappingPlane& view, const LocalToneMappingGameExposure& game,
    const LocalToneMappingBrackets& reach)
{
    const auto frame = AtReach(Exposed(view, game), AtGameKey({}, game), reach);
    return std::log2(GameExposure(game)) + frame.logGain.At(kGround);
}

// The player turns from one light to another and the ground stays in sight, while the exposure goes `share` of its way
// in each frame. Its Max is `room` stops over what the first view asks for, and its Min `span` stops under that.
struct Turn
{
    double from{}, to{}, room{}, span{}, share{};
};
// The most that the ground goes the wrong way, darker in a darker view and brighter in a brighter one, and in one frame.
struct Astray
{
    double whole{}, frame{};
};

[[nodiscard]] Astray AstrayIn(const Turn& turn)
{
    const auto first = WithGround(LocalToneMappingPlane(kView, turn.from));
    const auto view = WithGround(LocalToneMappingPlane(kView, turn.to));
    LocalToneMappingGameExposure game{.measured = MeteredLight(first), .minimum = 1.0e-6, .maximum = 1.0e6};
    game.maximum = ToneMapExposure(game) * std::exp2(turn.room);
    game.minimum = game.maximum * std::exp2(-turn.span);
    auto reach = MeasuredReach(Exposed(first, game), {}, &game);
    const double right = turn.to < turn.from ? 1.0 : -1.0;
    double last = right * GroundShown(view, game, reach);
    double furthest = last;
    Astray astray;
    const double end = MeteredLight(view);
    for (int frame = 0; frame < 120; ++frame)
    {
        game.measured += (end - game.measured) * turn.share;
        const double shown = right * GroundShown(view, game, reach);
        furthest = std::max(furthest, shown);
        astray.whole = std::max(astray.whole, furthest - shown);
        astray.frame = std::max(astray.frame, std::exchange(last, shown) - shown);
        reach = LocalToneMappingFollowReach(reach, MeasuredReach(Exposed(view, game), {}, &game),
            LocalToneMappingReachBlend(1.0 / 60.0, LocalToneMappingBracketConstants{}));
    }
    return astray;
}

// Ground that stays in sight does not get darker as the view does, unless a limit will hold the exposure and the lift
// has to go. That then takes a while, also from an exposure close to its limit. So does the way back, where the limits
// are close and the exposure has little way to go.
void CheckTurns()
{
    const auto check = [](const Turn& turn, const Astray& most) {
        const auto astray = AstrayIn(turn);
        const bool within = astray.whole <= most.whole && astray.frame <= most.frame;
        if (!within)
            std::cerr << "Local Tone Mapping turn from " << turn.from << " at " << turn.share << ": astray by "
                      << astray.whole << " stops, in a frame " << astray.frame << '\n';
        FO4HDR_WARP_CHECK(within);
    };
    for (const double room : {7.0, 3.0}) check({1.0, 0.012, room, 8.0, 0.01}, {0.01, 0.01});
    for (const double share : {0.025, 0.1, 0.4})
    {
        check({0.06, 0.012, 0.09, 8.0, share}, {0.7, 0.09});
        for (const double span : {0.6, 0.15}) check({0.012, 2.0, -3.3, span, share}, {0.65, 0.04});
    }
}

// At rest, Dark Places never makes anything brighter on its way down: in a place inside its limits, held by them, and
// with one exposure for every light.
void CheckDarkPlacesDarkens()
{
    using Game = LocalToneMappingGameExposure;
    double most = -std::numeric_limits<double>::infinity();
    for (Game game : {Game{.minimum = 0.5, .maximum = 10.0}, Game{.minimum = 0.9, .maximum = 3.0},
             Game{.minimum = 1.0, .maximum = 2.0}, Game{.middleGrey = 30.0, .minimum = 1.0, .maximum = 0.3}})
        for (const double light : {0.1, 0.03, 0.01})
        {
            const auto view = WithGround(LocalToneMappingPlane(kView, light));
            game.measured = MeteredLight(view);
            double last = std::numeric_limits<double>::infinity();
            for (const double strength : {2.0, 1.5, 1.0, 0.75, 0.5, 0.25, 0.0})
            {
                game.darkPlaces = strength;
                const auto reach = MeasuredReach(Exposed(view, game), {}, &game);
                const double shown = GroundShown(view, game, reach);
                most = std::max(most, shown - std::exchange(last, shown));
            }
        }
    if (most > 0.01) std::cerr << "Local Tone Mapping: lowering Dark Places brightens by " << most << " stops\n";
    FO4HDR_WARP_CHECK(most <= 0.01);
}

// The held stops come off the shadow reach after its setting's cap, and leave the highlight
// reach. A night 2.5 stops under mid grey then stays as dark, where the stage otherwise lifts
// it more than half a stop, and a lamp in it is still pulled down.
void CheckExposureCeiling()
{
    const CpuSettings settings;
    const LocalToneMappingBracketConstants constants;
    const auto black = LocalToneMappingRecordRegions(LocalToneMappingPlane({8, 8}), constants);
    FO4HDR_WARP_CHECK(LocalToneMappingMeasure(black, settings, constants, {0.5}).shadowEv ==
        settings.shadowExposureEv - 0.5);
    FO4HDR_WARP_CHECK(LocalToneMappingMeasure(black, settings, constants, {3.0}).shadowEv == 0.0);

    const double level = 0.18 * std::exp2(-2.5);
    LocalToneMappingPlane night({640, 360}, level);
    Fill(night, {300, 170, 310, 180}, 3.8);
    const LocalToneMappingGameExposure game{.measured = level / 4.0};
    const auto free = MeasuredReach(night, settings);
    const auto held = MeasuredReach(night, settings, &game);
    FO4HDR_WARP_CHECK(held.shadowEv == 0.0 && held.highlightEv.values == free.highlightEv.values);
    const double lifted = AtReach(night, settings, free).logGain.At({8, 8});
    const auto kept = AtReach(night, settings, held).logGain;
    FO4HDR_WARP_CHECK(lifted > 0.5 && std::abs(kept.At({8, 8})) < 1.0e-3);
    FO4HDR_WARP_CHECK(kept.At({305, 175}) < -0.25);
}

// All of each pull-down applies in SDR and up to a stop of HDR headroom over 203 nits, none
// from 1000 nits, scaled in stops between; a peak that is not a positive number keeps it all.
void CheckHighlightWeight()
{
    FO4HDR_WARP_CHECK(fo4hdr::LocalToneMappingHighlightWeight(true, 1000.0) == 1.0F);
    for (const double peak : {203.0, 400.0, 406.0, 0.0, -1.0, std::numeric_limits<double>::quiet_NaN()})
        FO4HDR_WARP_CHECK(fo4hdr::LocalToneMappingHighlightWeight(false, peak) == 1.0F);
    for (const double peak : {1000.0, 2000.0, 10000.0})
        FO4HDR_WARP_CHECK(fo4hdr::LocalToneMappingHighlightWeight(false, peak) == 0.0F);
    const double middle = 1.0 - (std::log2(600.0 / 203.0) - 1.0) / (std::log2(1000.0 / 203.0) - 1.0);
    FO4HDR_WARP_CHECK(std::abs(fo4hdr::LocalToneMappingHighlightWeight(false, 600.0) - middle) < 1.0e-6);
    bool falling = true;
    float previous = 1.0F;
    for (double peak = 300.0; peak <= 1100.0; peak += 25.0)
    {
        const float weight = fo4hdr::LocalToneMappingHighlightWeight(false, peak);
        falling = falling && weight <= previous;
        previous = weight;
    }
    FO4HDR_WARP_CHECK(falling);
}

// A pull-down keeps the weight's share of itself and a lift stays whole: weight 1 is the
// stage as in SDR, and 0 leaves no texel darker.
void CheckHeadroomPullDowns()
{
    const auto base = TwoTones(0.03, 2.0);
    const auto gains = [&base](double weight) {
        CpuSettings settings;
        settings.highlightWeight = weight;
        return EvaluateLocalToneMapping(base, settings, CpuConstants{}).logGain.values;
    };
    const auto full = gains(1.0);
    for (const double weight : {0.5, 0.0})
    {
        const auto weighted = gains(weight);
        Worst error{"weighted pull-down (EV)", 1.0e-12};
        for (std::size_t index = 0; index < full.size(); ++index)
            error.Add(weighted[index], full[index] < 0.0 ? weight * full[index] : full[index]);
        FO4HDR_WARP_CHECK(error.Within());
    }
    const auto [lowest, highest] = std::ranges::minmax(full);
    FO4HDR_WARP_CHECK(lowest < -0.5 && highest > 0.5);
}

// Past the proxy's white every exposure reads 1 and the inverse stops at the curve's white, so
// unbounded, a flat field of 20 lost 0.53 EV at Highlight Exposure 0 and one of 154 lost 4 EV.
// A pull-down goes no further than Highlight Exposure, and a field every exposure shows at
// white takes exactly that, so its texture keeps its contrast.
void CheckPullDownBound()
{
    for (const double highlight : {0.0, 1.0, 2.0, 4.0})
    {
        CpuSettings settings;
        settings.highlightExposureEv = highlight;
        for (const double level : {20.0, 40.0, 154.0, 1000.0})
        {
            const LocalToneMappingPlane base({64, 48}, level);
            const auto gain = EvaluateLocalToneMapping(base, settings, CpuConstants{}).logGain;
            const auto [lowest, highest] = std::ranges::minmax(gain.values);
            FO4HDR_WARP_CHECK(lowest >= -highlight - 1.0e-12 && highest <= 1.0e-12);
        }
    }
    const CpuSettings settings;
    const LocalToneMappingPlane white({64, 48}, 154.0);
    const auto gain = EvaluateLocalToneMapping(white, settings, CpuConstants{}).logGain;
    Worst bound{"pull-down past the proxy's white (EV)", 1.0e-12};
    for (const double value : gain.values)
        bound.Add(value, -settings.highlightExposureEv);
    FO4HDR_WARP_CHECK(bound.Within());
}

// Middle Gray moves the whole stage with mid grey: a frame 2^offset brighter at that offset,
// a lamp past the proxy's white included, measures the reach and takes the gain the frame
// takes at 0.
void CheckMiddleGray()
{
    LocalToneMappingPlane base({64, 48}, 0.04);
    Fill(base, {32, 0, 64, 48}, 1.5);
    Fill(base, {8, 8, 12, 12}, 12.0);
    const auto still = AtReach(base, CpuSettings{}, MeasuredReach(base));
    for (const double offset : {-1.0, 1.0})
    {
        LocalToneMappingPlane moved = base;
        for (auto& value : moved.values) value *= std::exp2(offset);
        CpuSettings settings;
        settings.middleGrayEv = offset;
        const auto reach = MeasuredReach(moved, settings);
        FO4HDR_WARP_CHECK(std::abs(reach.shadowEv - MeasuredReach(base).shadowEv) < 1.0e-9);
        const auto frame = AtReach(moved, settings, reach);
        Worst gain{"gain with Middle Gray moved (EV)", 1.0e-9};
        for (std::size_t index = 0; index < base.values.size(); ++index)
            gain.Add(frame.logGain.values[index], still.logGain.values[index]);
        FO4HDR_WARP_CHECK(gain.Within());
    }
    FO4HDR_WARP_CHECK(LargestMove(still.logGain) > 0.5);
}

// The raw mean at which the game's exposure puts a frame at `key`, the exposure given.
[[nodiscard]] double AdaptedFor(double key, double exposure)
{
    return key / exposure - 0.00100000005;
}

// Mid grey is where the game's exposure puts the luminance it measured, kept between 0.18 and
// the ImageSpace's Middle Gray, then moved by Middle Gray: 0.18 under a Middle Gray of 0.18
// whatever the exposure does; the Middle Gray itself inside the bounds; the frame's own key
// where a bound holds it between the two, and 0.18 past them; and 0.18 for a Middle Gray or
// measurement that is not a positive finite number.
void CheckGameKey()
{
    using Game = LocalToneMappingGameExposure;
    for (const Game& game : {Game{0.25, 0.18, 0.25, 4.0}, Game{0.01, 0.18, 0.25, 4.0}, Game{2.0, 0.18, 0.25, 4.0},
             Game{0.1, 0.18, 3.0, 3.0}})
        FO4HDR_WARP_CHECK(LocalToneMappingMidGrey(game) == 0.18 && LocalToneMappingMidGrey(game, 1.0) == 0.36);
    // Vault 81's 0.38, Min 0.5 and Max 9: inside its bounds, the ceiling holding the frame at
    // 0.25 and at 0.12, and the floor holding it at 0.5.
    const auto vault = [](double adapted) { return LocalToneMappingMidGrey({adapted, 0.38, 0.5, 9.0}); };
    FO4HDR_WARP_CHECK(std::abs(vault(0.2) - 0.38) < 1.0e-15);
    FO4HDR_WARP_CHECK(std::abs(vault(AdaptedFor(0.25, 9.0)) - 0.25) < 1.0e-12);
    FO4HDR_WARP_CHECK(vault(AdaptedFor(0.12, 9.0)) == 0.18 && vault(AdaptedFor(0.5, 0.5)) == 0.38);
    // A dusty day's 0.12, Min 1.5 and Max 3.5: inside, the floor holding the frame at 0.15 and
    // at 0.3, and the ceiling holding it at 0.05.
    const auto dusty = [](double adapted) { return LocalToneMappingMidGrey({adapted, 0.12, 1.5, 3.5}); };
    FO4HDR_WARP_CHECK(std::abs(dusty(0.06) - 0.12) < 1.0e-15);
    FO4HDR_WARP_CHECK(std::abs(dusty(AdaptedFor(0.15, 1.5)) - 0.15) < 1.0e-12);
    FO4HDR_WARP_CHECK(dusty(AdaptedFor(0.3, 1.5)) == 0.18 && dusty(AdaptedFor(0.05, 3.5)) == 0.12);
    // Diamond City's pastel night pins the exposure at its Max of 0.3, under its Min: 0.18
    // until that puts the frame over it.
    FO4HDR_WARP_CHECK(LocalToneMappingMidGrey({0.1, 30.0, 1.0, 0.3}) == 0.18);
    FO4HDR_WARP_CHECK(std::abs(LocalToneMappingMidGrey({AdaptedFor(0.3, 0.3), 30.0, 1.0, 0.3}) - 0.3) < 1.0e-12);
    const double nan = std::numeric_limits<double>::quiet_NaN();
    const double infinity = std::numeric_limits<double>::infinity();
    for (const double middleGray : {0.0, -1.0, nan, infinity})
        FO4HDR_WARP_CHECK(LocalToneMappingMidGrey({0.25, middleGray, 0.25, 4.0}) == 0.18);
    for (const double adapted : {nan, infinity})
        FO4HDR_WARP_CHECK(vault(adapted) == 0.18);
}

// The Institute weather's day blend runs from a Middle Gray of 0.18 (Min 1, Max 5) to one of 4
// whose Max of 0.35 falls under its Min of 2.3 on the way. At raw means of 0.2, 0.5 and 1, mid
// grey moves less than a hundredth of a stop in any ten-thousandth of the blend.
void CheckGameKeyBlend()
{
    for (const double adapted : {0.2, 0.5, 1.0})
    {
        double previous = 0.18;
        double largest = 0.0;
        for (int step = 0; step <= 10000; ++step)
        {
            const double t = step / 10000.0;
            const auto lerp = [t](double from, double to) { return from + (to - from) * t; };
            const double grey =
                LocalToneMappingMidGrey({adapted, lerp(0.18, 4.0), lerp(1.0, 2.3), lerp(5.0, 0.35)});
            largest = std::max(largest, std::abs(std::log2(grey / previous)));
            previous = grey;
        }
        if (largest >= 0.01) std::cerr << "Local Tone Mapping mid grey stepped " << largest << " EV in a blend\n";
        FO4HDR_WARP_CHECK(largest < 0.01);
    }
}

}  // namespace

void VerifyLocalToneMappingModel()
{
    CheckInverseProxy();
    CheckBase();
    CheckFlatField();
    CheckStep();
    CheckFades();
    CheckDepth();
    CheckHighlightInDarkRoom();
    CheckDarkBeforeBright();
    CheckBracketReach();
    CheckLowRangeFrames();
    CheckMidGreyHolds();
    CheckLampInDarkRoom();
    CheckLocalReach();
    CheckReachAverage();
    CheckHeldStops();
    CheckHeldDarkPlaces();
    CheckHeldInStep();
    CheckTurns();
    CheckDarkPlacesDarkens();
    CheckExposureCeiling();
    CheckHighlightWeight();
    CheckHeadroomPullDowns();
    CheckPullDownBound();
    CheckMiddleGray();
    CheckGameKey();
    CheckGameKeyBlend();
}

}  // namespace fo4hdr::tests::gpu
