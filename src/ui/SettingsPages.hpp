// SPDX-License-Identifier: LicenseRef-FO4Isotope-GPL-3.0-or-later-with-CommonLibF4-Exceptions
// The menu's pages: what their rows read and edit, and the builder that puts them together.
#pragma once

#include "SettingsModel.hpp"
#include "FO4Isotope/tonemap/ToneCurve.hpp"

#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <functional>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <vector>

namespace fo4hdr {

// What the color pages edit, as the output that is not in use has it.
struct OtherOutput
{
    HdrSettings settings;
    // The same without any change made there.
    HdrSettings unchanged;
    const char* name{};
};

// A color page's settings and those its rows are compared with: on a scene's page what the scene follows, to which its
// Resets return, and on Everywhere the scene the player is in. Both are copies, as an edit changes the page's settings
// partway through a frame.
struct ComparedScene
{
    HdrSettings page;
    HdrSettings other;
    std::string name{};
    bool followed{};
};

// What the page bindings read and edit while the host draws a page.
struct SettingsFrame
{
    HdrSettings* draft{};
    // The values when the menu opened; Revert restores them.
    HdrSettings* session{};
    // What opened then, for the texts that name that moment: a visit can begin with the window over the game.
    const char* opened{"the menu"};
    // [General] HdrEnabled, HostedPresentation and NightAndInterior and [Precision] HighPrecision and
    // Dithering save like the other settings; all but NightAndInterior and Dithering apply at the next game start.
    HdrInterfaceSettings* interfaceDraft{};
    HdrInterfaceSettings sessionInterface{};
    const SettingsMenuView* view{};
    const SettingsMenuRenderer* renderer{};
    bool* commitRequested{};
    // Problems that affect every page, which each page shows after its own messages.
    std::array<StatusMessage, 2> problems{};
    ComparedScene compared{};
    // On a color page, what it can take over from the other output.
    const OtherOutput* other{};
    void (*copyText)(const char* text){};
};

// Valid only while the menu draws one of its pages.
[[nodiscard]] SettingsFrame& CurrentSettingsFrame() noexcept;
// Requests a commit at the end of Present.
void RequestSettingsCommit() noexcept;
// Peak Brightness as the draft renders: on Auto, the display's own.
[[nodiscard]] double DisplayPeakInUse() noexcept;

template <class Value>
using SettingField = std::function<Value&(HdrSettings&)>;

// The messages of every page whose settings act through FO4Isotope's tone map and LUT.
[[nodiscard]] StatusList ColorSettingsMessages() noexcept;
// What the page shows above its groups: its own messages and the problems of every page, information first and errors
// last.
[[nodiscard]] std::vector<StatusMessage> PageMessages(const SettingsPage& page);

enum class Publish : std::uint8_t
{
    // LUT and peak edits wait for the slider's release.
    onRelease,
    // Constant-only edits publish while the slider moves.
    whileDragging
};

struct FieldText
{
    const char* id;
    const char* label;
    const char* description{};
};

struct SliderRange
{
    double minimum, maximum;
    const char* format;
    double displayScale{1.0};
    Publish publish{Publish::onRelease};
    // Values snap to multiples of this, in stored units; 0 leaves the slider free.
    double step{};
    // Gives every doubling of the value the same room.
    bool logarithmic{};
};

template <class Value>
struct ChoiceEntry
{
    Value value;
    const char* key;
    const char* label;
    // What it does, for the player to read before choosing it.
    const char* description{};
};

// How many settings another page has of what a line names, and that page as the menu calls it.
struct PageCount
{
    const char* page;
    std::size_t count;
};

// Null when the page has no such group or row.
[[nodiscard]] SettingGroup* FindGroup(SettingsPage& page, std::string_view id) noexcept;
[[nodiscard]] bool RowShown(const SettingRow& row);
// A shown row with a value, not a text.
[[nodiscard]] bool ShowsSetting(const SettingRow& row);
// False while another row disables this one.
[[nodiscard]] bool RowEnabled(const SettingRow& row);
[[nodiscard]] bool ActionShown(const ActionRow& action);
// The row's description now.
[[nodiscard]] std::string RowDescription(const SettingRow& row);
// The value that a slider takes for another: on its step and within its limits.
[[nodiscard]] SettingValue AllowedValue(const SettingRow& row, const SettingValue& value);
// The place of the option with this key; -1 for a key that is none.
[[nodiscard]] std::int32_t OptionIndex(const ChoiceControl& control, const std::string& key) noexcept;
// The default to give to the menu, which takes a row as changed while the shown value is not the default, and "Changed
// only" then leaves the others out. A row under an Auto switch shows the value in use instead of its own, and one dragged
// through its default would be gone before the release that saves it.
[[nodiscard]] SettingValue DefaultToCompare(const SettingRow& row, const SettingValue& shown, bool held);
// The rows a group shows under its table.
[[nodiscard]] std::vector<const SettingRow*> RowsUnderTable(const SettingGroup& group);
// The group's lines, a table's included.
[[nodiscard]] std::size_t LineCount(const SettingGroup& group);
// Shown or not, whether a row stores a setting that differs from its default.
[[nodiscard]] bool SettingChanged(const SettingRow& row);
struct SettingCounts
{
    std::size_t shown{};
    std::size_t changed{};
    // A changed one is greyed, and its own Reset with it.
    bool greyedChange{};
};
[[nodiscard]] SettingCounts CountSettings(std::span<const SettingGroup> groups);
// The same for any row of a group. Folded, the group would look untouched.
[[nodiscard]] bool HoldsChange(const SettingGroup& group);
// Settings with every row of the page as `from` has it.
[[nodiscard]] HdrSettings WithPageCopied(const SettingsPage& page, HdrSettings to, HdrSettings from);
// Whether the page's Reset all would change anything, and running it.
[[nodiscard]] bool ResetAllEnabled(const SettingsPage& page);
void ResetAll(const SettingsPage& page);
// Whether the page differs from when the menu opened, and restoring it.
[[nodiscard]] bool RevertEnabled(const SettingsPage& page);
void Revert(const SettingsPage& page);
// How many groups from first share its panel: first and each subsection after it.
[[nodiscard]] std::size_t PanelGroupCount(const SettingsPage& page, std::size_t first);

// Builds a page for one profile.
class SettingsPageBuilder
{
public:
    SettingsPageBuilder(SettingsPage& page, const HdrSettings& defaults, bool sdr);

    [[nodiscard]] bool Sdr() const noexcept { return sdr_; }
    [[nodiscard]] const HdrSettings& Defaults() const noexcept { return defaults_; }
    // Diagnostics pages hold no settings to reset or revert.
    void WithoutPageActions() noexcept;
    // Reset all runs only reset, which tooltip describes. While enabled returns false it would change nothing: the button
    // is greyed, and doneTooltip says why.
    void ResetOnly(std::string tooltip, std::string doneTooltip, std::function<void()> reset,
        std::function<bool()> enabled);
    // Shows the settings the current group has so far as a table, above the rows added next.
    void Table(SettingTable table);
    void Table(TextTable table);
    // Runs before each draw, so the page can relabel a group from the draft.
    void BeforeEachDraw(std::function<void(SettingsPage&)> prepare);
    // Text at the right end of the current group's heading while it returns any.
    void Notice(std::function<std::string()> text);
    // Other programs' names for a row of the current group, or for all of them, set apart by commas.
    void AlsoCalled(const char* row, const char* names);
    void GroupAlsoCalled(const char* names);

    // Starts a group; the rows added next belong to it.
    void Group(const char* id, const char* label, const char* icon, bool expanded = true);
    // Starts a group on the previous group's panel, under a heading marked with a small dot
    // in place of an icon; that panel folds and resets it too.
    void Subsection(const char* id, const char* label, bool expanded = true);
    // The messages above the page's groups.
    void Status(std::function<StatusList()> messages);
    // The setting to go to where these messages leave none to change here.
    void StatusLink(std::function<std::optional<SettingLink>()> link);
    // A returned row stays valid until the next row is added.
    SettingRow& Number(const FieldText& text, const SliderRange& range,
        SettingField<double> field);
    SettingRow& Toggle(const FieldText& text, SettingField<bool> field);
    template <class Option>
    SettingRow& Choice(const FieldText& text, SettingField<Option> field,
        std::span<const ChoiceEntry<Option>> entries);
    // A row the page binds itself, with how Revert restores it.
    SettingRow& Custom(SettingRow setting, std::function<void()> revert);
    SettingRow& Value(const FieldText& text, std::function<TextLine()> line);
    // A short explanation at the top of the current group.
    void Note(std::string text);
    ActionRow& Action(const FieldText& text, const char* button,
        std::function<void()> press, std::function<bool()> visible = {});

private:
    SettingGroup& CurrentGroup();
    SettingRow& Add(SettingRow setting);

    SettingsPage& page_;
    HdrSettings defaults_;
    bool sdr_;
};

// A message under a row, as a status or in words of its own.
[[nodiscard]] RowNote NoteOf(const StatusMessage& status);
[[nodiscard]] RowNote InfoNote(std::string text, std::optional<SettingLink> link = std::nullopt);

[[nodiscard]] inline SettingLink HostedPresentationLink()
{
    return {"compatibility", "hosted-presentation", "Hosted Presentation"};
}

// Phosphor's dots-three-outline.
inline constexpr char32_t kDotsIcon{0xE204};
// The menu's icons are Phosphor private-use code points, three bytes in UTF-8;
// every font of the menu carries them, so one shows inside any text.
[[nodiscard]] std::array<char, 4> IconText(char32_t glyph) noexcept;
// The text with a line break at the last space before every 60 letters. The menu draws a tooltip on as many lines as its
// text has.
[[nodiscard]] std::string WithLineBreaks(std::string_view text);

// The tooltip of a section's Reset: back to the defaults, or on a scene's page to what the scene follows.
[[nodiscard]] std::string SectionResetTooltip(bool enabled);
// The same for the whole page.
[[nodiscard]] std::string ResetAllTooltip(const SettingsPage& page);
// A category's Reset restores every shown row that has its own Reset, rows
// another row disables included, as Reset all restores them.
[[nodiscard]] bool CategoryModified(const SettingGroup& group);
void ResetCategory(const SettingGroup& group);
// A panel's Reset: the same over every group on the panel.
[[nodiscard]] bool CategoryModified(std::span<const SettingGroup> groups);
void ResetCategory(std::span<const SettingGroup> groups);
// Whether that Reset does more than the one beside a single row, or the one of a single subsection among these groups.
[[nodiscard]] bool OffersCategoryReset(std::span<const SettingGroup> groups);
// Returns the stored value to its default, whatever the row shows and even while another row disables this one.
void ResetStoredValue(const SettingRow& row);

// Commits once an edit completes, the slider's release or a click.
void PublishOnRelease(const SettingEdit& edit);
// Commits each change while a slider moves.
void PublishWhileDragging(const SettingEdit& edit);
// Whether a slider that has moved is still held.
[[nodiscard]] bool SliderHeld() noexcept;
// Ends the hold in place of the release, which the host reports only to a row it draws, and publishes what waited for
// that release.
void DropSlider(HdrSettings& draft, bool& commitRequested) noexcept;

template <class Option>
[[nodiscard]] std::string ChoiceKey(std::span<const ChoiceEntry<Option>> entries, Option value)
{
    const auto found = std::ranges::find(entries, value, &ChoiceEntry<Option>::value);
    return found == entries.end() ? std::string{} : std::string{found->key};
}

template <class Option>
void SelectChoice(std::span<const ChoiceEntry<Option>> entries, std::string_view key, Option& value)
{
    const auto found = std::ranges::find(entries, key,
        [](const ChoiceEntry<Option>& entry) { return std::string_view{entry.key}; });
    if (found != entries.end()) value = found->value;
}

template <class Option>
SettingRow& SettingsPageBuilder::Choice(const FieldText& text,
    SettingField<Option> field, std::span<const ChoiceEntry<Option>> entries)
{
    ChoiceControl control;
    for (const auto& entry : entries)
        control.options.push_back({entry.key, entry.label, entry.description ? entry.description : ""});
    const auto defaultValue = field(defaults_);
    SettingRow setting{.id = text.id, .label = text.label,
        .description = text.description ? text.description : "",
        .control = std::move(control), .defaultValue = ChoiceKey(entries, defaultValue)};
    setting.binding = BindSetting(
        [field, entries] { return ChoiceKey(entries, field(*CurrentSettingsFrame().draft)); },
        [field, entries](std::string selected) {
            auto& value = field(*CurrentSettingsFrame().draft);
            SelectChoice(entries, selected, value);
            return ChoiceKey(entries, value);
        });
    setting.isChanged = [field, defaultValue] {
        return field(*CurrentSettingsFrame().draft) != defaultValue;
    };
    setting.changedInVisit = [field] {
        const auto& frame = CurrentSettingsFrame();
        return field(*frame.draft) != field(*frame.session);
    };
    setting.afterEdit = PublishOnRelease;
    setting.revert = [field] {
        const auto& frame = CurrentSettingsFrame();
        field(*frame.draft) = field(*frame.session);
    };
    setting.scene = SceneUse{[field, entries](HdrSettings& settings) {
        const auto found = std::ranges::find(entries, field(settings), &ChoiceEntry<Option>::value);
        return std::string("uses ").append(found == entries.end() ? "" : found->label);
    }, false, [field, entries](HdrSettings& to, HdrSettings& from) {
        if (std::ranges::contains(entries, field(from), &ChoiceEntry<Option>::value)) field(to) = field(from);
    }};
    return Add(std::move(setting));
}

// sigmoid's looks, Standard first and the others alphabetically.
inline constexpr std::array<ChoiceEntry<SigmoidLook>, kSigmoidLookCount> kSigmoidLooks{{
    {SigmoidLook::standard, "standard", "Standard"},
    {SigmoidLook::aces100NitLike, "aces-100-nit-like", "ACES 100-nit Like"},
    {SigmoidLook::neutralGray, "neutral-gray", "Neutral Gray"},
    {SigmoidLook::reinhard, "reinhard", "Reinhard"},
    {SigmoidLook::smooth, "smooth", "Smooth"}}};

// flim's looks, Standard first and the others alphabetically.
inline constexpr std::array<ChoiceEntry<FlimLook>, kFlimLookCount> kFlimLooks{{
    {FlimLook::standard, "standard", "Standard"},
    {FlimLook::nostalgia, "nostalgia", "Nostalgia"},
    {FlimLook::silver, "silver", "Silver"}}};

// libre-dt-lab's color looks, Neutral first and the others alphabetically.
inline constexpr std::array<ChoiceEntry<BasecurveLook>, kBasecurveLookCount> kBasecurveLooks{{
    {BasecurveLook::neutral, "neutral", "Neutral"},
    {BasecurveLook::authenticCinema, "authentic-cinema", "Authentic Cinema"},
    {BasecurveLook::blueSky, "blue-sky", "Blue Sky"},
    {BasecurveLook::brightAtmosphere, "bright-atmosphere", "Bright Atmosphere"},
    {BasecurveLook::deepCool, "deep-cool", "Deep Cool"},
    {BasecurveLook::naturalLook, "natural-look", "Natural Look"},
    {BasecurveLook::nature, "nature", "Nature"},
    {BasecurveLook::portrait, "portrait", "Portrait"},
    {BasecurveLook::soft, "soft", "Soft"},
    {BasecurveLook::softWarm, "soft-warm", "Soft Warm"},
    {BasecurveLook::vibrant, "vibrant", "Vibrant"}}};
// 3DCF's: the same with Monochrome.
inline constexpr std::array<ChoiceEntry<DcfLook>, kDcfLookCount> kDcfLooks{{
    {DcfLook::neutral, "neutral", "Neutral"},
    {DcfLook::authenticCinema, "authentic-cinema", "Authentic Cinema"},
    {DcfLook::blueSky, "blue-sky", "Blue Sky"},
    {DcfLook::brightAtmosphere, "bright-atmosphere", "Bright Atmosphere"},
    {DcfLook::deepCool, "deep-cool", "Deep Cool"},
    {DcfLook::monochrome, "monochrome", "Monochrome"},
    {DcfLook::naturalLook, "natural-look", "Natural Look"},
    {DcfLook::nature, "nature", "Nature"},
    {DcfLook::portrait, "portrait", "Portrait"},
    {DcfLook::soft, "soft", "Soft"},
    {DcfLook::softWarm, "soft-warm", "Soft Warm"},
    {DcfLook::vibrant, "vibrant", "Vibrant"}}};

// Preserve Color, the final step Kinematic, Dynamic and 3DCF share.
inline constexpr auto kPreserveColorDescription =
    "Keeps the hue of colors past the display's range and darkens them, so bright saturated lights keep their "
    "color. When off, they move toward gray of the same brightness, which turns the brightest white.";

void BuildOutputPage(SettingsPageBuilder& page);
void BuildCompatibilityPage(SettingsPageBuilder& page);
void BuildPrecisionPage(SettingsPageBuilder& page);
void BuildGlobalToneMappingPage(SettingsPageBuilder& page);
// The Color Processing page's Method, Amount, MaxRGB's Path to White and Cross Saturation,
// and LPM's crosstalk (ColorProcessingPage.cpp).
void BuildColorProcessingPage(SettingsPageBuilder& page);
// The note under Global Tone Mapping's Method while Color Processing replaces the tone
// mapper's own color.
[[nodiscard]] std::optional<RowNote> ColorProcessingNote();
// The row on Global Tone Mapping that keeps Weather Response on in SDR for this tone mapper; empty for Vanilla.
[[nodiscard]] std::string SdrWeatherResponseRow(ProductionToneMapperAlgorithm algorithm);
// The Global Tone Mapping page's sigmoid rows for each look (SigmoidSettings.cpp).
void AddSigmoidSettings(SettingsPageBuilder& page);
// flim's HDR Headroom rows in the tone mapper's settings group, then its sections as
// subsections on that group's panel, for each look (FlimSettings.cpp).
void AddFlimSettings(SettingsPageBuilder& page);
// Basecurve's one Method entry, under key; its Workflow, Look and Look Intensity rows
// in the Look group, Cinematic DRT's HDR Headroom rows in the tone mapper's settings group,
// then its Curve, Tone, Colors and Gamut subsections, which its workflows share, Gamut ending
// with Kinematic's and Dynamic's Preserve Color; Workflow's switch between them follows
// upstream's rules. Before each draw Input and Output take the selected point's limits and
// Reset values. Reset all selects point 2 again, and a page opening or closing ends any
// drag (BasecurveSettings.cpp).
void GroupBasecurveWorkflows(SettingRow& method, std::string key);
void AddBasecurveWorkflow(SettingsPageBuilder& page);
void AddBasecurveLooks(SettingsPageBuilder& page);
void AddBasecurveHeadroom(SettingsPageBuilder& page);
void AddBasecurveSections(SettingsPageBuilder& page);
void PrepareBasecurveCurve(SettingsPage& page);
void ResetBasecurveCurveSelection() noexcept;
void EndBasecurveCurveDrag() noexcept;
// The group above whose rows the curve's graph goes, and the row whose value is Point's buttons.
inline constexpr auto kBasecurveCurveGroup = "base-curve-curve";
inline constexpr auto kBasecurvePointRow = "base-curve-point";
[[nodiscard]] const BasecurveParameters& ShownBasecurveCurve() noexcept;
[[nodiscard]] std::size_t SelectedBasecurvePoint() noexcept;
void SelectBasecurvePoint(std::size_t point) noexcept;
// Drags the selected point as far towards this place as the curve lets it; the points at black and white only up and
// down.
void MoveBasecurvePoint(double inputPercent, double outputPercent) noexcept;
// Plus and minus add or remove a point and space the points evenly, each read off the curve; they change nothing where
// the curve refuses.
[[nodiscard]] bool BasecurveTakesPointCount(std::size_t count);
void SetBasecurvePointCount(std::size_t count) noexcept;
// Point's own Reset: back to three points read off the curve, and from there to the straight line. Selects point 2.
void ResetBasecurvePoint(const SettingRow& row);
// 3DCF's Look and Look Intensity rows, then its Tone, Colors and Gamut subsections on the
// settings panel, upstream's tabs, Gamut ending with Preserve Color (DcfSettings.cpp).
void AddDcfLook(SettingsPageBuilder& page);
void AddDcfSections(SettingsPageBuilder& page);
void BuildLocalToneMappingPage(SettingsPageBuilder& page);
void BuildLuminancePage(SettingsPageBuilder& page);
void BuildColorsPage(SettingsPageBuilder& page);
void BuildPerHuePage(SettingsPageBuilder& page);
// Its first group is a table with a line for each number of the tints, Hue and Strength first, under a wheel for each tint.
void BuildSplitTonePage(SettingsPageBuilder& page);
inline constexpr auto kSplitToneGroup = "split-tone";
void EndWheelDrag() noexcept;
// Its first group is a table: the four curves, then the input and output of the selected point, all drawn beside a graph
// (ToneCurvePage.cpp, ToneCurveDrag.cpp, ToneCurveGraph.cpp).
void BuildToneCurvePage(SettingsPageBuilder& page);
inline constexpr auto kToneCurveGroup = "tone-curve";
void EndToneCurveDrag() noexcept;
// The curve on the graph, 0 for the main one, then red's, green's and blue's.
[[nodiscard]] std::size_t SelectedToneCurve() noexcept;
void SelectToneCurve(std::size_t curve) noexcept;
[[nodiscard]] const ToneCurve& ShownToneCurve(std::size_t curve) noexcept;
// The picture's scale: up to white in SDR, and up to the peak in use in HDR.
[[nodiscard]] ToneCurveScale ToneCurveScaleInUse() noexcept;
[[nodiscard]] std::size_t SelectedToneCurvePoint() noexcept;
void SelectToneCurvePoint(std::size_t point) noexcept;
// Moves the selected point as far towards this place as the points beside it let it, and returns where it then is.
ToneCurvePoint MoveToneCurvePoint(const ToneCurvePoint& to) noexcept;
// Adds a point on the curve and selects it; false where the curve is full or its points leave no room.
bool AddToneCurvePoint(double inputPercent) noexcept;
// Where another point has the most room; none on a full curve.
[[nodiscard]] std::optional<double> WidestToneCurveGap() noexcept;
// Every point but the ends.
[[nodiscard]] bool ToneCurvePointRemovable(std::size_t point) noexcept;
void RemoveToneCurvePoint(std::size_t point) noexcept;
void BuildLightingPage(SettingsPageBuilder& page);
void BuildFogPage(SettingsPageBuilder& page);
void BuildSkyPage(SettingsPageBuilder& page);
void BuildEffectsPage(SettingsPageBuilder& page);
void BuildGradePage(SettingsPageBuilder& page);
void BuildWeatherResponsePage(SettingsPageBuilder& page);
void BuildRendererPage(SettingsPageBuilder& page);
// What the developer's overlay says while the exposure lock is asked for.
[[nodiscard]] const char* ExposureOverlayText(const SettingsMenuView& view) noexcept;

}  // namespace fo4hdr
