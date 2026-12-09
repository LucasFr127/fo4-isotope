// SPDX-License-Identifier: LicenseRef-FO4Isotope-GPL-3.0-or-later-with-CommonLibF4-Exceptions

#include "PairedGpuTiming.hpp"
#include "ShaderTestSuite.hpp"
#include "d3d11/PresentationContextFixture.hpp"
#include "reference/LocalToneMappingBrackets.hpp"
#include "reference/LocalToneMappingReference.hpp"
#include "reference/LocalToneMappingSourceOracle.hpp"
#include "resources/DeveloperExposureResources.hpp"
#include "resources/LocalToneMappingResources.hpp"
#include "FO4Isotope/ShippingShaders.generated.hpp"
#include "FO4Isotope/TestShaders.generated.hpp"

#include <algorithm>
#include <array>
#include <atomic>
#include <bit>
#include <cmath>
#include <cstddef>
#include <cstring>
#include <iostream>
#include <limits>
#include <span>
#include <string_view>
#include <vector>

namespace fo4hdr::tests::gpu {
namespace {

// The CPU model's settings and constants; the renderer's own share their names.
using CpuSettings = LocalToneMappingSettings;
using CpuConstants = LocalToneMappingConstants;

// The worst difference over a set, printed when it exceeds its bound.
struct Worst
{
    const char* name;
    double bound;
    double value{};

    void Add(double actual, double expected) { value = std::max(value, std::abs(actual - expected)); }
    [[nodiscard]] bool Within() const
    {
        if (value > bound) std::cerr << "Local Tone Mapping " << name << ": " << value << " > " << bound << '\n';
        return value <= bound;
    }
};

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

// A flat field fuses to its coarsest blend everywhere: one gain, and no slope in the fit.
void CheckFlatField()
{
    const LocalToneMappingPlane base({64, 48}, 0.18);
    const auto constants = CpuConstants{};
    const CpuSettings settings;
    const auto frame = EvaluateLocalToneMapping(base, settings, constants);
    const auto exposures = LocalToneMappingExposures(base, settings, constants);
    const auto weights = LocalToneMappingWeights(exposures, constants);
    const double blend = RemixBlend({exposures[0].At({0, 0}), exposures[1].At({0, 0}), exposures[2].At({0, 0})},
        {weights[0].At({0, 0}), weights[1].At({0, 0}), weights[2].At({0, 0})});
    const double gain =
        settings.strength * std::log2(LocalToneMappingInverseProxy(blend) / constants.proxyExposure / 0.18);
    Worst fused{"flat fused value", 1.0e-9};
    Worst logGain{"flat log gain", 1.0e-9};
    Worst slope{"flat slope", 1.0e-9};
    for (std::size_t index = 0; index < base.values.size(); ++index)
    {
        fused.Add(frame.fused.values[index], blend);
        logGain.Add(frame.logGain.values[index], gain);
        logGain.Add(frame.coefficients.b.values[index], gain);
        slope.Add(frame.coefficients.a.values[index], 0.0);
    }
    FO4HDR_WARP_CHECK(fused.Within() && logGain.Within() && slope.Within());
    FO4HDR_WARP_CHECK(gain > 0.0);
}

// Strength 0 leaves every coefficient at exactly 0, which the tone map reads as off.
void CheckZeroStrength(const LocalToneMappingPlane& base)
{
    const auto frame = EvaluateLocalToneMapping(base, {0.0, 2.0, 2.0}, CpuConstants{});
    const auto zero = [](double value) { return value == 0.0; };
    FO4HDR_WARP_CHECK(std::ranges::all_of(frame.coefficients.a.values, zero));
    FO4HDR_WARP_CHECK(std::ranges::all_of(frame.coefficients.b.values, zero));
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
    CheckZeroStrength(base);
}

// Near black the gain fades toward 1, as RTX Remix fades it. On bright pixels a lift fades
// out and a pull-down stays whole.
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
}

// The renderer and the model blend at the same depth.
void CheckLevels()
{
    FO4HDR_WARP_CHECK(CpuConstants{}.levels == static_cast<int>(fo4hdr::kLocalToneMappingLevels));
}

// The gain a square highlight of `texels` base texels gets at its centre, in a dark room at
// 2560x1440, with the room's own gain.
struct HighlightGain
{
    double highlight;
    double room;
};

[[nodiscard]] HighlightGain GainOfHighlight(double luminance, int texels)
{
    constexpr double kRoom = 0.05;
    LocalToneMappingPlane base({640, 360}, kRoom);
    const int left = (base.width - texels) / 2;
    const int top = (base.height - texels) / 2;
    for (int y = top; y < top + texels; ++y)
        for (int x = left; x < left + texels; ++x) base[{x, y}] = luminance;
    const CpuConstants constants;
    const auto frame = EvaluateLocalToneMapping(base, CpuSettings{}, constants);
    const auto stops = [&](LocalToneMappingTexel texel, double pixel) {
        const LocalToneMappingCoefficient fit{frame.coefficients.a.At(texel), frame.coefficients.b.At(texel)};
        return std::log2(LocalToneMappingPixelGain(pixel, fit, constants));
    };
    return {stops({left + texels / 2, top + texels / 2}, luminance), stops({8, 8}, kRoom)};
}

// A highlight in a dark room is pulled down, or left within an eighth of a stop when small,
// while the room is lifted. A deeper blend lifted such highlights by up to 1.3 EV in game.
void CheckHighlightInDarkRoom()
{
    for (const double luminance : {2.0, 8.0})
        for (const int texels : {1, 2, 4, 16, 64})
        {
            const auto gain = GainOfHighlight(luminance, texels);
            const double limit = texels >= 4 && luminance < 4.0 ? -0.25 : 0.15;
            if (gain.highlight > limit)
                std::cerr << "Local Tone Mapping highlight " << luminance << " over " << texels
                          << " texels: " << gain.highlight << " EV > " << limit << '\n';
            FO4HDR_WARP_CHECK(gain.highlight <= limit && gain.room > 0.5);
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

// The largest absolute value of a plane.
[[nodiscard]] double LargestMove(const LocalToneMappingPlane& logGain)
{
    double largest = 0.0;
    for (const double gain : logGain.values) largest = std::max(largest, std::abs(gain));
    return largest;
}

// The reach: the darkest 2% of the regions, interpolated in its bin, past half a stop under
// mid grey, and per tile the brightest region near it past half a stop over mid grey.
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
    const CpuSettings widest{0.5, constants.maxShadowEv, constants.maxHighlightEv};
    const auto brackets = LocalToneMappingMeasure(regions, widest, constants);
    FO4HDR_WARP_CHECK(std::abs(brackets.shadowEv - (-0.5 - dark)) < 1.0e-9);
    // The bright region's tile reaches its 2.1 EV, and the tile beside it a twelfth of the cap less.
    FO4HDR_WARP_CHECK(std::abs(brackets.highlightEv.At({2, 1}) - 2.1) < 1.0e-9);
    FO4HDR_WARP_CHECK(std::abs(brackets.highlightEv.At({3, 1}) - (2.1 - constants.maxHighlightEv / 12.0)) < 1.0e-9);

    // A black frame opens the shadow reach fully, as far as its setting, and leaves the
    // highlight one closed.
    const auto blackRegions = LocalToneMappingRecordRegions(LocalToneMappingPlane({8, 8}), constants);
    const auto black = LocalToneMappingMeasure(blackRegions, widest, constants);
    FO4HDR_WARP_CHECK(black.shadowEv == constants.maxShadowEv && LargestMove(black.highlightEv) == 0.0);
    FO4HDR_WARP_CHECK(LocalToneMappingMeasure(blackRegions, CpuSettings{}, constants).shadowEv == 2.0);

    // Dark regions over two bins: 8 at 3.6 stops under mid grey, 56 at 2.9, so the 2% point
    // lies in the second bin past the first one's 8. A region 8 stops over meets the 6 EV limit.
    // The stops sit well inside their bins, so float and double agree on them.
    LocalToneMappingPlane spread({64, 48}, 0.18);
    Fill(spread, {0, 0, 16, 2}, 0.18 * std::exp2(-3.6));
    Fill(spread, {16, 0, spread.width, 4}, 0.18 * std::exp2(-2.9));
    Fill(spread, {0, 2, 16, 4}, 0.18 * std::exp2(-2.9));
    Fill(spread, {40, 20, 42, 22}, 0.18 * std::exp2(8.0));
    const auto split = LocalToneMappingMeasure(LocalToneMappingRecordRegions(spread, constants), widest, constants);
    const double secondBin = std::floor((-2.9 - constants.binLow) / constants.binWidth);
    const double past = constants.binLow + (secondBin + (0.02 * 768.0 - 8.0) / 56.0) * constants.binWidth;
    FO4HDR_WARP_CHECK(std::abs(split.shadowEv - (-0.5 - past)) < 1.0e-9);
    FO4HDR_WARP_CHECK(split.highlightEv.At({2, 1}) == constants.maxHighlightEv);
}

// The reach a frame's own regions measure, each capped by its setting.
[[nodiscard]] LocalToneMappingBrackets MeasuredReach(const LocalToneMappingPlane& base, const CpuSettings& settings = {})
{
    const LocalToneMappingBracketConstants constants;
    return LocalToneMappingMeasure(LocalToneMappingRecordRegions(base, constants), settings, constants);
}

// The reach before the first measurement: as far as the settings allow, everywhere.
[[nodiscard]] LocalToneMappingBrackets FullReach(const LocalToneMappingPlane& base)
{
    return LocalToneMappingUniformReach(base.Size(), kMaximumLocalToneMappingShadowExposureEv,
        kMaximumLocalToneMappingHighlightExposureEv, LocalToneMappingBracketConstants{});
}

// A frame at a reach, each exposure capped by its setting.
[[nodiscard]] LocalToneMappingFrame AtReach(
    const LocalToneMappingPlane& base, const CpuSettings& settings, const LocalToneMappingBrackets& reach)
{
    return EvaluateLocalToneMappingAtReach(base, settings, reach, CpuConstants{});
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

[[nodiscard]] double LargestChange(const std::vector<double>& before, const std::vector<double>& after)
{
    double largest = 0.0;
    for (std::size_t index = 0; index < after.size(); ++index)
        largest = std::max(largest, std::abs(after[index] - before[index]));
    return largest;
}

// A frame whose range fits keeps it: no texel of a two-stop frame round mid grey moves 0.15
// of a stop, where fixed brackets moved it about a third of a stop. A six-stop
// frame keeps the full effect. A frame inside the band, a gentle gradient, fuses three
// equal exposures.
void CheckLowRangeFrames()
{
    const double narrow = LargestMove(GainAtOwnReach(TwoTones(0.0875, 0.37)));
    if (narrow > 0.15) std::cerr << "Local Tone Mapping two-stop frame moved " << narrow << " EV\n";
    FO4HDR_WARP_CHECK(narrow <= 0.15);
    const auto wide = GainAtOwnReach(TwoTones(0.03, 2.0));
    FO4HDR_WARP_CHECK(wide.At({8, 180}) > 0.5 && wide.At({wide.width - 9, 180}) < -0.5);
    LocalToneMappingPlane band({64, 48});
    for (int y = 0; y < band.height; ++y)
        for (int x = 0; x < band.width; ++x) band[{x, y}] = 0.15 + 0.07 * x / (band.width - 1.0);
    const auto closed = MeasuredReach(band);
    FO4HDR_WARP_CHECK(closed.shadowEv == 0.0 && LargestMove(closed.highlightEv) == 0.0);
    FO4HDR_WARP_CHECK(LargestMove(GainAtOwnReach(band)) < 1.0e-3);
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

void VerifyLocalToneMappingModel()
{
    CheckInverseProxy();
    CheckBase();
    CheckFlatField();
    CheckStep();
    CheckFades();
    CheckLevels();
    CheckHighlightInDarkRoom();
    CheckBracketReach();
    CheckLowRangeFrames();
    CheckLocalReach();
    CheckReachAverage();
    CheckHighlightWeight();
    CheckHeadroomPullDowns();
}

}  // namespace
}  // namespace fo4hdr::tests::gpu

namespace fo4hdr::tests::gpu {
namespace {

// Neither side divides by 3 or 4, so the last guide blocks and regions hold part of a block.
constexpr UINT kSceneWidth = 250;
constexpr UINT kSceneHeight = 186;
constexpr UINT kComputeBind = D3D11_BIND_SHADER_RESOURCE | D3D11_BIND_UNORDERED_ACCESS;
constexpr float kMeasuredExposure = 0.25F;
constexpr Float4 kExposureBounds{4.0F, 0.25F, 0.18F, 0.0F};

using Extent = std::array<UINT, 2>;
using Half4 = std::array<std::uint16_t, 4>;

// Test-owned images in the renderer's formats, each with a staging copy, and whether the
// brackets hold a measured reach yet.
struct FusionImages
{
    Texture base;
    std::vector<Extent> sizes;
    std::vector<Texture> exposures, weights, fused;
    Texture logGain, coefficients, statistics, tiles, brackets;
    // The tiles of base texels the brackets' highlight reach has one texel for.
    Extent tileCount{};
    bool measured{};
};

// The guide pass per block side, from 1 pixel.
constexpr std::array<std::span<const std::byte>, fo4hdr::kLocalToneMappingMaximumBlock> kPrepareShaders{
    generated::kLocalToneMappingPrepareBlock1Cs, generated::kLocalToneMappingPrepareBlock2Cs,
    generated::kLocalToneMappingPrepareBlock3Cs, generated::kLocalToneMappingPrepareBlock4Cs,
    generated::kLocalToneMappingPrepareBlock5Cs, generated::kLocalToneMappingPrepareBlock6Cs,
    generated::kLocalToneMappingPrepareBlock7Cs, generated::kLocalToneMappingPrepareBlock8Cs};

[[nodiscard]] FusionImages CreateFusionImages(ID3D11Device& device, UINT width, UINT height, UINT block = 4)
{
    FusionImages images;
    Extent size{(width + block - 1) / block, (height + block - 1) / block};
    constexpr UINT kTile = fo4hdr::kLocalToneMappingTileTexels;
    images.tileCount = {(size[0] + kTile - 1) / kTile, (size[1] + kTile - 1) / kTile};
    const auto create = [&](Extent extent, DXGI_FORMAT format) {
        return CreateSizedTexture(device, {extent[0], extent[1], format, kComputeBind});
    };
    images.base = create(size, DXGI_FORMAT_R32_FLOAT);
    images.logGain = create(size, DXGI_FORMAT_R32_FLOAT);
    images.coefficients = create(size, DXGI_FORMAT_R32G32_FLOAT);
    images.statistics = create({fo4hdr::kLocalToneMappingBins, 1U}, DXGI_FORMAT_R32_UINT);
    images.tiles = create(images.tileCount, DXGI_FORMAT_R32_UINT);
    images.brackets = create({images.tileCount[0], images.tileCount[1] + 1U}, DXGI_FORMAT_R32_FLOAT);
    const auto levels = fo4hdr::kLocalToneMappingLevels + 1U;
    for (std::uint32_t level = 0; level < levels; ++level)
    {
        images.sizes.push_back(size);
        images.exposures.push_back(create(size, DXGI_FORMAT_R16G16B16A16_FLOAT));
        images.weights.push_back(create(size, DXGI_FORMAT_R16G16B16A16_FLOAT));
        images.fused.push_back(create(size, DXGI_FORMAT_R32_FLOAT));
        size = {(size[0] + 1) / 2, (size[1] + 1) / 2};
    }
    return images;
}

[[nodiscard]] ComPtr<ID3D11ComputeShader> CreatePrepareShader(ID3D11Device& device, UINT block)
{
    const auto bytecode = kPrepareShaders[block - 1U];
    ComPtr<ID3D11ComputeShader> shader;
    CheckHresult(device.CreateComputeShader(bytecode.data(), bytecode.size(), nullptr, &shader),
        "Create Local Tone Mapping guide pass");
    return shader;
}

struct FusionShaders
{
    ComPtr<ID3D11ComputeShader> prepare, downsample, blend, laplacian, gain, fit, measure;

    explicit FusionShaders(ID3D11Device& device, UINT block = 4) :
        prepare(CreatePrepareShader(device, block)),
        downsample(CreateShader(device, generated::kLocalToneMappingDownsampleCs)),
        blend(CreateShader(device, generated::kLocalToneMappingBlendCs)),
        laplacian(CreateShader(device, generated::kLocalToneMappingLaplacianCs)),
        gain(CreateShader(device, generated::kLocalToneMappingGainCs)),
        fit(CreateShader(device, generated::kLocalToneMappingCoefficientsCs)),
        measure(CreateShader(device, generated::kLocalToneMappingMeasureCs))
    {
    }
};

// The game's inputs and the pass constants.
struct FusionInputs
{
    ID3D11ShaderResourceView* scene;
    ID3D11ShaderResourceView* exposure;
    ID3D11ShaderResourceView* tag;
    ID3D11Buffer* imageSpace;
    ID3D11Buffer* constants;
};

struct ComputePass
{
    ID3D11ComputeShader* shader;
    std::array<ID3D11ShaderResourceView*, 4> inputs;
    std::array<ID3D11UnorderedAccessView*, 5> outputs;
    Extent size;
};

void RunPass(ID3D11DeviceContext& context, const ComputePass& pass)
{
    context.CSSetUnorderedAccessViews(0, static_cast<UINT>(pass.outputs.size()), pass.outputs.data(), nullptr);
    context.CSSetShaderResources(0, static_cast<UINT>(pass.inputs.size()), pass.inputs.data());
    context.CSSetShader(pass.shader, nullptr, 0);
    context.Dispatch((pass.size[0] + 7) / 8, (pass.size[1] + 7) / 8, 1);
}

// The passes in the renderer's order, written as an independent check of its sequence.
void RunFusion(ID3D11DeviceContext& context, const FusionShaders& shaders, FusionImages& images,
    const FusionInputs& inputs)
{
    context.CSSetConstantBuffers(0, 1, &inputs.constants);
    context.CSSetConstantBuffers(2, 1, &inputs.imageSpace);
    const auto levels = images.sizes.size() - 1;
    const auto& exposures = images.exposures;
    const auto& weights = images.weights;
    const auto& fused = images.fused;
    const auto& sizes = images.sizes;
    if (!images.measured)
    {
        constexpr auto kFull = static_cast<FLOAT>(
            std::max(kMaximumLocalToneMappingShadowExposureEv, kMaximumLocalToneMappingHighlightExposureEv));
        constexpr std::array<FLOAT, 4> full{kFull, kFull, kFull, kFull};
        context.ClearUnorderedAccessViewFloat(images.brackets.uav.Get(), full.data());
    }
    constexpr std::array<UINT, 4> zero{};
    context.ClearUnorderedAccessViewUint(images.statistics.uav.Get(), zero.data());
    context.ClearUnorderedAccessViewUint(images.tiles.uav.Get(), zero.data());
    RunPass(context, {shaders.prepare.Get(), {inputs.scene, inputs.exposure, inputs.tag, images.brackets.srv.Get()},
        {images.base.uav.Get(), exposures[0].uav.Get(), weights[0].uav.Get(), images.statistics.uav.Get(),
            images.tiles.uav.Get()},
        sizes[0]});
    for (std::size_t level = 1; level <= levels; ++level)
        RunPass(context, {shaders.downsample.Get(), {exposures[level - 1].srv.Get(), weights[level - 1].srv.Get()},
            {exposures[level].uav.Get(), weights[level].uav.Get()}, sizes[level]});
    RunPass(context, {shaders.blend.Get(), {exposures[levels].srv.Get(), weights[levels].srv.Get()},
        {fused[levels].uav.Get()}, sizes[levels]});
    for (std::size_t level = levels; level > 0; --level)
        RunPass(context, {shaders.laplacian.Get(),
            {fused[level].srv.Get(), exposures[level - 1].srv.Get(), exposures[level].srv.Get(),
                weights[level - 1].srv.Get()},
            {fused[level - 1].uav.Get()}, sizes[level - 1]});
    RunPass(context, {shaders.gain.Get(), {fused[0].srv.Get(), images.base.srv.Get()},
        {images.logGain.uav.Get()}, sizes[0]});
    RunPass(context, {shaders.fit.Get(), {images.logGain.srv.Get(), images.base.srv.Get()},
        {images.coefficients.uav.Get()}, sizes[0]});
    RunPass(context, {shaders.measure.Get(), {images.statistics.srv.Get(), images.tiles.srv.Get()},
        {images.brackets.uav.Get()}, {images.tileCount[0], images.tileCount[1] + 1U}});
    RunPass(context, {});
    images.measured = true;
}

template <class Texel>
[[nodiscard]] std::vector<Texel> ReadTexels(ID3D11DeviceContext& context, ID3D11Texture2D* texture, Extent size)
{
    D3D11_TEXTURE2D_DESC description{};
    texture->GetDesc(&description);
    description.Usage = D3D11_USAGE_STAGING;
    description.BindFlags = 0;
    description.CPUAccessFlags = D3D11_CPU_ACCESS_READ;
    description.MiscFlags = 0;
    ComPtr<ID3D11Device> device;
    context.GetDevice(&device);
    ComPtr<ID3D11Texture2D> staging;
    CheckHresult(device->CreateTexture2D(&description, nullptr, &staging), "Create Local Tone Mapping readback");
    context.CopyResource(staging.Get(), texture);
    D3D11_MAPPED_SUBRESOURCE mapped{};
    CheckHresult(context.Map(staging.Get(), 0, D3D11_MAP_READ, 0, &mapped), "Map Local Tone Mapping readback");
    std::vector<Texel> texels(static_cast<std::size_t>(size[0]) * size[1]);
    for (UINT y = 0; y < size[1]; ++y)
        std::memcpy(texels.data() + static_cast<std::size_t>(y) * size[0],
            static_cast<const std::byte*>(mapped.pData) + static_cast<std::size_t>(y) * mapped.RowPitch,
            size[0] * sizeof(Texel));
    context.Unmap(staging.Get(), 0);
    return texels;
}

// A dark room with a bright window, a lamp, a wide ramp, a tagged patch, and a NaN and
// a negative pixel the guide skips or counts as black.
struct SyntheticScene
{
    std::vector<Float4> pixels;
    std::vector<std::uint32_t> tags;
    std::vector<LocalToneMappingInputPixel> reference;
};

// A half-open rectangle of pixels.
struct PixelRect
{
    UINT left, top, right, bottom;

    [[nodiscard]] bool Contains(UINT x, UINT y) const
    {
        const std::array inside{x >= left, x < right, y >= top, y < bottom};
        return std::ranges::all_of(inside, [](bool value) { return value; });
    }
};

constexpr PixelRect kWindow{160, 20, 236, 100};
constexpr PixelRect kLamp{40, 140, 44, 144};
constexpr PixelRect kTaggedPatch{100, 120, 116, 136};
constexpr UINT kRampTop = 170;

[[nodiscard]] float SyntheticValue(UINT x, UINT y)
{
    const auto fx = static_cast<float>(x);
    if (y >= kRampTop) return std::exp2(-8.0F + 12.0F * fx / kSceneWidth);
    if (kWindow.Contains(x, y)) return 2.0F + 6.0F * static_cast<float>(y - kWindow.top) / 80.0F;
    if (kLamp.Contains(x, y)) return 40.0F;
    return 0.004F + 0.016F * fx / kSceneWidth;
}

[[nodiscard]] SyntheticScene MakeSyntheticScene()
{
    SyntheticScene scene;
    const auto count = static_cast<std::size_t>(kSceneWidth) * kSceneHeight;
    scene.pixels.resize(count);
    scene.tags.assign(count, 0xff000000U);
    for (UINT y = 0; y < kSceneHeight; ++y)
        for (UINT x = 0; x < kSceneWidth; ++x)
        {
            const auto index = static_cast<std::size_t>(y) * kSceneWidth + x;
            const float value = SyntheticValue(x, y);
            scene.pixels[index] = {value, value * 0.8F, value * 0.6F, 1.0F};
            if (kTaggedPatch.Contains(x, y)) scene.tags[index] = 0x04000000U;
        }
    scene.pixels[kSceneWidth * 10 + 10].red = std::numeric_limits<float>::quiet_NaN();
    scene.pixels[kSceneWidth * 11 + 13] = {-2.0F, -1.0F, -0.5F, 1.0F};
    for (std::size_t index = 0; index < count; ++index)
    {
        const auto& pixel = scene.pixels[index];
        scene.reference.push_back(
            {pixel.red, pixel.green, pixel.blue, static_cast<double>(scene.tags[index] >> 24U) / 255.0});
    }
    return scene;
}

struct SceneTextures
{
    Texture scene, tag, exposure;
    ComPtr<ID3D11Buffer> imageSpace;
};

[[nodiscard]] SceneTextures CreateSceneTextures(ID3D11Device& device, const SyntheticScene& scene)
{
    SceneTextures textures;
    const D3D11_SUBRESOURCE_DATA pixels{scene.pixels.data(), kSceneWidth * sizeof(Float4), 0};
    textures.scene = CreateSizedTexture(device,
        {kSceneWidth, kSceneHeight, DXGI_FORMAT_R32G32B32A32_FLOAT, D3D11_BIND_SHADER_RESOURCE, &pixels});
    const D3D11_SUBRESOURCE_DATA tags{scene.tags.data(), kSceneWidth * sizeof(std::uint32_t), 0};
    textures.tag = CreateSizedTexture(device,
        {kSceneWidth, kSceneHeight, DXGI_FORMAT_R8G8B8A8_UNORM, D3D11_BIND_SHADER_RESOURCE, &tags});
    const D3D11_SUBRESOURCE_DATA measured{&kMeasuredExposure, sizeof(float), 0};
    textures.exposure =
        CreateSizedTexture(device, {1, 1, DXGI_FORMAT_R32_FLOAT, D3D11_BIND_SHADER_RESOURCE, &measured});
    ImageSpaceConstants imageSpace{};
    imageSpace.values[1] = kExposureBounds;
    textures.imageSpace = CreateConstantBuffer(device, imageSpace);
    return textures;
}

// The tone map's bounded exposure times the scene exposure, in the shader's precision.
[[nodiscard]] double GameExposure(float sceneExposure)
{
    const float exposure = std::clamp(kExposureBounds.blue / (0.00100000005F + kMeasuredExposure),
        kExposureBounds.green, kExposureBounds.red);
    return static_cast<double>(exposure * sceneExposure);
}

[[nodiscard]] ComPtr<ID3D11Buffer> CreatePassConstants(
    ID3D11Device& device, const CpuSettings& settings, float sceneExposure, float reachBlend = 1.0F)
{
    const fo4hdr::LocalToneMappingConstants constants{.sceneExposure = sceneExposure,
        .highlightExposureEv = static_cast<float>(settings.highlightExposureEv),
        .shadowExposureEv = static_cast<float>(settings.shadowExposureEv),
        .strength = static_cast<float>(settings.strength),
        .reachBlend = reachBlend,
        .highlightWeight = static_cast<float>(settings.highlightWeight)};
    return CreateConstantBuffer(device, constants);
}

[[nodiscard]] std::vector<float> ReadPlane(ID3D11DeviceContext& context, const Texture& texture, Extent size)
{
    return ReadTexels<float>(context, texture.texture.Get(), size);
}

// A frame the passes ran: its base, its settings and the reach its exposures used.
struct FusionFrame
{
    const LocalToneMappingPlane& base;
    const CpuSettings& settings;
    const LocalToneMappingBrackets& reach;
};

// The base, level-0 exposures, weights and fused value, and the gain against the model.
void CheckFusionImages(ID3D11DeviceContext& context, FusionImages& images, const FusionFrame& frame)
{
    const auto& base = frame.base;
    const auto constants = CpuConstants{};
    auto settings = frame.settings;
    settings.shadowExposureEv = std::min(settings.shadowExposureEv, frame.reach.shadowEv);
    const auto reach = LocalToneMappingHighlightReach(frame.reach, base.Size(), LocalToneMappingBracketConstants{});
    const auto exposures = LocalToneMappingExposures(base, settings, constants, &reach);
    const auto weights = LocalToneMappingWeights(exposures, constants);
    const auto fused = LocalToneMappingFuse(exposures, weights, constants);
    const auto size = images.sizes[0];
    const auto gpuBase = ReadPlane(context, images.base, size);
    const auto gpuExposures = ReadTexels<Half4>(context, images.exposures[0].texture.Get(), size);
    const auto gpuWeights = ReadTexels<Half4>(context, images.weights[0].texture.Get(), size);
    const auto gpuFused = ReadPlane(context, images.fused[0], size);
    Worst baseError{"base (relative)", 1.0e-5};
    Worst exposureError{"exposures", 1.0e-3};
    Worst weightError{"weights", 1.0e-3};
    Worst fusedError{"fused", 1.0e-3};
    for (std::size_t index = 0; index < gpuBase.size(); ++index)
    {
        const double scale = std::max(base.values[index], 1.0e-6);
        baseError.Add(gpuBase[index] / scale, base.values[index] / scale);
        for (std::size_t k = 0; k < 3; ++k)
        {
            exposureError.Add(Binary16ToFloat(gpuExposures[index][k]), exposures[k].values[index]);
            weightError.Add(Binary16ToFloat(gpuWeights[index][k]), weights[k].values[index]);
        }
        fusedError.Add(gpuFused[index], fused.values[index]);
    }
    FO4HDR_WARP_CHECK(baseError.Within() && exposureError.Within());
    FO4HDR_WARP_CHECK(weightError.Within() && fusedError.Within());
}

// The model's frame for the base the passes read.
struct FusionExpectation
{
    const LocalToneMappingFrame& expected;
    const LocalToneMappingPlane& base;
};

// The log gain and the fit, as the gain each base texel applies to itself.
void CheckFusionGain(ID3D11DeviceContext& context, const FusionImages& images, const FusionExpectation& check)
{
    const auto& [expected, base] = check;
    const auto size = images.sizes[0];
    const auto gpuGain = ReadPlane(context, images.logGain, size);
    const auto gpuFit = ReadTexels<std::array<float, 2>>(context, images.coefficients.texture.Get(), size);
    Worst gainError{"log gain (EV)", 0.02};
    Worst appliedError{"fitted gain (EV)", 0.03};
    Worst slopeError{"slope", 0.01};
    for (std::size_t index = 0; index < gpuGain.size(); ++index)
    {
        FO4HDR_WARP_CHECK(std::isfinite(gpuGain[index]));
        gainError.Add(gpuGain[index], expected.logGain.values[index]);
        const double guide = std::log2(std::max(base.values[index], 5.9604644775390625e-08));
        const double a = expected.coefficients.a.values[index];
        const double b = expected.coefficients.b.values[index];
        appliedError.Add(gpuFit[index][0] * guide + gpuFit[index][1], a * guide + b);
        slopeError.Add(gpuFit[index][0], a);
    }
    FO4HDR_WARP_CHECK(gainError.Within() && appliedError.Within() && slopeError.Within());
}

// The reach the measure pass stored against the model's.
void CheckBrackets(ID3D11DeviceContext& context, const FusionImages& images, const LocalToneMappingBrackets& expected)
{
    const auto tiles = images.tileCount;
    const auto reach = ReadTexels<float>(context, images.brackets.texture.Get(), {tiles[0], tiles[1] + 1U});
    const auto count = static_cast<std::size_t>(tiles[0]) * tiles[1];
    FO4HDR_WARP_CHECK(expected.highlightEv.values.size() == count);
    Worst error{"bracket reach (EV)", 1.0e-3};
    error.Add(reach[count], expected.shadowEv);
    for (std::size_t tile = 0; tile < count; ++tile) error.Add(reach[tile], expected.highlightEv.values[tile]);
    FO4HDR_WARP_CHECK(error.Within());
}

// The regions the guide pass recorded against the model's: every bin's count exactly, for
// regions well inside their bins, and each tile's brightest region as float bits.
void CheckStatistics(ID3D11DeviceContext& context, const FusionImages& images, const LocalToneMappingPlane& base)
{
    const LocalToneMappingBracketConstants constants;
    FO4HDR_WARP_CHECK(constants.bins == static_cast<int>(fo4hdr::kLocalToneMappingBins));
    const auto expected = LocalToneMappingRecordRegions(base, constants);
    const auto texels = ReadTexels<std::uint32_t>(
        context, images.statistics.texture.Get(), {fo4hdr::kLocalToneMappingBins, 1U});
    FO4HDR_WARP_CHECK(std::equal(expected.counts.begin(), expected.counts.end(), texels.begin(),
        [](int count, std::uint32_t texel) { return static_cast<std::uint32_t>(count) == texel; }));
    const auto tiles = ReadTexels<std::uint32_t>(context, images.tiles.texture.Get(), images.tileCount);
    FO4HDR_WARP_CHECK(tiles.size() == expected.brightest.values.size());
    Worst brightest{"brightest region per tile (relative)", 1.0e-5};
    for (std::size_t tile = 0; tile < tiles.size(); ++tile)
        brightest.Add(std::bit_cast<float>(tiles[tile]) / expected.brightest.values[tile], 1.0);
    FO4HDR_WARP_CHECK(brightest.Within());
}

// Each compute pass against the double-precision model. The stage keeps no history, so a
// later frame's gain is its own scene's alone.
void VerifyLocalToneMappingPasses(Device& device)
{
    auto& gpu = *device.device.Get();
    auto& context = *device.context.Get();
    const auto scene = MakeSyntheticScene();
    const auto textures = CreateSceneTextures(gpu, scene);
    const FusionShaders shaders(gpu);
    auto images = CreateFusionImages(gpu, kSceneWidth, kSceneHeight);
    FO4HDR_WARP_CHECK(images.sizes.size() == 2);
    const CpuSettings settings;
    const auto constants = CreatePassConstants(gpu, settings, 1.25F);
    FusionInputs inputs{textures.scene.srv.Get(), textures.exposure.srv.Get(), textures.tag.srv.Get(),
        textures.imageSpace.Get(), constants.Get()};
    RunFusion(context, shaders, images, inputs);
    const auto base = LocalToneMappingBase({scene.reference, {kSceneWidth, kSceneHeight}}, GameExposure(1.25F));
    const auto full = FullReach(base);
    const auto first = AtReach(base, settings, full);
    CheckFusionImages(context, images, {base, settings, full});
    CheckFusionGain(context, images, {first, base});
    const auto measured = MeasuredReach(base, settings);
    CheckBrackets(context, images, measured);

    const auto brighter = CreatePassConstants(gpu, settings, 2.5F);
    inputs.constants = brighter.Get();
    RunFusion(context, shaders, images, inputs);
    const auto doubled = LocalToneMappingBase({scene.reference, {kSceneWidth, kSceneHeight}}, GameExposure(2.5F));
    const auto second = AtReach(doubled, settings, measured);
    CheckFusionGain(context, images, {second, doubled});
    // A stop brighter, the gain moves well past its tolerance, so any carried over would show.
    const double change = LargestChange(first.logGain.values, second.logGain.values);
    if (change <= 0.1) std::cerr << "Local Tone Mapping gain moved only " << change << " EV between frames\n";
    FO4HDR_WARP_CHECK(change > 0.1);

    // At half the highlight weight each pull-down halves and each lift stays, at the reach
    // the brighter frame measured.
    const auto brighterReach = MeasuredReach(doubled, settings);
    auto halfPull = settings;
    halfPull.highlightWeight = 0.5;
    const auto weighted = CreatePassConstants(gpu, halfPull, 1.25F);
    inputs.constants = weighted.Get();
    RunFusion(context, shaders, images, inputs);
    const auto third = AtReach(base, halfPull, brighterReach);
    CheckFusionGain(context, images, {third, base});
    const double halved =
        LargestChange(AtReach(base, settings, brighterReach).logGain.values, third.logGain.values);
    if (halved <= 0.1) std::cerr << "Local Tone Mapping half weight moved the gain only " << halved << " EV\n";
    FO4HDR_WARP_CHECK(halved > 0.1);
}

// The guide block follows the scene's height so the base holds about 360 rows, and a guide
// pass of another block side matches the model on the same scene.
static_assert(fo4hdr::LocalToneMappingBlock(720) == 2 && fo4hdr::LocalToneMappingBlock(1080) == 3);
static_assert(fo4hdr::LocalToneMappingBlock(1440) == 4 && fo4hdr::LocalToneMappingBlock(2160) == 6);
static_assert(fo4hdr::LocalToneMappingBlock(1) == 1 && fo4hdr::LocalToneMappingBlock(4320) == 8);

void VerifyLocalToneMappingBlocks(Device& device)
{
    constexpr UINT kBlock = 3;
    auto& gpu = *device.device.Get();
    auto& context = *device.context.Get();
    const auto scene = MakeSyntheticScene();
    const auto textures = CreateSceneTextures(gpu, scene);
    const FusionShaders shaders(gpu, kBlock);
    auto images = CreateFusionImages(gpu, kSceneWidth, kSceneHeight, kBlock);
    const CpuSettings settings;
    const auto constants = CreatePassConstants(gpu, settings, 1.25F);
    const FusionInputs inputs{textures.scene.srv.Get(), textures.exposure.srv.Get(), textures.tag.srv.Get(),
        textures.imageSpace.Get(), constants.Get()};
    RunFusion(context, shaders, images, inputs);
    const auto base =
        LocalToneMappingBase({scene.reference, {kSceneWidth, kSceneHeight}, kBlock}, GameExposure(1.25F));
    FO4HDR_WARP_CHECK(images.sizes[0] == (Extent{static_cast<UINT>(base.width), static_cast<UINT>(base.height)}));
    const auto full = FullReach(base);
    CheckFusionImages(context, images, {base, settings, full});
    CheckFusionGain(context, images, {AtReach(base, settings, full), base});
    CheckStatistics(context, images, base);
    CheckBrackets(context, images, MeasuredReach(base, settings));
}

// The bracket scene's stops from mid grey: a dark band 2.9 stops under it whose first eight
// regions sit 3.6 under, so its darkest 2% spans two bins, one region 2.3 stops over it, and
// the rest just over it. Each region holds one value, well inside its eighth-stop bin.
[[nodiscard]] double BracketStops(UINT x, UINT y)
{
    constexpr PixelRect kDarker{0, 0, 64, 8};
    constexpr PixelRect kBright{80, 80, 88, 88};
    if (kDarker.Contains(x, y)) return -3.6;
    if (y < 16) return -2.9;
    return kBright.Contains(x, y) ? 2.3 : 0.1;
}

// A grey scene whose base, after the game's exposure, is base(x, y).
template <class Base>
[[nodiscard]] SyntheticScene MakeGreyScene(double exposure, Base base)
{
    SyntheticScene scene;
    const auto count = static_cast<std::size_t>(kSceneWidth) * kSceneHeight;
    scene.pixels.resize(count);
    scene.tags.assign(count, 0xff000000U);
    for (UINT y = 0; y < kSceneHeight; ++y)
        for (UINT x = 0; x < kSceneWidth; ++x)
        {
            const auto value = static_cast<float>(base(x, y) / exposure);
            scene.pixels[static_cast<std::size_t>(y) * kSceneWidth + x] = {value, value, value, 1.0F};
        }
    for (const auto& pixel : scene.pixels) scene.reference.push_back({pixel.red, pixel.green, pixel.blue, 1.0});
    return scene;
}

// The measure pass's regions and reach against the model's, and the next frame's exposures
// taking it: the shadow reach past the setting is capped at it, the highlight reach of 1.8 EV
// is not. A frame inside the band at a blend of a half then moves the reach halfway to its
// own closed one, from its own regions alone, and the next frame's exposures take that.
void VerifyLocalToneMappingBrackets(Device& device)
{
    auto& gpu = *device.device.Get();
    auto& context = *device.context.Get();
    const double exposure = GameExposure(1.0F);
    const auto scene = MakeGreyScene(exposure, [](UINT x, UINT y) { return 0.18 * std::exp2(BracketStops(x, y)); });
    const auto textures = CreateSceneTextures(gpu, scene);
    const FusionShaders shaders(gpu);
    auto images = CreateFusionImages(gpu, kSceneWidth, kSceneHeight);
    const CpuSettings settings;
    const auto constants = CreatePassConstants(gpu, settings, 1.0F);
    FusionInputs inputs{textures.scene.srv.Get(), textures.exposure.srv.Get(), textures.tag.srv.Get(),
        textures.imageSpace.Get(), constants.Get()};
    RunFusion(context, shaders, images, inputs);
    const auto base = LocalToneMappingBase({scene.reference, {kSceneWidth, kSceneHeight}}, exposure);
    CheckStatistics(context, images, base);
    const LocalToneMappingBracketConstants limits;
    const auto open = MeasuredReach(base, {0.5, limits.maxShadowEv, limits.maxHighlightEv});
    const double brightest = LargestMove(open.highlightEv);
    FO4HDR_WARP_CHECK(open.shadowEv > 2.0 && brightest > 1.7 && brightest < 1.9);
    const auto stored = MeasuredReach(base, settings);
    CheckBrackets(context, images, stored);
    RunFusion(context, shaders, images, inputs);
    CheckFusionImages(context, images, {base, settings, stored});
    CheckFusionGain(context, images, {AtReach(base, settings, stored), base});

    // Regions left over from the frames before would hold the reach where it was.
    const auto band = MakeGreyScene(exposure, [](UINT x, UINT) { return 0.15 + 0.07 * x / (kSceneWidth - 1.0); });
    const auto bandTextures = CreateSceneTextures(gpu, band);
    const auto halfway = CreatePassConstants(gpu, settings, 1.0F, 0.5F);
    inputs.scene = bandTextures.scene.srv.Get();
    inputs.constants = halfway.Get();
    RunFusion(context, shaders, images, inputs);
    const auto bandBase = LocalToneMappingBase({band.reference, {kSceneWidth, kSceneHeight}}, exposure);
    const auto followed = LocalToneMappingFollowReach(stored, MeasuredReach(bandBase, settings), 0.5);
    CheckBrackets(context, images, followed);
    inputs.constants = constants.Get();
    RunFusion(context, shaders, images, inputs);
    CheckFusionImages(context, images, {bandBase, settings, followed});
    CheckFusionGain(context, images, {AtReach(bandBase, settings, followed), bandBase});
}

}  // namespace
}  // namespace fo4hdr::tests::gpu

namespace fo4hdr::tests::gpu {
namespace {

// The scene the tone-map programs draw: black, signed, near black (where the gain fades),
// grey, colour, past the HDR bound once doubled, tagged, and dim blue.
constexpr std::array<Float4, kWidth> kApplyScene{{
    {0.0F, 0.0F, 0.0F, 1.0F},
    {-0.5F, 0.25F, -0.125F, 1.0F},
    {1.0e-4F, 1.0e-4F, 1.0e-4F, 1.0F},
    {0.18F, 0.18F, 0.18F, 1.0F},
    {4.0F, 0.5F, 0.125F, 1.0F},
    {40000.0F, 20000.0F, 10000.0F, 1.0F},
    {2.0F, 1.0F, 0.5F, 1.0F},
    {0.02F, 0.05F, 0.3F, 1.0F},
}};
constexpr std::size_t kTaggedPixel = 6;

using Pixels = std::array<Float4, kWidth>;

struct ApplyProgram
{
    const char* name;
    ComPtr<ID3D11PixelShader> production;
    ComPtr<ID3D11PixelShader> stageless;
    // New A and New B read the scene at t0 and bloom at t1.
    bool newLayout;
};

struct ApplyDraw
{
    ComPtr<ID3D11VertexShader> vertexShader;
    ComPtr<ID3D11SamplerState> point, linear;
    Texture bloom, exposure, tag, output;
    ComPtr<ID3D11Buffer> imageSpace, toneMap;

    explicit ApplyDraw(ID3D11Device& device) :
        vertexShader(CreateVertexShader(device, generated::test::kFullscreenVs)),
        point(CreateClampPointSampler(device)), linear(CreateClampLinearSampler(device))
    {
        const auto zero = MakeFp16Pixels(UniformPixels({}));
        const D3D11_SUBRESOURCE_DATA zeroData{zero.data(), static_cast<UINT>(sizeof(zero)), 0};
        bloom = CreateTexture(device, DXGI_FORMAT_R16G16B16A16_FLOAT, D3D11_BIND_SHADER_RESOURCE, &zeroData);
        const auto one = MakeFp16Pixels(UniformPixels({1.0F, 1.0F, 1.0F, 1.0F}));
        const D3D11_SUBRESOURCE_DATA oneData{one.data(), static_cast<UINT>(sizeof(one)), 0};
        exposure = CreateTexture(device, DXGI_FORMAT_R16G16B16A16_FLOAT, D3D11_BIND_SHADER_RESOURCE, &oneData);
        std::array<std::uint32_t, kWidth> tags{};
        tags.fill(0xff000000U);
        tags[kTaggedPixel] = 0x04000000U;
        const D3D11_SUBRESOURCE_DATA tagData{tags.data(), static_cast<UINT>(sizeof(tags)), 0};
        tag = CreateTexture(device, DXGI_FORMAT_R8G8B8A8_UNORM, D3D11_BIND_SHADER_RESOURCE, &tagData);
        output = CreateTexture(device, DXGI_FORMAT_R32G32B32A32_FLOAT, D3D11_BIND_RENDER_TARGET);
        // Exposure 1, and a scene filter that changes nothing.
        ImageSpaceConstantsWithFinalAffine values{};
        values.values[1] = {100.0F, 0.0F, 1.001F, 0.0F};
        values.values[2] = {1.0F, 0.0F, 1.0F, 1.0F};
        imageSpace = CreateConstantBuffer(device, values);
        toneMap = CreateConstantBuffer(device,
            ToneMapConstants{0U, 1000.0F, kReferenceWhiteNits, kReferenceWhiteNits, 1.0F, kReferenceWhiteNits, 0.0F,
                0.0F});
    }

    // One program, the scene it reads and the coefficients at t10, if any.
    struct Inputs
    {
        ID3D11PixelShader* shader;
        ID3D11ShaderResourceView* scene;
        ID3D11ShaderResourceView* coefficients;
    };

    [[nodiscard]] Pixels Draw(Device& device, const ApplyProgram& program, const Inputs& inputs)
    {
        std::array<ID3D11ShaderResourceView*, kLocalToneMappingSlot + 1> resources{};
        resources[program.newLayout ? 0 : 1] = inputs.scene;
        resources[program.newLayout ? 1 : 0] = bloom.srv.Get();
        resources[2] = exposure.srv.Get();
        resources[3] = tag.srv.Get();
        resources[kLocalToneMappingSlot] = inputs.coefficients;
        const std::array samplers{point.Get(), point.Get(), point.Get(), point.Get(), linear.Get()};
        ID3D11RenderTargetView* targets[]{output.rtv.Get()};
        DrawFullscreen(*device.context.Get(),
            {vertexShader.Get(), inputs.shader, imageSpace.Get(), toneMap.Get(), resources.data(),
                static_cast<UINT>(resources.size()), samplers.data(), static_cast<UINT>(samplers.size()), targets, 1});
        ID3D11ShaderResourceView* none{};
        device.context->PSSetShaderResources(kLocalToneMappingSlot, 1, &none);
        Pixels pixels{};
        const auto texels = ReadTexels<Float4>(*device.context.Get(), output.texture.Get(), {kWidth, kHeight});
        std::ranges::copy(texels, pixels.begin());
        return pixels;
    }
};

[[nodiscard]] Texture CreatePixels(ID3D11Device& device, const Pixels& pixels)
{
    const D3D11_SUBRESOURCE_DATA data{pixels.data(), static_cast<UINT>(sizeof(pixels)), 0};
    return CreateTexture(device, DXGI_FORMAT_R32G32B32A32_FLOAT, D3D11_BIND_SHADER_RESOURCE, &data);
}

[[nodiscard]] Texture CreateCoefficients(ID3D11Device& device, float a, float b)
{
    std::array<std::array<float, 2>, kWidth> texels{};
    texels.fill({a, b});
    const D3D11_SUBRESOURCE_DATA data{texels.data(), static_cast<UINT>(sizeof(texels)), 0};
    return CreateSizedTexture(device, {kWidth, kHeight, DXGI_FORMAT_R32G32_FLOAT, D3D11_BIND_SHADER_RESOURCE, &data});
}

[[nodiscard]] bool SameBits(const Pixels& actual, const Pixels& expected)
{
    return std::memcmp(actual.data(), expected.data(), sizeof(Pixels)) == 0;
}

[[nodiscard]] bool Near(const Float4& actual, const Float4& expected)
{
    const std::array pairs{std::array{actual.red, expected.red}, std::array{actual.green, expected.green},
        std::array{actual.blue, expected.blue}};
    return std::ranges::all_of(pairs, [](const auto& pair) {
        return std::abs(pair[0] - pair[1]) <= 1.0e-5F * std::max(std::abs(pair[1]), 1.0e-3F);
    });
}

// Each pixel's gain for (a, b) = (0, 1): 2, faded toward 1 near black.
[[nodiscard]] std::array<double, kWidth> ApplyGains()
{
    std::array<double, kWidth> gains{};
    for (std::size_t index = 0; index < kWidth; ++index)
    {
        const auto& pixel = kApplyScene[index];
        gains[index] = LocalToneMappingPixelGain(
            LocalToneMappingLuminance({pixel.red, pixel.green, pixel.blue}), {0.0, 1.0}, CpuConstants{});
    }
    return gains;
}

// The scene times each pixel's gain, the tagged pixel as it is.
[[nodiscard]] Pixels ScaledScene()
{
    const auto gains = ApplyGains();
    Pixels scaled = kApplyScene;
    for (std::size_t index = 0; index < kWidth; ++index)
    {
        if (index == kTaggedPixel) continue;
        const auto gain = static_cast<float>(gains[index]);
        scaled[index] = {kApplyScene[index].red * gain, kApplyScene[index].green * gain,
            kApplyScene[index].blue * gain, 1.0F};
    }
    return scaled;
}

[[nodiscard]] bool PixelMatches(const Float4& actual, const Float4& expected, bool exact)
{
    if (exact) return std::memcmp(&actual, &expected, sizeof(Float4)) == 0;
    return Near(actual, expected);
}

// The draw with (0, 1) against the draw without the stage of the scaled scene: bit for bit
// where the gain is 2, closely where it fades, and the tagged pixel as the plain draw.
[[nodiscard]] bool AppliedMatches(const Pixels& applied, const Pixels& scaled, const Pixels& plain)
{
    const auto gains = ApplyGains();
    bool matches = true;
    for (std::size_t index = 0; index < kWidth; ++index)
    {
        const bool tagged = index == kTaggedPixel;
        const auto& expected = tagged ? plain[index] : scaled[index];
        matches = PixelMatches(applied[index], expected, tagged || gains[index] == 2.0) && matches;
    }
    return matches;
}

// With no coefficients or zero ones each program draws exactly what it draws without the
// stage, black and signed pixels included. With (0, 1) it draws what the program without
// the stage draws from the scene times each pixel's gain.
void CheckApplyProgram(Device& device, ApplyDraw& draw, const ApplyProgram& program)
{
    auto& gpu = *device.device.Get();
    const auto scene = CreatePixels(gpu, kApplyScene);
    const auto scaled = CreatePixels(gpu, ScaledScene());
    const auto zero = CreateCoefficients(gpu, 0.0F, 0.0F);
    const auto two = CreateCoefficients(gpu, 0.0F, 1.0F);
    auto* production = program.production.Get();
    const auto plain = draw.Draw(device, program, {program.stageless.Get(), scene.srv.Get(), nullptr});
    const bool unbound = SameBits(draw.Draw(device, program, {production, scene.srv.Get(), nullptr}), plain);
    const bool zeroed = SameBits(draw.Draw(device, program, {production, scene.srv.Get(), zero.srv.Get()}), plain);
    const bool applied = AppliedMatches(draw.Draw(device, program, {production, scene.srv.Get(), two.srv.Get()}),
        draw.Draw(device, program, {program.stageless.Get(), scaled.srv.Get(), nullptr}), plain);
    const std::array results{unbound, zeroed, applied};
    const bool passed = std::ranges::all_of(results, [](bool value) { return value; });
    if (!passed)
        std::cerr << "Local Tone Mapping in " << program.name << ": unbound=" << unbound << " zero=" << zeroed
                  << " applied=" << applied << '\n';
    FO4HDR_WARP_CHECK(passed);
}

void VerifyLocalToneMappingApply(Device& device)
{
    auto& gpu = *device.device.Get();
    ApplyDraw draw(gpu);
    const std::array programs{
        ApplyProgram{"ToneMapA", CreatePixelShader(gpu, generated::kToneMapA),
            CreatePixelShader(gpu, generated::test::kToneMapAWithoutLocalToneMapping), false},
        ApplyProgram{"ToneMapNewB", CreatePixelShader(gpu, generated::kToneMapNewB),
            CreatePixelShader(gpu, generated::test::kToneMapNewBWithoutLocalToneMapping), true},
        ApplyProgram{"ToneMapASdr", CreatePixelShader(gpu, generated::kToneMapASdr),
            CreatePixelShader(gpu, generated::test::kToneMapASdrWithoutLocalToneMapping), false},
        ApplyProgram{"ToneMapNewBSdr", CreatePixelShader(gpu, generated::kToneMapNewBSdr),
            CreatePixelShader(gpu, generated::test::kToneMapNewBSdrWithoutLocalToneMapping), true}};
    for (const auto& program : programs) CheckApplyProgram(device, draw, program);
}

}  // namespace
}  // namespace fo4hdr::tests::gpu

namespace fo4hdr::tests::gpu {
namespace {

constexpr std::string_view kActive{"Active."};
constexpr std::string_view kLocked{
    "The developer exposure lock holds the exposure, so Local Tone Mapping is paused."};
constexpr std::string_view kInputs{
    "This tone map's inputs are not the game's usual ones, so Local Tone Mapping is paused."};

[[nodiscard]] bool StatusIs(std::string_view text)
{
    return g_localToneMappingStatus.text != nullptr && text == g_localToneMappingStatus.text;
}

// What the hooked draw forwards to the device at t10 and s4.
struct LocalToneMappingDrawProbe
{
    ContextRecord& record;
    Draw next;
    ComPtr<ID3D11PixelShader> shader;
    ComPtr<ID3D11ShaderResourceView> view;
    ComPtr<ID3D11SamplerState> sampler;
    UINT calls{};
    static inline thread_local LocalToneMappingDrawProbe* active{};

    explicit LocalToneMappingDrawProbe(ContextRecord& observation) : record(observation), next(record.nextDraw)
    {
        FO4HDR_WARP_CHECK(active == nullptr);
        active = this;
        record.nextDraw = Invoke;
    }
    ~LocalToneMappingDrawProbe()
    {
        record.nextDraw = next;
        active = nullptr;
    }
    LocalToneMappingDrawProbe(const LocalToneMappingDrawProbe&) = delete;
    LocalToneMappingDrawProbe& operator=(const LocalToneMappingDrawProbe&) = delete;

    static void STDMETHODCALLTYPE Invoke(ID3D11DeviceContext* context, UINT count, UINT start)
    {
        auto& probe = *active;
        probe.shader.Reset();
        probe.view.Reset();
        probe.sampler.Reset();
        context->PSGetShader(&probe.shader, nullptr, nullptr);
        context->PSGetShaderResources(kLocalToneMappingSlot, 1, &probe.view);
        context->PSGetSamplers(kLocalToneMappingSamplerSlot, 1, &probe.sampler);
        ++probe.calls;
        probe.next(context, count, start);
    }

    [[nodiscard]] bool Bound() const
    {
        return calls == 1 && view && view.Get() == g_localToneMapping.coefficients.srv.Get() &&
            sampler.Get() == g_localToneMapping.sampler.Get();
    }
    [[nodiscard]] bool Unbound() const { return calls == 1 && !view && !sampler; }
};

constexpr std::array<Float4, kWidth> kDrawScene{{
    {0.002F, 0.002F, 0.002F, 1.0F},
    {0.01F, 0.008F, 0.006F, 1.0F},
    {0.05F, 0.05F, 0.05F, 1.0F},
    {0.18F, 0.18F, 0.18F, 1.0F},
    {1.0F, 0.9F, 0.8F, 1.0F},
    {3.0F, 3.0F, 3.0F, 1.0F},
    {8.0F, 6.0F, 4.0F, 1.0F},
    {20.0F, 20.0F, 20.0F, 1.0F},
}};
// Both exposures may reach their furthest, so the full reach of a frame not yet measured and
// the reach measured from this scene give different gains.
constexpr CpuSettings kDrawSettings{
    0.5, kMaximumLocalToneMappingShadowExposureEv, kMaximumLocalToneMappingHighlightExposureEv};

// A production tone map in a hooked context, with the game's inputs bound, and a
// sentinel in every slot the stage borrows.
struct LocalToneMappingDrawFixture : SharedPresentationContextFixture
{
    LocalToneMappingResources savedResources{g_localToneMapping};
    StatusMessage savedStatus{g_localToneMappingStatus};
    DeveloperExposureResources savedExposure{g_developerExposure};
    ComPtr<ID3D11Buffer> nativeConstants, imageSpace, computeConstants, computeRange;
    Texture scene, greyScene, smallScene, exposure, tag, sentinel;
    ComPtr<ID3D11SamplerState> sentinelSampler;

    explicit LocalToneMappingDrawFixture(Device& source) : SharedPresentationContextFixture(source)
    {
        BindHud();
        PrepareObservedProductionBindings(device);
        // The production replacements draw only while the display takes HDR.
        g_presentation.colorDomainGeneration = g_evidence.resourceGeneration.load();
        PublishActiveDisplay(nullptr, 1);
        g_observedPresentThread = GetCurrentThreadId();
        g_activeSettings.localToneMapping = {true, 100.0 * kDrawSettings.strength, kDrawSettings.shadowExposureEv,
            kDrawSettings.highlightExposureEv};
        auto& gpu = *device.device.Get();
        nativeConstants = CreateConstantBuffer(gpu, OperatorConstants{});
        ImageSpaceConstants values{};
        values.values[1] = kExposureBounds;
        values.values[2] = {1.0F, 0.0F, 1.0F, 1.0F};
        imageSpace = CreateConstantBuffer(gpu, values);
        computeConstants = CreateConstantBuffer(gpu, values);
        computeRange = CreateConstantBuffer(gpu, std::array<ImageSpaceConstants, 8>{});
        scene = CreatePixels(gpu, kDrawScene);
        // Mid grey after the game's exposure.
        greyScene = CreatePixels(gpu, UniformPixels({0.25F, 0.25F, 0.25F, 1.0F}));
        smallScene = CreateSizedTexture(gpu, {kWidth / 2, kHeight, DXGI_FORMAT_R16G16B16A16_FLOAT,
            D3D11_BIND_SHADER_RESOURCE});
        const D3D11_SUBRESOURCE_DATA measured{&kMeasuredExposure, sizeof(float), 0};
        exposure = CreateSizedTexture(gpu, {1, 1, DXGI_FORMAT_R32_FLOAT, D3D11_BIND_SHADER_RESOURCE, &measured});
        tag = CreateTexture(gpu, DXGI_FORMAT_R16G16B16A16_FLOAT, D3D11_BIND_SHADER_RESOURCE);
        sentinel = CreateTexture(gpu, DXGI_FORMAT_R16G16B16A16_FLOAT, D3D11_BIND_SHADER_RESOURCE);
        sentinelSampler = CreateClampPointSampler(gpu);
    }

    ~LocalToneMappingDrawFixture()
    {
        ResetShaderRegistry();
        g_developerExposure = savedExposure;
        g_localToneMapping = savedResources;
        g_localToneMappingStatus = savedStatus;
    }

    LocalToneMappingDrawFixture(const LocalToneMappingDrawFixture&) = delete;
    LocalToneMappingDrawFixture& operator=(const LocalToneMappingDrawFixture&) = delete;

    void Commit()
    {
        CommitLocalToneMappingAtEndPresent(device.device.Get(), g_activeSettings, {kWidth, kHeight}, g_frame);
    }

    // The next frame, with the heartbeat production draws need.
    static void NextFrame()
    {
        ++g_frame;
        g_heartbeat.BeginFrame(g_evidence.resourceGeneration.load(), g_frame);
    }

    void BindScene(ID3D11ShaderResourceView* view)
    {
        device.context->PSSetShaderResources(1, 1, &view);
    }

    // Tone map A with its scene at t1, the measured exposure at t2, the tag at t3 and the
    // ImageSpace constants at b2, drawn to the screen-sized proxy.
    void BindToneMap()
    {
        CreatedShaderIdentity identity{.descriptor = FindShaderDescriptor(RenoDxShaderPass::toneMapA)};
        auto* shader = hudShader.Get();
        identity.Register(S_OK, &shader);
        auto* target = proxy.rtv.Get();
        device.context->OMSetRenderTargets(1, &target, nullptr);
        device.context->PSSetShader(shader, nullptr, 0);
        const std::array constants{imageSpace.Get(), nativeConstants.Get()};
        device.context->PSSetConstantBuffers(2, 1, &constants[0]);
        device.context->PSSetConstantBuffers(kProductionOperatorConstantSlot, 1, &constants[1]);
        const std::array inputs{scene.srv.Get(), exposure.srv.Get(), tag.srv.Get()};
        device.context->PSSetShaderResources(1, static_cast<UINT>(inputs.size()), inputs.data());
        FO4HDR_WARP_CHECK(record->currentReplacementActive);
    }

    // The game's own state in every slot the stage borrows: t10 and s4, and compute's
    // shader inputs, outputs and constants, with a D3D11.1 range at b2.
    void BindSentinels()
    {
        auto* view = sentinel.srv.Get();
        auto* sampler = sentinelSampler.Get();
        device.context->PSSetShaderResources(kLocalToneMappingSlot, 1, &view);
        device.context->PSSetSamplers(kLocalToneMappingSamplerSlot, 1, &sampler);
        device.context->CSSetShaderResources(0, 1, &view);
        auto* constants = computeConstants.Get();
        device.context->CSSetConstantBuffers(0, 1, &constants);
        auto* range = computeRange.Get();
        constexpr UINT first = 16;
        constexpr UINT count = 16;
        g_rendererDevice.activeContext1->CSSetConstantBuffers1(2, 1, &range, &first, &count);
    }

    void CheckSentinels()
    {
        ComPtr<ID3D11ShaderResourceView> view, computeView;
        ComPtr<ID3D11SamplerState> sampler;
        device.context->PSGetShaderResources(kLocalToneMappingSlot, 1, &view);
        device.context->PSGetSamplers(kLocalToneMappingSamplerSlot, 1, &sampler);
        device.context->CSGetShaderResources(0, 1, &computeView);
        FO4HDR_WARP_CHECK(view.Get() == sentinel.srv.Get() && sampler.Get() == sentinelSampler.Get());
        FO4HDR_WARP_CHECK(computeView.Get() == sentinel.srv.Get());
        ComPtr<ID3D11Buffer> constants, range;
        UINT first{};
        UINT count{};
        device.context->CSGetConstantBuffers(0, 1, &constants);
        g_rendererDevice.activeContext1->CSGetConstantBuffers1(2, 1, &range, &first, &count);
        FO4HDR_WARP_CHECK(constants.Get() == computeConstants.Get());
        FO4HDR_WARP_CHECK(range.Get() == computeRange.Get() && first == 16U && count == 16U);
        ComPtr<ID3D11ComputeShader> shader;
        device.context->CSGetShader(&shader, nullptr, nullptr);
        ComPtr<ID3D11UnorderedAccessView> unordered;
        device.context->CSGetUnorderedAccessViews(0, 1, &unordered);
        FO4HDR_WARP_CHECK(!shader && !unordered);
    }

    // One hooked draw, and what reached t10 and s4.
    [[nodiscard]] bool DrawBound()
    {
        LocalToneMappingDrawProbe probe(*record);
        device.context->Draw(3, 0);
        return probe.Bound();
    }
    [[nodiscard]] bool DrawUnbound()
    {
        LocalToneMappingDrawProbe probe(*record);
        device.context->Draw(3, 0);
        return probe.Unbound();
    }
    // Our program drew, and found nothing at t10 or s4.
    [[nodiscard]] bool DrawOursUnbound()
    {
        LocalToneMappingDrawProbe probe(*record);
        device.context->Draw(3, 0);
        return probe.shader.Get() == g_replacements.toneMapA.Get() && probe.Unbound();
    }
};

// The model's base of the hooked draw's 8x1 scene.
[[nodiscard]] LocalToneMappingPlane DrawBase()
{
    std::vector<LocalToneMappingInputPixel> pixels;
    for (const auto& pixel : kDrawScene) pixels.push_back({pixel.red, pixel.green, pixel.blue, 1.0});
    const auto block = static_cast<int>(fo4hdr::LocalToneMappingBlock(kHeight));
    return LocalToneMappingBase({pixels, {kWidth, kHeight}, block}, GameExposure(1.0F));
}

// The gain a fit (a, b) gives a base texel.
[[nodiscard]] double FittedGain(double a, double b, double base)
{
    return a * std::log2(std::max(base, 5.9604644775390625e-08)) + b;
}

// The gain the model's fit gives each base texel of the hooked draw's scene, at a reach and
// with the share of each pull-down the active HDR display keeps.
[[nodiscard]] std::vector<double> DrawGains(const LocalToneMappingBrackets& reach)
{
    const auto base = DrawBase();
    auto settings = kDrawSettings;
    settings.highlightWeight = fo4hdr::LocalToneMappingHighlightWeight(false, g_activeSettings.displayPeakNits);
    const auto frame = AtReach(base, settings, reach);
    std::vector<double> gains;
    for (std::size_t index = 0; index < base.values.size(); ++index)
        gains.push_back(
            FittedGain(frame.coefficients.a.values[index], frame.coefficients.b.values[index], base.values[index]));
    return gains;
}

// The coefficients of the frame's draw against the model's gains for its scene.
void CheckDrawCoefficients(LocalToneMappingDrawFixture& fixture, const std::vector<double>& expected)
{
    const auto base = DrawBase();
    const Extent size{static_cast<UINT>(base.width), static_cast<UINT>(base.height)};
    const auto fit = ReadTexels<std::array<float, 2>>(
        *fixture.device.context.Get(), g_localToneMapping.coefficients.texture.Get(), size);
    Worst error{"hooked fitted gain (EV)", 0.03};
    for (std::size_t index = 0; index < fit.size(); ++index)
        error.Add(FittedGain(fit[index][0], fit[index][1], base.values[index]), expected[index]);
    FO4HDR_WARP_CHECK(error.Within());
}

// The reach the renderer stored for the next frame: the shadow reach, and the largest of the
// tiles' highlight reaches.
struct StoredDrawReach
{
    float shadow;
    float highlight;
};

[[nodiscard]] StoredDrawReach StoredReach(LocalToneMappingDrawFixture& fixture)
{
    D3D11_TEXTURE2D_DESC description{};
    g_localToneMapping.brackets.texture->GetDesc(&description);
    const auto texels = ReadTexels<float>(*fixture.device.context.Get(),
        g_localToneMapping.brackets.texture.Get(), {description.Width, description.Height});
    const auto tiles = static_cast<std::ptrdiff_t>(description.Width) * (description.Height - 1U);
    return {texels[static_cast<std::size_t>(tiles)], *std::max_element(texels.begin(), texels.begin() + tiles)};
}

// No reach at all, as a frame inside the band measures.
[[nodiscard]] LocalToneMappingBrackets ClosedReach()
{
    return LocalToneMappingUniformReach(DrawBase().Size(), 0.0, 0.0, LocalToneMappingBracketConstants{});
}

// After a restart a grey frame's measurement replaces the reach, from its own regions alone.
// The next frame takes that closed reach, and its own measurement, a moment later, moves the
// reach only part of the way toward the scene's.
void CheckReachRestart(LocalToneMappingDrawFixture& fixture, double measuredHighlight)
{
    RestartLocalToneMappingReach();
    fixture.NextFrame();
    fixture.BindScene(fixture.greyScene.srv.Get());
    FO4HDR_WARP_CHECK(fixture.DrawBound());
    const auto closed = StoredReach(fixture);
    FO4HDR_WARP_CHECK(closed.shadow == 0.0F && closed.highlight == 0.0F);
    fixture.NextFrame();
    fixture.BindScene(fixture.scene.srv.Get());
    FO4HDR_WARP_CHECK(fixture.DrawBound());
    CheckDrawCoefficients(fixture, DrawGains(ClosedReach()));
    const auto followed = StoredReach(fixture);
    FO4HDR_WARP_CHECK(followed.highlight > 0.0F && followed.highlight < measuredHighlight - 1.0e-3);
}

// The frame's first full-screen tone map runs the stage and binds its coefficients for
// that draw alone; later draws that frame bind none; every borrowed slot returns. The
// first frame takes the full reach, the next the reach the first measured, and a restart
// lets the next measurement replace the reach. The developer lock, a scene of another size
// and Strength 0 each leave the draw without the stage, and turned back on it starts again
// from the full reach.
void VerifyLocalToneMappingDraw(Device& device)
{
    const auto full = DrawGains(FullReach(DrawBase()));
    const auto reach = MeasuredReach(DrawBase(), kDrawSettings);
    const auto measured = DrawGains(reach);
    // Each draw's gains tell the full reach from a closed one. At the default 1000-nit peak
    // the display keeps no pull-down and this scene's shadows reach their cap either way, so
    // the stored reach itself tells the measured one from the full one below.
    FO4HDR_WARP_CHECK(LargestChange(full, DrawGains(ClosedReach())) > 0.1);
    LocalToneMappingDrawFixture fixture(device);
    fixture.Commit();
    FO4HDR_WARP_CHECK(LocalToneMappingResourcesMatch(device.device.Get(), {kWidth, kHeight}));
    FO4HDR_WARP_CHECK(g_localToneMappingStatus.text == kLocalToneMappingWaitingStatus.text);
    fixture.BindToneMap();
    fixture.BindSentinels();
    FO4HDR_WARP_CHECK(fixture.DrawBound());
    fixture.CheckSentinels();
    FO4HDR_WARP_CHECK(StatusIs(kActive));
    CheckDrawCoefficients(fixture, full);
    // The first frame's measurement, from its own regions and under the settings' caps.
    const auto stored = StoredReach(fixture);
    FO4HDR_WARP_CHECK(std::abs(stored.shadow - reach.shadowEv) < 1.0e-3);
    FO4HDR_WARP_CHECK(std::abs(stored.highlight - LargestMove(reach.highlightEv)) < 1.0e-3 &&
        stored.highlight < kMaximumLocalToneMappingHighlightExposureEv - 0.1);
    FO4HDR_WARP_CHECK(fixture.DrawUnbound());
    fixture.CheckSentinels();
    // The next frame runs again, at the reach the first frame measured.
    fixture.NextFrame();
    FO4HDR_WARP_CHECK(fixture.DrawBound());
    CheckDrawCoefficients(fixture, measured);
    CheckReachRestart(fixture, LargestMove(reach.highlightEv));

    fixture.NextFrame();
    fixture.BindScene(fixture.smallScene.srv.Get());
    FO4HDR_WARP_CHECK(fixture.DrawUnbound() && StatusIs(kInputs));
    fixture.BindScene(fixture.scene.srv.Get());
    fixture.CheckSentinels();

    // The lock's held exposure draws with its own b13 and snapshot.
    fixture.NextFrame();
    auto& lock = g_developerExposure;
    lock.constants = fixture.nativeConstants;
    lock.srv = fixture.sentinel.srv;
    lock.state.Request(true);
    lock.state.Capture(g_frame, 1);
    lock.state.EndFrame(g_frame, 1, true);
    FO4HDR_WARP_CHECK(lock.state.Active() && fixture.DrawUnbound() && StatusIs(kLocked));
    lock.state.Reset();

    // A frame whose heartbeat has not begun draws our program with bypass settings; it
    // still reads t10, so the game's view there must not reach it.
    ++g_frame;
    FO4HDR_WARP_CHECK(fixture.DrawOursUnbound());
    fixture.CheckSentinels();

    g_activeSettings.localToneMapping.strengthPercent = 0.0;
    fixture.Commit();
    FO4HDR_WARP_CHECK(!g_localToneMapping.coefficients.srv && !g_localToneMapping.sampler);
    fixture.NextFrame();
    FO4HDR_WARP_CHECK(fixture.DrawUnbound());

    g_activeSettings.localToneMapping.strengthPercent = 100.0 * kDrawSettings.strength;
    fixture.Commit();
    fixture.NextFrame();
    FO4HDR_WARP_CHECK(fixture.DrawBound());
    CheckDrawCoefficients(fixture, full);
}

std::atomic<unsigned> g_refusedTextures{};

HRESULT STDMETHODCALLTYPE RefuseTexture2D(
    ID3D11Device*, const D3D11_TEXTURE2D_DESC*, const D3D11_SUBRESOURCE_DATA*, ID3D11Texture2D** texture) noexcept
{
    g_refusedTextures.fetch_add(1U);
    if (texture != nullptr) *texture = nullptr;
    return E_OUTOFMEMORY;
}

// A refused creation leaves no partial resources and is not retried each frame at the
// same size; another size retries, and a reset clears the refusal.
void VerifyLocalToneMappingCreationFailure(Device& device)
{
    const LocalToneMappingResources saved{g_localToneMapping};
    auto* gpu = device.device.Get();
    HdrSettings settings;
    settings.localToneMapping.enabled = true;
    ResetLocalToneMappingResources();
    {
        const FailingDeviceCreation failure(gpu, kDeviceCreateTexture2D, reinterpret_cast<void*>(&RefuseTexture2D));
        const auto before = g_refusedTextures.load();
        CommitLocalToneMappingAtEndPresent(gpu, settings, {64, 48}, 1);
        const auto refused = g_refusedTextures.load();
        FO4HDR_WARP_CHECK(refused > before && !LocalToneMappingResourcesMatch(gpu, {64, 48}));
        FO4HDR_WARP_CHECK(!g_localToneMapping.base.texture && g_localToneMapping.exposures.empty());
        FO4HDR_WARP_CHECK(g_localToneMappingStatus.text == kLocalToneMappingFailedStatus.text);
        CommitLocalToneMappingAtEndPresent(gpu, settings, {64, 48}, 2);
        FO4HDR_WARP_CHECK(g_refusedTextures.load() == refused);
        FO4HDR_WARP_CHECK(g_localToneMappingStatus.text == kLocalToneMappingFailedStatus.text);
        CommitLocalToneMappingAtEndPresent(gpu, settings, {128, 48}, 3);
        FO4HDR_WARP_CHECK(g_refusedTextures.load() > refused);
    }
    CommitLocalToneMappingAtEndPresent(gpu, settings, {128, 48}, 4);
    FO4HDR_WARP_CHECK(!LocalToneMappingResourcesMatch(gpu, {128, 48}));
    ResetLocalToneMappingResources();
    CommitLocalToneMappingAtEndPresent(gpu, settings, {128, 48}, 5);
    FO4HDR_WARP_CHECK(LocalToneMappingResourcesMatch(gpu, {128, 48}));
    g_localToneMapping = saved;
}

}  // namespace

void VerifyLocalToneMapping(Device& device)
{
    VerifyLocalToneMappingModel();
    VerifyLocalToneMappingPasses(device);
    VerifyLocalToneMappingBlocks(device);
    VerifyLocalToneMappingBrackets(device);
    VerifyLocalToneMappingApply(device);
    auto native = CreateNativeContextDevice(device);
    VerifyLocalToneMappingDraw(native);
    VerifyLocalToneMappingCreationFailure(native);
}

}  // namespace fo4hdr::tests::gpu

namespace fo4hdr::tests::gpu {
namespace {

constexpr UINT kBenchmarkWidth = 2560;
constexpr UINT kBenchmarkHeight = 1440;

// The synthetic scene stretched to the benchmark's size, in FP16 like the game's.
[[nodiscard]] Texture CreateBenchmarkScene(ID3D11Device& device)
{
    std::vector<Half4> pixels(static_cast<std::size_t>(kBenchmarkWidth) * kBenchmarkHeight);
    for (UINT y = 0; y < kBenchmarkHeight; ++y)
        for (UINT x = 0; x < kBenchmarkWidth; ++x)
        {
            const float value = SyntheticValue(x * kSceneWidth / kBenchmarkWidth, y * kSceneHeight / kBenchmarkHeight);
            pixels[static_cast<std::size_t>(y) * kBenchmarkWidth + x] = {FloatToBinary16(value),
                FloatToBinary16(value * 0.8F), FloatToBinary16(value * 0.6F), FloatToBinary16(1.0F)};
        }
    const D3D11_SUBRESOURCE_DATA data{pixels.data(), kBenchmarkWidth * sizeof(Half4), 0};
    return CreateSizedTexture(device, {kBenchmarkWidth, kBenchmarkHeight, DXGI_FORMAT_R16G16B16A16_FLOAT,
        D3D11_BIND_SHADER_RESOURCE, &data});
}

[[nodiscard]] Texture CreateBenchmarkTag(ID3D11Device& device)
{
    const std::vector<std::uint32_t> tags(static_cast<std::size_t>(kBenchmarkWidth) * kBenchmarkHeight, 0xff000000U);
    const D3D11_SUBRESOURCE_DATA data{tags.data(), kBenchmarkWidth * sizeof(std::uint32_t), 0};
    return CreateSizedTexture(device, {kBenchmarkWidth, kBenchmarkHeight, DXGI_FORMAT_R8G8B8A8_UNORM,
        D3D11_BIND_SHADER_RESOURCE, &data});
}

struct BenchmarkDraw
{
    ID3D11PixelShader* shader;
    ID3D11ShaderResourceView* scene;
    ID3D11ShaderResourceView* tag;
    ID3D11RenderTargetView* target;
};

// Tone map A bound once over the whole frame, its scene doubling as bloom.
void BindBenchmarkToneMap(Device& device, const ApplyDraw& state, const BenchmarkDraw& draw)
{
    auto& context = *device.context.Get();
    const auto& [shader, scene, tag, target] = draw;
    const D3D11_VIEWPORT viewport{0.0F, 0.0F, static_cast<float>(kBenchmarkWidth),
        static_cast<float>(kBenchmarkHeight), 0.0F, 1.0F};
    const std::array resources{scene, scene, state.exposure.srv.Get(), tag};
    const std::array samplers{state.linear.Get(), state.point.Get(), state.point.Get(), state.point.Get(),
        state.linear.Get()};
    const std::array constants{state.imageSpace.Get(), state.toneMap.Get()};
    context.IASetInputLayout(nullptr);
    context.IASetPrimitiveTopology(D3D11_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
    context.RSSetViewports(1, &viewport);
    context.VSSetShader(state.vertexShader.Get(), nullptr, 0);
    context.PSSetShader(shader, nullptr, 0);
    context.PSSetConstantBuffers(2, 1, &constants[0]);
    context.PSSetConstantBuffers(13, 1, &constants[1]);
    context.PSSetShaderResources(0, static_cast<UINT>(resources.size()), resources.data());
    context.PSSetSamplers(0, static_cast<UINT>(samplers.size()), samplers.data());
    context.OMSetRenderTargets(1, &target, nullptr);
}

}  // namespace

void BenchmarkLocalToneMapping(Device& device)
{
    auto& gpu = *device.device.Get();
    auto& context = *device.context.Get();
    const auto scene = CreateBenchmarkScene(gpu);
    const auto tag = CreateBenchmarkTag(gpu);
    const auto target = CreateSizedTexture(gpu, {kBenchmarkWidth, kBenchmarkHeight, DXGI_FORMAT_R16G16B16A16_FLOAT,
        D3D11_BIND_RENDER_TARGET});
    const ApplyDraw state(gpu);
    const auto toneMap = CreatePixelShader(gpu, generated::kToneMapA);
    const auto textures = CreateSceneTextures(gpu, MakeSyntheticScene());
    const FusionShaders shaders(gpu);
    auto images = CreateFusionImages(gpu, kBenchmarkWidth, kBenchmarkHeight);
    const auto constants = CreatePassConstants(gpu, CpuSettings{}, 1.0F);
    FusionInputs inputs{scene.srv.Get(), textures.exposure.srv.Get(), tag.srv.Get(), textures.imageSpace.Get(),
        constants.Get()};
    BindBenchmarkToneMap(device, state, {toneMap.Get(), scene.srv.Get(), tag.srv.Get(), target.rtv.Get()});
    PairedGpuTiming timing(device);
    timing.Measure([&](UINT arm) {
        ID3D11ShaderResourceView* coefficients{};
        if (arm == 1)
        {
            RunFusion(context, shaders, images, inputs);
            coefficients = images.coefficients.srv.Get();
        }
        context.PSSetShaderResources(kLocalToneMappingSlot, 1, &coefficients);
        context.Draw(3, 0);
        ID3D11ShaderResourceView* none{};
        context.PSSetShaderResources(kLocalToneMappingSlot, 1, &none);
    });
    const auto without = timing.Percentiles(0);
    const auto with = timing.Percentiles(1);
    std::cout << "Local Tone Mapping 2560x1440 before tone map A: without the stage GPU p50/p95 ms=" << without[0]
              << '/' << without[1] << ", with its compute passes p50/p95 ms=" << with[0] << '/' << with[1]
              << ", median difference ms=" << with[0] - without[0]
              << "; 16 warmups/64 alternating samples. Excludes the rest of the frame; no game FPS claim.\n";
    context.ClearState();
}

}  // namespace fo4hdr::tests::gpu
