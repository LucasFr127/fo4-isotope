// SPDX-License-Identifier: GPL-3.0-only
// Compiles the GPL-3.0-only DearModdingUI API headers; the CommonLib exceptions do not apply.
#include "SettingsPages.hpp"

#include "SettingsStatus.hpp"
#include "FO4Isotope/output/Hdr10Color.hpp"
#include "FO4Isotope/tonemap/Spektrafilm.hpp"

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

struct InterfaceSwitch
{
    FieldText text;
    bool HdrInterfaceSettings::* flag;
    bool defaultValue;
    // The row's note for the saved value; its text is null when there is none.
    StatusMessage (*status)(bool value, const SettingsMenuView& view) noexcept;
    // Applies at once through the renderer's commit instead of at the next start.
    bool live{};
};

// These switches are the interface draft's, not the color profile's.
void AddInterfaceSwitch(SettingsPageBuilder& page, const InterfaceSwitch& control)
{
    const auto flag = control.flag;
    const auto status = control.status;
    dmui::SettingDescriptor setting{.id = control.text.id, .label = control.text.label,
        .description = control.text.description,
        .control = dmui::CheckboxSettingControl{}, .defaultValue = control.defaultValue};
    setting.binding = dmui::BindSetting(
        [flag] { return CurrentSettingsFrame().interfaceDraft->*flag; },
        [flag](bool enabled) { return CurrentSettingsFrame().interfaceDraft->*flag = enabled; });
    if (control.live) setting.onEdit = PublishOnRelease;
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

void AddPresentation(SettingsPageBuilder& page)
{
    page.Group("presentation", "Presentation", "monitor-play");
    AddInterfaceSwitch(page, {{"hdr-enabled", "Enable HDR",
        "Uses HDR10 output on an HDR display with Windows HDR on. HDR and SDR keep their own settings. "
        "Applies after a restart."},
        &HdrInterfaceSettings::hdrEnabled, true, &HdrSwitchStatus});
}

// Under hosted HDR the host owns the menu, HUD and video brightness, so their
// rows are hidden.
[[nodiscard]] bool OwnsWhiteLevels() noexcept { return !View().hostedHdr; }

// Auto has nothing to follow on a display that reports no usable peak. With HDR off in Windows
// the display reports none that counts, so the note waits for HDR.
[[nodiscard]] std::optional<dmui::FieldFeedback> AutoPeakFeedback()
{
    const auto& view = View();
    const bool hdrShown = view.hdrActive || view.hostedHdr;
    if (!Draft().displayPeakAuto || !hdrShown) return std::nullopt;
    if (!view.display.known || view.display.usablePeakNits) return std::nullopt;
    return dmui::FieldFeedback{FeedbackSeverity(StatusSeverity::warning),
        "Your display reports no peak brightness. Turn this off to set it yourself."};
}

// A white level stops at the peak in use. On Auto the row shows what renders, and until it is
// edited the setting keeps a higher level for a brighter display.
void AddWhiteLevel(SettingsPageBuilder& page, const FieldText& text, double HdrSettings::* nits)
{
    auto& row = page.Number(text, kWhiteRange, [nits](HdrSettings& settings) -> double& { return settings.*nits; });
    row.isVisible = OwnsWhiteLevels;
    row.binding = dmui::BindSetting([nits] { return std::min(Draft().*nits, DisplayPeakInUse()); },
        [nits](double shown) { return Draft().*nits = std::min(shown, DisplayPeakInUse()); });
}

void AddDisplayBrightness(SettingsPageBuilder& page)
{
    page.Toggle({"display-peak-auto", "Auto Peak Brightness",
        "Uses the peak brightness your display reports to Windows."},
        [](HdrSettings& settings) -> bool& { return settings.displayPeakAuto; })
        .resolveFeedback = AutoPeakFeedback;
    auto& peak = page.Number({"display-peak", "Peak Brightness",
        "The brightest level highlights can reach. Match your display's HDR peak."},
        {kMinimumDisplayPeakNits, kMaximumDisplayPeakNits, "%.0f nits"},
        [](HdrSettings& settings) -> double& { return settings.displayPeakNits; });
    peak.isEnabled = [] { return !Draft().displayPeakAuto; };
    peak.binding.get = []() -> dmui::SettingValue { return DisplayPeakInUse(); };
    AddWhiteLevel(page, {"ui-white", "Menu & HUD White",
        "Brightness of white in menus, the HUD and loading screens."}, &HdrSettings::uiPaperWhiteNits);
    AddWhiteLevel(page, {"video-white", "Video White", "Brightness of white in videos."},
        &HdrSettings::videoWhiteNits);
    page.Value({"host-paper-white", "Host Paper White",
        "Community Shaders' Paper White. It sets the brightness of menus, the HUD and loading "
        "screens."},
        [] { dmui::ui::TextUnformatted(Nits(View().hostPaperWhiteNits).data()); })
        .isVisible = [] { return View().hostedHdr; };
}

constexpr auto kPipBoyText = "Brightness of the Pip-Boy's screen. 100% is the game's own. A fullscreen Pip-Boy, such "
    "as the one inside power armor, stays as it is.";
constexpr auto kSdrPipBoyText = "Dims the Pip-Boy's screen. 100% is the game's own, which SDR cannot exceed. A "
    "fullscreen Pip-Boy, such as the one inside power armor, stays as it is.";

// The one row here that Isotope's tone map applies, so it says itself when another's is shown.
void AddPipBoyBrightness(SettingsPageBuilder& page)
{
    const bool sdr = page.Sdr();
    page.Number({"pip-boy-brightness", "Pip-Boy Brightness", sdr ? kSdrPipBoyText : kPipBoyText},
        {kMinimumPipBoyBrightnessPercent,
            sdr ? kMaximumSdrPipBoyBrightnessPercent : kMaximumPipBoyBrightnessPercent, "%.0f%%", 1.0,
            Publish::whileDragging},
        [](HdrSettings& settings) -> double& { return settings.pipBoyBrightnessPercent; })
        .resolveFeedback = []() -> std::optional<dmui::FieldFeedback> {
        const auto status = ColorSettingsStatus(View());
        if (status.text == nullptr) return std::nullopt;
        return dmui::FieldFeedback{FeedbackSeverity(status.severity), status.text};
    };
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
            Draft().displayPeakNits = View().display.usablePeakNits.value_or(Draft().displayPeakNits);
            RequestSettingsCommit();
        }, [] { return View().display.usablePeakNits && !Draft().displayPeakAuto; });
    page.Action({"use-windows-sdr-white", "Use Windows SDR White",
        "Sets Menu & HUD White to the Windows SDR white, within the supported range."}, "Use", [] {
            Draft().uiPaperWhiteNits = std::clamp(static_cast<double>(View().display.sdrWhiteNits),
                kMinimumUiPaperWhiteNits, std::min(kMaximumUiPaperWhiteNits, DisplayPeakInUse()));
            RequestSettingsCommit();
        }, [sdrWhiteKnown = known(&SettingsDisplayView::sdrWhiteNits)] {
            return sdrWhiteKnown() && OwnsWhiteLevels();
        });
}

struct OperatorControl
{
    FieldText text;
    double ToneMapperParameters::* parameter;
    SliderRange range;
};

// Only the selected operator's controls show, for AgX and OpenDRT only with
// their standard look.
void AddOperatorControl(SettingsPageBuilder& page, ProductionToneMapperAlgorithm algorithm,
    const OperatorControl& control)
{
    auto& setting = page.Number(control.text, control.range,
        [parameter = control.parameter](HdrSettings& settings) -> double& {
            return settings.toneMapperParameters.*parameter;
        });
    setting.isVisible = [algorithm] {
        const auto& draft = Draft();
        const auto& parameters = draft.toneMapperParameters;
        return draft.productionAlgorithm == algorithm &&
            (algorithm != agX || parameters.agxLook == AgxLook::standard) &&
            (algorithm != openDrt || parameters.openDrtLook == OpenDrtLook::standard);
    };
}

// Every AgX look in look order; the menu offers those its gate admits.
constexpr std::array<ChoiceEntry<AgxLook>, kAgxLookCount> kAgxLooks{{
    {AgxLook::standard, "standard", "Standard"}, {AgxLook::punchy, "punchy", "Punchy"}}};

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

// One AgX row for Standard, then a copy for every other look. Look Intensity and
// Shadow Lift have no Standard row: Standard has no look to blend or lift.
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

// The Look group's row, under Look.
constexpr AgxControl kAgxLookIntensity{"look-intensity", "Look Intensity",
    "Strength of the look. 0% removes it.", nullptr, &AgxLookParameters::lookIntensity,
    {kMinimumAgxLookIntensity, kMaximumAgxLookIntensity, "%.0f%%", 100.0}};

void AddAgxSettings(SettingsPageBuilder& page)
{
    const auto sdr = page.Sdr();
    const std::array controls{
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
        AgxControl{"shoulder", "Highlight Shoulder", "Highlight compression near the display peak. "
            "Higher values keep highlights brighter before they roll off.",
            &ToneMapperParameters::agxHdrShoulderPower, &AgxLookParameters::hdrShoulderPower,
            {kMinimumAgxHdrShoulderPower, kMaximumAgxHdrShoulderPower, "%.2fx"}},
        // SDR takes its brightness from its own curve, so its text leaves brightness out.
        AgxControl{"purity", "Purity", sdr ? "Saturation of bright colors." :
            "Saturation of bright colors. Values away from 0.5 can also change their brightness.",
            &ToneMapperParameters::agxHdrPurity, &AgxLookParameters::hdrPurity,
            {kMinimumAgxHdrPurity, kMaximumAgxHdrPurity, "%.2f"}}};
    for (const auto& control : controls)
    {
        if (sdr && control.look == &AgxLookParameters::hdrShoulderPower) continue;
        AddAgxControlRows(page, control);
    }
}

// Every OpenDRT look, Standard first and the others alphabetically; the menu
// offers those its gate admits.
constexpr std::array<ChoiceEntry<OpenDrtLook>, kOpenDrtLookCount> kOpenDrtLooks{{
    {OpenDrtLook::standard, "standard", "Standard"}, {OpenDrtLook::aery, "aery", "Aery"},
    {OpenDrtLook::arriba, "arriba", "Arriba"}, {OpenDrtLook::colorful, "colorful", "Colorful"},
    {OpenDrtLook::dystopic, "dystopic", "Dystopic"}, {OpenDrtLook::sylvan, "sylvan", "Sylvan"},
    {OpenDrtLook::umbra, "umbra", "Umbra"}}};

struct OpenDrtControl
{
    const char* suffix;
    const char* label;
    const char* description;
    double ToneMapperParameters::* standard;
    double OpenDrtLookParameters::* look;
    SliderRange range;
};

// Standard's row, then a copy for every other look, shown only while that look
// is selected. Look Intensity has no Standard row: Standard has no look to blend.
void AddOpenDrtControlRows(SettingsPageBuilder& page, const OpenDrtControl& control)
{
    std::array<char, 48> id{};
    if (control.standard != nullptr)
    {
        std::snprintf(id.data(), id.size(), "opendrt-%s", control.suffix);
        AddOperatorControl(page, openDrt, {{id.data(), control.label, control.description},
            control.standard, control.range});
    }
    for (const auto& entry : std::span{kOpenDrtLooks}.subspan(1))
    {
        std::snprintf(id.data(), id.size(), "opendrt-%s-%s", entry.key, control.suffix);
        const auto look = entry.value;
        auto& setting = page.Number({id.data(), control.label, control.description}, control.range,
            [slot = OpenDrtLookSlot(look), value = control.look](HdrSettings& settings) -> double& {
                return settings.toneMapperParameters.openDrtLooks[slot].*value;
            });
        setting.isVisible = [look] {
            const auto& draft = Draft();
            return draft.productionAlgorithm == openDrt && draft.toneMapperParameters.openDrtLook == look;
        };
    }
}

// The Look group's row, under Look. Each look's own rows default away from Standard's, so 0%
// is not Standard.
constexpr OpenDrtControl kOpenDrtLookIntensity{"look-intensity", "Look Intensity",
    "Strength of the look. 0% removes it, but the rows below still apply.", nullptr,
    &OpenDrtLookParameters::lookIntensity,
    {kMinimumOpenDrtLookIntensity, kMaximumOpenDrtLookIntensity, "%.0f%%", 100.0}};

// OpenDRT's Middle Gray is set for a 100-nit peak, and HDR raises it with the
// peak; Purity has no effect at the SDR white, so SDR has no Purity row.
void AddOpenDrtSettings(SettingsPageBuilder& page)
{
    const auto sdr = page.Sdr();
    const std::array controls{
        OpenDrtControl{"middle-gray", "Middle Gray", sdr ?
            "Middle-gray brightness; SDR white stays fixed." :
            "Middle-gray brightness at a 100-nit peak; higher peaks raise it.",
            &ToneMapperParameters::openDrtMiddleGrayNits, &OpenDrtLookParameters::middleGrayNits,
            {kMinimumOpenDrtMiddleGrayNits, kMaximumOpenDrtMiddleGrayNits, "%.1f nits"}},
        OpenDrtControl{"contrast", "Curve Contrast", "Slope of the curve around middle gray.",
            &ToneMapperParameters::openDrtContrast, &OpenDrtLookParameters::contrast,
            {kMinimumOpenDrtContrast, kMaximumOpenDrtContrast, "%.2f"}},
        OpenDrtControl{"toe", "Shadow Toe", "Shadow compression. Higher values deepen shadows.",
            &ToneMapperParameters::openDrtShadowToe, &OpenDrtLookParameters::shadowToe,
            {kMinimumOpenDrtShadowToe, kMaximumOpenDrtShadowToe, "%.3f"}},
        OpenDrtControl{"purity", "Purity", "Saturation of bright colors. 0 keeps their SDR saturation.",
            &ToneMapperParameters::openDrtHdrPurity, &OpenDrtLookParameters::hdrPurity,
            {kMinimumOpenDrtHdrPurity, kMaximumOpenDrtHdrPurity, "%.2f"}}};
    for (const auto& control : controls)
    {
        if (sdr && control.look == &OpenDrtLookParameters::hdrPurity) continue;
        AddOpenDrtControlRows(page, control);
    }
}

// An entry's label; the first entry's for a value outside them.
template <class Option, std::size_t Count>
[[nodiscard]] const char* ChoiceLabel(const std::array<ChoiceEntry<Option>, Count>& entries, Option value) noexcept
{
    const auto found = std::ranges::find(entries, value, &ChoiceEntry<Option>::value);
    return found == entries.end() ? entries.front().label : found->label;
}

// The selected look of a tone mapper whose looks keep their own settings, and ACES 2.0's
// contrast look; null for the others.
[[nodiscard]] const char* LookName(const HdrSettings& draft) noexcept
{
    const auto& parameters = draft.toneMapperParameters;
    switch (draft.productionAlgorithm)
    {
    case aces2: return "Contrast";
    case agX: return ChoiceLabel(kAgxLooks, parameters.agxLook);
    case openDrt: return ChoiceLabel(kOpenDrtLooks, parameters.openDrtLook);
    case sigmoid: return ChoiceLabel(kSigmoidLooks, parameters.sigmoidLook);
    case flim: return ChoiceLabel(kFlimLooks, parameters.flimLook);
    default: return nullptr;
    }
}

// The selected tone mapper's name without its look; Basecurve's three workflows
// share theirs.
[[nodiscard]] const char* ToneMapperName(ProductionToneMapperAlgorithm algorithm) noexcept
{
    return IsBasecurveWorkflow(algorithm) ? "Basecurve" : SettingsOperatorDisplayName(algorithm);
}

// The settings panel names the selected tone mapper and its look, Standard included, such
// as "AgX (Punchy) Settings" or "ACES 2.0 (Contrast) Settings"; a tone mapper whose looks
// share one set, such as 3DCF, gets its name alone.
void LabelToneMapperSettings(dmui::SettingsPage& page)
{
    const auto& draft = Draft();
    std::array<char, 64> label{};
    const auto* name = ToneMapperName(draft.productionAlgorithm);
    if (const auto* look = LookName(draft))
        std::snprintf(label.data(), label.size(), "%s (%s) Settings", name, look);
    else
        std::snprintf(label.data(), label.size(), "%s Settings", name);
    for (auto& group : page.groups)
        if (group.id == "tone-mapper-settings" && group.label != label.data()) group.label = label.data();
}

// The Look group names the selected tone mapper without its look, such as "AgX Look".
void LabelToneMapperLook(dmui::SettingsPage& page)
{
    std::array<char, 64> label{};
    std::snprintf(label.data(), label.size(), "%s Look", ToneMapperName(Draft().productionAlgorithm));
    for (auto& group : page.groups)
        if (group.id == "tone-mapper-look" && group.label != label.data()) group.label = label.data();
}

// SDR keeps Middle Gray at or below neutral, has no HDR shoulder and lets
// GT7's shoulder start lower, at the default Toe End.
void AddToneMapperSettings(SettingsPageBuilder& page)
{
    const auto sdr = page.Sdr();
    page.Group("tone-mapper-settings", "Settings", "sliders-horizontal");
    page.BeforeEachDraw([](dmui::SettingsPage& view) {
        LabelToneMapperLook(view);
        LabelToneMapperSettings(view);
        PrepareBasecurveCurve(view);
    });
    AddOperatorControl(page, aces2, {{"aces-shadow-lift", "Shadow Lift",
        "Brightens shadows below middle gray. 0% keeps ACES 2.0's own shadows."},
        &ToneMapperParameters::acesShadowLift,
        {kMinimumAcesShadowLift, kMaximumAcesShadowLift, "%.0f%%", 100.0}});
    AddAgxSettings(page);
    // GT7 runs per pixel, so its rows publish while dragged.
    const auto addGt7 = [&page](OperatorControl control) {
        control.range.publish = Publish::whileDragging;
        AddOperatorControl(page, gt7, control);
    };
    addGt7({{"gt7-toe", "Shadow Toe",
        "Shadow compression. Higher values deepen shadows."},
        &ToneMapperParameters::gt7ToeStrength, {kMinimumGt7ToeStrength, kMaximumGt7ToeStrength, "%.2f"}});
    addGt7({{"gt7-toe-end", "Toe End",
        "Where shadow compression ends and the curve turns linear."},
        &ToneMapperParameters::gt7ToeEnd, {kMinimumGt7ToeEnd, kMaximumGt7ToeEnd, "%.3f"}});
    addGt7({{"gt7-shoulder", "Shoulder Start", sdr ?
        "Where highlight compression starts, as a share of SDR white." :
        "Where highlight compression starts, as a share of the display peak."},
        &ToneMapperParameters::gt7ShoulderStart,
        {sdr ? kMinimumSdrGt7ShoulderStart : kMinimumGt7ShoulderStart, kMaximumGt7ShoulderStart,
            "%.1f%%", 100.0}});
    addGt7({{"gt7-shoulder-hardness", "Shoulder Hardness", sdr ?
        "How the shoulder meets SDR white. 0 approaches it without reaching it; higher values "
        "reach it sooner and flatten the brightest highlights." :
        "How the shoulder meets the peak. 0 approaches it without reaching it; higher values "
        "reach it sooner and flatten the brightest highlights."},
        &ToneMapperParameters::gt7ShoulderHardness,
        {kMinimumGt7ShoulderHardness, kMaximumGt7ShoulderHardness, "%.2f"}});
    addGt7({{"gt7-color-blend", "Color Blend",
        "Hue and saturation handling. 0 uses per-channel RGB curves; 1 keeps each color's hue "
        "and saturation until Fade Start."},
        &ToneMapperParameters::gt7ColorBlend, {kMinimumGt7ColorBlend, kMaximumGt7ColorBlend, "%.2f"}});
    addGt7({{"gt7-fade-start", "Fade Start", sdr ?
        "Where bright colors start fading to white, as a share of SDR white's perceptual "
        "brightness." :
        "Where bright colors start fading to white, as a share of the peak's perceptual "
        "brightness."},
        &ToneMapperParameters::gt7FadeStart, {kMinimumGt7Fade, kMaximumGt7Fade, "%.0f%%", 100.0}});
    addGt7({{"gt7-fade-end", "Fade End", sdr ?
        "Where bright colors finish fading to white, as a share of SDR white's perceptual "
        "brightness." :
        "Where bright colors finish fading to white, as a share of the peak's perceptual "
        "brightness."},
        &ToneMapperParameters::gt7FadeEnd, {kMinimumGt7Fade, kMaximumGt7Fade, "%.0f%%", 100.0}});
    AddOpenDrtSettings(page);
}

[[nodiscard]] bool SpektrafilmSelected() noexcept { return Draft().productionAlgorithm == spektrafilm; }

// spektrafilm's films and papers by profile id, labelled with their profiles' names: the
// default first and the others alphabetically.
constexpr std::array<ChoiceEntry<SpektrafilmFilm>, kSpektrafilmFilmCount> kSpektrafilmFilms{{
    {SpektrafilmFilm::kodakPortra400, "kodak_portra_400", "Kodak Portra 400"},
    {SpektrafilmFilm::fujifilmC200, "fujifilm_c200", "Fujifilm C200"},
    {SpektrafilmFilm::fujifilmPro400h, "fujifilm_pro_400h", "Fujifilm Pro 400H"},
    {SpektrafilmFilm::fujifilmXtra400, "fujifilm_xtra_400", "Fujifilm X-Tra 400"},
    {SpektrafilmFilm::kodakEktar100, "kodak_ektar_100", "Kodak Ektar 100"},
    {SpektrafilmFilm::kodakGold200, "kodak_gold_200", "Kodak Gold 200"},
    {SpektrafilmFilm::kodakPortra160, "kodak_portra_160", "Kodak Portra 160"},
    {SpektrafilmFilm::kodakPortra800, "kodak_portra_800", "Kodak Portra 800"},
    {SpektrafilmFilm::kodakPortra800Push1, "kodak_portra_800_push1", "Kodak Portra 800 (Push 1)"},
    {SpektrafilmFilm::kodakPortra800Push2, "kodak_portra_800_push2", "Kodak Portra 800 (Push 2)"},
    {SpektrafilmFilm::kodakUltramax400, "kodak_ultramax_400", "Kodak Ultramax 400"},
    {SpektrafilmFilm::kodakVerita200d, "kodak_verita_200d", "Kodak Verita 200D"},
    {SpektrafilmFilm::kodakVision3_50d, "kodak_vision3_50d", "Kodak Vision3 50D"},
    {SpektrafilmFilm::kodakVision3_200t, "kodak_vision3_200t", "Kodak Vision3 200T"},
    {SpektrafilmFilm::kodakVision3_250d, "kodak_vision3_250d", "Kodak Vision3 250D"},
    {SpektrafilmFilm::kodakVision3_500t, "kodak_vision3_500t", "Kodak Vision3 500T"}}};
constexpr std::array<ChoiceEntry<SpektrafilmPrint>, kSpektrafilmPrintCount> kSpektrafilmPrints{{
    {SpektrafilmPrint::kodakPortraEndura, "kodak_portra_endura", "Kodak Professional Portra Endura"},
    {SpektrafilmPrint::fujifilmCrystalArchiveTypeII, "fujifilm_crystal_archive_typeii",
        "Fujifilm Crystal Archive Type II"},
    {SpektrafilmPrint::kodakEktacolorEdge, "kodak_ektacolor_edge", "Kodak Ektacolor Edge"},
    {SpektrafilmPrint::kodakEnduraPremier, "kodak_endura_premier", "Kodak Professional Endura Premier"},
    {SpektrafilmPrint::kodakSupraEndura, "kodak_supra_endura", "Kodak Professional Supra Endura"},
    {SpektrafilmPrint::kodakUltraEndura, "kodak_ultra_endura", "Kodak Professional Ultra Endura"},
    {SpektrafilmPrint::kodak2383, "kodak_2383", "Kodak Vision 2383"},
    {SpektrafilmPrint::kodak2393, "kodak_2393", "Kodak Vision Premier 2393"}}};
// Each stock the INI names, once.
static_assert(std::ranges::is_permutation(kSpektrafilmFilmIds, kSpektrafilmFilms, {}, {},
    [](const auto& entry) { return std::string_view{entry.key}; }));
static_assert(std::ranges::is_permutation(kSpektrafilmPrintIds, kSpektrafilmPrints, {}, {},
    [](const auto& entry) { return std::string_view{entry.key}; }));
static_assert(kSpektrafilmFilms[0].value == SpektrafilmParameters{}.film &&
    kSpektrafilmPrints[0].value == SpektrafilmParameters{}.print);

[[nodiscard]] bool AutoPrint() noexcept
{
    return Draft().toneMapperParameters.spektrafilm.printAuto;
}

// The paper the draft's film prints on: Auto Print's, or Print's own while it is off.
[[nodiscard]] dmui::SettingValue PrintInUse()
{
    const auto& film = Draft().toneMapperParameters.spektrafilm;
    const auto print = film.printAuto ? RecommendedSpektrafilmPrint(film.film) : film.print;
    return ChoiceKey<SpektrafilmPrint>(kSpektrafilmPrints, print);
}

// spektrafilm's Look group holds Film, Auto Print and Print instead of a Look row.
// Print is enabled while Auto Print is off; greyed, it shows Auto Print's paper.
void AddFilmAndPrint(SettingsPageBuilder& page)
{
    page.Choice<SpektrafilmFilm>({"spektrafilm-film", "Film", "The negative film stock."},
        [](HdrSettings& settings) -> SpektrafilmFilm& { return settings.toneMapperParameters.spektrafilm.film; },
        kSpektrafilmFilms).isVisible = SpektrafilmSelected;
    page.Toggle({"spektrafilm-print-auto", "Auto Print",
        "Prints each film on its recommended paper."},
        [](HdrSettings& settings) -> bool& { return settings.toneMapperParameters.spektrafilm.printAuto; })
        .isVisible = SpektrafilmSelected;
    auto& print = page.Choice<SpektrafilmPrint>(
        {"spektrafilm-print", "Print", "The paper the negative is printed on."},
        [](HdrSettings& settings) -> SpektrafilmPrint& { return settings.toneMapperParameters.spektrafilm.print; },
        kSpektrafilmPrints);
    print.isVisible = SpektrafilmSelected;
    print.isEnabled = [] { return !AutoPrint(); };
    print.binding.get = PrintInUse;
}

// One of spektrafilm's rows: a slider when it names a number, else a switch.
struct SpektrafilmRow
{
    FieldText text;
    double SpektrafilmParameters::* number{};
    SliderRange range{};
    bool SpektrafilmParameters::* flag{};
    // Greys the row out while it returns false; null keeps the row enabled.
    bool (*applies)() noexcept{};
};

[[nodiscard]] constexpr SliderRange Stepped(double minimum, double maximum, const char* format, double step) noexcept
{
    return {.minimum = minimum, .maximum = maximum, .format = format, .step = step};
}

[[nodiscard]] constexpr SpektrafilmRow SpektrafilmNumber(FieldText text,
    double SpektrafilmParameters::* number, SliderRange range, bool (*applies)() noexcept = nullptr) noexcept
{
    return {.text = text, .number = number, .range = range, .applies = applies};
}

[[nodiscard]] constexpr SpektrafilmRow SpektrafilmSwitch(FieldText text, bool SpektrafilmParameters::* flag) noexcept
{
    return {.text = text, .flag = flag};
}

// The rows these gate have no effect while they return false: the chain skips
// the couplers while they are off, and a scanner level while its correction is off.
[[nodiscard]] bool CouplersApply() noexcept
{
    return Draft().toneMapperParameters.spektrafilm.couplersEnabled;
}

[[nodiscard]] bool WhiteLevelApplies() noexcept
{
    return Draft().toneMapperParameters.spektrafilm.whiteCorrection;
}

[[nodiscard]] bool BlackLevelApplies() noexcept
{
    return Draft().toneMapperParameters.spektrafilm.blackCorrection;
}

using Controls = SpektrafilmParameters;
constexpr SliderRange kGammaFactors{kMinimumSpektrafilmGammaFactor, kMaximumSpektrafilmGammaFactor, "%.2f"};
constexpr SliderRange kFastAndChannelGammaFactors{
    kMinimumSpektrafilmGammaFactor, kMaximumSpektrafilmFastAndChannelGammaFactor, "%.2f"};
constexpr SliderRange kPrintFilters{-kMaximumSpektrafilmPrintFilterCc, kMaximumSpektrafilmPrintFilterCc, "%+.0f CC"};
constexpr SliderRange kPreflashFilters{
    -kMaximumSpektrafilmPreflashFilterCc, kMaximumSpektrafilmPreflashFilterCc, "%+.0f CC"};
constexpr std::array kFilmRows{
    SpektrafilmNumber({"film-exposure", "Exposure",
        "Exposure of the negative. With Auto Compensation on, middle gray keeps about the same brightness."},
        &Controls::filmExposureEv,
        {-kMaximumSpektrafilmFilmExposureEv, kMaximumSpektrafilmFilmExposureEv, "%+.2f EV"})};
constexpr std::array kCouplerRows{
    SpektrafilmSwitch({"couplers-enabled", "Enabled",
        "Simulates the negative's development-inhibitor-releasing couplers, which raise saturation."},
        &Controls::couplersEnabled),
    SpektrafilmNumber({"couplers-amount", "Amount",
        "Strength of both inhibitions. 1 keeps spektrafilm's own strength."},
        &Controls::couplersAmount, {0.0, kMaximumSpektrafilmCouplersAmount, "%.2f"}, CouplersApply),
    SpektrafilmNumber({"couplers-same-layer", "Same-Layer Inhibition",
        "Inhibition within each color layer, which strengthens the saturation Inter-Layer Inhibition adds."},
        &Controls::sameLayerInhibition, {0.0, kMaximumSpektrafilmSameLayerInhibition, "%.2f"}, CouplersApply),
    SpektrafilmNumber({"couplers-inter-layer", "Inter-Layer Inhibition",
        "Inhibition between color layers, which raises saturation."},
        &Controls::interLayerInhibition, {0.0, kMaximumSpektrafilmInterLayerInhibition, "%.2f"}, CouplersApply)};
constexpr std::array kPrintRows{
    SpektrafilmSwitch({"print-auto-compensation", "Auto Compensation", "Re-times the print for the film's exposure."},
        &Controls::printAutoCompensation),
    SpektrafilmNumber({"print-exposure", "Exposure", "Exposure time of the print. Higher values darken the print."},
        &Controls::printExposure, {kMinimumSpektrafilmPrintExposure, kMaximumSpektrafilmPrintExposure, "%.2f"}),
    SpektrafilmNumber({"print-y-filter", "Print Y Filter",
        "Shift of the enlarger's yellow filter from neutral. Higher values make the print bluer."},
        &Controls::printYFilterCc, kPrintFilters),
    SpektrafilmNumber({"print-m-filter", "Print M Filter",
        "Shift of the enlarger's magenta filter from neutral. Higher values make the print greener."},
        &Controls::printMFilterCc, kPrintFilters),
    SpektrafilmNumber({"preflash-exposure", "Preflash Exposure",
        "Uniform exposure of the paper before printing. Higher values darken the print, mostly around middle gray."},
        &Controls::preflashExposure, {0.0, kMaximumSpektrafilmPreflashExposure, "%.3f"}),
    SpektrafilmNumber({"preflash-y-filter", "Preflash Y Filter",
        "Shift of the preflash's yellow filter from neutral. Higher values make the print bluer."},
        &Controls::preflashYFilterCc, kPreflashFilters),
    SpektrafilmNumber({"preflash-m-filter", "Preflash M Filter",
        "Shift of the preflash's magenta filter from neutral. Higher values make the print greener."},
        &Controls::preflashMFilterCc, kPreflashFilters)};
constexpr std::array kChemistryRows{
    SpektrafilmNumber({"gamma-factor", "Gamma Factor",
        "Contrast of the paper's density curves. 1 keeps the paper's own."}, &Controls::gammaFactor, kGammaFactors),
    SpektrafilmNumber({"gamma-factor-fast", "Gamma Factor Fast",
        "Contrast of the paper's fast sub-layers, mostly around middle gray."},
        &Controls::gammaFactorFast, kFastAndChannelGammaFactors),
    SpektrafilmNumber({"gamma-factor-slow", "Gamma Factor Slow",
        "Contrast of the paper's middle and slow sub-layers, mostly in shadows."},
        &Controls::gammaFactorSlow, kGammaFactors),
    SpektrafilmNumber({"gamma-factor-red", "Gamma Factor R", "Contrast of the paper's red channel."},
        &Controls::gammaFactorRed, kFastAndChannelGammaFactors),
    SpektrafilmNumber({"gamma-factor-green", "Gamma Factor G", "Contrast of the paper's green channel."},
        &Controls::gammaFactorGreen, kFastAndChannelGammaFactors),
    SpektrafilmNumber({"gamma-factor-blue", "Gamma Factor B", "Contrast of the paper's blue channel."},
        &Controls::gammaFactorBlue, kFastAndChannelGammaFactors),
    SpektrafilmNumber({"developer-exhaustion", "Developer Exhaustion",
        "Wear of the print developer. 0 keeps fresh developer."},
        &Controls::developerExhaustion, {0.0, kMaximumSpektrafilmDeveloperExhaustion, "%.2f"})};
constexpr std::array kScannerRows{
    SpektrafilmSwitch({"white-correction", "White Correction", "Maps the print's white to White Level."},
        &Controls::whiteCorrection),
    SpektrafilmNumber({"white-level", "White Level", "Target of White Correction."}, &Controls::whiteLevel,
        {kMinimumSpektrafilmWhiteLevel, kMaximumSpektrafilmWhiteLevel, "%.3f"}, WhiteLevelApplies),
    SpektrafilmSwitch({"black-correction", "Black Correction", "Maps the print's black to Black Level."},
        &Controls::blackCorrection),
    SpektrafilmNumber({"black-level", "Black Level", "Target of Black Correction."}, &Controls::blackLevel,
        {0.0, kMaximumSpektrafilmBlackLevel, "%.3f"}, BlackLevelApplies)};

// A group of spektrafilm's rows.
struct SpektrafilmSection
{
    const char* group;
    const char* label;
    bool expanded;
    std::span<const SpektrafilmRow> rows;
};

constexpr std::array<SpektrafilmSection, 5> kSpektrafilmSections{{
    {"film", "Film", true, kFilmRows},
    {"couplers", "Couplers", false, kCouplerRows},
    {"print", "Print", true, kPrintRows},
    {"print-chemistry", "Advanced Print Chemistry", false, kChemistryRows},
    {"scanner", "Scanner", true, kScannerRows}}};

// A greyed row still resets: a section's Reset and Reset all restore it too.
void AddSpektrafilmRow(SettingsPageBuilder& page, const SpektrafilmRow& row)
{
    auto& setting = row.number != nullptr ?
        page.Number(row.text, row.range, [number = row.number](HdrSettings& settings) -> double& {
            return settings.toneMapperParameters.spektrafilm.*number;
        }) :
        page.Toggle(row.text, [flag = row.flag](HdrSettings& settings) -> bool& {
            return settings.toneMapperParameters.spektrafilm.*flag;
        });
    setting.isVisible = SpektrafilmSelected;
    if (row.applies != nullptr) setting.isEnabled = row.applies;
}

[[nodiscard]] bool AutoHdrHeadroom() noexcept
{
    return Draft().toneMapperParameters.spektrafilm.hdrHeadroomAuto;
}

// The headroom the draft renders with: Auto HDR Headroom's at Peak Brightness,
// or HDR Headroom's own while it is off.
[[nodiscard]] dmui::SettingValue HeadroomInUse()
{
    const auto& draft = Draft();
    return SpektrafilmHdrHeadroomEv(draft.toneMapperParameters.spektrafilm, DisplayPeakInUse());
}

// SpektraLab's HDR Peak Brightness, in the operator's settings group: HDR only,
// following Peak Brightness unless Auto HDR Headroom is off. HDR Headroom is
// enabled while Auto HDR Headroom is off; greyed, it shows Auto's headroom.
void AddSpektrafilmHeadroom(SettingsPageBuilder& page)
{
    if (page.Sdr()) return;
    page.Toggle({"spektrafilm-hdr-headroom-auto", "Auto HDR Headroom",
        "Sets HDR Headroom to the display's own headroom, from Peak Brightness."},
        [](HdrSettings& settings) -> bool& { return settings.toneMapperParameters.spektrafilm.hdrHeadroomAuto; })
        .isVisible = SpektrafilmSelected;
    auto& headroom = page.Number({"spektrafilm-hdr-headroom", "HDR Headroom",
        "Limit on how far highlights brighten over SDR. Past the display's own headroom, higher values dim "
        "the print's white."},
        Stepped(kMinimumSpektrafilmHdrHeadroomEv, kMaximumSpektrafilmHdrHeadroomEv, "%.1f EV", 0.1),
        [](HdrSettings& settings) -> double& { return settings.toneMapperParameters.spektrafilm.hdrHeadroomEv; });
    headroom.isVisible = SpektrafilmSelected;
    headroom.isEnabled = [] { return !AutoHdrHeadroom(); };
    headroom.binding.get = HeadroomInUse;
}

// The sections show only while spektrafilm is selected.
void AddSpektrafilmSections(SettingsPageBuilder& page)
{
    for (const auto& section : kSpektrafilmSections)
    {
        page.Subsection(section.group, section.label, section.expanded);
        for (const auto& row : section.rows) AddSpektrafilmRow(page, row);
    }
}

// SDR lists the game's curve and each qualified operator: GT7, the default, first and the
// others alphabetically. Basecurve's one entry stands for its three workflows,
// which its Workflow row selects, Dynamic by default.
constexpr std::array<ChoiceEntry<ProductionToneMapperAlgorithm>, 10> kToneMappers{{
    {gt7, "gt7", "GT7"}, {dcf, "3dcf", "3DCF"}, {aces2, "aces2", "ACES 2.0"}, {agX, "agx", "AgX"},
    {cinematicDrt, "basecurve", "Basecurve"}, {flim, "flim", "flim"}, {openDrt, "opendrt", "OpenDRT"},
    {sigmoid, "sigmoid", "Sigmoid"}, {spektrafilm, "spektrafilm", "spektrafilm"}, {native, "vanilla", "Vanilla"}}};
// HDR has no Vanilla curve, so its list leaves Vanilla out.
constexpr auto kOperators = [] {
    std::array<ChoiceEntry<ProductionToneMapperAlgorithm>, kToneMappers.size() - 1> operators{};
    std::ranges::copy_if(kToneMappers, operators.begin(), [](const auto& entry) { return entry.value != native; });
    return operators;
}();
static_assert(IsSelectableSdrToneMapper(aces2) && IsSelectableSdrToneMapper(agX) &&
    IsSelectableSdrToneMapper(gt7) && IsSelectableSdrToneMapper(openDrt) &&
    IsSelectableSdrToneMapper(spektrafilm) && IsSelectableSdrToneMapper(sigmoid) && IsSelectableSdrToneMapper(flim) &&
    IsSelectableSdrToneMapper(kinematic) && IsSelectableSdrToneMapper(dynamic) &&
    IsSelectableSdrToneMapper(cinematicDrt) && IsSelectableSdrToneMapper(dcf));

constexpr auto kMethodDescription = "How scene colors and highlights fit the display.";

// Method's sentences below its own and a three-dots line: the selected tone mapper's origin, then
// how it works at Isotope's defaults, without its name.
[[nodiscard]] const char* ToneMapperDescription(
    ProductionToneMapperAlgorithm algorithm, bool sdr) noexcept
{
    constexpr auto vanilla = "The tone mapping Bethesda shipped with Fallout 4.";
    constexpr auto baseCurve =
        "Christian Bouhon's adaptive engine on darktable's base curve, a tone curve through points "
        "on each RGB channel. Its color looks, saturation balance and gamut compression by hue "
        "work in every workflow.";
    // In enumeration order; GT7's names the white it keeps saturation to.
    constexpr std::array<const char*, kProductionToneMapperAlgorithmCount> descriptions{
        "The Academy's film and TV color standard, designed to keep hues steady as brightness "
        "changes. A Michaelis-Menten tone scale maps lightness in JMh, then chroma and gamut "
        "compress to fit the display.",
        "Eary Chow's version of Troy Sobotka's picture formation, Blender's default view "
        "transform. A per-channel sigmoid on a log encoding over an inset gamut fades bright "
        "saturated colors toward white.",
        nullptr,
        vanilla,
        "Jed Smith's picture formation transform, built for creative control. A hyperbolic tone "
        "scale sets intensity while RGB ratios carry color, and purity compression eases bright "
        "colors toward white.",
        "Andrea Volpato's physically based film simulation, built from Kodak and Fujifilm "
        "datasheets. Each color becomes a spectrum that exposes a negative, which is printed on "
        "paper and scanned.",
        "The tone mapper of darktable's default scene-referred workflow. A log-logistic curve "
        "modeled on film and paper runs per channel with hue preserved and approaches white "
        "without clipping.",
        "Hadi Farid's film emulation transform for Blender and other OCIO apps. Its virtual "
        "negative and print are each a density curve over log exposure, so highlights roll off "
        "into white.",
        baseCurve,
        baseCurve,
        baseCurve,
        "Christian Bouhon's 3D Colorimetric Film, built on ACES 2.0's tone scale with flare "
        "compensation. Colors near the spectral locus roll off in CIE chromaticity, and highlights "
        "fade to white."};
    if (algorithm == gt7)
        return sdr ?
            "Polyphony Digital's tone mapping for Gran Turismo 7, a per-channel curve with a "
            "linear mid-section. Blending back ICtCp chroma keeps bright colors saturated until "
            "near SDR white." :
            "Polyphony Digital's tone mapping for Gran Turismo 7, a per-channel curve with a "
            "linear mid-section. Blending back ICtCp chroma keeps bright colors saturated until "
            "near the peak.";
    const auto index = static_cast<std::size_t>(algorithm);
    return index < descriptions.size() ? descriptions[index] : vanilla;
}

constexpr auto kLookDescription =
    "A variant of the selected tone mapper. Each look keeps its own settings.";

template <class Look, std::size_t Count>
struct LookEntries
{
    std::array<ChoiceEntry<Look>, Count> entries{};
    std::size_t count{};

    [[nodiscard]] std::span<const ChoiceEntry<Look>> Offered() const noexcept { return {entries.data(), count}; }
};

// The looks a gate admits, in look order.
template <class Look, std::size_t Count>
[[nodiscard]] constexpr LookEntries<Look, Count> SelectableLooks(
    const std::array<ChoiceEntry<Look>, Count>& looks, bool (*selectable)(Look, bool) noexcept,
    bool sdr) noexcept
{
    LookEntries<Look, Count> offered;
    for (const auto& entry : looks)
        if (selectable(entry.value, sdr)) offered.entries[offered.count++] = entry;
    return offered;
}

// Choice rows keep their entries, so these live as long as the pages.
constexpr auto kHdrAgxLooks = SelectableLooks(kAgxLooks, IsSelectableAgxLook, false);
constexpr auto kSdrAgxLooks = SelectableLooks(kAgxLooks, IsSelectableAgxLook, true);
constexpr auto kHdrOpenDrtLooks = SelectableLooks(kOpenDrtLooks, IsSelectableOpenDrtLook, false);
constexpr auto kSdrOpenDrtLooks = SelectableLooks(kOpenDrtLooks, IsSelectableOpenDrtLook, true);
constexpr auto kHdrSigmoidLooks = SelectableLooks(kSigmoidLooks, IsSelectableSigmoidLook, false);
constexpr auto kSdrSigmoidLooks = SelectableLooks(kSigmoidLooks, IsSelectableSigmoidLook, true);
constexpr auto kHdrFlimLooks = SelectableLooks(kFlimLooks, IsSelectableFlimLook, false);
constexpr auto kSdrFlimLooks = SelectableLooks(kFlimLooks, IsSelectableFlimLook, true);
static_assert(kHdrAgxLooks.entries[0].value == AgxLook::standard &&
    kSdrAgxLooks.entries[0].value == AgxLook::standard &&
    kHdrOpenDrtLooks.entries[0].value == OpenDrtLook::standard &&
    kSdrOpenDrtLooks.entries[0].value == OpenDrtLook::standard &&
    kHdrSigmoidLooks.entries[0].value == SigmoidLook::standard &&
    kSdrSigmoidLooks.entries[0].value == SigmoidLook::standard &&
    kHdrFlimLooks.entries[0].value == FlimLook::standard && kSdrFlimLooks.entries[0].value == FlimLook::standard);

// A method's Look shows while that method is selected and is greyed out while it
// has no other look.
void ShowLookFor(dmui::SettingDescriptor& look, ProductionToneMapperAlgorithm algorithm, std::size_t count)
{
    look.isVisible = [algorithm] { return Draft().productionAlgorithm == algorithm; };
    look.isEnabled = [count] { return count > 1; };
}

// Each tone mapper's Look row, followed by Look Intensity where its looks blend.
void AddLooks(SettingsPageBuilder& page)
{
    const auto& agx = page.Sdr() ? kSdrAgxLooks : kHdrAgxLooks;
    ShowLookFor(page.Choice<AgxLook>({"look", "Look", kLookDescription},
        [](HdrSettings& settings) -> AgxLook& { return settings.toneMapperParameters.agxLook; },
        agx.Offered()), agX, agx.count);
    AddAgxControlRows(page, kAgxLookIntensity);
    const auto& looks = page.Sdr() ? kSdrOpenDrtLooks : kHdrOpenDrtLooks;
    ShowLookFor(page.Choice<OpenDrtLook>({"opendrt-look", "Look", kLookDescription},
        [](HdrSettings& settings) -> OpenDrtLook& { return settings.toneMapperParameters.openDrtLook; },
        looks.Offered()), openDrt, looks.count);
    AddOpenDrtControlRows(page, kOpenDrtLookIntensity);
    const auto& sigmoidLooks = page.Sdr() ? kSdrSigmoidLooks : kHdrSigmoidLooks;
    ShowLookFor(page.Choice<SigmoidLook>({"sigmoid-look", "Look", kLookDescription},
        [](HdrSettings& settings) -> SigmoidLook& { return settings.toneMapperParameters.sigmoidLook; },
        sigmoidLooks.Offered()), sigmoid, sigmoidLooks.count);
    const auto& flimLooks = page.Sdr() ? kSdrFlimLooks : kHdrFlimLooks;
    ShowLookFor(page.Choice<FlimLook>({"flim-look", "Look", kLookDescription},
        [](HdrSettings& settings) -> FlimLook& { return settings.toneMapperParameters.flimLook; },
        flimLooks.Offered()), flim, flimLooks.count);
    AddBasecurveLooks(page);
    AddDcfLook(page);
}

// A greyed-out row with a fixed value, nothing to reset and nothing to revert.
void AddFixedRow(SettingsPageBuilder& page, dmui::SettingDescriptor setting, bool (*visible)() noexcept)
{
    setting.isVisible = visible;
    setting.isEnabled = [] { return false; };
    setting.isModified = [] { return false; };
    setting.isDirty = [] { return false; };
    setting.showReset = false;
    (void)page.Custom(std::move(setting), [] {});
}

[[nodiscard]] bool AcesSelected() noexcept { return Draft().productionAlgorithm == aces2; }

// ACES 2.0 has one look, its contrast look: a greyed-out Look row shows it, then Look
// Intensity. GT7 and Vanilla have no look, so their Look group shows no row and hides.
void AddAcesLook(SettingsPageBuilder& page)
{
    dmui::ChoiceSettingControl control;
    control.options = {{"contrast", "Contrast"}};
    dmui::SettingDescriptor setting{.id = "look-unavailable", .label = "Look",
        .description = kLookDescription, .control = std::move(control),
        .defaultValue = std::string{"contrast"}};
    setting.binding = dmui::BindSetting([] { return std::string{"contrast"}; },
        [](std::string) { return std::string{"contrast"}; });
    AddFixedRow(page, std::move(setting), AcesSelected);
    AddOperatorControl(page, aces2, {{"aces-look-intensity", "Look Intensity",
        "Strength of the look. 0% removes it."},
        &ToneMapperParameters::acesLookIntensity,
        {kMinimumAcesLookIntensity, kMaximumAcesLookIntensity, "%.0f%%", 100.0}});
}

// AgX's or OpenDRT's Standard, which has no look to blend.
[[nodiscard]] bool StandardLookSelected() noexcept
{
    const auto& draft = Draft();
    switch (draft.productionAlgorithm)
    {
    case agX: return draft.toneMapperParameters.agxLook == AgxLook::standard;
    case openDrt: return draft.toneMapperParameters.openDrtLook == OpenDrtLook::standard;
    default: return false;
    }
}

// Standard keeps no Look Intensity, having no look to blend: its row is greyed out at 100%,
// the other looks' default.
void AddStandardLookIntensity(SettingsPageBuilder& page)
{
    dmui::SettingDescriptor setting{.id = "look-intensity-standard", .label = "Look Intensity",
        .description = "Strength of the look. 0% removes it.",
        .control = dmui::DoubleSettingControl{.range = dmui::NumericSettingRange<double>{0.0, 100.0},
            .format = "%.0f%%"},
        .defaultValue = 100.0};
    setting.binding = dmui::BindSetting([] { return 100.0; }, [](double) { return 100.0; });
    AddFixedRow(page, std::move(setting), StandardLookSelected);
}

// Grade Share ends spektrafilm's Look group, after Film and Print. Like Grade Luminance and
// Grade Color, it changes only constants, so it publishes while dragged.
void AddGradeShare(SettingsPageBuilder& page)
{
    page.Number({"spektrafilm-grade-share", "Grade Share",
        "The share of Grade Luminance and Grade Color kept while spektrafilm is selected. "
        "100% keeps them in full."},
        {kMinimumVanillaColorGradingPercent, kMaximumVanillaColorGradingPercent, "%.0f%%", 1.0,
            Publish::whileDragging},
        [](HdrSettings& settings) -> double& { return settings.spektrafilmGradeSharePercent; })
        .isVisible = SpektrafilmSelected;
}

// The Look group, a subsection on Master's panel; each draw names it after the selected tone
// mapper. Basecurve's Workflow opens it.
void AddToneMapperLook(SettingsPageBuilder& page)
{
    page.Subsection("tone-mapper-look", "Look");
    AddBasecurveWorkflow(page);
    AddLooks(page);
    AddStandardLookIntensity(page);
    AddAcesLook(page);
    AddFilmAndPrint(page);
    AddGradeShare(page);
}

// The table being prepared, which the Master group names beside its Reset.
[[nodiscard]] std::string PendingOperatorNotice()
{
    const auto& view = View();
    if (!view.lutPending) return {};
    const auto* name = SettingsOperatorDisplayName(
        view.pendingAlgorithm, view.pendingAgxLook, view.pendingOpenDrtLook);
    Text text{};
    if (view.sdrMode)
        std::snprintf(text.data(), text.size(), "Applying %s...", name);
    else
        std::snprintf(text.data(), text.size(), "Applying %s at %.0f nits...", name, view.pendingPeakNits);
    return text.data();
}

// A tone mapper's own SDR switch; Vanilla follows the Weather Response page instead.
void AddSdrWeatherResponse(SettingsPageBuilder& page, const ChoiceEntry<ProductionToneMapperAlgorithm>& entry)
{
    std::array<char, 48> id{};
    std::snprintf(id.data(), id.size(), "sdr-weather-response-%s", entry.key);
    const auto algorithm = entry.value;
    page.Toggle({id.data(), "Weather Response (Recommended)",
        "Keeps Weather Response on while this tone mapper is selected. When off, the Weather "
        "Response page decides."},
        [algorithm](HdrSettings& settings) -> bool& {
            return OperatorWeatherResponse(settings, algorithm);
        }).isVisible = [slot = WeatherResponseSlot(algorithm)] {
            return WeatherResponseSlot(Draft().productionAlgorithm) == slot;
        };
}

void AddToneMapper(SettingsPageBuilder& page)
{
    const auto sdr = page.Sdr();
    page.Group("master", "Master", "faders");
    page.Notice(PendingOperatorNotice);
    const std::span<const ChoiceEntry<ProductionToneMapperAlgorithm>> entries{kToneMappers};
    auto& method = page.Choice<ProductionToneMapperAlgorithm>({"method", "Method", kMethodDescription},
        [](HdrSettings& settings) -> ProductionToneMapperAlgorithm& {
            return settings.productionAlgorithm;
        }, sdr ? entries : std::span{kOperators});
    method.resolveDescription =
        [sdr, dots = IconText(DearModdingUI::FindPhosphorSlugGlyphOrZero("dots-three-outline"))] {
            return std::string{kMethodDescription} + "\n" + dots.data() + "\n" +
                ToneMapperDescription(Draft().productionAlgorithm, sdr);
        };
    method.resolveFeedback = ColorProcessingFeedback;
    GroupBasecurveWorkflows(method, ChoiceKey<ProductionToneMapperAlgorithm>(kOperators, cinematicDrt));
    page.AlsoCalled("method", "view transform, look, profile, film simulation");
    if (!sdr) return;
    for (const auto& entry : kOperators) AddSdrWeatherResponse(page, entry);
}

// The settings of every look of AgX, OpenDRT, sigmoid or flim, or of a libre-dt-lab tone
// mapper, back at the profile's defaults.
void ResetLooks(ProductionToneMapperAlgorithm algorithm, ToneMapperParameters& parameters,
    const ToneMapperParameters& initial)
{
    switch (algorithm)
    {
    case agX:
        parameters.agxMiddleGrayEv = initial.agxMiddleGrayEv;
        parameters.agxContrast = initial.agxContrast;
        parameters.agxHdrPurity = initial.agxHdrPurity;
        parameters.agxHdrShoulderPower = initial.agxHdrShoulderPower;
        parameters.agxLook = initial.agxLook;
        parameters.agxLooks = initial.agxLooks;
        break;
    case openDrt:
        parameters.openDrtMiddleGrayNits = initial.openDrtMiddleGrayNits;
        parameters.openDrtContrast = initial.openDrtContrast;
        parameters.openDrtShadowToe = initial.openDrtShadowToe;
        parameters.openDrtHdrPurity = initial.openDrtHdrPurity;
        parameters.openDrtLook = initial.openDrtLook;
        parameters.openDrtLooks = initial.openDrtLooks;
        break;
    case sigmoid:
        parameters.sigmoid = initial.sigmoid;
        parameters.sigmoidLook = initial.sigmoidLook;
        parameters.sigmoidLooks = initial.sigmoidLooks;
        break;
    case flim:
        parameters.flim = initial.flim;
        parameters.flimLook = initial.flimLook;
        parameters.flimLooks = initial.flimLooks;
        break;
    default:
        CopyLibreDtLabParameters(algorithm, initial, parameters);
        break;
    }
}

// The draft with the selected tone mapper's settings, every look's, its SDR Weather Response
// and spektrafilm's Grade Share included, back at the profile's defaults; Method stays.
[[nodiscard]] HdrSettings WithSelectedToneMapperReset(const HdrSettings& defaults)
{
    auto draft = Draft();
    auto& parameters = draft.toneMapperParameters;
    const auto& initial = defaults.toneMapperParameters;
    switch (draft.productionAlgorithm)
    {
    case aces2:
        parameters.acesLookIntensity = initial.acesLookIntensity;
        parameters.acesShadowLift = initial.acesShadowLift;
        break;
    case gt7:
        parameters.gt7ToeStrength = initial.gt7ToeStrength;
        parameters.gt7ShoulderStart = initial.gt7ShoulderStart;
        parameters.gt7ColorBlend = initial.gt7ColorBlend;
        parameters.gt7ShoulderHardness = initial.gt7ShoulderHardness;
        parameters.gt7ToeEnd = initial.gt7ToeEnd;
        parameters.gt7FadeStart = initial.gt7FadeStart;
        parameters.gt7FadeEnd = initial.gt7FadeEnd;
        break;
    case spektrafilm:
        parameters.spektrafilm = initial.spektrafilm;
        draft.spektrafilmGradeSharePercent = defaults.spektrafilmGradeSharePercent;
        break;
    case native:
        return draft;
    default:
        ResetLooks(draft.productionAlgorithm, parameters, initial);
        break;
    }
    // Basecurve's Workflow resets with its settings.
    FollowBasecurveWorkflow(draft);
    const auto slot = WeatherResponseSlot(draft.productionAlgorithm);
    draft.sdrOperatorWeatherResponse[slot] = defaults.sdrOperatorWeatherResponse[slot];
    return draft;
}

constexpr std::array<ChoiceEntry<RenderPrecision>, 3> kRenderPrecisions{{
    {RenderPrecision::high, "high", "High"},
    {RenderPrecision::medium, "medium", "Medium"},
    {RenderPrecision::low, "low", "Low"}}};

// Like Enable HDR, an interface draft: saved now, applied at the next game start.
void AddRenderPrecision(SettingsPageBuilder& page)
{
    const std::span<const ChoiceEntry<RenderPrecision>> entries{kRenderPrecisions};
    dmui::ChoiceSettingControl control;
    for (const auto& entry : entries) control.options.push_back({entry.key, entry.label});
    dmui::SettingDescriptor setting{.id = "render-precision", .label = "Render Precision",
        .description = "Bit depth of the game's 11-bit scene targets. High: all 16-bit. Medium: "
            "the two lighting buffers at the game's own 11-bit. Low: all at 11-bit. "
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
    AddPresentation(page);
    page.Group("brightness", "Brightness", "sun");
    if (!page.Sdr()) AddDisplayBrightness(page);
    AddPipBoyBrightness(page);
    if (page.Sdr()) return;
    AddInfo(page);
    // The row Auto greys skips the host's Reset all, so reset it here.
    page.AlsoOnReset([peak = page.Defaults().displayPeakNits] { Draft().displayPeakNits = peak; });
}

// The switch's own note gives Community Shaders' live state, so Status holds only the
// shared problems.
void BuildCompatibilityPage(SettingsPageBuilder& page)
{
    page.Status();
    page.Group("community-shaders", "Community Shaders", "plugs-connected");
    AddInterfaceSwitch(page, {{"hosted-presentation", "Hosted Presentation",
        "Lets Community Shaders' Upscaling and Frame Generation run beside Isotope. Isotope "
        "keeps its tone mapping and color settings. HDR works with this on or off. For HDR "
        "with this on, also turn on HDR in Community Shaders. Applies after a restart."},
        &HdrInterfaceSettings::hostedPresentation, false, &HostedSwitchStatus});
}

void BuildGlobalToneMappingPage(SettingsPageBuilder& page)
{
    page.Status(ColorSettingsMessages);
    page.ResetOnly(
        "Restores every setting of the selected tone mapper, its looks included, to its default.",
        [defaults = page.Defaults()] {
            Draft() = WithSelectedToneMapperReset(defaults);
            // The curve's selection goes with the curve, as with Point's own Reset.
            if (IsBasecurveWorkflow(Draft().productionAlgorithm)) ResetBasecurveCurveSelection();
        },
        [defaults = page.Defaults()] { return WithSelectedToneMapperReset(defaults) != Draft(); });
    AddToneMapper(page);
    AddToneMapperLook(page);
    AddToneMapperSettings(page);
    AddSigmoidSettings(page);
    AddBasecurveHeadroom(page);
    AddSpektrafilmHeadroom(page);
    AddFlimSettings(page);
    AddSpektrafilmSections(page);
    AddBasecurveSections(page);
    AddDcfSections(page);
}

void BuildPrecisionPage(SettingsPageBuilder& page)
{
    page.Status();
    page.Group("bit-depth", "Bit Depth", "gradient");
    AddRenderPrecision(page);
    // SDR has no HDR10 output, so its text names only the buffers.
    AddInterfaceSwitch(page, {{"dithering", "Dithering", page.Sdr() ?
        "Adds faint static noise to hide banding in smooth gradients. It dithers the 11-bit "
        "and 8-bit buffers Isotope writes." :
        "Adds faint static noise to hide banding in smooth gradients. It dithers the HDR10 "
        "output, and with Render Precision Low or Hosted Presentation the 11-bit buffers "
        "Isotope writes."},
        &HdrInterfaceSettings::dithering, true, &DitheringStatus, true});
}

}  // namespace fo4hdr
