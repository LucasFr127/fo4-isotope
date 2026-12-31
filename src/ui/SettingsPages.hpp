// SPDX-License-Identifier: GPL-3.0-only
// Compiles the GPL-3.0-only DearModdingUI API headers; the CommonLib exceptions do not apply.
#pragma once

#include "FO4Isotope/ui/SettingsMenu.hpp"

#include <DearModdingUI/Client.h>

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

// The menu library's types for what a page is made of, under the names the pages use.
using SettingValue = dmui::SettingValue;
using SettingEdit = dmui::SettingEditEvent;
using ToggleControl = dmui::CheckboxSettingControl;
using SliderControl = dmui::DoubleSettingControl;
using ChoiceControl = dmui::ChoiceSettingControl;
using ChoiceOption = dmui::ChoiceSettingOption;
using SettingRow = dmui::SettingDescriptor;
using ActionRow = dmui::SettingsActionRow;
using SettingGroup = dmui::SettingGroup;
using SettingsPage = dmui::SettingsPage;
using RowNote = dmui::FieldFeedback;
using dmui::BindSetting;
using dmui::ResetSettingToDefault;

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
    dmui::Client* client{};
    HdrSettings* draft{};
    // The values when the menu opened; Revert restores them.
    HdrSettings* session{};
    // [General] HdrEnabled, HostedPresentation and NightAndInterior and [Precision] HighPrecision and
    // Dithering save like the other settings; all but NightAndInterior and Dithering apply at the next game start.
    HdrInterfaceSettings* interfaceDraft{};
    HdrInterfaceSettings sessionInterface{};
    const SettingsMenuView* view{};
    const SettingsMenuRenderer* renderer{};
    bool* commitRequested{};
    // Problems that affect every page; each page's Status group shows them.
    std::array<StatusMessage, 2> problems{};
    ComparedScene compared{};
    // On a color page, what it can take over from the other output.
    const OtherOutput* other{};
};

// Valid only while the menu draws one of its pages.
[[nodiscard]] SettingsFrame& CurrentSettingsFrame() noexcept;
// Requests a commit at the end of Present.
void RequestSettingsCommit() noexcept;
// Peak Brightness as the draft renders: on Auto, the display's own.
[[nodiscard]] double DisplayPeakInUse() noexcept;

template <class Value>
using SettingField = std::function<Value&(HdrSettings&)>;

// Up to six page-specific messages; null entries draw nothing.
using StatusList = std::array<StatusMessage, 6>;
// The Status messages of every page whose settings act through FO4Isotope's tone map and LUT.
[[nodiscard]] StatusList ColorSettingsMessages() noexcept;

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
};

template <class Value>
struct ChoiceEntry
{
    Value value;
    const char* key;
    const char* label;
};

// Text a group shows left of its Reset, empty while there is none.
struct GroupNotice
{
    std::string group;
    std::function<std::string()> text;
};

// What other programs call a row, or the rows of a group. Only the search knows it.
struct OtherNames
{
    std::string id;
    const char* names;
};

// An editable table above a group's rows. It draws the group's first settings, its cells,
// which are ordinary settings to Reset, Reset all and Revert, on this many lines.
struct GroupTable
{
    std::string group;
    std::size_t cells;
    std::size_t lines;
    std::function<void()> draw;
};

// A row whose setting a scene can change.
struct SceneRow
{
    std::string id;
    // What these settings do there, such as "uses -40", after a scene's name.
    std::function<std::string(HdrSettings&)> text;
    // Night can change it: a number that is cheap to change in small steps.
    bool fades{};
    std::function<void(HdrSettings& to, HdrSettings& from)> copy;
};

// One page as its builder made it: the part the host draws, how Revert restores
// it, its groups' tables and notices, when its Reset all takes a press, by its rows
// while empty, and the groups it draws as subsections on the previous group's panel.
struct BuiltSettingsPage
{
    SettingsPage page;
    std::vector<std::function<void()>> reverts;
    std::vector<GroupTable> tables;
    std::vector<GroupNotice> notices;
    // Rows of text, which a group's heading does not count.
    std::vector<std::string> notes;
    // What the header's filter leaves: rows with this many of the searched words, and with Modified only the changed
    // ones among them.
    std::vector<std::string> searchTerms;
    std::size_t termsInRow{};
    std::vector<std::string> changedRows;
    std::vector<OtherNames> otherNames;
    // The searched words are not in the page's own texts, so the other names count too.
    bool searchesOtherNames{};
    std::function<bool()> resetEnabled;
    std::vector<std::string> joinedGroups;
    std::vector<SceneRow> sceneRows;
};

// How many settings another page has of what a line names, and that page as the menu calls and finds it.
struct PageCount
{
    const char* page;
    std::size_t count;
    DMUI_PageHandle handle{DMUI_INVALID_PAGE_HANDLE};
};

// The notice a page's group shows now; empty while it has none.
[[nodiscard]] std::string GroupNoticeText(const BuiltSettingsPage& built, std::string_view group);
// Shown or not, whether a row holds a setting that differs from its default.
[[nodiscard]] bool SettingChanged(const SettingRow& row);
// Opens the folded groups in which a setting is changed. Folded, they would look untouched.
void OpenChangedGroups(BuiltSettingsPage& built);
// Settings with every row of the page as `from` has it.
[[nodiscard]] HdrSettings WithPageCopied(const BuiltSettingsPage& built, HdrSettings to, HdrSettings from);
// Whether the page's Reset all would change anything.
[[nodiscard]] bool ResetAllEnabled(const BuiltSettingsPage& built);
// How many groups from first share first's panel: first and each subsection after it.
[[nodiscard]] std::size_t PanelGroupCount(const BuiltSettingsPage& built, std::size_t first);

// Builds one profile's declarative page. The menu then draws its Reset all and
// Revert with the host's buttons, and the host each row's Reset.
class SettingsPageBuilder
{
public:
    SettingsPageBuilder(BuiltSettingsPage& built, const HdrSettings& defaults, bool sdr);

    [[nodiscard]] bool Sdr() const noexcept { return sdr_; }
    [[nodiscard]] const HdrSettings& Defaults() const noexcept { return defaults_; }
    // Diagnostics pages hold no settings to reset or revert.
    void WithoutPageActions() noexcept;
    // Reset all also runs this, after every row is back at its default.
    void AlsoOnReset(std::function<void()> reset);
    // Reset all runs only reset, which tooltip describes, and is greyed out while
    // enabled returns false, which it does when reset would change nothing.
    void ResetOnly(std::string tooltip, std::function<void()> reset, std::function<bool()> enabled);
    // Draws the settings the current group has so far as a table of this many lines, above
    // the rows added next.
    void Table(std::size_t lines, std::function<void()> draw);
    // Runs before each draw, so the page can relabel a group from the draft.
    void BeforeEachDraw(std::function<void(SettingsPage&)> prepare);
    // Text the current group shows left of its Reset while it returns any.
    void Notice(std::function<std::string()> text);
    // Other programs' names for a row or a whole group, by its id, set apart by commas.
    void AlsoCalled(const char* id, const char* names);

    // Starts a group; the rows added next belong to it.
    void Group(const char* id, const char* label, const char* icon, bool expanded = true);
    // Starts a group on the previous group's panel, under a heading marked with a small dot
    // in place of an icon; that panel's heading folds, counts and resets it too.
    void Subsection(const char* id, const char* label, bool expanded = true);
    // A Status group with the page's messages and the shared problems.
    void Status(std::function<StatusList()> messages = {});
    // A returned row stays valid until the next row is added.
    SettingRow& Number(const FieldText& text, const SliderRange& range,
        SettingField<double> field);
    SettingRow& Toggle(const FieldText& text, SettingField<bool> field);
    template <class Option>
    SettingRow& Choice(const FieldText& text, SettingField<Option> field,
        std::span<const ChoiceEntry<Option>> entries);
    // A row the page binds itself, with how Revert restores it.
    SettingRow& Custom(SettingRow setting, std::function<void()> revert);
    SettingRow& Value(const FieldText& text, std::function<void()> draw);
    // Muted text across the row, for a short explanation inside a group.
    void Note(const char* id, const char* text);
    void Messages(std::function<StatusList()> messages);
    ActionRow& Action(const FieldText& text, const char* button,
        std::function<void()> activate, std::function<bool()> visible = {});

private:
    SettingGroup& CurrentGroup();
    SettingRow& Add(SettingRow setting);

    BuiltSettingsPage& built_;
    SettingsPage& page_;
    std::vector<std::function<void()>>& reverts_;
    HdrSettings defaults_;
    bool sdr_;
};

// A message under a row, as a status or in words of its own.
[[nodiscard]] RowNote NoteOf(const StatusMessage& status);
[[nodiscard]] RowNote InfoNote(std::string text);

// Phosphor's dots-three-outline.
inline constexpr char32_t kDotsIcon{0xE204};
// The host's icons are Phosphor private-use code points, three bytes in UTF-8;
// every host font carries them, so one shows inside any text.
[[nodiscard]] std::array<char, 4> IconText(char32_t glyph) noexcept;

// The host's row Reset button, its icon and size, for Resets the pages draw
// themselves: its width, and drawing it at origin; true when pressed.
[[nodiscard]] float ResetButtonWidth() noexcept;
[[nodiscard]] bool DrawResetButton(dmui::ui::Vec2 origin, bool enabled, const char* tooltip) noexcept;
struct IconButton
{
    const char* id;
    char32_t glyph;
    const char* tooltip;
    bool enabled;
};
// A button that looks like the host's Reset with another of the host's icons; true when pressed.
[[nodiscard]] bool DrawIconButton(const IconButton& button, dmui::ui::Vec2 origin, dmui::ui::Vec2 size) noexcept;
// Its tooltip for a part of a page, such as a section or row: back to the defaults, or on a scene's page to what
// the scene follows.
[[nodiscard]] std::array<char, 256> ResetTooltip(const char* part, bool enabled) noexcept;
// What a category's heading names: its key, title and icon.
struct CategoryTitle
{
    const char* key;
    const char* label;
    char32_t glyph;
};

// A category's heading: the host's collapsing heading with the category's icon
// at its left, inset like the Reset at its right, and an empty column as wide at
// the right so the title stays centered; false when the host refused it.
[[nodiscard]] bool DrawCategoryHeading(const CategoryTitle& title, bool& expanded,
    std::size_t count) noexcept;
// A category's Reset, on its own line under the heading at the x the host's
// settings table gives each row's Reset, with any notice at the line's left in
// the host's Info color; true when pressed. key is the category's own, as a panel can
// hold several categories.
[[nodiscard]] bool DrawCategoryReset(const char* key, bool enabled,
    std::string_view notice = {}) noexcept;

// A category's Reset restores every shown row that has its own Reset, rows
// another row disables included, as Reset all restores them. A category that shows
// only one such row has none beside that row's.
[[nodiscard]] bool HasCategoryReset(const SettingGroup& group);
[[nodiscard]] bool CategoryModified(const SettingGroup& group);
void ResetCategory(const SettingGroup& group);
// A panel heading's Reset: the same over every group on the panel.
[[nodiscard]] bool HasCategoryReset(std::span<const SettingGroup> groups);
[[nodiscard]] bool CategoryModified(std::span<const SettingGroup> groups);
void ResetCategory(std::span<const SettingGroup> groups);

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
    for (const auto& entry : entries) control.options.push_back({entry.key, entry.label});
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
    setting.isModified = [field, defaultValue] {
        return field(*CurrentSettingsFrame().draft) != defaultValue;
    };
    setting.isDirty = [field] {
        const auto& frame = CurrentSettingsFrame();
        return field(*frame.draft) != field(*frame.session);
    };
    setting.onEdit = PublishOnRelease;
    reverts_.push_back([field] {
        const auto& frame = CurrentSettingsFrame();
        field(*frame.draft) = field(*frame.session);
    });
    built_.sceneRows.push_back({text.id, [field, entries](HdrSettings& settings) {
        const auto found = std::ranges::find(entries, field(settings), &ChoiceEntry<Option>::value);
        return std::string("uses ").append(found == entries.end() ? "" : found->label);
    }, false, [field, entries](HdrSettings& to, HdrSettings& from) {
        if (std::ranges::contains(entries, field(from), &ChoiceEntry<Option>::value)) field(to) = field(from);
    }});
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
[[nodiscard]] std::optional<RowNote> ColorProcessingFeedback();
// The Global Tone Mapping page's sigmoid rows for each look (SigmoidSettings.cpp).
void AddSigmoidSettings(SettingsPageBuilder& page);
// flim's HDR Headroom rows in the tone mapper's settings group, then its sections as
// subsections on that group's panel, for each look (FlimSettings.cpp).
void AddFlimSettings(SettingsPageBuilder& page);
// Basecurve's one Method entry, under key; its Workflow, Look and Look Intensity rows
// in the Look group, Cinematic DRT's HDR Headroom rows in the tone mapper's settings group,
// then its Curve, Tone, Colors and Gamut subsections, which its workflows share, Gamut ending
// with Kinematic's and Dynamic's Preserve Color; Workflow's switch between them follows
// upstream's rules. Before each draw, while the Curve section is open, Input and Output take
// the selected point's limits and Reset values. Reset all selects point 2 again, and a page
// opening or closing ends any slider drag. Point's plus and minus add or remove a point and
// space the points evenly, each read off the curve; false, changing nothing, where the curve
// refuses. Point's own Reset goes back to three points and selects point 2, and takes a press
// while the count or the selection differs (BasecurveSettings.cpp).
void GroupBasecurveWorkflows(SettingRow& method, std::string key);
void AddBasecurveWorkflow(SettingsPageBuilder& page);
void AddBasecurveLooks(SettingsPageBuilder& page);
void AddBasecurveHeadroom(SettingsPageBuilder& page);
void AddBasecurveSections(SettingsPageBuilder& page);
void PrepareBasecurveCurve(SettingsPage& view);
void ResetBasecurveCurveSelection() noexcept;
void EndBasecurveCurveDrag() noexcept;
bool PressBasecurvePointAdd() noexcept;
bool PressBasecurvePointRemove() noexcept;
void ResetBasecurvePointCount() noexcept;
[[nodiscard]] bool BasecurvePointResetEnabled() noexcept;
// A row Isotope draws itself in the host's row frame, with the host's Reset:
// Basecurve's Point, as number icons with plus and minus. Nullopt for any other row, which the
// host draws (BasecurveSettings.cpp).
[[nodiscard]] std::optional<bool> DrawOwnSettingRow(
    dmui::Client& client, const dmui::setting_detail::EvaluatedSetting& row);
// 3DCF's Look and Look Intensity rows, then its Tone, Colors and Gamut subsections on the
// settings panel, upstream's tabs, Gamut ending with Preserve Color (DcfSettings.cpp).
void AddDcfLook(SettingsPageBuilder& page);
void AddDcfSections(SettingsPageBuilder& page);
void BuildLocalToneMappingPage(SettingsPageBuilder& page);
void BuildLuminancePage(SettingsPageBuilder& page);
void BuildColorsPage(SettingsPageBuilder& page);
void BuildPerHuePage(SettingsPageBuilder& page);
void BuildLightingPage(SettingsPageBuilder& page);
void BuildFogPage(SettingsPageBuilder& page);
void BuildSkyPage(SettingsPageBuilder& page);
void BuildEffectsPage(SettingsPageBuilder& page);
void BuildGradePage(SettingsPageBuilder& page);
void BuildWeatherResponsePage(SettingsPageBuilder& page);
void BuildRendererPage(SettingsPageBuilder& page);
void DrawExposureOverlay(const SettingsMenuView& view) noexcept;

}  // namespace fo4hdr
