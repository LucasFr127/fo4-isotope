// SPDX-License-Identifier: GPL-3.0-only
// Compiles the GPL-3.0-only DearModdingUI API headers; the CommonLib exceptions do not apply.
#include "SettingsPages.hpp"

#include "SettingsStatus.hpp"
#include "FO4Isotope/output/Hdr10Color.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <cstdio>
#include <optional>
#include <span>
#include <string>

namespace fo4hdr {
namespace {

using enum ProductionToneMapperAlgorithm;
using Text = std::array<char, 256>;

// Both white levels share one range; a commit keeps each at or below the peak.
constexpr SliderRange kWhiteRange{kMinimumUiPaperWhiteNits, kMaximumUiPaperWhiteNits, "%.0f nits", 1.0,
    Publish::whileDragging};
constexpr auto kDisplayDescription = "The display the game runs on, as Windows reports it.";

[[nodiscard]] HdrSettings& Draft() noexcept { return *CurrentSettingsFrame().draft; }
[[nodiscard]] const SettingsMenuView& View() noexcept { return *CurrentSettingsFrame().view; }

[[nodiscard]] bool Reported(float nits) noexcept
{
    return std::isfinite(nits) && nits > 0.0F;
}

[[nodiscard]] Text Nits(float nits) noexcept
{
    Text text{"Not reported"};
    if (Reported(nits)) std::snprintf(text.data(), text.size(), "%.0f nits", nits);
    return text;
}

struct RestartSwitch
{
    FieldText text;
    bool HdrInterfaceSettings::* flag;
    bool defaultValue;
    // The row's note for the saved value; its text is null when there is none.
    StatusMessage (*status)(bool value, const SettingsMenuView& view) noexcept;
};

// These switches are the interface draft's, not the color profile's, and apply at the next start.
void AddRestartSwitch(SettingsPageBuilder& page, const RestartSwitch& control)
{
    const auto flag = control.flag;
    const auto status = control.status;
    dmui::SettingDescriptor setting{.id = control.text.id, .label = control.text.label,
        .description = control.text.description,
        .control = dmui::CheckboxSettingControl{}, .defaultValue = control.defaultValue};
    setting.binding = dmui::BindSetting(
        [flag] { return CurrentSettingsFrame().interfaceDraft->*flag; },
        [flag](bool enabled) { return CurrentSettingsFrame().interfaceDraft->*flag = enabled; });
    setting.isModified = [flag, defaultValue = control.defaultValue] {
        return CurrentSettingsFrame().interfaceDraft->*flag != defaultValue;
    };
    setting.isDirty = [flag] {
        const auto& frame = CurrentSettingsFrame();
        return frame.interfaceDraft->*flag != frame.sessionInterface.*flag;
    };
    setting.resolveFeedback = [flag, status]() -> std::optional<dmui::FieldFeedback> {
        const auto note = status(CurrentSettingsFrame().interfaceDraft->*flag, View());
        if (note.text == nullptr) return std::nullopt;
        return dmui::FieldFeedback{FeedbackSeverity(note.severity), note.text};
    };
    (void)page.Custom(std::move(setting), [flag] {
        auto& frame = CurrentSettingsFrame();
        frame.interfaceDraft->*flag = frame.sessionInterface.*flag;
    });
}

void AddHdrRequest(SettingsPageBuilder& page)
{
    page.Group("hdr", "HDR", "circle-half");
    AddRestartSwitch(page, {{"hdr-enabled", "Enable HDR",
        "Uses HDR10 output on an HDR display with Windows HDR on. Applies after a restart."},
        &HdrInterfaceSettings::hdrEnabled, true, &HdrSwitchStatus});
}

void AddPresentation(SettingsPageBuilder& page)
{
    page.Group("presentation", "Presentation", "monitor-play");
    AddRestartSwitch(page, {{"hosted-presentation", "Hosted Presentation",
        "Lets Community Shaders present the game, including HDR output, upscaling and "
        "frame generation. Isotope applies its tone mapping and color settings. "
        "For HDR, also turn on Community Shaders' HDR Display. Applies after a restart."},
        &HdrInterfaceSettings::hostedPresentation, false, &HostedSwitchStatus});
}

// Under hosted HDR the host owns the menu, HUD and video brightness; their rows
// stay visible but disabled.
[[nodiscard]] bool OwnsWhiteLevels() noexcept { return !View().hostedHdr; }

void AddBrightness(SettingsPageBuilder& page)
{
    page.Group("brightness", "Brightness", "sun");
    (void)page.Number({"display-peak", "Peak Brightness",
        "The brightest level highlights reach. Match your display's HDR peak."},
        {kMinimumDisplayPeakNits, kMaximumDisplayPeakNits, "%.0f nits"},
        [](HdrSettings& settings) -> double& { return settings.displayPeakNits; });
    page.Number({"ui-white", "Menu & HUD White", "Brightness of white menus and HUD."}, kWhiteRange,
        [](HdrSettings& settings) -> double& { return settings.uiPaperWhiteNits; })
        .isEnabled = OwnsWhiteLevels;
    page.Number({"video-white", "Video White", "Brightness of white in videos."}, kWhiteRange,
        [](HdrSettings& settings) -> double& { return settings.videoWhiteNits; })
        .isEnabled = OwnsWhiteLevels;
    page.Value({"host-paper-white", "Host Paper White",
        "Community Shaders' Paper White. It sets menu and HUD brightness, not the scene's."},
        [] { dmui::ui::TextUnformatted(Nits(View().hostPaperWhiteNits).data()); })
        .isVisible = [] { return View().hostedHdr; };
}

void DrawDisplayName() noexcept
{
    const auto& display = View().display;
    if (!display.known)
    {
        dmui::ui::TextUnformatted("Not reported. Set brightness manually.");
        return;
    }
    std::array<char, 256> name{};
    const auto* wide = display.friendlyName[0] != L'\0' ?
        display.friendlyName.data() : display.deviceName.data();
    (void)WideCharToMultiByte(CP_UTF8, 0, wide, -1, name.data(),
        static_cast<int>(name.size()), nullptr, nullptr);
    dmui::ui::TextUnformatted(name[0] != '\0' ? name.data() : "Unknown");
}

// Reported values are references; the actions copy them into the brightness settings.
void AddInfo(SettingsPageBuilder& page)
{
    page.Group("display-info", "Display Info", "info");
    (void)page.Value({"display-name", "Display Name", kDisplayDescription}, DrawDisplayName);
    const auto reported = [](float SettingsDisplayView::* nits) {
        return [nits] { dmui::ui::TextUnformatted(Nits(View().display.*nits).data()); };
    };
    const auto known = [](float SettingsDisplayView::* nits) {
        return [nits] { return View().display.known && Reported(View().display.*nits); };
    };
    page.Value({"reported-peak", "Reported Peak",
        "The peak brightness the display reports."}, reported(&SettingsDisplayView::peakNits))
        .isVisible = [] { return View().display.known; };
    page.Value({"reported-full-frame", "Reported Full Frame",
        "The brightness the display reports for a fully bright screen. For reference only."},
        reported(&SettingsDisplayView::fullFrameNits)).isVisible = [] { return View().display.known; };
    page.Value({"windows-sdr-white", "Windows SDR White",
        "The SDR content brightness set in Windows display settings."},
        reported(&SettingsDisplayView::sdrWhiteNits)).isVisible = [] { return View().display.known; };
    page.Action({"use-reported-peak", "Use Reported Peak",
        "Sets Peak Brightness to the reported peak, within the supported range."}, "Use", [] {
            Draft().displayPeakNits = std::clamp(std::round(static_cast<double>(View().display.peakNits)),
                kMinimumDisplayPeakNits, kMaximumDisplayPeakNits);
            RequestSettingsCommit();
        }, known(&SettingsDisplayView::peakNits));
    page.Action({"use-windows-sdr-white", "Use Windows SDR White",
        "Sets Menu & HUD White to the Windows SDR white, within the supported range."}, "Use", [] {
            Draft().uiPaperWhiteNits = std::clamp(static_cast<double>(View().display.sdrWhiteNits),
                kMinimumUiPaperWhiteNits, kMaximumUiPaperWhiteNits);
            RequestSettingsCommit();
        }, known(&SettingsDisplayView::sdrWhiteNits)).isEnabled = OwnsWhiteLevels;
}

struct OperatorControl
{
    FieldText text;
    double ToneMapperParameters::* parameter;
    SliderRange range;
};

// Only the selected operator's controls show, for AgX only with its Default
// look.
void AddOperatorControl(SettingsPageBuilder& page, ProductionToneMapperAlgorithm algorithm,
    const OperatorControl& control)
{
    auto& setting = page.Number(control.text, control.range,
        [parameter = control.parameter](HdrSettings& settings) -> double& {
            return settings.toneMapperParameters.*parameter;
        });
    setting.isVisible = [algorithm] {
        const auto& draft = Draft();
        return draft.productionAlgorithm == algorithm &&
            (algorithm != agX || draft.toneMapperParameters.agxLook == AgxLook::standard);
    };
}

// Every AgX look in look order; the menu offers those its gate admits.
constexpr std::array<ChoiceEntry<AgxLook>, kAgxLookCount> kAgxLooks{{
    {AgxLook::standard, "default", "Default"}, {AgxLook::punchy, "punchy", "Punchy"}}};

struct AgxControl
{
    const char* suffix;
    const char* label;
    const char* description;
    double ToneMapperParameters::* standard;
    double AgxLookParameters::* look;
    SliderRange range;
};

// A look's own copy of an AgX row, shown only while that look is selected.
void AddAgxLookControl(SettingsPageBuilder& page, const ChoiceEntry<AgxLook>& entry,
    const AgxControl& control)
{
    std::array<char, 48> id{};
    std::snprintf(id.data(), id.size(), "agx-%s-%s", entry.key, control.suffix);
    const auto look = entry.value;
    const auto slot = AgxLookSlot(look);
    auto& setting = page.Number({id.data(), control.label, control.description}, control.range,
        [slot, value = control.look](HdrSettings& settings) -> double& {
            return settings.toneMapperParameters.agxLooks[slot].*value;
        });
    setting.isVisible = [look] {
        const auto& draft = Draft();
        return draft.productionAlgorithm == agX && draft.toneMapperParameters.agxLook == look;
    };
}

// One AgX row for Default, then a copy for every other look. Look Intensity and
// Shadow Lift have no Default row: Default has no look to blend or lift.
void AddAgxControlRows(SettingsPageBuilder& page, const AgxControl& control)
{
    if (control.standard != nullptr)
    {
        std::array<char, 48> id{};
        std::snprintf(id.data(), id.size(), "agx-%s", control.suffix);
        AddOperatorControl(page, agX, {{id.data(), control.label, control.description},
            control.standard, control.range});
    }
    for (const auto& entry : std::span{kAgxLooks}.subspan(1)) AddAgxLookControl(page, entry, control);
}

void AddAgxSettings(SettingsPageBuilder& page)
{
    const auto sdr = page.Sdr();
    const std::array controls{
        AgxControl{"look-intensity", "Look Intensity", "Strength of the look. 0% removes it.",
            nullptr, &AgxLookParameters::lookIntensity,
            {kMinimumAgxLookIntensity, kMaximumAgxLookIntensity, "%.0f%%", 100.0}},
        AgxControl{"shadow-lift", "Shadow Lift",
            "Brightens shadows below middle gray. 0% keeps the look's own shadows.",
            nullptr, &AgxLookParameters::shadowLift,
            {kMinimumAgxShadowLift, kMaximumAgxShadowLift, "%.0f%%", 100.0}},
        AgxControl{"middle-gray", "Middle Gray", sdr ?
            "Middle-gray brightness; SDR white stays fixed." :
            "Middle-gray brightness; the display peak stays fixed.",
            &ToneMapperParameters::agxMiddleGrayEv, &AgxLookParameters::middleGrayEv,
            {kMinimumAgxMiddleGrayEv, sdr ? kMaximumSdrAgxMiddleGrayEv : kMaximumAgxMiddleGrayEv,
                "%+.2f EV"}},
        AgxControl{"contrast", "Curve Contrast", "Slope of the curve around middle gray.",
            &ToneMapperParameters::agxContrast, &AgxLookParameters::contrast,
            {kMinimumAgxContrast, kMaximumAgxContrast, "%.2f"}},
        AgxControl{"shoulder", "Highlight Shoulder", "Highlight compression near the display peak.",
            &ToneMapperParameters::agxHdrShoulderPower, &AgxLookParameters::hdrShoulderPower,
            {kMinimumAgxHdrShoulderPower, kMaximumAgxHdrShoulderPower, "%.2fx"}},
        AgxControl{"purity", "Purity",
            "Saturation of bright colors. Values away from 0.5 can also change their brightness.",
            &ToneMapperParameters::agxHdrPurity, &AgxLookParameters::hdrPurity,
            {kMinimumAgxHdrPurity, kMaximumAgxHdrPurity, "%.2f"}}};
    for (const auto& control : controls)
    {
        if (sdr && control.look == &AgxLookParameters::hdrShoulderPower) continue;
        AddAgxControlRows(page, control);
    }
}

// The group names the selected tone mapper and look, such as "AgX (Punchy) Settings".
void LabelToneMapperSettings(dmui::SettingsPage& page)
{
    const auto& draft = Draft();
    std::array<char, 64> label{};
    std::snprintf(label.data(), label.size(), "%s Settings", SettingsOperatorDisplayName(
        draft.productionAlgorithm, draft.toneMapperParameters.agxLook));
    for (auto& group : page.groups)
        if (group.id == "tone-mapper-settings" && group.label != label.data())
            group.label = label.data();
}

// OpenDRT's Middle Gray is set for a 100-nit peak, and HDR raises it with the
// peak; Purity has no effect at the SDR white, so SDR has no Purity row.
void AddOpenDrtSettings(SettingsPageBuilder& page)
{
    const auto sdr = page.Sdr();
    AddOperatorControl(page, openDrt, {{"opendrt-middle-gray", "Middle Gray", sdr ?
        "Middle-gray brightness; SDR white stays fixed." :
        "Middle-gray brightness at a 100-nit peak; higher peaks raise it."},
        &ToneMapperParameters::openDrtMiddleGrayNits,
        {kMinimumOpenDrtMiddleGrayNits, kMaximumOpenDrtMiddleGrayNits, "%.1f nits"}});
    AddOperatorControl(page, openDrt, {{"opendrt-contrast", "Curve Contrast",
        "Slope of the curve around middle gray."},
        &ToneMapperParameters::openDrtContrast, {kMinimumOpenDrtContrast, kMaximumOpenDrtContrast, "%.2f"}});
    AddOperatorControl(page, openDrt, {{"opendrt-toe", "Shadow Toe",
        "Shadow compression. Higher values deepen shadows."},
        &ToneMapperParameters::openDrtShadowToe,
        {kMinimumOpenDrtShadowToe, kMaximumOpenDrtShadowToe, "%.3f"}});
    if (sdr) return;
    AddOperatorControl(page, openDrt, {{"opendrt-purity", "Purity",
        "Saturation of bright colors. 0 keeps their SDR saturation."},
        &ToneMapperParameters::openDrtHdrPurity, {kMinimumOpenDrtHdrPurity, kMaximumOpenDrtHdrPurity, "%.2f"}});
}

// SDR keeps Middle Gray at or below neutral, has no HDR shoulder and lets
// GT7's shoulder start lower, where its toe ends.
void AddToneMapperSettings(SettingsPageBuilder& page)
{
    const auto sdr = page.Sdr();
    page.Group("tone-mapper-settings", "Settings", "sliders-horizontal");
    page.BeforeEachDraw(LabelToneMapperSettings);
    AddOperatorControl(page, aces2, {{"aces-look-intensity", "Look Intensity",
        "Strength of the ACES 2 contrast look. 0% removes it."},
        &ToneMapperParameters::acesLookIntensity,
        {kMinimumAcesLookIntensity, kMaximumAcesLookIntensity, "%.0f%%", 100.0}});
    AddOperatorControl(page, aces2, {{"aces-shadow-lift", "Shadow Lift",
        "Brightens shadows below middle gray. 0% keeps ACES 2's own shadows."},
        &ToneMapperParameters::acesShadowLift,
        {kMinimumAcesShadowLift, kMaximumAcesShadowLift, "%.0f%%", 100.0}});
    AddAgxSettings(page);
    AddOperatorControl(page, gt7, {{"gt7-toe", "Shadow Toe",
        "Shadow compression. Higher values deepen shadows."},
        &ToneMapperParameters::gt7ToeStrength, {kMinimumGt7ToeStrength, kMaximumGt7ToeStrength, "%.2f"}});
    AddOperatorControl(page, gt7, {{"gt7-shoulder", "Shoulder Start", sdr ?
        "Where highlight compression starts, as a share of SDR white." :
        "Where highlight compression starts, as a share of the display peak."},
        &ToneMapperParameters::gt7ShoulderStart,
        {sdr ? kMinimumSdrGt7ShoulderStart : kMinimumGt7ShoulderStart, kMaximumGt7ShoulderStart,
            "%.1f%%", 100.0}});
    AddOperatorControl(page, gt7, {{"gt7-color-blend", "Color Blend",
        "Highlight hue and saturation handling. 0 uses per-channel RGB curves."},
        &ToneMapperParameters::gt7ColorBlend, {kMinimumGt7ColorBlend, kMaximumGt7ColorBlend, "%.2f"}});
    AddOpenDrtSettings(page);
}

// SDR lists the game's curve and each qualified operator; HDR has no native curve.
constexpr std::array<ChoiceEntry<ProductionToneMapperAlgorithm>, 5> kToneMappers{{
    {native, "vanilla", "Vanilla"}, {aces2, "aces2", "ACES 2"},
    {agX, "agx", "AgX"}, {gt7, "gt7", "GT7"}, {openDrt, "opendrt", "OpenDRT"}}};
static_assert(IsSelectableSdrToneMapper(aces2) && IsSelectableSdrToneMapper(agX) &&
    IsSelectableSdrToneMapper(gt7) && IsSelectableSdrToneMapper(openDrt));

constexpr auto kLookDescription =
    "A variant of the selected tone mapper. Each look keeps its own settings.";

struct LookEntries
{
    std::array<ChoiceEntry<AgxLook>, kAgxLookCount> entries{};
    std::size_t count{};
};

[[nodiscard]] constexpr LookEntries SelectableAgxLooks(bool sdr) noexcept
{
    LookEntries offered;
    for (const auto& entry : kAgxLooks)
        if (IsSelectableAgxLook(entry.value, sdr)) offered.entries[offered.count++] = entry;
    return offered;
}

// Choice rows keep their entries, so these live as long as the pages.
constexpr auto kHdrAgxLooks = SelectableAgxLooks(false);
constexpr auto kSdrAgxLooks = SelectableAgxLooks(true);
static_assert(kHdrAgxLooks.entries[0].value == AgxLook::standard &&
    kSdrAgxLooks.entries[0].value == AgxLook::standard);

// AgX's Look, shown while AgX is the method and greyed out while AgX has no
// other look. Its enablement never depends on the method: Reset all skips
// disabled rows and would leave a stale look behind.
void AddAgxLook(SettingsPageBuilder& page)
{
    const auto& offered = page.Sdr() ? kSdrAgxLooks : kHdrAgxLooks;
    const std::span<const ChoiceEntry<AgxLook>> entries{offered.entries.data(), offered.count};
    auto& look = page.Choice<AgxLook>({"look", "Look", kLookDescription},
        [](HdrSettings& settings) -> AgxLook& { return settings.toneMapperParameters.agxLook; },
        entries);
    look.isVisible = [] { return Draft().productionAlgorithm == agX; };
    look.isEnabled = [count = entries.size()] { return count > 1; };
}

// The other methods have no look besides Default: a greyed-out row in its place.
void AddUnavailableLook(SettingsPageBuilder& page)
{
    dmui::ChoiceSettingControl control;
    control.options.push_back({"default", "Default"});
    dmui::SettingDescriptor setting{.id = "look-unavailable", .label = "Look",
        .description = kLookDescription, .control = std::move(control),
        .defaultValue = std::string{"default"}};
    setting.binding = dmui::BindSetting([] { return std::string{"default"}; },
        [](std::string) { return std::string{"default"}; });
    setting.isVisible = [] { return Draft().productionAlgorithm != agX; };
    setting.isEnabled = [] { return false; };
    setting.isModified = [] { return false; };
    setting.isDirty = [] { return false; };
    setting.showReset = false;
    (void)page.Custom(std::move(setting), [] {});
}

[[nodiscard]] std::optional<dmui::FieldFeedback> PendingOperatorFeedback()
{
    const auto& view = View();
    if (!view.lutPending) return std::nullopt;
    const auto* name = SettingsOperatorDisplayName(view.pendingAlgorithm, view.pendingAgxLook);
    Text text{};
    if (view.sdrMode)
        std::snprintf(text.data(), text.size(), "Applying %s...", name);
    else
        std::snprintf(text.data(), text.size(), "Applying %s at %.0f nits...", name, view.pendingPeakNits);
    return dmui::FieldFeedback{dmui::FieldFeedbackSeverity::kInfo, text.data()};
}

void AddToneMapper(SettingsPageBuilder& page)
{
    const auto sdr = page.Sdr();
    page.Group("tone-mapper", "Tone Mapper", "chart-line");
    const std::span<const ChoiceEntry<ProductionToneMapperAlgorithm>> entries{kToneMappers};
    page.Choice<ProductionToneMapperAlgorithm>({"method", "Method", sdr ?
        "Vanilla keeps the game's curve; ACES 2, AgX, GT7 and OpenDRT replace it." :
        "How scene colors and highlights fit the display."},
        [](HdrSettings& settings) -> ProductionToneMapperAlgorithm& {
            return settings.productionAlgorithm;
        }, sdr ? entries : entries.subspan(1)).resolveFeedback = PendingOperatorFeedback;
    AddAgxLook(page);
    AddUnavailableLook(page);
    if (!sdr) return;
    // Vanilla follows the Weather Response page instead.
    page.Toggle({"sdr-weather-response", "Weather Response (Recommended)",
        "Turns on Weather Response while this tone mapper replaces the game's curve."},
        [](HdrSettings& settings) -> bool& { return settings.sdrOperatorWeatherResponse; })
        .isVisible = [] { return Draft().productionAlgorithm != native; };
}

constexpr std::array<ChoiceEntry<RenderPrecision>, 3> kRenderPrecisions{{
    {RenderPrecision::high, "high", "High"},
    {RenderPrecision::medium, "medium", "Medium"},
    {RenderPrecision::low, "low", "Low"}}};

// Like Enable HDR, an interface draft: saved now, applied at the next game start.
void AddRenderPrecision(SettingsPageBuilder& page)
{
    page.Group("hdr", "HDR", "gradient");
    const std::span<const ChoiceEntry<RenderPrecision>> entries{kRenderPrecisions};
    dmui::ChoiceSettingControl control;
    for (const auto& entry : entries) control.options.push_back({entry.key, entry.label});
    dmui::SettingDescriptor setting{.id = "render-precision", .label = "Render Precision",
        .description = "Bit depth of the game's render targets in HDR. High: all 16-bit. Medium: "
            "the two lighting buffers at the game's own 11-bit. Low: every target at 11-bit. "
            "Lower settings halve the memory per target and can show banding in smooth "
            "gradients. HDR only. Applies after a restart.",
        .control = std::move(control), .defaultValue = ChoiceKey(entries, RenderPrecision::high)};
    setting.binding = dmui::BindSetting(
        [entries] {
            return ChoiceKey(entries, CurrentSettingsFrame().interfaceDraft->renderPrecision);
        },
        [entries](std::string selected) {
            auto& value = CurrentSettingsFrame().interfaceDraft->renderPrecision;
            SelectChoice(entries, selected, value);
            return ChoiceKey(entries, value);
        });
    setting.isModified = [] {
        return CurrentSettingsFrame().interfaceDraft->renderPrecision != RenderPrecision::high;
    };
    setting.isDirty = [] {
        const auto& frame = CurrentSettingsFrame();
        return frame.interfaceDraft->renderPrecision != frame.sessionInterface.renderPrecision;
    };
    setting.resolveFeedback = []() -> std::optional<dmui::FieldFeedback> {
        const auto status = RenderPrecisionStatus(*CurrentSettingsFrame().interfaceDraft, View());
        if (status.text == nullptr) return std::nullopt;
        return dmui::FieldFeedback{FeedbackSeverity(status.severity), status.text};
    };
    // A hosted start never promotes the game's render targets, so the saved switch decides.
    setting.isEnabled = [] {
        return !HostedAtNextStart(*CurrentSettingsFrame().interfaceDraft, View());
    };
    (void)page.Custom(std::move(setting), [] {
        auto& frame = CurrentSettingsFrame();
        frame.interfaceDraft->renderPrecision = frame.sessionInterface.renderPrecision;
    });
}

}  // namespace

// The switches' rows explain the output mode, so Status holds only the shared problems.
void BuildOutputPage(SettingsPageBuilder& page)
{
    page.Status();
    AddHdrRequest(page);
    AddPresentation(page);
    if (page.Sdr()) return;
    AddBrightness(page);
    AddInfo(page);
}

void BuildToneMappingPage(SettingsPageBuilder& page)
{
    page.Status(ColorSettingsMessages);
    AddToneMapper(page);
    AddToneMapperSettings(page);
}

void BuildPerformancePage(SettingsPageBuilder& page)
{
    page.Status();
    AddRenderPrecision(page);
}

}  // namespace fo4hdr
