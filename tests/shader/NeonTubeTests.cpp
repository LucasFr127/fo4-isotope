// SPDX-License-Identifier: LicenseRef-FO4Isotope-GPL-3.0-or-later-with-CommonLibF4-Exceptions

#include "NeonDrawFixture.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <iostream>
#include <numbers>
#include <optional>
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
        FO4HDR_WARP_CHECK(Matches(fixture.Read(), 1.0e-5, [&](Point at) -> std::optional<Color> {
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

// Where tubes meet, as in the letters T, V and E and in a crossing, the light follows the shape they make
// together, and each tube's middle stays bright through the joint.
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
        fixture.NextFrame();
        fixture.Draw({.bars = bars});
        const DrawnShape drawn{fixture.Read(), FlatLight({})[0]};
        const auto [mean, farOff] = ShapeErrors(drawn, Shape(bars));
        const double darkest = DarkestMiddle(drawn, bars);
        const bool follows = mean <= 0.05 && farOff <= 0.02 && darkest >= 1.2;
        if (!follows)
            std::cerr << "A joint is off by " << mean << " on average, " << farOff
                      << " of its pixels far off, its darkest middle " << darkest << '\n';
        FO4HDR_WARP_CHECK(follows);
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
        FO4HDR_WARP_CHECK((g_neonTubes.nearest.view != nullptr) == hides);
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
    // So does a draw with another mod's view in the slot of a second target, which stays there.
    fixture.neighborSlot = 1;
    FO4HDR_WARP_CHECK(draw(100.0, true).pixels == twice.pixels);
    fixture.neighborSlot = 2;
    // And every draw where there was no memory for that target.
    FO4HDR_WARP_CHECK(draw(100.0, false).pixels == twice.pixels && !g_neonTubes.nearest.view);
    g_neonTubes.refusedNearest = g_neonTubes.size;
    g_activeSettings.lighting.neonHidesOverlaps = true;
    fixture.NextFrame();
    fixture.Draw({.bars = bars});
    FO4HDR_WARP_CHECK(!g_neonTubes.nearest.view && fixture.Read() == twice.pixels);
}

// An upright face from this column on, which gets so many units farther with each unit to the right and is this far
// behind a plane of its own at column 140.
[[nodiscard]] Bar Face(double from, double size, double slope, double behind = 0.0)
{
    const auto depth = [&](double x) {
        return 0.4 + (slope * (x - 140.0) * kUnitsPerPixel + behind) / (0.1 * kViewDepth);
    };
    // Turned so that its width runs to the right.
    return {.middle = {from + 0.5 * size, 100.0}, .length = 400.0, .width = size, .degrees = -90.0,
        .depth = depth(from + 0.5 * size), .slant = depth(from + size) - depth(from)};
}

// Two upright strokes of these widths with a gap of 0.3 units, seen from 25 degrees aside, so that the left one's side
// fills the gap and goes on behind the right one. Their slopes are the tangents of 25 and 65 degrees.
[[nodiscard]] std::vector<Bar> StrokesFromAside(double left, double right)
{
    return {Face(140.0, std::min(46.0, 13.0 + right), 2.1445), Face(140.0 - left, left, -0.4663),
        Face(155.0, right, -0.4663)};
}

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

// Whether each stroke is round by itself, the left one with the part of its side that is not in the groove, and the
// groove dark, once they are turned back. Near the picture's border slanted ones do not count, because beyond it they
// do not go on the same way.
[[nodiscard]] bool AreApart(const DrawnShape& strokes, double left, double right, double degrees = 0.0)
{
    const auto light = FlatLight({});
    return Matches(strokes.pixels, 0.08 * light[0], [&](Point at) -> std::optional<Color> {
        const auto place = Bar{.degrees = degrees}.Place(at);
        const Point back{160.0 + place[0], 100.0 + place[1]};
        const double border = std::min({at[0], at[1], kPicture[0] - at[0], kPicture[1] - at[1]});
        if (std::fmod(degrees, 90.0) != 0.0 && border < 30.0) return std::nullopt;
        if (std::abs(back[0] - 151.0) < 3.0) return Color{};
        if (std::abs(back[0] - 151.0) < 5.5) return std::nullopt;
        return RoundLight(
            back[0] < 150.0 ? Upright(140.0 - left, 147.0) : Upright(155.0, 155.0 + right), light, back);
    }, 0.005);
}

// Whether both are flat, as parts of one shape that is too wide for a tube.
[[nodiscard]] bool AreOneShape(const DrawnShape& strokes)
{
    return std::abs(strokes.Shading(90, 100) - 1.0) < 1.0e-4 && std::abs(strokes.Shading(205, 100) - 1.0) < 1.0e-4;
}

// The strokes of a sign stay apart from aside, where they would be one shape, and the groove between them is dark.
// Without the sign's name, with the switch off and from far away they are that one shape.
void VerifyGrooves(Device& device)
{
    constexpr double kSign{3.6};
    const auto strokes = StrokesFromAside(100.0, 100.0);
    NeonFixture fixture(device);
    TurnOn(fixture);
    const auto draw = [&](const std::vector<Bar>& bars, double named, double widestPixels = 1000.0) {
        fixture.NextFrame();
        fixture.Bind({.bars = bars});
        SetEffectDraw({static_cast<float>(named * kPicture[0] / widestPixels), static_cast<float>(named)});
        device.context->Draw(6U * static_cast<UINT>(bars.size()), 0);
        return DrawnShape{fixture.Read(), FlatLight({})[0]};
    };
    // Thin ones, too, and where the front of only one is wide enough to tell that it is at a right angle to the side.
    for (const auto& [left, right] : {Point{100.0, 100.0}, Point{50.0, 50.0}, Point{100.0, 23.0}, Point{20.0, 100.0}})
        FO4HDR_WARP_CHECK(AreApart(draw(StrokesFromAside(left, right), kSign), left, right));
    for (const double degrees : {40.0, 90.0, 180.0, 270.0})
        FO4HDR_WARP_CHECK(
            AreApart(draw(Turned(StrokesFromAside(50.0, 50.0), degrees), kSign), 50.0, 50.0, degrees));
    FO4HDR_WARP_CHECK(AreOneShape(draw(strokes, 0.0)));
    FO4HDR_WARP_CHECK(!AreOneShape(draw(strokes, kSign, 8.1)) && AreOneShape(draw(strokes, kSign, 7.9)));
    // A face as flat as this one is no side, as where the tubes of a sign meet, however much nearer the next part is.
    FO4HDR_WARP_CHECK(AreOneShape(draw({Face(40.0, 100.0, 0.5), Face(140.0, 100.0, 0.0, -1.0)}, kSign)));
    // Where two tubes of three sides cross, nothing is at a right angle, and they are round as one, however wide the
    // nearer one is. The first two faces are the farther tube.
    const auto crossing = draw({Face(100.0, 20.0, -1.7321, -0.6928), Face(120.0, 20.0, 1.7321, 0.6928),
                                   Face(140.0, 30.0, 1.7321, -1.0), Face(170.0, 60.0, 0.0, 0.0392)}, kSign);
    const auto light = FlatLight({});
    FO4HDR_WARP_CHECK(Matches(crossing.pixels, 0.08 * light[0],
        [&](Point at) { return RoundLight(Upright(100.0, 230.0), light, at); }, 0.005));
    // Here both fronts are too thin to tell the angle. Only a side 1.5 units behind the next front is in a groove all
    // the same.
    const auto betweenThin = [&](double slope) {
        return draw({Face(140.0, 20.0, slope), Face(120.0, 20.0, -1.0 / slope), Face(148.0, 23.0, -1.0 / slope)},
            kSign).Shading(146, 100);
    };
    FO4HDR_WARP_CHECK(betweenThin(12.5) < 1.0e-4 && betweenThin(10.0) > 0.2);
    g_activeSettings.lighting.neonHidesOverlaps = false;
    fixture.NextFrame();
    const auto added = draw(strokes, kSign);
    FO4HDR_WARP_CHECK(AreOneShape(added) && std::abs(added.Shading(150, 100) - 1.0) < 1.0e-4);
    // Neon Surface Light needs the image that tells the grooves, but the switch still decides.
    g_activeSettings.lighting.neonSurfaceLightPercent = 50.0;
    fixture.NextFrame();
    FO4HDR_WARP_CHECK(g_neonTubes.nearest.view && draw(strokes, kSign).pixels == added.pixels);
}

// A groove has to be a pixel wide, also where the game layer cannot say how far the sign is.
void VerifyThinGrooves(Device& device)
{
    NeonFixture fixture(device);
    TurnOn(fixture);
    const auto inGroove = [&](double unitsPerPixel) {
        FrameConstants frame{};
        frame.values[20][0] = static_cast<float>(0.5 * unitsPerPixel * kPicture[0] / kViewDepth);
        fixture.SetFrame(frame);
        fixture.NextFrame();
        const double scale = unitsPerPixel / kUnitsPerPixel;
        fixture.Draw({.bars = {Face(140.0, 3.0, 2.1445 * scale), Face(130.0, 10.0, -0.4663 * scale),
                          Face(141.0, 10.0, -0.4663 * scale)},
            .named = 3.6});
        return DrawnShape{fixture.Read(), FlatLight({})[0]}.Shading(140, 100);
    };
    FO4HDR_WARP_CHECK(inGroove(0.44) < 1.0e-4 && std::abs(inGroove(0.46) - 1.0) < 1.0e-4);
}

// With under 16 pixels for a game unit no angle can be told. Then only a next stroke that is wide with its side, or a
// side as deep as only letters have, makes a groove.
void VerifyCoarseGrooves(Device& device)
{
    NeonFixture fixture(device);
    TurnOn(fixture);
    // The third pixel of a side with this slope, beside a stroke this many units wide.
    const auto isGroove = [&](double pixelsPerUnit, double width, double slope) {
        const double scale = 1.0 / (pixelsPerUnit * kUnitsPerPixel);
        FrameConstants frame{};
        frame.values[20][0] = static_cast<float>(0.5 * kPicture[0] / (pixelsPerUnit * kViewDepth));
        fixture.SetFrame(frame);
        fixture.NextFrame();
        fixture.Draw({.bars = {Face(140.0, 18.0, slope * scale), Face(124.0, 16.0, -scale / slope),
                          Face(147.0, width * pixelsPerUnit, -scale / slope)},
            .named = 3.6});
        return DrawnShape{fixture.Read(), FlatLight({})[0]}.Shading(143, 100) < 1.0e-4;
    };
    FO4HDR_WARP_CHECK(!isGroove(12.0, 1.0, 1.0) && isGroove(12.0, 2.0, 1.0) && isGroove(12.0, 1.0, 5.0));
    FO4HDR_WARP_CHECK(isGroove(17.0, 1.0, 1.0));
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

// The mask leaves the depth buffer alone, so a draw's far parts still show through its near ones, as the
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

// The game's own shader draws while the setting is off, before the mask exists, in another size's target and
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
    FO4HDR_WARP_CHECK(g_neonTubesActive && !g_neonTubes.mask.view && drewStandIn());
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

    // A smaller target beside the scene draws the game's shader and does not take its mask away.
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
    fixture.Draw({});
    fixture.NextFrame();
    FO4HDR_WARP_CHECK((g_neonTubes.size == ImageExtent{kPicture[0], kPicture[1]}));
    FO4HDR_WARP_CHECK(g_neonTubes.programs[0].Get() == program);

    g_activeSettings.lighting.neonRoundnessPercent = 0.0;
    fixture.NextFrame();
    FO4HDR_WARP_CHECK(!g_neonTubesActive && !g_neonTubes.mask.view);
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

} // namespace

void VerifyNeonTubes(Device& device)
{
    auto native = CreateNativeContextDevice(device);
    VerifyNeonReadyForNight(native);
    VerifyWhenNeonRuns(native);
    VerifyRoundTubes(native);
    VerifyTexturedTubes(native);
    VerifyTextureOpacity(native);
    VerifyWideNamedTubes(native);
    VerifyEdgeDirections(native);
    VerifyFadingTubes(native);
    VerifyFlatShapes(native);
    VerifyLamp(native);
    VerifyJoints(native);
    VerifyOverlaps(native);
    VerifyWideOverlaps(native);
    VerifyGrooves(native);
    VerifyThinGrooves(native);
    VerifyCoarseGrooves(native);
    VerifyNarrowGaps(native);
    VerifySmoothBends(native);
    VerifyTubeAcrossBorder(native);
    VerifyNeighbors(native);
    VerifyNeonDepth(native);
    VerifyBeyondOurDepthTest(native);
    VerifyFarTubes(native);
    VerifyFarTubesAreFlat(native);
    VerifyNeonInSdr(native);
    std::cout << "Neon tubes: round and joined against separate models, flat shapes, neighbors, depth and the game's state checked\n";
}

} // namespace fo4hdr::tests::gpu
