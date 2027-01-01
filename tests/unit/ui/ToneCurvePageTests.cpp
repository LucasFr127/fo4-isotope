// SPDX-License-Identifier: LicenseRef-FO4Isotope-GPL-3.0-or-later-with-CommonLibF4-Exceptions
#include "../UnitTestSuite.hpp"
#include "ConfigurationText.hpp"
#include "SettingsTestPage.hpp"
#include "TestHarness.hpp"
#include "ToneCurveDrag.hpp"
#include "ToneCurveLanes.hpp"

#include <array>
#include <cmath>
#include <cstddef>
#include <random>
#include <string>
#include <variant>

namespace fo4hdr::tests {
namespace {

constexpr std::array kCurveRows{"tone-curve-main", "tone-curve-red", "tone-curve-green", "tone-curve-blue"};

void Choose(const TestPage& page, std::size_t curve, const std::string& shape)
{
    const auto& row = page.Row(kCurveRows[curve]);
    row.afterEdit({row.binding.set(shape), true, true});
}

[[nodiscard]] std::string Shown(const TestPage& page, std::size_t curve)
{
    return std::get<std::string>(page.Row(kCurveRows[curve]).binding.get());
}

// Each shape fits both outputs, shows its name back and goes to the graph.
void CheckShapes()
{
    for (const bool sdr : {false, true})
    {
        TestPage page(BuildToneCurvePage, sdr);
        const auto& options = std::get<ChoiceControl>(page.Row(kCurveRows[0]).control).options;
        FO4HDR_CHECK(options.size() == 5);
        FO4HDR_CHECK(Shown(page, 0) == options[0].key);
        for (std::size_t option = 1; option < options.size(); ++option)
        {
            const auto curve = option % kToneCurveCount;
            Choose(page, curve, options[option].key);
            const auto& chosen = page.draft.toneCurve.curves[curve];
            FO4HDR_CHECK(IsValidToneCurve(chosen));
            FO4HDR_CHECK(!IsStraightToneCurve(chosen));
            FO4HDR_CHECK(ToneCurveEndPercent(chosen) == (sdr ? 100.0 : 200.0));
            FO4HDR_CHECK(Shown(page, curve) == options[option].key);
            FO4HDR_CHECK(SelectedToneCurve() == curve);
        }
    }
}

// Any other curve is Custom, whose key is none. Reset gives the straight line back and leaves the curve on the graph.
void CheckReset()
{
    TestPage page(BuildToneCurvePage);
    FO4HDR_CHECK(!page.ResetEnabled(kToneCurveGroup));
    Choose(page, 3, "faded-film");
    Choose(page, 1, "medium-contrast");
    SelectToneCurvePoint(1);
    (void)MoveToneCurvePoint({12.5, 9.0});
    FO4HDR_CHECK(Shown(page, 1).empty());
    FO4HDR_CHECK(page.ResetEnabled(kToneCurveGroup));
    page.PressReset(kToneCurveGroup);
    FO4HDR_CHECK(page.draft == HdrSettings{});
    FO4HDR_CHECK(SelectedToneCurve() == 1);
}

// Points come where there is the most room, on the curve, until it is full.
void CheckAddedPoints()
{
    TestPage page(BuildToneCurvePage);
    auto& curve = page.draft.toneCurve.curves[0];
    SelectToneCurve(0);
    FO4HDR_CHECK(WidestToneCurveGap() == 50.0);
    FO4HDR_CHECK(AddToneCurvePoint(50.0));
    FO4HDR_CHECK((curve.points[1] == ToneCurvePoint{50.0, 50.0}));
    FO4HDR_CHECK(SelectedToneCurvePoint() == 1);
    FO4HDR_CHECK(Shown(page, 0).empty());
    (void)MoveToneCurvePoint({50.0, 40.0});
    while (const auto gap = WidestToneCurveGap())
    {
        FO4HDR_CHECK(AddToneCurvePoint(*gap));
        FO4HDR_CHECK(IsValidToneCurve(curve));
    }
    FO4HDR_CHECK(curve.count == kMaximumToneCurvePoints);
    FO4HDR_CHECK(!AddToneCurvePoint(3.0));
}

// Every point but the ends can go, and the last one leaves the two of a straight line.
void CheckRemovedPoints()
{
    TestPage page(BuildToneCurvePage);
    auto& curve = page.draft.toneCurve.curves[0];
    curve = CurveOf({{0.0, 0.0}, {30.0, 20.0}, {60.0, 70.0}, {200.0, 200.0}});
    SelectToneCurve(0);
    FO4HDR_CHECK(!ToneCurvePointRemovable(0));
    FO4HDR_CHECK(!ToneCurvePointRemovable(3));
    RemoveToneCurvePoint(3);
    FO4HDR_CHECK(curve.count == 4);
    RemoveToneCurvePoint(1);
    FO4HDR_CHECK(curve == CurveOf({{0.0, 0.0}, {60.0, 70.0}, {200.0, 200.0}}));
    RemoveToneCurvePoint(1);
    FO4HDR_CHECK(curve == CurveOf({{0.0, 0.0}, {200.0, 200.0}}));
}

// A point goes as far as the ones beside it let it, in steps of 0.1%, and the ends only up and down.
void CheckMoves()
{
    TestPage page(BuildToneCurvePage, true);
    auto& curve = page.draft.toneCurve.curves[2];
    curve = CurveOf({{0.0, 5.0}, {30.0, 25.0}, {60.0, 70.0}, {100.0, 90.0}});
    SelectToneCurve(2);
    const auto moves = [](std::size_t point, const ToneCurvePoint& to, const ToneCurvePoint& stop) {
        SelectToneCurvePoint(point);
        FO4HDR_CHECK(MoveToneCurvePoint(to) == stop);
    };
    moves(1, {40.04, 33.36}, {40.0, 33.4});
    moves(1, {90.0, 90.0}, {59.0, 70.0});
    moves(1, {-5.0, 0.0}, {1.0, 5.0});
    moves(0, {50.0, -10.0}, {0.0, 0.0});
    moves(9, {50.0, 130.0}, {100.0, 100.0});
    // A limit that an INI has put between two steps still holds.
    curve.points[2] = {60.004, 70.006};
    moves(1, {90.0, 90.0}, {59.004, 70.006});
    FO4HDR_CHECK(IsValidToneCurve(curve));
}

// No room between two points at the smallest distance, and none beside a third at twice that. A curve with fewer points
// keeps the selection on one of its own.
void CheckCrowdedPoints()
{
    TestPage page(BuildToneCurvePage, true);
    auto& curve = page.draft.toneCurve.curves[2];
    curve = CurveOf({{0.0, 0.0}, {20.0, 20.0}, {21.0, 20.0}, {22.0, 20.0}, {100.0, 100.0}});
    SelectToneCurve(2);
    FO4HDR_CHECK(!AddToneCurvePoint(20.5));
    FO4HDR_CHECK(curve.count == 5);
    SelectToneCurvePoint(2);
    FO4HDR_CHECK((MoveToneCurvePoint({50.0, 50.0}) == ToneCurvePoint{21.0, 20.0}));
    SelectToneCurvePoint(3);
    SelectToneCurve(1);
    FO4HDR_CHECK(SelectedToneCurvePoint() == 1);
}

// Input and Output show and move the selected point within its limits.
void CheckPointRows()
{
    TestPage page(BuildToneCurvePage);
    auto& curve = page.draft.toneCurve.curves[0];
    curve = CurveOf({{0.0, 0.0}, {40.0, 30.0}, {120.0, 110.0}, {200.0, 200.0}});
    SelectToneCurve(0);
    SelectToneCurvePoint(1);
    page.built.prepare(page.built);
    const auto& input = page.Row("tone-curve-input");
    const auto& output = page.Row("tone-curve-output");
    FO4HDR_CHECK(std::get<SliderControl>(input.control).minimum == 1.0);
    FO4HDR_CHECK(std::get<SliderControl>(input.control).maximum == 119.0);
    FO4HDR_CHECK(std::get<SliderControl>(output.control).maximum == 110.0);
    FO4HDR_CHECK(std::get<double>(input.binding.get()) == 40.0);
    FO4HDR_CHECK(std::get<double>(output.binding.set(50.0)) == 50.0);
    FO4HDR_CHECK((curve.points[1] == ToneCurvePoint{40.0, 50.0}));
}

// Input stays grey at the ends. The two rows have no Reset, also while they are dragged, and Reset all gives the curve
// back alone: the rows of a point that it no longer has must not move another one.
void CheckPointRowsAtTheEnds()
{
    TestPage page(BuildToneCurvePage);
    page.draft.toneCurve.curves[0] = CurveOf({{0.0, 0.0}, {40.0, 30.0}, {120.0, 110.0}, {200.0, 190.0}});
    SelectToneCurve(0);
    SelectToneCurvePoint(1);
    FO4HDR_CHECK(page.Enabled("tone-curve-input"));
    SelectToneCurvePoint(3);
    page.built.prepare(page.built);
    FO4HDR_CHECK(!page.Enabled("tone-curve-input"));
    const auto& input = page.Row("tone-curve-input");
    FO4HDR_CHECK(std::get<double>(input.binding.set(10.0)) == 200.0);
    FO4HDR_CHECK(DefaultToCompare(input, input.binding.get(), true) == input.binding.get());
    page.ResetAll();
    FO4HDR_CHECK(page.draft == HdrSettings{});
    FO4HDR_CHECK(!page.ResetAllEnabled());
}

// On a scene's page Reset gives back the curve that the scene follows, which can be one that has no name.
void CheckResetFollows()
{
    HdrSettings followed{};
    followed.toneCurve.curves[1] = CurveOf({{0.0, 3.0}, {200.0, 170.0}});
    HdrSettings draft = followed;
    SettingsPage page;
    bool commits{};
    CurrentSettingsFrame().draft = &draft;
    CurrentSettingsFrame().commitRequested = &commits;
    SettingsPageBuilder builder{page, followed, false};
    BuildToneCurvePage(builder);
    FO4HDR_CHECK(!ResetAllEnabled(page));
    draft.toneCurve.curves[1] = CurveOf({{0.0, 0.0}, {200.0, 150.0}});
    SelectToneCurve(1);
    FO4HDR_CHECK(ResetAllEnabled(page));
    ResetAll(page);
    FO4HDR_CHECK(draft == followed);
    CurrentSettingsFrame() = {};
}

// The other output takes a curve over with its own end.
void CheckCopies()
{
    TestPage page(BuildToneCurvePage);
    auto sdr = DefaultSdrSettings();
    sdr.toneCurve.curves[0] = CurveOf({{0.0, 0.0}, {30.0, 20.0}, {100.0, 95.0}});
    sdr.toneCurve.saturationPercent = 20.0;
    page.draft.toneCurve.curves[3] = CurveOf({{0.0, 9.0}, {200.0, 200.0}});
    const auto copied = WithPageCopied(page.built, page.draft, sdr).toneCurve;
    FO4HDR_CHECK(copied.curves[0] == CurveOf({{0.0, 0.0}, {30.0, 20.0}, {100.0, 95.0}, {200.0, 195.0}}));
    FO4HDR_CHECK(copied.curves[3] == ToneCurve{});
    FO4HDR_CHECK(copied.saturationPercent == 20.0);
}

// SDR gets white as it is in HDR on this display, whose peak Auto uses in place of the stored one. The point before
// white can then be raised to its stop.
void CheckCopiedWhite()
{
    TestPage page(BuildToneCurvePage, true);
    page.view.display.usablePeakNits = 400.0;
    HdrSettings hdr{};
    hdr.toneCurve.curves[0] = CurveOf({{0.0, 0.0}, {50.0, 40.0}, {200.0, 200.0}});
    const auto white = [&] {
        return WithPageCopied(page.built, page.draft, hdr).toneCurve.curves[0].points[2].outputPercent;
    };
    FO4HDR_CHECK(std::abs(white() - 92.8) < 0.1);
    hdr.displayPeakAuto = false;
    FO4HDR_CHECK(std::abs(white() - 89.2) < 0.1);
    page.draft = WithPageCopied(page.built, page.draft, hdr);
    auto& curve = page.draft.toneCurve.curves[0];
    SelectToneCurve(0);
    SelectToneCurvePoint(1);
    (void)MoveToneCurvePoint({50.0, 100.0});
    FO4HDR_CHECK(IsValidToneCurve(curve));
}

// A scene tells two curves of the player's own apart.
void CheckSceneComparison()
{
    const TestPage page(BuildToneCurvePage);
    const auto& scene = *page.Row(kCurveRows[0]).scene;
    HdrSettings one = page.draft, other = page.draft;
    one.toneCurve.curves[0] = CurveOf({{0.0, 1.0}, {200.0, 200.0}});
    other.toneCurve.curves[0] = CurveOf({{0.0, 2.0}, {200.0, 200.0}});
    FO4HDR_CHECK(scene.text(one) == scene.text(other));
    FO4HDR_CHECK(scene.differs(one, other));
    FO4HDR_CHECK(!scene.differs(one, one));
}

void EditAtRandom(const TestPage& page, std::mt19937& random, double end)
{
    std::uniform_real_distribution<double> place{-0.1 * end, 1.1 * end};
    SelectToneCurve(random() % kToneCurveCount);
    SelectToneCurvePoint(random() % kMaximumToneCurvePoints);
    switch (random() % 8U)
    {
    case 0: return Choose(page, SelectedToneCurve(), "faded-film");
    case 1: return RemoveToneCurvePoint(SelectedToneCurvePoint());
    case 2:
    case 3: return static_cast<void>(AddToneCurvePoint(place(random)));
    default: (void)MoveToneCurvePoint({place(random), place(random)});
    }
}

// Whatever a player does, the curve stays one that the settings accept, and the INI gives it back exactly.
void CheckAnyEditIsValid()
{
    std::mt19937 random{5};
    for (const bool sdr : {false, true})
    {
        TestPage page(BuildToneCurvePage, sdr);
        const double end = sdr ? 100.0 : 200.0;
        for (int edit = 0; edit < 4000; ++edit)
        {
            EditAtRandom(page, random, end);
            const auto& curve = ShownToneCurve(SelectedToneCurve());
            FO4HDR_CHECK(IsValidToneCurve(curve));
            ToneCurve read;
            FO4HDR_CHECK(ParseToneCurve(FormatToneCurve(curve), end, read));
            FO4HDR_CHECK(read == curve);
        }
    }
}

// SDR's main curve on the graph, where a line of text is 5% of the side.
struct GraphFixture
{
    TestPage page{BuildToneCurvePage, true};
    ToneCurve& curve{page.draft.toneCurve.curves[0]};
    GraphPointer pointer{.line = 0.05, .seconds = 10.0};

    explicit GraphFixture(const ToneCurve& start)
    {
        curve = start;
        SelectToneCurve(0);
        SelectToneCurvePoint(0);
    }
    ~GraphFixture() { EndToneCurveDrag(); }
    GraphFixture(const GraphFixture&) = delete;
    GraphFixture& operator=(const GraphFixture&) = delete;

    void Frame(double x, double y, bool held)
    {
        pointer.at = {x, y};
        pointer.pressed = held && !pointer.held;
        pointer.held = held;
        pointer.seconds += 1.0 / 60.0;
        DragOnToneCurve(pointer);
    }
    void Press(double x, double y)
    {
        Frame(x, y, true);
        Frame(x, y, true);
    }
    void Release() { Frame(pointer.at.x, pointer.at.y, false); }
    void Click(double x, double y)
    {
        Press(x, y);
        Release();
    }
};

const ToneCurve kBent = CurveOf({{0.0, 0.0}, {40.0, 30.0}, {100.0, 100.0}});

// A press near a point takes it as it is, and it then moves as far as the pointer.
void CheckPointDrag()
{
    GraphFixture graph(kBent);
    graph.Press(0.42, 0.31);
    FO4HDR_CHECK(SelectedToneCurvePoint() == 1);
    graph.Frame(0.424, 0.312, true);
    FO4HDR_CHECK(graph.curve == kBent);
    FO4HDR_CHECK(!graph.page.commitRequested);
    graph.Frame(0.52, 0.41, true);
    FO4HDR_CHECK((graph.curve.points[1] == ToneCurvePoint{50.0, 40.0}));
    FO4HDR_CHECK(graph.page.commitRequested);
    FO4HDR_CHECK(SliderHeld());
    graph.Release();
    FO4HDR_CHECK(!SliderHeld());
}

// A press on the line adds a point, and one away from both does nothing.
void CheckLinePress()
{
    GraphFixture graph(SdrStraightToneCurve());
    graph.Click(0.3, 0.6);
    FO4HDR_CHECK(graph.curve == SdrStraightToneCurve());
    FO4HDR_CHECK(!graph.page.commitRequested);
    graph.Press(0.5, 0.51);
    FO4HDR_CHECK(graph.curve.count == 3);
    FO4HDR_CHECK(graph.page.commitRequested);
    graph.Frame(0.5, 0.71, true);
    FO4HDR_CHECK(std::abs(graph.curve.points[1].outputPercent - 70.0) < 1.0);
    graph.Release();
}

// Two quick clicks on a point remove it. The click that adds one is not the first of them, nor is a drag, and a slow
// second click is none.
void CheckDoubleClick()
{
    GraphFixture graph(kBent);
    graph.Click(0.7, ToneCurveLine(kBent)[90].y);
    graph.Click(0.7, ToneCurveLine(kBent)[90].y);
    FO4HDR_CHECK(graph.curve.count == 4);
    graph.Press(0.4, 0.3);
    graph.Frame(0.45, 0.3, true);
    graph.Release();
    graph.Click(0.45, 0.3);
    FO4HDR_CHECK(graph.curve.count == 4);
    graph.pointer.seconds += 1.0;
    graph.Click(0.45, 0.3);
    FO4HDR_CHECK(graph.curve.count == 4);
    graph.page.commitRequested = false;
    graph.Click(0.45, 0.3);
    FO4HDR_CHECK(graph.curve.count == 3);
    FO4HDR_CHECK(graph.page.commitRequested);
    // The ends stay, and a second press on one still holds it.
    graph.Click(0.0, 0.0);
    graph.Press(0.0, 0.0);
    graph.Frame(0.0, 0.1, true);
    FO4HDR_CHECK(graph.curve.points[0].outputPercent == 10.0);
}

// Shift keeps the input and Ctrl the output, and letting go of either does not make the point jump. Alt slows it.
void CheckDragKeys()
{
    GraphFixture graph(kBent);
    graph.Press(0.4, 0.3);
    graph.pointer.keepsInput = true;
    graph.Frame(0.5, 0.4, true);
    FO4HDR_CHECK((graph.curve.points[1] == ToneCurvePoint{40.0, 40.0}));
    graph.pointer.keepsInput = false;
    graph.Frame(0.5, 0.4, true);
    FO4HDR_CHECK((graph.curve.points[1] == ToneCurvePoint{40.0, 40.0}));
    graph.pointer.keepsOutput = true;
    graph.Frame(0.6, 0.6, true);
    FO4HDR_CHECK((graph.curve.points[1] == ToneCurvePoint{50.0, 40.0}));
    graph.pointer.keepsOutput = false;
    graph.pointer.fine = true;
    graph.Frame(0.7, 0.7, true);
    FO4HDR_CHECK((graph.curve.points[1] == ToneCurvePoint{52.0, 42.0}));
}

// A number that was still being typed at the press moves the point away, which the press holds all the same.
void CheckPressWhileTyping()
{
    GraphFixture graph(kBent);
    graph.Frame(0.4, 0.3, true);
    graph.curve.points[1].outputPercent = 60.0;
    graph.Frame(0.4, 0.3, true);
    FO4HDR_CHECK(graph.curve.count == 3);
    graph.Frame(0.4, 0.2, true);
    FO4HDR_CHECK((graph.curve.points[1] == ToneCurvePoint{40.0, 50.0}));
}

}  // namespace

void TestToneCurvePage()
{
    for (const auto check : {CheckShapes, CheckReset, CheckAddedPoints, CheckRemovedPoints, CheckMoves, CheckCrowdedPoints,
             CheckPointRows, CheckPointRowsAtTheEnds, CheckResetFollows, CheckCopies, CheckCopiedWhite,
             CheckSceneComparison, CheckAnyEditIsValid, CheckPointDrag, CheckLinePress, CheckDoubleClick, CheckDragKeys,
             CheckPressWhileTyping})
        check();
}

}  // namespace fo4hdr::tests
