// SPDX-License-Identifier: LicenseRef-FO4Isotope-GPL-3.0-or-later-with-CommonLibF4-Exceptions

#include "NeonDrawFixture.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <initializer_list>
#include <iostream>
#include <iterator>
#include <numbers>
#include <optional>
#include <random>
#include <tuple>
#include <utility>
#include <vector>

namespace fo4hdr::tests::gpu {
namespace {

// The model's light in a round tube, up to half a width from its ends and not at its very sides.
[[nodiscard]] std::optional<Color> RoundLight(const Bar& bar, const Color& light, Point at)
{
    const auto [along, across] = bar.Place(at);
    if (std::abs(along) > 0.5 * (bar.length - bar.width) || std::abs(across) > 0.5 * bar.width - 1.5)
        return std::nullopt;
    return Scaled(light, RoundShading(2.0 * across / bar.width));
}

// Tubes in every direction, with and without vertex colors, against the model up to half a width from their
// ends. Their light over the width is the flat tube's.
void VerifyRoundTubes(Device& device)
{
    NeonFixture fixture(device);
    constexpr Vector kVertexColor{0.9F, 0.8F, 0.7F, 0.95F};
    for (const double percent : {50.0, 100.0})
    {
        TurnOn(fixture, percent);
        for (const double degrees : {0.0, 30.0, 45.0, 90.0, 137.0})
            for (const auto* vertexColor : {static_cast<const Vector*>(nullptr), &kVertexColor})
            {
                const Bar bar{.length = 170.0, .degrees = degrees};
                const NeonDraw draw{.bars = {bar}, .property = {0.9, 0.7, 0.5}, .propertyAlpha = 0.8,
                    .influence = 0.4, .fog = 0.25, .vertexColor = vertexColor};
                fixture.NextFrame();
                fixture.Draw(draw);
                const auto pixels = fixture.Read();
                const auto light = FlatLight(draw);
                double sum{}, count{};
                const auto model = [&](Point at) -> std::optional<Color> {
                    const auto [along, across] = bar.Place(at);
                    if (std::abs(along) > 0.5 * (bar.length - bar.width)) return std::nullopt;
                    if (std::abs(across) > 0.5 * bar.width + 1.0) return Color{};
                    if (std::abs(across) > 0.5 * bar.width - 1.5) return std::nullopt;
                    const auto& pixel = pixels[static_cast<std::size_t>(at[1]) * kPicture[0] +
                        static_cast<std::size_t>(at[0])];
                    sum += pixel[0] / light[0];
                    ++count;
                    const double shading = RoundShading(2.0 * across / bar.width);
                    return Scaled(light, 1.0 + percent / 100.0 * (shading - 1.0));
                };
                FO4HDR_WARP_CHECK(Matches(pixels, 0.05 * light[0], model, 0.005));
                FO4HDR_WARP_CHECK(std::abs(sum / count - 1.0) < 0.04 * percent / 100.0 + 0.005);
            }
    }
}

// Neon with a texture against the model, and without a name, which counts for one draw, the game's own.
void CheckTexturedTube(NeonFixture& fixture, NeonDraw draw, const Bar& bar)
{
    fixture.NextFrame();
    fixture.Draw(draw);
    const auto light = FlatLight(draw);
    // Half a pixel is a larger share of a thin tube.
    const double tolerance = 3.0 / bar.width * light[0];
    FO4HDR_WARP_CHECK(Matches(fixture.Read(), tolerance, [&](Point at) -> std::optional<Color> {
        const auto [along, across] = bar.Place(at);
        const bool beside = std::abs(across) > 0.5 * bar.width + 1.0 || std::abs(along) > 0.5 * bar.length + 1.0;
        return beside ? Color{} : RoundLight(bar, light, at);
    }, 0.005));
    draw.named = 0.0;
    fixture.NextFrame();
    fixture.Draw(draw);
    FO4HDR_WARP_CHECK(fixture.DrewStandIn());
}

// Tubes that only a texture shows, and a mesh's own with one, are as round as others, white and dim ones too. In a thin
// one the search for the middle starts beside it, on the same mesh.
void VerifyTexturedTubes(Device& device)
{
    NeonFixture fixture(device);
    TurnOn(fixture);
    constexpr Vector kVertexColor{0.9F, 0.8F, 0.7F, 0.95F};
    const Bar sheet{.length = 2.0 * kPicture[0], .width = 2.0 * kPicture[1]};
    const auto plain = fixture.Paint(sheet);
    NeonDraw draw{.color = {2.4, 2.4, 2.4}, .property = {0.9, 0.7, 0.5}, .propertyAlpha = 0.8, .influence = 0.4,
        .fog = 0.25, .alphaTest = 0.5, .shown = 0.95, .named = kWidest};
    for (const double width : {60.0, 24.0})
    {
        const Bar bar{.length = 170.0, .width = width, .degrees = 30.0};
        const auto tube = fixture.Paint(bar);
        for (const auto* vertexColor : {static_cast<const Vector*>(nullptr), &kVertexColor})
        {
            draw.vertexColor = vertexColor;
            draw.bars = {sheet};
            draw.painting = &tube;
            CheckTexturedTube(fixture, draw, bar);
            draw.bars = {bar};
            draw.painting = &plain;
            CheckTexturedTube(fixture, draw, bar);
        }
    }
    // As dark as the darkest spots on the tubes of Fiddler's Green.
    draw.paint = 0.017;
    draw.bars = {sheet};
    const Bar bar{.length = 170.0, .degrees = 30.0};
    const auto dim = fixture.Paint(bar, draw.paint);
    draw.painting = &dim;
    CheckTexturedTube(fixture, draw, bar);
}

// The alpha test and the fade-in go by the texture's opacity.
void VerifyTextureOpacity(Device& device)
{
    NeonFixture fixture(device);
    TurnOn(fixture);
    const auto tube = fixture.Paint(Bar{});
    for (const auto& [alphaTest, shown] : {std::pair{0.95, 1.0}, std::pair{0.0, 0.85}})
    {
        fixture.NextFrame();
        fixture.Draw({.alphaTest = alphaTest, .shown = shown, .painting = &tube, .named = kWidest});
        FO4HDR_WARP_CHECK(Matches(fixture.Read(), 0.0, [](Point) { return std::optional{Color{}}; }));
    }
}

// Where the game layer knows the neon by name, wider tubes than usual are round, and the usual ones do not run into
// each other across a gap of 0.16 units, which the search for the edge would miss with longer steps.
void VerifyWideNamedTubes(Device& device)
{
    NeonFixture fixture(device);
    TurnOn(fixture);
    constexpr Vector kVertexColor{0.9F, 0.8F, 0.7F, 0.95F};
    const Bar wide{.length = 300.0, .width = 160.0};
    const Bar upper{.middle = {160.0, 66.0}}, lower{.middle = {160.0, 134.0}};
    for (const auto& bars : {std::vector{wide}, std::vector{upper, lower}})
    {
        const NeonDraw draw{.bars = bars, .vertexColor = &kVertexColor, .named = 6.0};
        fixture.NextFrame();
        fixture.Draw(draw);
        const auto light = FlatLight(draw);
        FO4HDR_WARP_CHECK(Matches(fixture.Read(), 0.05 * light[0],
            [&](Point at) { return RoundLight(at[1] < 100.0 ? bars.front() : bars.back(), light, at); }));
    }
}

// How far the stored ways to the nearest edge turn from the true one on one side of a bar, in degrees: on average, and
// how far single ones do, because an edge's staircase of pixels turns those beside it either way.
[[nodiscard]] std::array<double, 2> Turns(const std::vector<std::uint32_t>& depths, const Bar& bar, double side)
{
    const double wanted = (bar.degrees + side * 90.0) * std::numbers::pi / 180.0;
    double sum{}, squares{}, count{};
    for (std::size_t index = 0; index < depths.size(); ++index)
    {
        const auto [along, across] = bar.Place({index % kPicture[0] + 0.5, index / kPicture[0] + 0.5});
        // Neither on the edge itself nor near the middle line, where both edges are as near.
        const double out = side * across;
        const bool between = std::min(out - 3.0, 0.5 * bar.width - 2.0 - out) >= 0.0;
        if (!between || std::abs(along) > 0.5 * (bar.length - bar.width)) continue;
        const double turn = std::remainder(
            (depths[index] >> 16U & 255U) * std::numbers::pi / 128.0 - wanted, 2.0 * std::numbers::pi);
        sum += turn;
        squares += turn * turn;
        ++count;
    }
    return {sum / count * 180.0 / std::numbers::pi, std::sqrt(squares / count) * 180.0 / std::numbers::pi};
}

// Edges that face every way round, also just short of a full turn. Single ways are steadier than one pixel alone could
// tell them.
void VerifyEdgeDirections(Device& device)
{
    NeonFixture fixture(device);
    TurnOn(fixture);
    double singles{}, edges{};
    for (double degrees = 5.0; degrees < 180.0; degrees += 15.0)
    {
        const Bar bar{.length = 170.0, .degrees = degrees};
        fixture.NextFrame();
        fixture.Draw({.bars = {bar}});
        const auto depths = fixture.ReadDepths();
        for (const double side : {-1.0, 1.0})
        {
            const auto [mean, single] = Turns(depths, bar, side);
            if (std::abs(mean) >= 3.0)
                std::cerr << "Edges at " << degrees + side * 90.0 << " degrees are stored " << mean << " off\n";
            FO4HDR_WARP_CHECK(std::abs(mean) < 3.0);
            singles += single;
            ++edges;
        }
    }
    if (singles / edges >= 7.2) std::cerr << "Single edges are stored " << singles / edges << " degrees off\n";
    FO4HDR_WARP_CHECK(singles / edges < 7.2);
}

// A lamp whose vertex colors fade to black along it, or across it: as round as its light is bright, without
// a step where it gets dim.
void VerifyFadingTubes(Device& device)
{
    NeonFixture fixture(device);
    TurnOn(fixture);
    constexpr Vector kFull{1.0F, 1.0F, 1.0F, 1.0F};
    for (const auto& bar : {Bar{}, Bar{.middle = {130.0, 100.0}, .length = 170.0, .degrees = 90.0}})
    {
        fixture.NextFrame();
        fixture.Draw({.bars = {bar}, .vertexColor = &kFull, .fade = 1.0});
        const auto model = [&](Point at) {
            const auto light = Scaled(kNeonRed, std::pow(1.0 - at[0] / kPicture[0], 2.2));
            const double shine = std::clamp(light[0] / 0.45 - 1.0, 0.0, 1.0);
            auto shaded = RoundLight(bar, light, at);
            for (std::size_t channel = 0; shaded && channel < light.size(); ++channel)
                (*shaded)[channel] = std::lerp(light[channel], (*shaded)[channel], shine);
            return shaded;
        };
        FO4HDR_WARP_CHECK(Matches(fixture.Read(), 0.03 * kNeonRed[0], model, 0.005));
    }
}

// Panels, tubes too thin to show it, white strips and dim lights keep the game's flat color.
void VerifyFlatShapes(Device& device)
{
    NeonFixture fixture(device);
    TurnOn(fixture);
    const std::array draws{NeonDraw{.bars = {Bar{.length = 300.0, .width = 160.0}}},
        NeonDraw{.bars = {Bar{.width = 2.0}}},
        NeonDraw{.color = {4.0, 4.0, 3.0}, .fog = 0.5},
        NeonDraw{.color = {0.4, 0.01, 0.01}},
        NeonDraw{.color = {4.0, 4.0, 3.0}, .alpha = 0.5, .alphaTest = 0.4, .shown = 0.75}};
    for (const auto& draw : draws)
    {
        fixture.NextFrame();
        fixture.Draw(draw);
        const auto& bar = draw.bars[0];
        const auto light = FlatLight(draw);
        FO4HDR_WARP_CHECK(Matches(fixture.Read(), 1.0e-3 * light[0], [&](Point at) -> std::optional<Color> {
            const auto [along, across] = bar.Place(at);
            const double end = 0.5 * bar.length - std::abs(along), side = 0.5 * bar.width - std::abs(across);
            // Only near a panel's corners, within half the widest tube, may it be rounded.
            const double corner = 1.3 / kUnitsPerPixel;
            if (std::max(end, side) < corner && std::min(end, side) > 0.0) return std::nullopt;
            return end > 0.0 && side > 0.0 ? light : Color{};
        }));
    }
    // The alpha test, then a noise of a half against a quarter of the object shown.
    for (const auto& hidden : {NeonDraw{.alpha = 0.3, .alphaTest = 0.4}, NeonDraw{.shown = 0.25}})
    {
        fixture.NextFrame();
        fixture.Draw(hidden);
        FO4HDR_WARP_CHECK(Matches(fixture.Read(), 0.0, [](Point) { return std::optional{Color{}}; }));
    }
}

// A lamp as high as it is wide is bright in its middle and deep toward every side and corner alike.
void VerifyLamp(Device& device)
{
    NeonFixture fixture(device);
    TurnOn(fixture);
    const Bar bar{.length = 50.0, .width = 50.0};
    fixture.NextFrame();
    fixture.Draw({.bars = {bar}});
    const auto pixels = fixture.Read();
    const auto light = FlatLight({});
    const auto shading = [&](double x, double y) {
        return pixels[static_cast<std::size_t>(bar.middle[1] + y) * kPicture[0] +
            static_cast<std::size_t>(bar.middle[0] + x)][0] / light[0];
    };
    FO4HDR_WARP_CHECK(std::abs(shading(0.0, 0.0) - 1.51) < 0.03);
    for (const double side : {-20.0, 20.0})
    {
        FO4HDR_WARP_CHECK(shading(side, 0.0) < 0.8 && std::abs(shading(side, 0.0) - shading(0.0, side)) < 0.08);
        FO4HDR_WARP_CHECK(shading(side, side) < 0.8 && shading(side, -side) < 0.8);
    }
}

// The shape that bars make together, with each pixel's depth in it measured exactly.
class Shape
{
public:
    explicit Shape(const std::vector<Bar>& bars)
    {
        ForEachPixel([&](int x, int y) { inside_[Index(x, y)] = Covered(bars, {x + 0.5, y + 0.5}); });
        ForEachPixel([&](int x, int y) { steps_[Index(x, y)] = ColumnSteps(x, y); });
        ForEachPixel([&](int x, int y) { depths_[Index(x, y)] = Measure(x, y); });
    }

    // Pixels to the edge, 0 outside.
    [[nodiscard]] double Depth(int x, int y) const { return depths_[Index(x, y)]; }

    // The shading the record asks for: a pixel's own depth against that of every place, each less 0.35 of the
    // way there.
    [[nodiscard]] double Shading(int x, int y) const
    {
        constexpr double kPath = 0.35;
        const double own = Depth(x, y);
        double best = own;
        ForEachPixel([&](int column, int row) {
            const double depth = Depth(column, row);
            if (depth > best) best = std::max(best, depth - kPath * std::hypot(row - y, column - x));
        });
        return RoundShading((best - own) / (best - kPath * own));
    }

private:
    static constexpr int kColumns = kPicture[0], kRows = kPicture[1];
    static constexpr std::size_t kPixels = std::size_t{kPicture[0]} * kPicture[1];
    // Farther than the edge of any shape here.
    static constexpr int kFar = 70;

    template <class Visit>
    static void ForEachPixel(Visit visit)
    {
        for (int index = 0; index < kColumns * kRows; ++index) visit(index % kColumns, index / kColumns);
    }

    [[nodiscard]] static std::size_t Index(int x, int y) { return static_cast<std::size_t>(y * kColumns + x); }

    [[nodiscard]] static bool Covered(const std::vector<Bar>& bars, Point at)
    {
        return std::ranges::any_of(bars, [&](const Bar& bar) {
            const auto [along, across] = bar.Place(at);
            return std::abs(along) < 0.5 * bar.length && std::abs(across) < 0.5 * bar.width;
        });
    }

    // Up or down to the nearest pixel outside.
    [[nodiscard]] int ColumnSteps(int x, int y) const
    {
        const int limit = std::min({y, kRows - 1 - y, kFar});
        for (int steps = 0; steps < limit; ++steps)
            if (!inside_[Index(x, y - steps)] || !inside_[Index(x, y + steps)]) return steps;
        return limit;
    }

    // The nearest of all columns' own nearest, to the edge between the two pixels.
    [[nodiscard]] double Measure(int x, int y) const
    {
        if (!inside_[Index(x, y)]) return 0.0;
        int nearest = kFar * kFar;
        for (int column = std::max(x - kFar, 0); column < std::min(x + kFar, kColumns); ++column)
        {
            const int steps = steps_[Index(column, y)];
            nearest = std::min(nearest, (column - x) * (column - x) + steps * steps);
        }
        return std::sqrt(nearest) - 0.5;
    }

    std::vector<bool> inside_ = std::vector<bool>(kPixels);
    std::vector<int> steps_ = std::vector<int>(kPixels);
    std::vector<double> depths_ = std::vector<double>(kPixels);
};

// The light of a drawn shape against a flat one's.
struct DrawnShape
{
    std::vector<Vector> pixels;
    double light{};

    [[nodiscard]] double Shading(int x, int y) const
    {
        return pixels[static_cast<std::size_t>(y) * kPicture[0] + static_cast<std::size_t>(x)][0] / light;
    }
};

// How far a shape is from the model on average, and the share of its pixels that are far off: beside a
// staircase of an edge single ones may be. Every third pixel both ways counts.
[[nodiscard]] std::array<double, 2> ShapeErrors(const DrawnShape& drawn, const Shape& shape)
{
    double sum{}, off{}, count{};
    for (int y = 1; y < static_cast<int>(kPicture[1]); y += 3)
        for (int x = 1; x < static_cast<int>(kPicture[0]); x += 3)
        {
            if (shape.Depth(x, y) < 1.5) continue;
            const double error = std::abs(drawn.Shading(x, y) - shape.Shading(x, y));
            sum += error;
            off += error > 0.35;
            ++count;
        }
    return {sum / count, off / count};
}

// The darkest place on the bars' middle lines, but for their ends.
[[nodiscard]] double DarkestMiddle(const DrawnShape& drawn, const std::vector<Bar>& bars)
{
    double darkest{2.0};
    for (const auto& bar : bars)
    {
        const double angle = bar.degrees * std::numbers::pi / 180.0;
        for (double along = bar.width - 0.5 * bar.length; along < 0.5 * bar.length - bar.width; along += 2.0)
            darkest = std::min(darkest, drawn.Shading(static_cast<int>(bar.middle[0] + along * std::cos(angle)),
                static_cast<int>(bar.middle[1] + along * std::sin(angle))));
    }
    return darkest;
}

// How wide the strokes of a sign may be.
constexpr double kSign{3.6};

[[nodiscard]] DrawnShape DrawSign(NeonFixture& fixture, NeonDraw draw, double named = kSign)
{
    draw.named = named;
    fixture.NextFrame();
    fixture.Draw(draw);
    return {fixture.Read(), FlatLight(draw)[0]};
}

// A bar with a far side so many units behind its front, and so many more from one side of the bar to the other.
[[nodiscard]] std::vector<Bar> Solid(Bar front, double thickness, double twist = 0.0)
{
    auto behind = front;
    behind.turnedAway = true;
    behind.depth += thickness / (0.1 * kViewDepth);
    behind.slant += twist / (0.1 * kViewDepth);
    return {front, behind};
}

// Whether the light follows the shape that bars make together, and each one's middle stays bright through the joint.
[[nodiscard]] bool AreJoined(const DrawnShape& drawn, const std::vector<Bar>& bars)
{
    const auto [mean, farOff] = ShapeErrors(drawn, Shape(bars));
    const double darkest = DarkestMiddle(drawn, bars);
    const bool follows = mean <= 0.05 && farOff <= 0.02 && darkest >= 1.2;
    if (!follows)
        std::cerr << "A joint is off by " << mean << " on average, " << farOff
                  << " of its pixels far off, its darkest middle " << darkest << '\n';
    return follows;
}

// Tubes meet as in the letters T, V and E and in a crossing.
void VerifyJoints(Device& device)
{
    constexpr double kFront = 0.4;
    const std::array letters{
        std::vector{Bar{.middle = {160.0, 45.0}, .length = 200.0, .width = 40.0, .depth = kFront},
            Bar{.middle = {160.0, 110.0}, .length = 130.0, .width = 40.0, .degrees = 90.0}},
        std::vector{Bar{.middle = {130.0, 100.0}, .length = 170.0, .width = 36.0, .degrees = 70.0, .depth = kFront},
            Bar{.middle = {186.0, 100.0}, .length = 170.0, .width = 36.0, .degrees = 110.0}},
        std::vector{Bar{.middle = {120.0, 100.0}, .length = 180.0, .width = 50.0, .degrees = 90.0, .depth = kFront},
            Bar{.middle = {170.0, 100.0}, .length = 100.0, .width = 26.0}},
        std::vector{Bar{.length = 190.0, .width = 40.0, .degrees = 25.0, .depth = kFront},
            Bar{.length = 180.0, .width = 30.0, .degrees = 100.0}}};
    NeonFixture fixture(device);
    TurnOn(fixture);
    for (const auto& bars : letters)
    {
        FO4HDR_WARP_CHECK(AreJoined(DrawSign(fixture, {.bars = bars}, 0.0), bars));
        // As a sign's, 2 units deep and with fronts that are half a unit apart.
        std::vector<Bar> solids;
        for (auto bar : bars)
        {
            bar.depth = std::lerp(kFront, bar.depth, 0.125);
            std::ranges::copy(Solid(bar, 2.0), std::back_inserter(solids));
        }
        FO4HDR_WARP_CHECK(AreJoined(DrawSign(fixture, {.bars = solids}), bars));
    }
}

// Where parts of one draw lie behind each other, the pixel is lit once, as the shape they make together. With the
// switch off it is lit again for each part, and at half the setting the other parts keep half their light.
void VerifyOverlaps(Device& device)
{
    // The far bar comes first, so that the game's depth test leaves both.
    const std::vector bars{Bar{.length = 180.0, .width = 30.0, .degrees = 100.0},
        Bar{.length = 190.0, .width = 40.0, .degrees = 25.0, .depth = 0.4}};
    NeonFixture fixture(device);
    const auto draw = [&](double percent, bool hides) {
        g_activeSettings.lighting.neonHidesOverlaps = hides;
        TurnOn(fixture, percent);
        fixture.NextFrame();
        fixture.Draw({.bars = bars});
        return DrawnShape{fixture.Read(), FlatLight({})[0]};
    };
    const auto once = draw(100.0, true), twice = draw(100.0, false), half = draw(50.0, true);
    const auto [mean, farOff] = ShapeErrors(once, Shape(bars));
    FO4HDR_WARP_CHECK(mean <= 0.05 && farOff <= 0.02);
    // In the middle of the crossing, then beside it.
    const double single = once.Shading(160, 100);
    FO4HDR_WARP_CHECK(std::abs(twice.Shading(160, 100) - 2.0 * single) < 1.0e-4);
    FO4HDR_WARP_CHECK(std::abs(half.Shading(160, 100) - (0.5 * (1.0 + single) + 0.5)) < 1.0e-4);
    FO4HDR_WARP_CHECK(std::abs(twice.Shading(100, 72) - once.Shading(100, 72)) < 1.0e-4);
    // With vertex colors a part that is dark may lie before a bright one, and while an effect fades in the nearer one
    // may leave a pixel out. Both keep all their light.
    constexpr Vector kFull{1.0F, 1.0F, 1.0F, 1.0F};
    TurnOn(fixture);
    for (const auto& keeps : {NeonDraw{.bars = bars, .vertexColor = &kFull}, NeonDraw{.bars = bars, .shown = 0.75}})
    {
        fixture.NextFrame();
        fixture.Draw(keeps);
        const DrawnShape drawn{fixture.Read(), FlatLight({})[0]};
        FO4HDR_WARP_CHECK(std::abs(drawn.Shading(160, 100) - twice.Shading(160, 100)) < 1.0e-4);
    }
    // Another mod's view beside the target changes nothing.
    fixture.neighborSlot = 1;
    FO4HDR_WARP_CHECK(draw(100.0, true).pixels == once.pixels);
}

// An upright face from this column on and so many pixels wide, which gets so many units farther with each unit to the
// right and is this far behind a plane of its own at column 140.
[[nodiscard]] Bar Face(Point place, double slope, double behind = 0.0, double pixel = kUnitsPerPixel)
{
    const auto [from, size] = place;
    const auto depth = [&](double x) { return 0.4 + (slope * (x - 140.0) * pixel + behind) / (0.1 * kViewDepth); };
    // Turned so that its width runs to the right.
    return {.middle = {from + 0.5 * size, 100.0}, .length = 400.0, .width = size, .degrees = -90.0,
        .depth = depth(from + 0.5 * size), .slant = depth(from + size) - depth(from)};
}

// A sign's upright strokes, seen from so many degrees aside, how many units they are deep and how many a pixel is wide.
struct Aside
{
    double degrees{25.0}, deep{2.0}, pixel{kUnitsPerPixel};

    [[nodiscard]] double Angle() const { return degrees * std::numbers::pi / 180.0; }
    // How wide in pixels the side of a stroke is.
    [[nodiscard]] double Side() const { return deep * std::sin(Angle()) / pixel; }
};

// A stroke whose front is this wide from this column on: the front, the side to its right, and the two far sides.
[[nodiscard]] std::vector<Bar> Stroke(double from, double front, const Aside& view)
{
    const double angle = view.Angle(), side = view.Side();
    const auto frontFrom = [&](double column, double behind) {
        return Face({column, front}, -std::tan(angle), behind, view.pixel);
    };
    // All fronts lie in one plane, which every side starts from.
    const auto sideFrom = [&](double column) {
        return Face({column, side}, 1.0 / std::tan(angle),
            -(std::tan(angle) + 1.0 / std::tan(angle)) * (column - 140.0) * view.pixel, view.pixel);
    };
    std::vector stroke{frontFrom(from, 0.0), sideFrom(from + front), sideFrom(from),
        frontFrom(from + side, view.deep / std::cos(angle))};
    stroke[2].turnedAway = stroke[3].turnedAway = true;
    return stroke;
}

// Two of them with a gap between, which the side of the left one fills and goes on behind the right one.
struct StrokePair
{
    double left{}, right{};
    Aside view{};

    // Where the right one begins: the gap is 0.33 units wide.
    [[nodiscard]] double Border() const { return 140.0 + 0.331 * std::cos(view.Angle()) / view.pixel; }

    [[nodiscard]] std::vector<Bar> Bars() const
    {
        auto bars = Stroke(140.0 - left, left, view);
        std::ranges::copy(Stroke(Border(), right, view), std::back_inserter(bars));
        return bars;
    }
};

// An upright tube between two columns.
[[nodiscard]] Bar Upright(double from, double to)
{
    return {.middle = {0.5 * (from + to), 100.0}, .length = 400.0, .width = to - from, .degrees = 90.0};
}

// The same bars turned about the picture's middle.
[[nodiscard]] std::vector<Bar> Turned(std::vector<Bar> bars, double degrees)
{
    for (auto& bar : bars)
    {
        const auto [right, down] = Bar{.degrees = -degrees}.Place(bar.middle);
        bar.middle = {160.0 + right, 100.0 + down};
        bar.degrees += degrees;
    }
    return bars;
}

// Whether each stroke is round by itself up to where the right one begins to cover the left one, once they are turned
// back. Near the picture's border slanted ones do not count, because beyond it they do not go on the same way.
[[nodiscard]] bool AreApart(const DrawnShape& drawn, const StrokePair& strokes, double turned = 0.0)
{
    const auto light = FlatLight({});
    const double border = strokes.Border();
    const double end = border + strokes.right + strokes.view.Side();
    const double cut = std::fmod(turned, 90.0) == 0.0 ? 0.0 : 0.6 * (end - border);
    return Matches(drawn.pixels, 0.08 * light[0], [&](Point at) -> std::optional<Color> {
        const Point back = Bar{.degrees = turned}.Place(at);
        if (std::min({at[0], at[1], kPicture[0] - at[0], kPicture[1] - at[1]}) < cut) return std::nullopt;
        const Point place{160.0 + back[0], 100.0 + back[1]};
        const auto stroke = place[0] < border ? Upright(140.0 - strokes.left, border) : Upright(border, end);
        return RoundLight(stroke, light, place);
    }, 0.005);
}

// Whether both get dark toward the border, down its whole length.
[[nodiscard]] bool IsBorderDark(const DrawnShape& drawn, const StrokePair& strokes)
{
    const int right = static_cast<int>(std::lround(strokes.Border()));
    double brightest{};
    for (int row = 0; row < static_cast<int>(kPicture[1]); ++row)
        brightest = std::max({brightest, drawn.Shading(right - 1, row), drawn.Shading(right, row)});
    return brightest < 0.75;
}

// Whether the left one is flat with its side, as a part of one shape that is too wide for a tube.
[[nodiscard]] bool AreOneShape(const DrawnShape& strokes)
{
    return std::abs(strokes.Shading(120, 100) - 1.0) < 1.0e-4 && std::abs(strokes.Shading(148, 100) - 1.0) < 1.0e-4;
}

// The strokes of a sign are shapes of their own from any angle, also where one covers part of the next: from 75 degrees
// aside their sides are wider than their fronts and the gaps.
void VerifyStrokes(Device& device)
{
    NeonFixture fixture(device);
    TurnOn(fixture);
    for (const auto& strokes : {StrokePair{90.0, 80.0}, StrokePair{50.0, 50.0}, StrokePair{90.0, 23.0},
             StrokePair{20.0, 80.0}, StrokePair{13.0, 13.0, {75.0}}, StrokePair{30.0, 26.0, {75.0}}})
    {
        const auto drawn = DrawSign(fixture, {.bars = strokes.Bars()});
        FO4HDR_WARP_CHECK(AreApart(drawn, strokes) && IsBorderDark(drawn, strokes));
    }
    for (const double turned : {40.0, 90.0, 180.0, 250.0})
        for (const auto& strokes : {StrokePair{40.0, 40.0, {25.0, 1.0}}, StrokePair{13.0, 13.0, {75.0, 0.8}}})
            FO4HDR_WARP_CHECK(AreApart(DrawSign(fixture, {.bars = Turned(strokes.Bars(), turned)}), strokes, turned));
    // Hiding what lies behind a part has no share in that.
    const StrokePair strokes{90.0, 80.0};
    g_activeSettings.lighting.neonHidesOverlaps = false;
    const auto added = DrawSign(fixture, {.bars = strokes.Bars()});
    FO4HDR_WARP_CHECK(std::abs(added.Shading(100, 100) - 1.51) < 0.05 && std::abs(added.Shading(170, 100) - 1.0) > 0.2);
}

// The strokes are as much apart close to the camera, and where they hang on a plate that hides all but their far sides'
// beginning.
void VerifyStrokesInPlace(Device& device)
{
    NeonFixture fixture(device);
    TurnOn(fixture);
    const StrokePair strokes{50.0, 50.0};
    const double angle = strokes.view.Angle();
    fixture.NextFrame();
    fixture.Draw({.bars = {Face({0.0, kPicture[0]}, -std::tan(angle), 1.98 / std::cos(angle))}, .color = {}});
    fixture.Draw({.bars = strokes.Bars(), .named = kSign});
    FO4HDR_WARP_CHECK(AreApart({fixture.Read(), FlatLight({})[0]}, strokes));
    fixture.SetPixel(kUnitsPerPixel, 60.0);
    for (const auto& close : {strokes, StrokePair{13.0, 13.0, {75.0}}})
    {
        auto bars = close.Bars();
        for (auto& bar : bars) bar.distance = 60.0;
        FO4HDR_WARP_CHECK(AreApart(DrawSign(fixture, {.bars = bars}), close));
    }
}

// From a few steps away and steeply aside the gap between two strokes is narrower than a pixel, and nothing shows
// between their fronts, which lie in one plane. Nearly from the front a stroke's far side is deep after two pixels. An
// edge is found between them wherever the pixels fall, also far away through a scope, where the stored steps in depth
// are coarse.
void VerifyStrokesFromAfar(Device& device)
{
    NeonFixture fixture(device);
    TurnOn(fixture);
    for (const auto& [degrees, pixel, distance] : {std::tuple{75.0, 0.05, kViewDepth}, std::tuple{75.0, 0.08, kViewDepth},
             std::tuple{75.0, 0.11, kViewDepth}, std::tuple{20.0, 0.14, kViewDepth}, std::tuple{20.0, 0.2, kViewDepth},
             std::tuple{46.0, 0.246, 750.0}, std::tuple{62.0, 0.14, 860.0}})
    {
        fixture.SetPixel(pixel, distance);
        const Aside view{.degrees = degrees, .pixel = pixel};
        const double front = std::cos(view.Angle()) / pixel;
        const StrokePair strokes{front, front, view};
        for (double shift = 0.0; shift < 1.0; shift += 0.1)
        {
            auto bars = strokes.Bars();
            for (auto& bar : bars)
            {
                bar.middle[0] += shift;
                bar.distance = distance;
            }
            fixture.NextFrame();
            fixture.Draw({.bars = bars, .named = kSign});
            const auto depths = fixture.ReadDepths();
            const auto right = static_cast<std::size_t>(std::ceil(strokes.Border() + shift - 0.5));
            const auto away = [&](std::size_t x) { return (depths[100U * kPicture[0] + x] & 65535U) / 64.0; };
            FO4HDR_WARP_CHECK(away(right - 1U) < 1.5 && away(right) < 1.5);
        }
    }
}

// Without the far sides nothing tells the strokes apart: where a mesh has none, where it is no sign by its name or for
// its vertex colors, and in a state that the game draws no neon with.
void VerifyOpenStrokes(Device& device)
{
    NeonFixture fixture(device);
    TurnOn(fixture);
    const auto strokes = StrokePair{90.0, 80.0}.Bars();
    auto open = strokes;
    std::erase_if(open, [](const Bar& bar) { return bar.turnedAway; });
    constexpr Vector kFull{1.0F, 1.0F, 1.0F, 1.0F};
    FO4HDR_WARP_CHECK(AreOneShape(DrawSign(fixture, {.bars = open})));
    FO4HDR_WARP_CHECK(AreOneShape(DrawSign(fixture, {.bars = strokes}, 0.0)));
    FO4HDR_WARP_CHECK(AreOneShape(DrawSign(fixture, {.bars = strokes, .vertexColor = &kFull})));
    fixture.SetRasterizer({D3D11_FILL_SOLID, D3D11_CULL_BACK, TRUE, -3, -100.0F, -0.4F, TRUE, FALSE, FALSE, FALSE});
    FO4HDR_WARP_CHECK(AreOneShape(DrawSign(fixture, {.bars = strokes})));
    // A tube that the game draws from both sides is as round from behind, and so is one in the default state, whose
    // fronts are the other way round.
    fixture.SetRasterizer({D3D11_FILL_SOLID, D3D11_CULL_NONE, TRUE, 0, -100.0F, 0.0F, TRUE, FALSE, FALSE, FALSE});
    const Bar behind{.turnedAway = true};
    const auto light = FlatLight({});
    for (const bool isDefault : {false, true})
    {
        if (isDefault) fixture.rasterizer.Reset();
        FO4HDR_WARP_CHECK(Matches(DrawSign(fixture, {.bars = {behind}}).pixels, 0.05 * light[0],
            [&](Point at) { return RoundLight(behind, light, at); }));
    }
}

// A part of a bar between two columns, with its front and its far side so many units behind one plane.
struct Piece
{
    double from{}, to{}, front{}, behind{};
};

[[nodiscard]] std::vector<Bar> Pieces(std::initializer_list<Piece> pieces, double distance)
{
    std::vector<Bar> bars;
    for (const auto& [from, to, front, behind] : pieces)
    {
        const Bar piece{.middle = {0.5 * (from + to), 100.0}, .length = to - from, .width = 40.0,
            .depth = 0.5 + front / (0.1 * kViewDepth), .distance = distance};
        std::ranges::copy(Solid(piece, behind - front), std::back_inserter(bars));
    }
    return bars;
}

// A twisted bar has faces that pass before each other. It stays one solid at the rim of such a face, one pixel behind
// which it is as deep as before, and where it is inside out.
void VerifyTwistedSolids(Device& device)
{
    NeonFixture fixture(device);
    TurnOn(fixture);
    const auto draw = [&](std::initializer_list<Piece> pieces, double distance = kViewDepth) {
        fixture.SetPixel(kUnitsPerPixel, distance);
        return DrawSign(fixture, {.bars = Pieces(pieces, distance)}).pixels;
    };
    const auto plain = draw({{70.0, 250.0, 0.0, 0.5}});
    FO4HDR_WARP_CHECK(plain[100U * kPicture[0] + 160U][0] > 1.4 * kNeonRed[0]);
    FO4HDR_WARP_CHECK(
        LooksLike(draw({{70.0, 160.0, 0.0, 0.5}, {160.0, 161.0, -1.3, -1.0}, {161.0, 250.0, -1.3, 0.5}}), plain, 0.01));
    FO4HDR_WARP_CHECK(LooksLike(draw({{70.0, 160.0, 0.0, 0.5}, {160.0, 250.0, -1.0, -1.6}}), plain, 0.01));
    // From far away it can be inside out by just two of the steps in which the depth is stored.
    FO4HDR_WARP_CHECK(LooksLike(
        draw({{70.0, 160.0, 0.0, 0.5}, {160.0, 250.0, -1.0, -1.0 - 1800.0 * kDepthStep}}, 900.0), plain, 0.01));
    // Two solids, one before the other.
    const auto apart = draw({{70.0, 160.0, 0.0, 0.5}, {160.0, 250.0, -1.3, -0.8}});
    FO4HDR_WARP_CHECK(apart[100U * kPicture[0] + 160U][0] < 0.75 * kNeonRed[0]);
}

// Bars that make one solid although the spans of neighboring pixels are apart, or lie the wrong way round.
void VerifyThinSolids(Device& device)
{
    NeonFixture fixture(device);
    TurnOn(fixture);
    const auto light = FlatLight({});
    // Twisted, so that its far side comes to the front halfway up.
    const Bar bar{.length = 280.0};
    FO4HDR_WARP_CHECK(Matches(DrawSign(fixture, {.bars = Solid(bar, 0.0, 2.0)}).pixels, 0.08 * light[0],
        [&](Point at) { return RoundLight(bar, light, at); }, 0.005));
    // Seen lengthwise, against the same one across the view: 0.1 units thick and 0.4 farther with every pixel to the
    // right, then close to the camera as thin as paper, with a bend after which it is only 0.25 farther.
    const auto along = [&](std::array<double, 2> steps, double thickness, double distance) {
        fixture.SetPixel(4.0 * kUnitsPerPixel, distance);
        std::vector<Bar> bars;
        for (const double side : {-1.0, 1.0})
        {
            const double slant = 50.0 * steps[side < 0.0 ? 0U : 1U] / (0.1 * kViewDepth);
            const Bar half{.middle = {160.0 + 25.0 * side, 100.0}, .length = 20.0, .width = 50.0, .degrees = -90.0,
                .depth = 0.5 + 0.5 * side * slant, .slant = slant, .distance = distance};
            std::ranges::copy(Solid(half, thickness), std::back_inserter(bars));
        }
        return DrawSign(fixture, {.bars = bars}).pixels;
    };
    for (const auto& [steps, thickness, distance] :
        {std::tuple{std::array{0.4, 0.4}, 0.1, kViewDepth}, std::tuple{std::array{0.4, 0.25}, 0.0, 160.0}})
    {
        const auto across = along({}, thickness, distance);
        FO4HDR_WARP_CHECK(across[100U * kPicture[0] + 160U][0] > 1.4 * light[0]);
        FO4HDR_WARP_CHECK(LooksLike(along(steps, thickness, distance), across, 0.01));
    }
}

// Depths for all pixels at random, of which only some overlap, or a sheet that runs away from the view to the lower right
// by more than two pixels beside each other may be apart.
[[nodiscard]] std::vector<std::array<float, 2>> OneSolid(std::uint32_t draw, bool isSheet)
{
    std::mt19937 random(5);
    std::vector<std::array<float, 2>> spans(std::size_t{kPicture[0]} * kPicture[1]);
    for (std::size_t index = 0; index < spans.size(); ++index)
    {
        const auto deeper = isSheet ? 4U * (index % kPicture[0] + index / kPicture[0]) : random() % 3U;
        spans[index].fill(static_cast<float>(draw + (41000U - deeper) / 65536.0));
    }
    return spans;
}

// A ray that ran straight through a corner of pixels could turn back there again and again, which hung the graphics
// card. Many did in these pictures: their long stride goes from one such corner to just behind another, the search ends
// half a pixel later, and one solid fills the picture.
void VerifyRaysEnd(Device& device)
{
    NeonFixture fixture(device);
    TurnOn(fixture);
    const double pixel = 0.2167 / (2.0 * std::numbers::sqrt2 - 1.0);
    fixture.SetPixel(pixel);
    // Strides that differ by a few millionths, because rounding decides which ones are hit.
    const Bar plate{.length = 400.0, .width = 400.0, .degrees = 90.0, .slant = 5.0e-4};
    ComPtr<ID3D11Resource> spans;
    g_neonTubes.spans.view->GetResource(&spans);
    for (const double corner : {6.5, 8.5, 9.5, 11.5})
        for (const bool isSheet : {false, true})
        {
            const double reach = corner * std::numbers::sqrt2 + 0.5;
            fixture.NextFrame();
            // Nearer than the plate, so that they stay when it is drawn.
            const auto stored = OneSolid(g_neonTubes.draw + 1U, isSheet);
            device.context->UpdateSubresource(
                spans.Get(), 0, nullptr, stored.data(), kPicture[0] * static_cast<UINT>(sizeof(stored[0])), 0);
            fixture.Draw({.bars = {plate}, .named = 2.0 * reach * pixel});
            RequireDone(device);
            const auto endless = g_neonTubes.draw << 24U | static_cast<std::uint32_t>(std::lround(reach * 64.0));
            FO4HDR_WARP_CHECK(std::ranges::count(fixture.ReadDepths(), endless) == std::ssize(stored));
        }
}

// Where one bar of a draw passes before another, it is round as if it was alone, and the other one ends there.
void VerifyPassingBars(Device& device)
{
    const Bar front{.length = 260.0, .width = 40.0, .degrees = 25.0, .depth = 0.4};
    const Bar back{.length = 180.0, .width = 30.0, .degrees = 100.0};
    auto bars = Solid(back, 0.8);
    std::ranges::copy(Solid(front, 0.8), std::back_inserter(bars));
    NeonFixture fixture(device);
    TurnOn(fixture);
    const auto light = FlatLight({});
    const auto drawn = DrawSign(fixture, {.bars = bars});
    FO4HDR_WARP_CHECK(Matches(
        drawn.pixels, 0.08 * light[0], [&](Point at) { return RoundLight(front, light, at); }, 0.005));
    // The other one's middle, in the last pixels before the crossing.
    FO4HDR_WARP_CHECK(drawn.Shading(163, 78) < 0.8);
}

// Two strokes whose middle lines meet at 22 degrees, 70 pixels behind the picture's middle, turned any way.
[[nodiscard]] std::vector<Bar> MeetingStrokes(double degrees)
{
    const auto along = [](double way) -> Point {
        const double angle = way * std::numbers::pi / 180.0;
        return {70.0 * std::cos(angle), 70.0 * std::sin(angle)};
    };
    const auto back = along(degrees);
    std::vector<Bar> strokes;
    for (const double way : {degrees - 11.0, degrees + 11.0})
        strokes.push_back({.middle = {160.0 - back[0] + along(way)[0], 100.0 - back[1] + along(way)[1]},
            .length = 140.0, .width = 30.0, .degrees = way});
    return strokes;
}

// The share of a shape's pixels at which an edge is stored that is over 3 pixels farther than the nearest one.
[[nodiscard]] double MissedEdges(const std::vector<std::uint32_t>& depths, const Shape& shape)
{
    double missed{}, count{};
    for (std::size_t index = 0; index < depths.size(); ++index)
    {
        const double exact = shape.Depth(static_cast<int>(index % kPicture[0]), static_cast<int>(index / kPicture[0]));
        if (exact <= 0.0) continue;
        missed += (depths[index] & 65535U) / 64.0 > exact + 3.0;
        ++count;
    }
    return missed / count;
}

// The model's light in one of the strokes from 4 pixels past the end of their gap on.
[[nodiscard]] std::optional<Color> MeetingLight(const std::vector<Bar>& strokes, const Color& light, Point at)
{
    std::optional<Color> round;
    for (const auto& stroke : strokes)
        if (!round && stroke.Place(at)[0] + 0.5 * stroke.length > 78.6 + 4.0) round = RoundLight(stroke, light, at);
    return round;
}

// Round the narrow end of the gap between two strokes that meet, all rays of a single pixel could pass it by. The
// search finds no edge much farther than the nearest one, and with its bends smoothed each stroke is round up to that
// end.
void VerifyNarrowGaps(Device& device)
{
    constexpr int kTurns{9};
    NeonFixture fixture(device);
    g_activeSettings.lighting.neonSmoothsBends = true;
    TurnOn(fixture);
    const auto light = FlatLight({});
    double missed{};
    for (int turn = 0; turn < kTurns; ++turn)
    {
        const auto strokes = MeetingStrokes(360.0 * turn / kTurns);
        fixture.NextFrame();
        fixture.Draw({.bars = strokes});
        missed += MissedEdges(fixture.ReadDepths(), Shape(strokes)) / kTurns;
        FO4HDR_WARP_CHECK(Matches(
            fixture.Read(), 0.1 * light[0], [&](Point at) { return MeetingLight(strokes, light, at); }, 0.005));
    }
    if (missed >= 0.015) std::cerr << "The nearest edge is missed in " << missed << " of the pixels\n";
    FO4HDR_WARP_CHECK(missed < 0.015);
}

// How far the bright middle of a bent tube runs from its bars' own middle lines, in half widths and toward the inside
// of the bend, in the column this far from the corner.
[[nodiscard]] double InsideBend(const DrawnShape& drawn, double width, double slope, int fromCorner)
{
    const int column = 160 + fromCorner;
    const double line = 70.0 + slope * std::abs(fromCorner + 0.5);
    double light{}, moment{};
    for (int row = static_cast<int>(line - 0.7 * width); row <= static_cast<int>(line + 0.7 * width); ++row)
    {
        // Only the brightest part tells where the middle is.
        const double bright = std::max(drawn.Shading(column, row) - 1.3, 0.0);
        light += bright;
        moment += bright * (row + 0.5 - line);
    }
    return moment / light / (0.5 * width);
}

// Letters are too wide to be round, but their overlapping parts light a pixel once, too. From where on the game's own
// shader draws all its light, ours gives the same.
void VerifyWideOverlaps(Device& device)
{
    const Bar back{.length = 300.0, .width = 160.0, .depth = 0.6};
    const Bar front{.length = 180.0, .width = 160.0, .degrees = 90.0, .depth = 0.4};
    NeonFixture fixture(device);
    TurnOn(fixture);
    const auto middle = [&] {
        fixture.NextFrame();
        fixture.Draw({.bars = {back, front}});
        return DrawnShape{fixture.Read(), FlatLight({})[0]}.Shading(160, 100);
    };
    FO4HDR_WARP_CHECK(std::abs(middle() - 1.0) < 1.0e-4);
    FrameConstants frame{};
    frame.values[20][0] = static_cast<float>(0.5 * kWidest / 2.49 * kPicture[0] / kViewDepth);
    fixture.SetFrame(frame);
    FO4HDR_WARP_CHECK(std::abs(middle() - 2.0) < 1.0e-4);
}

// A bend of 30 degrees runs in a curve with the switch on and is a corner with it off. Away from it nothing changes.
void VerifySmoothBends(Device& device)
{
    constexpr double kWidth{40.0}, kSlope{0.26795};  // The tangent of 15 degrees.
    const double along = 80.0 * std::cos(std::numbers::pi / 12.0);
    const double down = 80.0 * std::sin(std::numbers::pi / 12.0);
    // Both reach a little past the corner, which fills its outer side.
    const std::vector bars{Bar{.middle = {160.0 - along, 70.0 + down}, .length = 170.0, .width = kWidth,
                               .degrees = -15.0, .depth = 0.4},
        Bar{.middle = {160.0 + along, 70.0 + down}, .length = 170.0, .width = kWidth, .degrees = 15.0}};
    NeonFixture fixture(device);
    for (const bool smooths : {true, false})
    {
        g_activeSettings.lighting.neonSmoothsBends = smooths;
        TurnOn(fixture);
        fixture.NextFrame();
        fixture.Draw({.bars = bars});
        const DrawnShape drawn{fixture.Read(), FlatLight({})[0]};
        const double corner = InsideBend(drawn, kWidth, kSlope, 0);
        if ((corner > 0.12) != smooths) std::cerr << "The bend's middle is " << corner << " half widths inside\n";
        FO4HDR_WARP_CHECK((corner > 0.12) == smooths);
        for (const int away : {-60, 60})
            FO4HDR_WARP_CHECK(std::abs(InsideBend(drawn, kWidth, kSlope, away)) < 0.05);
    }
}

// A tube that leaves the picture is round up to the border, also at the odd edges of a picture smaller than its target.
void VerifyTubeAcrossBorder(Device& device)
{
    NeonFixture fixture(device);
    TurnOn(fixture);
    const auto light = FlatLight({});
    for (const auto& [view, bar] : {std::pair{kPicture, Bar{.middle = {20.0, 100.0}, .degrees = 30.0}},
             std::pair{Extent{243U, 151U}, Bar{.middle = {223.0, 75.0}, .degrees = 30.0}},
             std::pair{Extent{243U, 151U}, Bar{.middle = {120.0, 131.0}, .degrees = 60.0}}})
    {
        fixture.view = view;
        FrameConstants frame{};
        frame.values[20][0] = static_cast<float>(0.5 * kUnitsPerPixel * view[0] / kViewDepth);
        fixture.SetFrame(frame);
        fixture.NextFrame();
        fixture.Draw({.bars = {bar}});
        FO4HDR_WARP_CHECK(Matches(fixture.Read(), 0.1 * light[0], [&](Point at) -> std::optional<Color> {
            return at[0] < view[0] && at[1] < view[1] ? RoundLight(bar, light, at) : Color{};
        }, 0.001));
    }
}

// Two tubes side by side are each round, over many draws, and do not see an earlier frame's.
void VerifyNeighbors(Device& device)
{
    NeonFixture fixture(device);
    TurnOn(fixture);
    const std::array bars{Bar{.middle = {160.0, 70.0}}, Bar{.middle = {160.0, 130.0}}};
    for (unsigned frame = 0; frame < 140U; ++frame)
    {
        fixture.NextFrame();
        for (const auto& bar : bars) fixture.Draw({.bars = {bar}});
    }
    const auto light = FlatLight({});
    FO4HDR_WARP_CHECK(Matches(fixture.Read(), 0.05 * light[0],
        [&](Point at) { return RoundLight(bars[at[1] < 100.0 ? 0U : 1U], light, at); }));
}

// Our draws leave the depth buffer alone, so a draw's far parts still show through its near ones, as the
// game adds them, and what is behind the scene stays hidden.
void VerifyNeonDepth(Device& device)
{
    NeonFixture fixture(device);
    TurnOn(fixture);
    const Bar back{.length = 120.0, .depth = 0.6};
    const Bar front{.length = 60.0, .depth = 0.4};
    const NeonDraw layers{.bars = {back, front}, .color = {4.0, 4.0, 3.0}};
    fixture.NextFrame();
    fixture.Draw(layers);
    const auto light = FlatLight(layers);
    const auto inside = [](const Bar& bar, Point at) {
        const auto [along, across] = bar.Place(at);
        return std::abs(along) < 0.5 * bar.length && std::abs(across) < 0.5 * bar.width;
    };
    FO4HDR_WARP_CHECK(Matches(fixture.Read(), 1.0e-4, [&](Point at) {
        return std::optional{Scaled(light, double(inside(back, at)) + double(inside(front, at)))};
    }));
    // A second tube behind the first shows only beside it.
    const Bar behind{.length = 240.0, .depth = 0.8};
    fixture.Draw({.bars = {behind}});
    FO4HDR_WARP_CHECK(Matches(fixture.Read(), 1.0e-4, [&](Point at) -> std::optional<Color> {
        if (inside(behind, at) && !inside(back, at)) return std::nullopt;
        return Scaled(light, double(inside(back, at)) + double(inside(front, at)));
    }));
}

// What only the game's own depth test lets through has no place in our images and gets the game's flat light, also
// behind an earlier draw's tube.
void VerifyBeyondOurDepthTest(Device& device)
{
    NeonFixture fixture(device);
    TurnOn(fixture);
    fixture.NextFrame();
    fixture.Draw({.bars = {Bar{.depth = 0.3}}});
    const DrawnShape before{fixture.Read(), FlatLight({})[0]};
    device.context->ClearDepthStencilView(fixture.depth.Get(), D3D11_CLEAR_DEPTH, 0.3F, 0);
    const D3D11_DEPTH_STENCIL_DESC none{};
    CheckHresult(device.device->CreateDepthStencilState(&none, fixture.depthState.ReleaseAndGetAddressOf()),
        "No depth test");
    fixture.Draw({.bars = {Bar{.depth = 0.8}, Bar{.middle = {160.0, 25.0}, .width = 30.0, .depth = 0.8}}});
    const DrawnShape after{fixture.Read(), before.light};
    for (const int y : {25, 100})
        FO4HDR_WARP_CHECK(std::abs(after.Shading(160, y) - before.Shading(160, y) - 1.0) < 1.0e-4);
}

// The night's settings have the programs made by day, when no draw takes them yet.
void VerifyNeonReadyForNight(Device& device)
{
    for (const auto setting : {&LightingSettings::neonRoundnessPercent, &LightingSettings::neonSurfaceLightPercent})
    {
        NeonFixture fixture(device);
        fixture.NextFrame();
        FO4HDR_WARP_CHECK(!g_neonTubes.ready);
        g_outdoorSettings[1].lighting.*setting = 100.0;
        fixture.NextFrame();
        FO4HDR_WARP_CHECK(g_neonTubes.ready && !g_neonTubesActive);
        g_outdoorSettings = {};
    }
}

// The game's own shader draws while the setting is off, before the images exist, in another size's target and
// inside an occlusion query.
void VerifyWhenNeonRuns(Device& device)
{
    NeonFixture fixture(device);
    const auto drewStandIn = [&] { return fixture.DrewStandIn(); };
    fixture.NextFrame();
    fixture.Draw({});
    FO4HDR_WARP_CHECK(!g_neonTubesActive && drewStandIn());
    g_activeSettings.lighting.neonRoundnessPercent = 100.0;
    fixture.NextFrame();
    // The programs do not wait for a tube.
    const auto* const program = g_neonTubes.programs[0].Get();
    FO4HDR_WARP_CHECK(program != nullptr);
    fixture.Draw({});
    FO4HDR_WARP_CHECK(g_neonTubesActive && !g_neonTubes.spans.view && drewStandIn());
    FO4HDR_WARP_CHECK(ReadGameLightGains().neonTubes);
    fixture.NextFrame();
    FO4HDR_WARP_CHECK((g_neonTubes.size == ImageExtent{kPicture[0], kPicture[1]}));
    fixture.Draw({});
    FO4HDR_WARP_CHECK(!drewStandIn());

    const D3D11_QUERY_DESC occlusion{D3D11_QUERY_OCCLUSION, 0};
    ComPtr<ID3D11Query> query;
    CheckHresult(device.device->CreateQuery(&occlusion, &query), "Neon occlusion query");
    fixture.NextFrame();
    device.context->Begin(query.Get());
    fixture.Draw({});
    device.context->End(query.Get());
    FO4HDR_WARP_CHECK(drewStandIn());

    // The tube's width takes the frame's constants.
    fixture.NextFrame();
    fixture.Bind({});
    ID3D11Buffer* const none = nullptr;
    device.context->VSSetConstantBuffers(12, 1, &none);
    device.context->Draw(6, 0);
    FO4HDR_WARP_CHECK(drewStandIn());

    // A smaller target beside the scene draws the game's shader and does not take its images away.
    const auto smaller = CreateSizedTexture(*device.device.Get(),
        {64U, 64U, DXGI_FORMAT_R32G32B32A32_FLOAT, D3D11_BIND_RENDER_TARGET});
    fixture.NextFrame();
    fixture.Draw({});
    fixture.Bind({});
    device.context->OMSetRenderTargets(1, smaller.rtv.GetAddressOf(), nullptr);
    device.context->Draw(6, 0);
    const auto draw = g_neonTubes.draw;
    fixture.NextFrame();
    FO4HDR_WARP_CHECK((g_neonTubes.size == ImageExtent{kPicture[0], kPicture[1]}) && g_neonTubes.draw == draw);

    // Nor by itself, until it has been the only one for a while. A larger one gets its images at once. The
    // programs outlast both changes.
    for (std::uint32_t frame = 1; frame <= kNeonIdleFrames; ++frame)
    {
        FO4HDR_WARP_CHECK((g_neonTubes.size == ImageExtent{kPicture[0], kPicture[1]}));
        fixture.Bind({});
        device.context->OMSetRenderTargets(1, smaller.rtv.GetAddressOf(), nullptr);
        device.context->Draw(6, 0);
        fixture.NextFrame();
    }
    FO4HDR_WARP_CHECK((g_neonTubes.size == ImageExtent{64U, 64U}));
    // Unless they were refused before, which leaves the draw to the game.
    g_neonTubes.refused = {kPicture[0], kPicture[1]};
    fixture.Draw({});
    fixture.NextFrame();
    fixture.Draw({});
    FO4HDR_WARP_CHECK((g_neonTubes.size == ImageExtent{64U, 64U}) && drewStandIn());
    g_neonTubes.refused = {};
    fixture.NextFrame();
    FO4HDR_WARP_CHECK((g_neonTubes.size == ImageExtent{kPicture[0], kPicture[1]}));
    FO4HDR_WARP_CHECK(g_neonTubes.programs[0].Get() == program);

    g_activeSettings.lighting.neonRoundnessPercent = 0.0;
    fixture.NextFrame();
    FO4HDR_WARP_CHECK(!g_neonTubesActive && !g_neonTubes.spans.view);
    fixture.Draw({});
    FO4HDR_WARP_CHECK(drewStandIn());
}

// One of the widest tube's widths in pixels at which rounding cannot show.
constexpr double kFar{2.49};

// From where the widest tube is at most 2.5 pixels wide, the game's shader draws alone. What the game layer says of the
// distance counts for one draw.
void VerifyFarTubes(Device& device)
{
    NeonFixture fixture(device);
    TurnOn(fixture);
    const auto rounds = [&](std::optional<double> widestPixels, float named = 0.0F) {
        fixture.NextFrame();
        const double widest = named > 0.0F ? named : kWidest;
        if (widestPixels) SetEffectDraw({static_cast<float>(widest * kPicture[0] / *widestPixels), named});
        const auto before = g_neonTubes.draw;
        fixture.Draw({});
        return g_neonTubes.draw != before;
    };
    FO4HDR_WARP_CHECK(rounds(std::nullopt) && rounds(2.51) && !rounds(kFar) && !rounds(0.1) && rounds(std::nullopt));
    FO4HDR_WARP_CHECK(rounds(2.51, 6.0F) && !rounds(kFar, 6.0F));
}

// One pixel looks for every four from where the widest tube is 35 pixels wide on, and where its distance is not known.
void VerifyWhoLooks(Device& device)
{
    NeonFixture fixture(device);
    TurnOn(fixture);
    const auto oneForFour = [&](double viewWidth) {
        fixture.NextFrame();
        SetEffectDraw({static_cast<float>(viewWidth)});
        fixture.Draw({});
        return fixture.ReadDepths(g_neonTubes.quarter)[50U * kPicture[0] / 2U + 80U] >> 24U == g_neonTubes.draw;
    };
    const double onePixel = kWidest * kPicture[0];
    FO4HDR_WARP_CHECK(oneForFour(0.0) && oneForFour(onePixel / 35.1) && !oneForFour(onePixel / 34.9));
}

// Our shader would draw every width flat there, too.
void VerifyFarTubesAreFlat(Device& device)
{
    NeonFixture fixture(device);
    TurnOn(fixture);
    FrameConstants frame{};
    frame.values[20][0] = static_cast<float>(0.5 * kWidest / kFar * kPicture[0] / kViewDepth);
    fixture.SetFrame(frame);
    for (const double width : {1.0, 2.0, 3.0, 4.0, 12.0})
    {
        // No pixel's center lies on an edge.
        const Bar bar{.middle = {160.2, 100.3}, .width = width};
        fixture.NextFrame();
        const auto before = g_neonTubes.draw;
        fixture.Draw({.bars = {bar}});
        const auto light = FlatLight({});
        FO4HDR_WARP_CHECK(g_neonTubes.draw != before);
        FO4HDR_WARP_CHECK(Matches(fixture.Read(), 1.0e-5, [&](Point at) -> std::optional<Color> {
            const auto [along, across] = bar.Place(at);
            const bool inside = std::abs(along) < 0.5 * bar.length && std::abs(across) < 0.5 * bar.width;
            return Scaled(light, inside ? 1.0 : 0.0);
        }));
    }
}

void VerifyNeonInSdr(Device& device)
{
    NeonFixture fixture(device);
    SetSdrModeActive(true);
    // The game's own SDR curve, which needs no operator table.
    g_activeSettings.productionAlgorithm = ProductionToneMapperAlgorithm::native;
    FO4HDR_WARP_CHECK(BuildSdrReplacementShaders(device.device.Get()));
    TurnOn(fixture);
    const Bar bar{};
    fixture.NextFrame();
    fixture.Draw({.bars = {bar}});
    const auto light = FlatLight({});
    FO4HDR_WARP_CHECK(
        Matches(fixture.Read(), 0.05 * light[0], [&](Point at) { return RoundLight(bar, light, at); }));
    SetSdrModeActive(false);
}

// These run with a look for each pixel and with one for four.
constexpr std::array kShapeTests{VerifyRoundTubes, VerifyTexturedTubes, VerifyTextureOpacity, VerifyWideNamedTubes,
    VerifyEdgeDirections, VerifyFadingTubes, VerifyFlatShapes, VerifyLamp, VerifyJoints, VerifyOverlaps,
    VerifyWideOverlaps, VerifyStrokes, VerifyStrokesInPlace, VerifyStrokesFromAfar, VerifyOpenStrokes, VerifyThinSolids,
    VerifyTwistedSolids, VerifyRaysEnd, VerifyPassingBars, VerifyNarrowGaps, VerifySmoothBends, VerifyTubeAcrossBorder,
    VerifyNeighbors, VerifyNeonDepth, VerifyBeyondOurDepthTest};

} // namespace

void VerifyNeonTubes(Device& device)
{
    auto native = CreateNativeContextDevice(device);
    VerifyNeonReadyForNight(native);
    VerifyWhenNeonRuns(native);
    for (const bool farAway : {false, true})
    {
        NeonFixture::farAway = farAway;
        for (const auto verify : kShapeTests) verify(native);
    }
    NeonFixture::farAway = false;
    VerifyWhoLooks(native);
    VerifyFarTubes(native);
    VerifyFarTubesAreFlat(native);
    VerifyNeonInSdr(native);
    std::cout << "Neon tubes: round and joined against separate models, flat shapes, neighbors, depth and the game's state checked\n";
}

} // namespace fo4hdr::tests::gpu
