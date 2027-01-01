// SPDX-License-Identifier: LicenseRef-FO4Isotope-GPL-3.0-or-later-with-CommonLibF4-Exceptions

#include "ShaderTestSuite.hpp"
#include "d3d11/PresentationContextFixture.hpp"
#include "d3d11/BorrowedFullscreenState.hpp"
#include "ToneCurveLanes.hpp"
#include "FO4Isotope/graphics/HdrRenderer.hpp"
#include "GameLightGains.hpp"
#include "HostedPresentation.hpp"
#include "LiveSettings.hpp"
#include "LutProfileBindings.hpp"
#include "resources/FilmGrainResources.hpp"
#include "resources/NeonLightResources.hpp"
#include "SkyChanges.hpp"
#include "passes/CharacterLightPass.hpp"
#include "passes/FogCompositePass.hpp"
#include "passes/PresentationPass.hpp"
#include "FO4Isotope/tonemap/OperatorLut.hpp"
#include "FO4Isotope/ui/SettingsMenu.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <set>
#include <utility>
#include <vector>

namespace fo4hdr::tests::gpu {
namespace {

// ID3D11Device declares CreateTexture3D between CreateTexture2D and CreateShaderResourceView.
constexpr std::size_t kDeviceCreateTexture3D{kDeviceCreateTexture2D + 1U};
static_assert(kDeviceCreateTexture3D + 1U == kDeviceCreateSrv);

HRESULT STDMETHODCALLTYPE FailTexture3D(ID3D11Device*, const D3D11_TEXTURE3D_DESC*,
    const D3D11_SUBRESOURCE_DATA*, ID3D11Texture3D** texture) noexcept
{
    if (texture != nullptr) *texture = nullptr;
    return E_OUTOFMEMORY;
}

HRESULT STDMETHODCALLTYPE FailPixelShader(ID3D11Device*, const void*, SIZE_T,
    ID3D11ClassLinkage*, ID3D11PixelShader** shader) noexcept
{
    if (shader != nullptr) *shader = nullptr;
    return E_OUTOFMEMORY;
}

// SDR mode with an operator selected in the SDR profile. The renderer does not
// gate selectability; the settings menu does.
struct SdrOperatorFixture : SharedPresentationContextFixture
{
    std::unique_ptr<OperatorLutBuildResult> savedHdrLut{std::move(RetainedCpuLut(OperatorLutTarget::hdr10))};
    std::unique_ptr<OperatorLutBuildResult> savedSdrLut{std::move(RetainedCpuLut(OperatorLutTarget::sdr))};

    SdrOperatorFixture(Device& source, ProductionToneMapperAlgorithm algorithm,
        ProductionToneMapperAlgorithm hdrAlgorithm = ProductionToneMapperAlgorithm::gt7) :
        SharedPresentationContextFixture(source)
    {
        BindHud();
        PluginConfiguration configuration{};
        configuration.productionAlgorithm = hdrAlgorithm;
        configuration.sdrSettings.productionAlgorithm = algorithm;
        InitializeLiveSettings(configuration);
        SetSdrModeActive(true);
    }

    ~SdrOperatorFixture()
    {
        SetSdrModeActive(false);
        ResetShaderRegistry();
        RetainedCpuLut(OperatorLutTarget::hdr10) = std::move(savedHdrLut);
        RetainedCpuLut(OperatorLutTarget::sdr) = std::move(savedSdrLut);
    }

    ID3D11PixelShader* Bind(RenoDxShaderPass pass)
    {
        ResetShaderRegistry();
        auto* shader = hudShader.Get();
        CreatedShaderIdentity{.descriptor = FindShaderDescriptor(pass)}.Register(S_OK, &shader);
        device.context->PSSetShader(shader, nullptr, 0);
        ComPtr<ID3D11PixelShader> bound;
        device.context->PSGetShader(&bound, nullptr, nullptr);
        return bound.Get();
    }

    static void RetainSdrTable()
    {
        auto result = std::make_unique<OperatorLutBuildResult>();
        result->request = OperatorLutKeyFor(g_activeSettings, OperatorLutTarget::sdr);
        result->data = BuildSdrOperatorLut(g_activeSettings.productionAlgorithm);
        RetainedCpuLut(OperatorLutTarget::sdr) = std::move(result);
    }

    // Edits the SDR draft without a commit, as a slider that publishes on release does
    // while dragged.
    static void EditSdrDraft(const HdrSettings& draft)
    {
        InitializeSettingsMenu({HdrSettings{}, draft}, {}, false);
        SelectSettingsMenuProfile(true);
    }

    // Commits an SDR draft through the path end Present takes on a commit request.
    void CommitSdrDraft(const HdrSettings& draft)
    {
        EditSdrDraft(draft);
        CommitUiDraft(device.device.Get(), device.context.Get());
    }
};

void CheckRetainedOperatorBinding(Device& device)
{
    SdrOperatorFixture fixture(device, ProductionToneMapperAlgorithm::aces2);
    SdrOperatorFixture::RetainSdrTable();
    FO4HDR_WARP_CHECK(BuildSdrReplacementShaders(device.device.Get()));
    FO4HDR_WARP_CHECK(g_replacements.configurationKey.mode == 1U && ReplacementSetMatchesConfiguration());
    // The shaper lanes follow the table's SDR white; ACES2's would differ at the profile's peak.
    const auto& published = g_replacements.configurationKey;
    const auto shaper = OperatorLutShaperParameters(ProductionToneMapperAlgorithm::aces2,
        SdrOperatorWhiteNits(ProductionToneMapperAlgorithm::aces2));
    const std::array shaperParameters{shaper[2], shaper[3]};
    FO4HDR_WARP_CHECK(published.operatorShaperAngleGain == shaper[0] &&
        published.operatorShaperBias == shaper[1] &&
        published.operatorShaperParameters == shaperParameters);
    FO4HDR_WARP_CHECK(OperatorLutShaperParameters(ProductionToneMapperAlgorithm::aces2,
        g_activeSettings.displayPeakNits) != shaper);
    // The operator replaces the curve even at neutral scene controls.
    FO4HDR_WARP_CHECK(fixture.Bind(RenoDxShaderPass::toneMapA) == g_replacements.toneMapASdr.Get());
    {
        NativeReplacementDrawProbe probe(*fixture.record, g_replacements.toneMapASdr.Get(),
            g_replacements.operatorConstants.Get(), g_replacements.operatorLutSrv.Get());
        device.context->Draw(3, 0);
        FO4HDR_WARP_CHECK(probe.calls == 1);
    }
    // b13 and t7/s7 were borrowed for the draw; the game's empty slots return.
    ComPtr<ID3D11Buffer> constants;
    ComPtr<ID3D11ShaderResourceView> lut;
    ComPtr<ID3D11SamplerState> sampler;
    device.context->PSGetConstantBuffers(kProductionOperatorConstantSlot, 1, &constants);
    device.context->PSGetShaderResources(kProductionOperatorLutSlot, 1, &lut);
    device.context->PSGetSamplers(kProductionOperatorSamplerSlot, 1, &sampler);
    FO4HDR_WARP_CHECK(!constants && !lut && !sampler && g_productionHealthy.load());
}

// A look that changes nothing, in the game's format, without which the weather response stays out.
Texture3D CreateGameLook(ID3D11Device& device)
{
    constexpr UINT edge = 16;
    std::array<std::array<std::uint8_t, 4>, edge * edge * edge> texels{};
    for (UINT index = 0; index < texels.size(); ++index)
    {
        const auto code = [index](UINT axis) { return static_cast<std::uint8_t>(index / axis % edge * 17U); };
        texels[index] = {code(1), code(edge), code(edge * edge), 255U};
    }
    const D3D11_SUBRESOURCE_DATA data{texels.data(), 4U * edge, 4U * edge * edge};
    const D3D11_TEXTURE3D_DESC description{edge, edge, edge, 1, DXGI_FORMAT_R8G8B8A8_UNORM,
        D3D11_USAGE_IMMUTABLE, D3D11_BIND_SHADER_RESOURCE, 0, 0};
    Texture3D look;
    CheckHresult(device.CreateTexture3D(&description, &data, &look.texture), "Game look");
    CheckHresult(device.CreateShaderResourceView(look.texture.Get(), nullptr, &look.srv), "Game look view");
    return look;
}

// With Dithering on, the LUT pass draws as soon as the tone map changes the picture, because an
// upscaler turns off temporal AA, whose place the program that dithers after it takes.
void CheckDitheredLutStore(Device& device)
{
    SdrOperatorFixture fixture(device, ProductionToneMapperAlgorithm::gt7);
    FO4HDR_WARP_CHECK(PrepareSdrMode({.requested = true}, device.device.Get()));
    const auto savedDithering = std::exchange(g_activeDithering, true);
    const auto look = CreateGameLook(*device.device.Get());
    const auto drawsGame = [&fixture] {
        return fixture.Bind(RenoDxShaderPass::lut) == fixture.hudShader.Get();
    };
    // The lowest and highest code that our pass stores, with constants of the settings in force.
    using Range = std::array<unsigned, 2>;
    const auto stored = [&device, &fixture, &look]() -> Range {
        FO4HDR_WARP_CHECK(PublishReplacementSettings(
            device.context.Get(), g_activeSettings, g_settingsGeneration));
        if (fixture.Bind(RenoDxShaderPass::lut) != g_replacements.lutSdr.Get()) return {};
        auto frame = fixture.StoreFlatLut(look.srv.Get());
        const auto codes = ReadRedCodes(device, frame);
        return {std::ranges::min(codes), std::ranges::max(codes)};
    };
    // At the defaults the tone mapper's weather response already has the pass draw.
    const auto defaults = stored();
    FO4HDR_WARP_CHECK(defaults[0] < defaults[1]);
    // From here on the grade is neutral, and the pass adds the dither alone.
    constexpr Range kGameLook{127U, 128U};
    g_activeSettings.sdrOperatorWeatherResponse.fill(false);
    FO4HDR_WARP_CHECK(SdrGradeControlsNeutral(g_activeSettings) && stored() == kGameLook);
    // Local Tone Mapping still changes the picture.
    g_activeSettings.productionAlgorithm = ProductionToneMapperAlgorithm::native;
    FO4HDR_WARP_CHECK(stored() == kGameLook);
    g_activeDithering = false;
    FO4HDR_WARP_CHECK(drawsGame());
    g_activeDithering = true;
    g_activeSettings.localToneMapping.enabled = false;
    FO4HDR_WARP_CHECK(SdrSceneControlsNeutral(g_activeSettings) && drawsGame());
    g_activeDithering = savedDithering;
}

// In gameplay the weather response usually gives the LUT draw constants of its own. They name the
// draw's store and hold the film grain's place too.
void CheckWeatherResponseConstants(Device& device)
{
    SdrOperatorFixture fixture(device, ProductionToneMapperAlgorithm::gt7);
    FO4HDR_WARP_CHECK(PrepareSdrMode({.requested = true}, device.device.Get()));
    const auto savedDithering = g_activeDithering;
    // A process publishes one catalog, so a second round finds this one.
    constexpr std::array catalog{WeatherGradeAggregate{
        {0.75, 0.6, 0.35, 0.25}, 3, 3, WeatherGradeAvailability::complete, 1}};
    (void)PublishWeatherGradeCatalog(catalog);
    RefreshWeatherGradeResponses();
    SetNativeLutObserverStatus(NativeLutObserverStatus::ready);
    SetImageSpaceObservationReady(true);
    const auto look = CreateGameLook(*device.device.Get());
    NativeLutObservation native{.imageSpaceValidSlots = 1, .weatherGradeValidSlots = 1,
        .imageSpaceStatus = ImageSpaceObservationStatus::matched, .validSlots = 1,
        .threadId = GetCurrentThreadId(), .imageSpaceRevision = InvalidateImageSpaceObservation()};
    native.luts[0].weight = 1.0F;
    native.expectedShaderViews[0] = reinterpret_cast<std::uintptr_t>(look.srv.Get());
    native.weatherGrades[0] = catalog[0];
    const auto stored = [&](const ComPtr<ID3D11PixelShader>& program) {
        const NativeLutScope observed(native);
        FO4HDR_WARP_CHECK(fixture.Bind(RenoDxShaderPass::lut) == program.Get());
        auto frame = fixture.StoreFlatLut(look.srv.Get());
        return ReadRedCodes(device, frame);
    };
    for (const bool dithers : {true, false})
    {
        g_activeDithering = dithers;
        const auto codes = stored(g_replacements.lutSdr);
        FO4HDR_WARP_CHECK(g_replacements.lutProfileKeyReady && g_replacements.lutProfileKey.ditherTarget ==
            static_cast<std::uint32_t>(dithers ? DitherTarget::unorm8 : DitherTarget::none));
        FO4HDR_WARP_CHECK((std::ranges::min(codes) < std::ranges::max(codes)) == dithers);
    }
    const auto plain = stored(g_replacements.lutSdr).front();
    native.pictureSettled = true;
    LiftCodes(device, 0.1F);
    const auto grained = stored(g_replacements.lutGrain).front();
    FO4HDR_WARP_CHECK(g_replacements.lutProfileKey.filmGrainScale == 0.1F);
    FO4HDR_WARP_CHECK(grained == plain + 25 || grained == plain + 26);
    ResetFilmGrainResources();
    SetImageSpaceObservationReady(false);
    SetNativeLutObserverStatus(NativeLutObserverStatus::unavailable);
    g_activeDithering = savedDithering;
}

// In HDR a Tone Curve that lifts black needs the game's fade to black in every LUT draw, those that would share one set
// of constants included. SDR's curve comes before the fade, and other curves leave black alone.
void CheckFadedDrawConstants(Device& device)
{
    SdrOperatorFixture fixture(device, ProductionToneMapperAlgorithm::gt7);
    FO4HDR_WARP_CHECK(PrepareSdrMode({.requested = true}, device.device.Get()));
    SetNativeLutObserverStatus(NativeLutObserverStatus::ready);
    auto& key = g_replacements.configurationKey;
    const auto savedCurve = key.toneCurve;
    auto* const shared = g_replacements.operatorConstants.Get();
    const auto prepared = [&](const ToneCurve& curve, float fade, bool sdr) {
        g_sdrModeActive.store(sdr);
        key.toneCurve = ComputeToneCurveShaderConstants({.curves = {curve}}, 1000.0);
        const NativeLutScope observed(NativeLutObservation{.fadeToBlack = fade});
        auto* const constants = PrepareLutProfileDraw(device.context.Get(), {}, shared);
        g_sdrModeActive.store(true);
        return constants;
    };
    const auto lifted = CurveOf({{0.0, 10.0}, {200.0, 200.0}});
    FO4HDR_WARP_CHECK(shared != nullptr && prepared(lifted, 0.5F, false) == g_replacements.lutProfileConstants.Get());
    const auto& own = g_replacements.lutProfileKey;
    FO4HDR_WARP_CHECK(own.toneCurve.fadeToBlack == 0.5F && own.lutProfilesActive == 1U);
    for (std::size_t slot = 0; slot < own.lutProfileColorRemoval.size(); ++slot)
        FO4HDR_WARP_CHECK(own.lutProfileLuminanceRemoval[slot] == own.perHuePlaneA[3] &&
            own.lutProfileColorRemoval[slot] == own.perHuePlaneB[3]);
    FO4HDR_WARP_CHECK(prepared(lifted, 0.0F, false) == shared && prepared(lifted, 0.5F, true) == shared);
    FO4HDR_WARP_CHECK(prepared(CurveOf({{0.0, 0.0}, {50.0, 70.0}, {200.0, 200.0}}), 0.5F, false) == shared);
    key.toneCurve = savedCurve;
    SetNativeLutObserverStatus(NativeLutObserverStatus::unavailable);
}

// Drives end-Present commits until the worker's table publishes.
void PublishPendingTable(Device& device)
{
    for (unsigned attempt = 0; attempt < 6000 && g_lutPending; ++attempt)
    {
        CommitLiveSettingsAtEndPresent(device.device.Get(), device.context.Get());
        if (g_lutPending) Sleep(10);
    }
}

void CheckDeferredOperator(Device& device)
{
    SdrOperatorFixture fixture(device, ProductionToneMapperAlgorithm::agX);
    FO4HDR_WARP_CHECK(InitializeOperatorLutWorker());
    auto* hdrMarker = new OperatorLutBuildResult{};
    RetainedCpuLut(OperatorLutTarget::hdr10).reset(hdrMarker);
    const SdrModeInputs inputs{.requested = true};
    FO4HDR_WARP_CHECK(PrepareSdrMode(inputs, device.device.Get()));
    // Without a retained table the Vanilla curve draws until the build publishes.
    FO4HDR_WARP_CHECK(g_activeSettings.productionAlgorithm == ProductionToneMapperAlgorithm::native);
    FO4HDR_WARP_CHECK(g_replacements.configurationKey.mode == 0U && g_replacements.operatorLutSampler);
    FO4HDR_WARP_CHECK(g_lutPending && g_pendingLutRequest.target == OperatorLutTarget::sdr);
    PublishPendingTable(device);
    FO4HDR_WARP_CHECK(!g_lutPending && !g_liveSettingsError);
    FO4HDR_WARP_CHECK(g_activeSettings.productionAlgorithm == ProductionToneMapperAlgorithm::agX);
    FO4HDR_WARP_CHECK(g_replacements.configurationKey.mode == 2U && ReplacementSetMatchesConfiguration());
    // The SDR profile keeps its own peak, and the HDR table stays retained.
    FO4HDR_WARP_CHECK(g_activeSettings.displayPeakNits == DefaultSdrSettings().displayPeakNits);
    const auto& retained = RetainedCpuLut(OperatorLutTarget::sdr);
    FO4HDR_WARP_CHECK(retained && retained->data.target == OperatorLutTarget::sdr);
    FO4HDR_WARP_CHECK(RetainedCpuLut(OperatorLutTarget::hdr10).get() == hdrMarker);
}

void CheckProfileSwitchRetiresPendingTable(Device& device)
{
    SdrOperatorFixture fixture(device, ProductionToneMapperAlgorithm::aces2);
    FO4HDR_WARP_CHECK(InitializeOperatorLutWorker());
    FO4HDR_WARP_CHECK(PrepareSdrMode({.requested = true}, device.device.Get()));
    FO4HDR_WARP_CHECK(g_lutPending);
    // The pending SDR table belongs to the profile being left.
    SetSdrModeActive(false);
    FO4HDR_WARP_CHECK(!g_lutPending && !g_sdrModeActive.load());
}

// The Vanilla curve leaves the last SDR table retained; returning to its
// operator publishes that table at once instead of rebuilding it.
void CheckRetainedTableAfterNativeCurve(Device& device)
{
    SdrOperatorFixture fixture(device, ProductionToneMapperAlgorithm::aces2);
    SdrOperatorFixture::RetainSdrTable();
    FO4HDR_WARP_CHECK(BuildSdrReplacementShaders(device.device.Get()));
    const auto* retained = RetainedCpuLut(OperatorLutTarget::sdr).get();
    const auto operatorDraft = g_activeSettings;
    auto nativeDraft = operatorDraft;
    nativeDraft.productionAlgorithm = ProductionToneMapperAlgorithm::native;
    fixture.CommitSdrDraft(nativeDraft);
    FO4HDR_WARP_CHECK(g_replacements.configurationKey.mode == 0U && !g_replacements.operatorLutSrv);
    fixture.CommitSdrDraft(operatorDraft);
    FO4HDR_WARP_CHECK(!g_lutPending && !g_liveSettingsError);
    FO4HDR_WARP_CHECK(g_replacements.configurationKey.mode == 1U && ReplacementSetMatchesConfiguration());
    FO4HDR_WARP_CHECK(RetainedCpuLut(OperatorLutTarget::sdr).get() == retained);
}

// A page Revert can leave sigmoid for a retained table and restore sigmoid's Look in one
// commit. The table draws at once, and the renderer then holds the whole draft, which
// autosave waits for.
void CheckRevertLeavingSigmoid(Device& device)
{
    SdrOperatorFixture fixture(device, ProductionToneMapperAlgorithm::aces2);
    SdrOperatorFixture::RetainSdrTable();
    FO4HDR_WARP_CHECK(BuildSdrReplacementShaders(device.device.Get()));
    const auto reverted = g_activeSettings;
    auto edited = reverted;
    edited.productionAlgorithm = ProductionToneMapperAlgorithm::sigmoid;
    edited.toneMapperParameters.sigmoidLook = SigmoidLook::reinhard;
    fixture.CommitSdrDraft(edited);
    FO4HDR_WARP_CHECK(g_replacements.configurationKey.mode == 6U);
    fixture.CommitSdrDraft(reverted);
    FO4HDR_WARP_CHECK(g_replacements.configurationKey.mode == 1U && ReplacementSetMatchesConfiguration());
    FO4HDR_WARP_CHECK(!SettingsCommitRequested() && SettingsHoldDraft(g_activeSettings, reverted));
    // Only the Present thread can report that hold to the menu.
    const auto menu = PresentationSettingsMenuRenderer();
    FO4HDR_WARP_CHECK(menu.draftApplied(reverted));
    g_observedPresentThread.store(GetCurrentThreadId() + 1U, std::memory_order_release);
    FO4HDR_WARP_CHECK(!menu.draftApplied(reverted));
}

// flim (mode 7) and GT7 (mode 3) run per pixel: committed from a table operator, they publish
// at once and leave no table pending. Modes 1, 2, 4 and 5 still read their tables.
void CheckPerPixelOperatorsQueueNoTable(Device& device)
{
    for (const auto [algorithm, mode] : {std::pair{ProductionToneMapperAlgorithm::flim, 7U},
             std::pair{ProductionToneMapperAlgorithm::gt7, 3U}})
    {
        SdrOperatorFixture fixture(device, ProductionToneMapperAlgorithm::aces2);
        SdrOperatorFixture::RetainSdrTable();
        FO4HDR_WARP_CHECK(BuildSdrReplacementShaders(device.device.Get()));
        auto edited = g_activeSettings;
        edited.productionAlgorithm = algorithm;
        fixture.CommitSdrDraft(edited);
        FO4HDR_WARP_CHECK(g_replacements.configurationKey.mode == mode && !g_lutPending);
        FO4HDR_WARP_CHECK(!RequiresOperatorLut(mode));
    }
    for (const auto mode : {1U, 2U, 4U, 5U}) FO4HDR_WARP_CHECK(RequiresOperatorLut(mode));
}

// A table that publishes while a slider is still dragged leaves the dragged value
// uncommitted: the table's operator keeps its committed settings, and no commit follows.
void CheckTablePublishedDuringDrag(Device& device)
{
    SdrOperatorFixture fixture(device, ProductionToneMapperAlgorithm::sigmoid);
    FO4HDR_WARP_CHECK(InitializeOperatorLutWorker());
    FO4HDR_WARP_CHECK(BuildSdrReplacementShaders(device.device.Get()));
    auto committed = g_activeSettings;
    committed.productionAlgorithm = ProductionToneMapperAlgorithm::aces2;
    fixture.CommitSdrDraft(committed);
    FO4HDR_WARP_CHECK(g_lutPending && g_replacements.configurationKey.mode == 6U);
    auto dragged = committed;
    dragged.toneMapperParameters.acesShadowLift = kMaximumAcesShadowLift;
    SdrOperatorFixture::EditSdrDraft(dragged);
    PublishPendingTable(device);
    FO4HDR_WARP_CHECK(!g_lutPending && g_replacements.configurationKey.mode == 1U);
    FO4HDR_WARP_CHECK(!SettingsCommitRequested() && SettingsHoldDraft(g_activeSettings, committed));
}

// A retained table that fails to upload keeps SDR mode on the Vanilla curve
// until the rebuilt table publishes.
void CheckFailedTableUpload(Device& device)
{
    SdrOperatorFixture fixture(device, ProductionToneMapperAlgorithm::agX);
    FO4HDR_WARP_CHECK(InitializeOperatorLutWorker());
    SdrOperatorFixture::RetainSdrTable();
    {
        const FailingDeviceCreation failure(device.device.Get(), kDeviceCreateTexture3D,
            reinterpret_cast<void*>(&FailTexture3D));
        FO4HDR_WARP_CHECK(PrepareSdrMode({.requested = true}, device.device.Get()));
    }
    FO4HDR_WARP_CHECK(g_sdrModeActive.load() && g_replacements.configurationKey.mode == 0U);
    FO4HDR_WARP_CHECK(g_activeSettings.productionAlgorithm == ProductionToneMapperAlgorithm::native);
    FO4HDR_WARP_CHECK(g_lutPending && g_pendingLutRequest.target == OperatorLutTarget::sdr);
    PublishPendingTable(device);
    FO4HDR_WARP_CHECK(!g_lutPending && !g_liveSettingsError);
    FO4HDR_WARP_CHECK(g_activeSettings.productionAlgorithm == ProductionToneMapperAlgorithm::agX);
    FO4HDR_WARP_CHECK(g_replacements.configurationKey.mode == 2U && ReplacementSetMatchesConfiguration());
}

// Failed SDR replacements keep the mode for the settings menu, without
// substitution. The redirect after a rejected HDR attempt shares this path.
void CheckFailedSdrShaderBuild(Device& device)
{
    SdrOperatorFixture fixture(device, ProductionToneMapperAlgorithm::native);
    {
        const FailingDeviceCreation failure(device.device.Get(), kDeviceCreatePixelShader,
            reinterpret_cast<void*>(&FailPixelShader));
        FO4HDR_WARP_CHECK(PrepareSdrMode({.requested = true, .hdrPathRequested = true},
            device.device.Get()));
    }
    FO4HDR_WARP_CHECK(g_sdrModeActive.load() && g_replacements.sdrSubstitutionDisabled);
    FO4HDR_WARP_CHECK(g_evidence.sdrModeReason.load() ==
        static_cast<std::uint8_t>(SdrModeReason::hdrCandidateRejected));
    ResetReplacementShaders();
}

// ENB applies its effects only when it receives the game's own shaders, so SDR
// mode keeps them bound under ENB even with an operator selected.
void CheckEnbKeepsGameShaders(Device& device)
{
    SdrOperatorFixture fixture(device, ProductionToneMapperAlgorithm::aces2);
    SdrOperatorFixture::RetainSdrTable();
    // ENB first, so the last preparation leaves substitution on for later checks.
    for (const bool enb : {true, false})
    {
        FO4HDR_WARP_CHECK(PrepareSdrMode({.requested = true, .enbDetected = enb},
            device.device.Get()));
        auto* game = fixture.hudShader.Get();
        FO4HDR_WARP_CHECK(fixture.Bind(RenoDxShaderPass::toneMapA) ==
            (enb ? game : g_replacements.toneMapASdr.Get()));
        FO4HDR_WARP_CHECK(fixture.Bind(RenoDxShaderPass::lut) ==
            (enb ? game : g_replacements.lutSdr.Get()));
    }
}

// While a host shows HDR, in either format, SDR mode leaves the tone map and LUT
// to the host, and substitutes again once it shows SDR.
void CheckHostHdrKeepsGameShaders(Device& device)
{
    SdrOperatorFixture fixture(device, ProductionToneMapperAlgorithm::aces2);
    SdrOperatorFixture::RetainSdrTable();
    FO4HDR_WARP_CHECK(PrepareSdrMode({.requested = true}, device.device.Get()));
    auto* game = fixture.hudShader.Get();
    // SDR last, so later checks find substitution on.
    for (const auto output : {HostOutput::hdr, HostOutput::hdrUnknownFormat, HostOutput::sdr})
    {
        g_hostedState.output.store(output, std::memory_order_release);
        const bool yields = output != HostOutput::sdr;
        FO4HDR_WARP_CHECK(fixture.Bind(RenoDxShaderPass::toneMapA) ==
            (yields ? game : g_replacements.toneMapASdr.Get()));
        FO4HDR_WARP_CHECK(fixture.Bind(RenoDxShaderPass::lut) ==
            (yields ? game : g_replacements.lutSdr.Get()));
    }
}

// The answer the state query gives while a test plays the host.
HostHdrOutputState g_hostAnswer{.size = sizeof(HostHdrOutputState)};

bool AnswerAsHost(HostHdrOutputState* state) noexcept
{
    const auto size = state->size;
    *state = g_hostAnswer;
    state->size = size;
    return true;
}

// A hosted session that can follow the host, cleared when the test ends.
struct PlayedHost
{
    explicit PlayedHost(const SdrModeInputs& inputs) noexcept
    {
        g_hostedState.query = &AnswerAsHost;
        g_hostedState.available = true;
        g_hostedState.inputs = inputs;
    }
    ~PlayedHost()
    {
        ClearLatchedModes();
        g_hostedState.inputs = {};
        g_liveSettingsThreadCompatible.store(true, std::memory_order_release);
        g_observedQualifiedDrawThread.store(0, std::memory_order_release);
        ResetReplacementShaders();
        // Drops the HDR table build a deferred operator queued.
        InitializeLiveSettings(PluginConfiguration{});
    }
    PlayedHost(const PlayedHost&) = delete;
    PlayedHost& operator=(const PlayedHost&) = delete;

    // The end of a Present while the host shows HDR or SDR.
    static void Show(Device& device, bool hdr)
    {
        g_hostAnswer.hdrActive = hdr ? 1U : 0U;
        g_hostAnswer.paperWhiteNits = 203.0F;
        RefreshHostedState(device.context.Get());
    }
};

// SDR mode facing a host that reports HDR holds, and the host's own shaders draw, when
// the frame drew off the Present thread and when the last qualified draw ran on another
// thread.
void CheckHostedSwitchHolds(Device& device, SdrOperatorFixture& fixture)
{
    auto* game = fixture.hudShader.Get();
    const auto holds = [&] {
        PlayedHost::Show(device, true);
        return !g_hostedHdrActive.load() && fixture.Bind(RenoDxShaderPass::toneMapA) == game;
    };
    g_liveSettingsThreadCompatible.store(false, std::memory_order_release);
    FO4HDR_WARP_CHECK(holds());
    g_liveSettingsThreadCompatible.store(true, std::memory_order_release);
    g_observedQualifiedDrawThread.store(
        g_observedPresentThread.load() + 1U, std::memory_order_release);
    FO4HDR_WARP_CHECK(holds());
    g_observedQualifiedDrawThread.store(0, std::memory_order_release);
}

// Whether the limited copy of a composite with fog draws a full-screen triangle in its place.
[[nodiscard]] bool DrawsLimitedFog(SdrOperatorFixture& fixture)
{
    ResetShaderRegistry();
    auto* const composite = fixture.hudShader.Get();
    auto* const copy = g_presentation.presentShader.Get();
    KeepFogLimitedCopy(composite, copy);
    struct Probe
    {
        ID3D11DeviceContext* context{};
        ComPtr<ID3D11PixelShader> drawn;
    } probe{fixture.device.context.Get()};
    probe.context->PSSetShader(composite, nullptr, 0);
    ExecuteObservedDraw(*fixture.record, probe.context, {[](void* value) {
        auto& seen = *static_cast<Probe*>(value);
        seen.context->PSGetShader(&seen.drawn, nullptr, nullptr);
    }, &probe, true});
    KeepFogLimitedCopy(composite, nullptr);
    FO4HDR_WARP_CHECK(probe.drawn.Get() == copy || probe.drawn.Get() == composite);
    return probe.drawn.Get() == copy;
}

// Whether the game's character light reads another light level than its own while it draws.
[[nodiscard]] bool FadesCharacterLight(SdrOperatorFixture& fixture)
{
    constexpr float kDark{0.0025F};
    const D3D11_SUBRESOURCE_DATA texel{&kDark, sizeof(kDark), 0};
    const auto level = CreateSizedTexture(
        *fixture.device.device.Get(), {1, 1, DXGI_FORMAT_R32_FLOAT, D3D11_BIND_SHADER_RESOURCE, &texel});
    g_activeSettings.lighting.characterLightFades = true;
    CommitCharacterLightLevelAtEndPresent(fixture.device.device.Get(), g_activeSettings);
    struct Probe
    {
        ID3D11DeviceContext* context{};
        ComPtr<ID3D11ShaderResourceView> read;
    } probe{fixture.device.context.Get()};
    probe.context->PSSetShaderResources(8, 1, level.srv.GetAddressOf());
    ExecuteObservedDraw(*fixture.record, probe.context, {[](void* value) {
        auto& seen = *static_cast<Probe*>(value);
        seen.context->PSGetShaderResources(8, 1, &seen.read);
    }, &probe, false, true});
    g_activeSettings.lighting.characterLightFades = false;
    ResetCharacterLightLevel();
    return probe.read != level.srv;
}

// Composites with fog draw their limited copies, the character light can fade, and the averages of the game's
// blurs wait for the frame's tone map.
void CheckHostedScene(SdrOperatorFixture& fixture)
{
    FO4HDR_WARP_CHECK(DrawsLimitedFog(fixture));
    FO4HDR_WARP_CHECK(FadesCharacterLight(fixture));
    g_heartbeat.BeginFrame(g_evidence.resourceGeneration.load(), g_frame);
    using enum RenoDxShaderPass;
    constexpr std::array kAverages{sceneDownsample, sceneBlur3, sceneBlur5, sceneBlur7, sceneBlur9, sceneBlur11,
        sceneBlur13, sceneBlur15};
    const auto bound = [&] {
        std::set<ID3D11PixelShader*> programs;
        for (const auto pass : kAverages) programs.insert(fixture.Bind(pass));
        return programs;
    };
    auto* const game = fixture.hudShader.Get();
    FO4HDR_WARP_CHECK(bound() == std::set{game});
    g_heartbeat.Observe(toneMapA);
    const auto replacements = bound();
    FO4HDR_WARP_CHECK(replacements.size() == kAverages.size() && !replacements.contains(game));
}

// A hosted frame draws the bright pass and the distance blur itself only while their settings are used.
void CheckHostedEffects(SdrOperatorFixture& fixture)
{
    auto* game = fixture.hudShader.Get();
    FO4HDR_WARP_CHECK(fixture.Bind(RenoDxShaderPass::bloomBright) == game);
    FO4HDR_WARP_CHECK(fixture.Bind(RenoDxShaderPass::gameDof) == game);
    for (const auto setting : {&HdrSettings::softGlowPercent, &HdrSettings::bloomThresholdPercent,
             &HdrSettings::bloomSaturationPercent})
    {
        g_activeSettings.*setting = 30.0;
        FO4HDR_WARP_CHECK(fixture.Bind(RenoDxShaderPass::bloomBright) == g_replacements.bloomBright.Get());
        fixture.CheckDitheredSceneDraw(g_replacements.bloomBright.Get());
        g_activeSettings.*setting = HdrSettings{}.*setting;
    }
    g_activeSettings.distanceBlurStrengthPercent = 50.0;
    FO4HDR_WARP_CHECK(fixture.Bind(RenoDxShaderPass::gameDof) == g_replacements.gameDepthOfField.Get());
    g_activeSettings.distanceBlurStrengthPercent = 100.0;
}

// An available session follows the host's HDR setting at the end of Present: hosted
// HDR with the HDR profile while it reports HDR, SDR mode with the SDR profile while it
// reports SDR, and a retained HDR table of another key, or sigmoid without one, until
// the profile's own is built.
void CheckHostedModeFollowsHost(Device& device)
{
    using enum ProductionToneMapperAlgorithm;
    // ACES2 in the HDR profile and AgX in the SDR one tell the profiles apart.
    SdrOperatorFixture fixture(device, agX, aces2);
    // A hosted session prepares the HDR profile's table at startup.
    SetSdrModeActive(false);
    auto& hdrTable = RetainedCpuLut(OperatorLutTarget::hdr10);
    hdrTable = std::make_unique<OperatorLutBuildResult>();
    hdrTable->request = OperatorLutKeyFor(g_activeSettings, OperatorLutTarget::hdr10);
    hdrTable->data = BuildOperatorLut(g_activeSettings.productionAlgorithm,
        g_activeSettings.displayPeakNits, OperatorLutParameters(g_activeSettings));
    SetSdrModeActive(true);
    SdrOperatorFixture::RetainSdrTable();
    const SdrModeInputs inputs{.requested = true, .hostedPresentation = true,
        .hostedHdrRequested = true, .hostAnswered = true};
    FO4HDR_WARP_CHECK(PrepareSdrMode(inputs, device.device.Get()));
    const PlayedHost host(inputs);
    auto* game = fixture.hudShader.Get();
    FO4HDR_WARP_CHECK(HostedHdrFollowable());

    PlayedHost::Show(device, true);
    FO4HDR_WARP_CHECK(g_hostedHdrActive.load() && !g_sdrModeActive.load());
    FO4HDR_WARP_CHECK(g_activeSettings.productionAlgorithm == aces2);
    FO4HDR_WARP_CHECK(fixture.Bind(RenoDxShaderPass::skyDome) == g_replacements.skyDome.Get());
    fixture.CheckDitheredSceneDraw(g_replacements.skyDome.Get());
    CheckHostedEffects(fixture);
    FO4HDR_WARP_CHECK(fixture.Bind(RenoDxShaderPass::toneMapA) == g_replacements.toneMapA.Get());
    CheckHostedScene(fixture);
    PlayedHost::Show(device, false);
    FO4HDR_WARP_CHECK(!g_hostedHdrActive.load() && g_sdrModeActive.load());
    FO4HDR_WARP_CHECK(DrawsLimitedFog(fixture));
    FO4HDR_WARP_CHECK(g_activeSettings.productionAlgorithm == agX);
    FO4HDR_WARP_CHECK(fixture.Bind(RenoDxShaderPass::toneMapA) == g_replacements.toneMapASdr.Get());

    // A retained HDR table for another key, as after an operator change whose build
    // the switch retired, draws until the profile's own table is built.
    const auto stalePeak = hdrTable->data.displayPeakNits + 500.0;
    hdrTable->request.displayPeakNits = stalePeak;
    hdrTable->data = BuildOperatorLut(aces2, stalePeak,
        ActiveToneMapperParameters(aces2, hdrTable->request.toneMapperParameters));
    PlayedHost::Show(device, true);
    FO4HDR_WARP_CHECK(g_hostedHdrActive.load() && !g_replacements.sdrSubstitutionDisabled);
    FO4HDR_WARP_CHECK(g_activeSettings.displayPeakNits == stalePeak);
    FO4HDR_WARP_CHECK(fixture.Bind(RenoDxShaderPass::toneMapA) == g_replacements.toneMapA.Get());
    PlayedHost::Show(device, false);
    // Without a retained HDR table, as after a start on sigmoid, sigmoid draws.
    auto retained = std::move(hdrTable);
    FO4HDR_WARP_CHECK(HostedHdrFollowable());
    PlayedHost::Show(device, true);
    FO4HDR_WARP_CHECK(g_hostedHdrActive.load() && g_activeSettings.productionAlgorithm == sigmoid);
    FO4HDR_WARP_CHECK(fixture.Bind(RenoDxShaderPass::toneMapA) == g_replacements.toneMapA.Get());
    PlayedHost::Show(device, false);
    hdrTable = std::move(retained);
    CheckHostedSwitchHolds(device, fixture);

    // With SdrEnabled=0 the host's SDR leaves neither mode substituting.
    g_hostedState.inputs.requested = false;
    PlayedHost::Show(device, true);
    PlayedHost::Show(device, false);
    FO4HDR_WARP_CHECK(!g_hostedHdrActive.load() && !g_sdrModeActive.load());
    FO4HDR_WARP_CHECK(fixture.Bind(RenoDxShaderPass::toneMapA) == game);
    g_hostedState.inputs.requested = true;

    // A build that fails during a switch disables substitution, and the failed
    // generation then keeps its mode.
    {
        const FailingDeviceCreation failure(device.device.Get(), kDeviceCreatePixelShader,
            reinterpret_cast<void*>(&FailPixelShader));
        PlayedHost::Show(device, true);
    }
    FO4HDR_WARP_CHECK(g_hostedHdrActive.load() && g_replacements.sdrSubstitutionDisabled);
    FO4HDR_WARP_CHECK(!HostedHdrFollowable());
    PlayedHost::Show(device, false);
    FO4HDR_WARP_CHECK(g_hostedHdrActive.load() && !g_sdrModeActive.load());
    FO4HDR_WARP_CHECK(fixture.Bind(RenoDxShaderPass::toneMapA) == game);
}

// The renderer fills Gamut Expansion's lane for production HDR alone, not for SDR or hosted HDR.
void CheckGamutExpansionLane(Device& device)
{
    const SdrOperatorFixture fixture(device, ProductionToneMapperAlgorithm::agX);
    const auto lane = [] {
        auto settings = g_activeSettings;
        settings.colorProcessing.gamutExpansionPercent = 40.0;
        OperatorConstants constants{};
        FO4HDR_WARP_CHECK(BuildOperatorSettings(settings, constants));
        return constants.gamutExpansion;
    };
    FO4HDR_WARP_CHECK(lane() == 0.0F);
    SetSdrModeActive(false);
    FO4HDR_WARP_CHECK(lane() == 0.4F);
    g_hostedHdrActive.store(true, std::memory_order_release);
    FO4HDR_WARP_CHECK(lane() == 0.0F);
    g_hostedHdrActive.store(false, std::memory_order_release);
}

// The menu says why the character light's settings do nothing, once one of them is used: the game layer has not
// found the light, or the console has switched it off.
void CheckCharacterLightNote()
{
    const auto note = [](const LightingSettings& used) {
        g_activeSettings.lighting = used;
        return CharacterLightStatus().text;
    };
    for (const LightingSettings& used : {LightingSettings{.rimLightPercent = 50.0},
             LightingSettings{.fillLightPercent = 50.0}, LightingSettings{.characterLightFades = true}})
    {
        SetCharacterLightState(CharacterLightState::drawn);
        FO4HDR_WARP_CHECK(note(used) == nullptr);
        SetCharacterLightState(CharacterLightState::switchedOff);
        FO4HDR_WARP_CHECK(note(used) == kCharacterLightOffStatus.text && note({}) == nullptr);
        // The fade needs nothing from the game layer.
        SetCharacterLightState(CharacterLightState::missing);
        FO4HDR_WARP_CHECK(note(used) == (used.characterLightFades ? nullptr : kCharacterLightMissingStatus.text));
        FO4HDR_WARP_CHECK(note({}) == nullptr);
    }
}

// The menu says when the game layer has not found what a setting changes, once the setting is used.
void CheckEffectNotes()
{
    FO4HDR_WARP_CHECK(LightEffectsStatus().text == kLightEffectsMissingStatus.text);
    FO4HDR_WARP_CHECK(MistStatus().text == kMistMissingStatus.text);
    FO4HDR_WARP_CHECK(GodRaysStatus().text == kGodRaysMissingStatus.text);
    const auto silent = [] {
        FO4HDR_WARP_CHECK(LightEffectsStatus().text == nullptr);
        FO4HDR_WARP_CHECK(MistStatus().text == nullptr);
        FO4HDR_WARP_CHECK(GodRaysStatus().text == nullptr);
    };
    SetLightEffectsHooked(true);
    SetGodRaysHooked(true);
    silent();
    SetLightEffectsHooked(false);
    SetGodRaysHooked(false);
    const auto used = g_activeSettings;
    g_activeSettings.lighting = {};
    g_activeSettings.fog = {};
    silent();
    g_activeSettings.lighting = {.neonBrightnessPercent = 200.0};
    FO4HDR_WARP_CHECK(LightEffectsStatus().text == kLightEffectsMissingStatus.text);
    SetLightEffectsHooked(true);
    silent();
    SetLightEffectsHooked(false);
    g_activeSettings = used;
}

void CheckSkyNotes()
{
    FO4HDR_WARP_CHECK(SkyStatus().text == kSkyMissingStatus.text);
    FO4HDR_WARP_CHECK(FogStatus().text == kFogMissingStatus.text);
    // Without the sky's hook that message stands for the glow, too.
    FO4HDR_WARP_CHECK(SunGlowStatus().text == nullptr);
    SetSkyHooked(true);
    FO4HDR_WARP_CHECK(SkyStatus().text == nullptr);
    FO4HDR_WARP_CHECK(FogStatus().text == nullptr);
    FO4HDR_WARP_CHECK(SunGlowStatus().text == kSunGlowMissingStatus.text);
    SetSunGlowFound(true);
    FO4HDR_WARP_CHECK(SunGlowStatus().text == nullptr);
    SetSunGlowFound(false);
    const auto used = g_activeSettings;
    g_activeSettings.fog.sunGlowPercent = 100.0;
    FO4HDR_WARP_CHECK(SunGlowStatus().text == nullptr);
    SetSkyHooked(false);
    // Mist and God Rays act elsewhere.
    g_activeSettings.sky = {};
    g_activeSettings.fog = {.mistPercent = 25.0, .godRaysPercent = 150.0};
    FO4HDR_WARP_CHECK(SkyStatus().text == nullptr);
    FO4HDR_WARP_CHECK(FogStatus().text == nullptr);
    g_activeSettings = used;
}

// The menu shows each message in its place: the sky's on its page, and on the fog's its own, the glow's, the mist's and
// the light shafts'.
void CheckNotesInMenu()
{
    const auto shown = [] {
        SettingsMenuView view;
        PresentationSettingsMenuRenderer().refreshView(view);
        return view;
    };
    auto view = shown();
    FO4HDR_WARP_CHECK(view.skyStatus.text == kSkyMissingStatus.text);
    FO4HDR_WARP_CHECK(view.fogStatus[0].text == kFogMissingStatus.text && view.fogStatus[1].text == nullptr);
    FO4HDR_WARP_CHECK(view.fogStatus[2].text == kMistMissingStatus.text);
    FO4HDR_WARP_CHECK(view.fogStatus[3].text == kGodRaysMissingStatus.text);
    SetSkyHooked(true);
    view = shown();
    FO4HDR_WARP_CHECK(view.skyStatus.text == nullptr && view.fogStatus[0].text == nullptr);
    FO4HDR_WARP_CHECK(view.fogStatus[1].text == kSunGlowMissingStatus.text);
    SetSkyHooked(false);
}

// Whether the settings reach the game, all of them together, or its own light, sky and fog stay.
[[nodiscard]] bool GameTakesSettings(Device& device)
{
    g_activeSettings.autoWhiteBalancePercent = 20.0;
    g_activeSettings.lighting = {.lightEffectsPercent = 250.0, .neonSurfaceLightPercent = 40.0, .rimLightPercent = 50.0,
        .fillLightPercent = 75.0};
    CommitCharacterLightLevelAtEndPresent(device.device.Get(), g_activeSettings);
    g_activeSettings.sky = {.brightnessEv = 1.0};
    g_activeSettings.fog = {.fogPercent = 50.0, .sunGlowPercent = 200.0, .mistPercent = 25.0, .godRaysPercent = 150.0};
    PublishGameLightGains(g_activeSettings);
    PublishSkyChanges(g_activeSettings);
    const auto [effects, rim, fill, mist, godRays, behindMenus, neonTubes, neonPlaces] = ReadGameLightGains();
    const std::array gains{effects, rim, fill, mist, godRays};
    const bool own = gains == std::array{1.0F, 1.0F, 0.0F, 1.0F, 1.0F};
    FO4HDR_WARP_CHECK(own || (gains == std::array{2.5F, 0.5F, 0.75F, 0.25F, 1.5F}));
    FO4HDR_WARP_CHECK(behindMenus == !own && neonPlaces == !own && !neonTubes);
    FO4HDR_WARP_CHECK(
        ReadSkyChanges() == (own ? SkyChanges{} : DeriveSkyChanges(g_activeSettings.sky, g_activeSettings.fog)));
    return !own;
}

// Each setting that reads the scene's surfaces has the game draw it behind every menu, unlike the page's others.
void CheckSceneBehindMenus()
{
    const auto drawn = [](double autoWhiteBalance, const LightingSettings& lighting) {
        HdrSettings settings;
        settings.autoWhiteBalancePercent = autoWhiteBalance;
        settings.lighting = lighting;
        PublishGameLightGains(settings);
        return ReadGameLightGains().behindMenus;
    };
    FO4HDR_WARP_CHECK(!drawn(0.0, {}));
    FO4HDR_WARP_CHECK(drawn(20.0, {}));
    FO4HDR_WARP_CHECK(drawn(0.0, {.lampBrightnessPercent = 200.0}));
    FO4HDR_WARP_CHECK(drawn(0.0, {.lightContrastPercent = -25.0}));
    FO4HDR_WARP_CHECK(drawn(0.0, {.highlightStrengthPercent = 50.0}));
    FO4HDR_WARP_CHECK(drawn(0.0, {.neonSurfaceLightPercent = 50.0}));
    // The game's own picture may have the light of neon in it, but only as strong as it was then, also once it is off.
    g_keptNeonLightPercent = 50.0;
    FO4HDR_WARP_CHECK(!drawn(0.0, {.neonSurfaceLightPercent = 50.0}));
    FO4HDR_WARP_CHECK(drawn(0.0, {.neonSurfaceLightPercent = 60.0}));
    FO4HDR_WARP_CHECK(drawn(0.0, {}));
    FO4HDR_WARP_CHECK(drawn(0.0, {.lampBrightnessPercent = 200.0, .neonSurfaceLightPercent = 50.0}));
    g_keptNeonLightPercent = 0.0;
    FO4HDR_WARP_CHECK(!drawn(0.0, {.lightEffectsPercent = 250.0, .neonRoundnessPercent = 100.0,
        .rimLightPercent = 50.0, .fillLightPercent = 75.0, .characterLightFades = true}));
}

// The game draws its own light, sky and fog with the active profile's settings only while FO4Isotope draws the picture.
void CheckGameLightGains(Device& device)
{
    const SdrOperatorFixture fixture(device, ProductionToneMapperAlgorithm::native);
    FO4HDR_WARP_CHECK(!GameTakesSettings(device));
    FO4HDR_WARP_CHECK(BuildSdrReplacementShaders(device.device.Get()));
    FO4HDR_WARP_CHECK(GameTakesSettings(device));
    DisableSdrSubstitution();
    FO4HDR_WARP_CHECK(!GameTakesSettings(device));
    SetSdrModeActive(false);
    // HDR without its resources, as after a failed attempt.
    FO4HDR_WARP_CHECK(!GameTakesSettings(device));
    PrepareObservedProductionBindings(device);
    g_presentation.colorDomainGeneration = g_evidence.resourceGeneration.load();
    FO4HDR_WARP_CHECK(GameTakesSettings(device));
    CheckSceneBehindMenus();
    g_gameplayReadyApplied = false;
    FO4HDR_WARP_CHECK(!GameTakesSettings(device));
    g_gameplayReadyApplied = true;
    g_hostedHdrActive = true;
    FO4HDR_WARP_CHECK(!GameTakesSettings(device));
    g_hostedHdrActive = false;

    CheckEffectNotes();
    CheckCharacterLightNote();
    CheckSkyNotes();
    CheckNotesInMenu();
    g_activeSettings.autoWhiteBalancePercent = 0.0;
    g_activeSettings.lighting = {};
    g_activeSettings.sky = {};
    g_activeSettings.fog = {};
    ResetCharacterLightLevel();
    PublishGameLightGains(g_activeSettings);
    PublishSkyChanges(g_activeSettings);
}

// ID3D11DeviceContext declaration order.
constexpr std::size_t kContextPsGetShader{74};
constexpr std::size_t kContextVsGetShader{76};
constexpr std::size_t kContextGsGetShader{82};
constexpr std::size_t kContextHsGetShader{98};
constexpr std::size_t kContextDsGetShader{102};
constexpr std::size_t kContextCsGetShader{107};

// Counts releases of a pointer the context never handed out.
struct ForeignClassInstance : ID3D11ClassInstance
{
    ULONG releases{};

    HRESULT STDMETHODCALLTYPE QueryInterface(REFIID, void** object) override
    {
        *object = nullptr;
        return E_NOINTERFACE;
    }
    ULONG STDMETHODCALLTYPE AddRef() override { return 1; }
    ULONG STDMETHODCALLTYPE Release() override { return ++releases; }
    void STDMETHODCALLTYPE GetDevice(ID3D11Device** device) override { *device = nullptr; }
    HRESULT STDMETHODCALLTYPE GetPrivateData(REFGUID, UINT*, void*) override { return E_NOTIMPL; }
    HRESULT STDMETHODCALLTYPE SetPrivateData(REFGUID, UINT, const void*) override
    {
        return E_NOTIMPL;
    }
    HRESULT STDMETHODCALLTYPE SetPrivateDataInterface(REFGUID, const IUnknown*) override
    {
        return E_NOTIMPL;
    }
    void STDMETHODCALLTYPE GetClassLinkage(ID3D11ClassLinkage** linkage) override
    {
        *linkage = nullptr;
    }
    void STDMETHODCALLTYPE GetDesc(D3D11_CLASS_INSTANCE_DESC* description) override
    {
        *description = {};
    }
    void STDMETHODCALLTYPE GetInstanceName(LPSTR, SIZE_T* length) override { *length = 0; }
    void STDMETHODCALLTYPE GetTypeName(LPSTR, SIZE_T* length) override { *length = 0; }
};

ForeignClassInstance g_foreignInstance;
void* const* g_overrunNext{};

// Like ENB's context, writes an unowned pointer after the instances it returns.
template <class Shader, std::size_t Slot>
void STDMETHODCALLTYPE OverrunGetShader(ID3D11DeviceContext* context, Shader** shader,
    ID3D11ClassInstance** instances, UINT* count) noexcept
{
    using Getter = void(STDMETHODCALLTYPE*)(ID3D11DeviceContext*, Shader**,
        ID3D11ClassInstance**, UINT*);
    const auto capacity = (instances && count) ? *count : 0U;
    reinterpret_cast<Getter>(g_overrunNext[Slot])(context, shader, instances, count);
    if (capacity > 0 && *count < capacity) instances[*count] = &g_foreignInstance;
}

// Overruns every stage's shader getter while alive, like FailingDeviceCreation.
class OverrunningShaderGetters
{
public:
    explicit OverrunningShaderGetters(ID3D11DeviceContext* context) noexcept :
        object_(reinterpret_cast<void***>(context)), original_(*object_)
    {
        std::copy_n(original_ - kShadowHeaderSlots, table_.size(), table_.begin());
        g_overrunNext = original_;
        Overrun<ID3D11VertexShader, kContextVsGetShader>();
        Overrun<ID3D11HullShader, kContextHsGetShader>();
        Overrun<ID3D11DomainShader, kContextDsGetShader>();
        Overrun<ID3D11GeometryShader, kContextGsGetShader>();
        Overrun<ID3D11PixelShader, kContextPsGetShader>();
        Overrun<ID3D11ComputeShader, kContextCsGetShader>();
        *object_ = table_.data() + kShadowHeaderSlots;
    }
    ~OverrunningShaderGetters() { *object_ = original_; }
    OverrunningShaderGetters(const OverrunningShaderGetters&) = delete;
    OverrunningShaderGetters& operator=(const OverrunningShaderGetters&) = delete;

private:
    template <class Shader, std::size_t Slot>
    void Overrun() noexcept
    {
        table_[kShadowHeaderSlots + Slot] =
            reinterpret_cast<void*>(&OverrunGetShader<Shader, Slot>);
    }

    void*** object_;
    void** original_;
    std::array<void*, kShadowHeaderSlots + kContextBaseSlots> table_{};
};

// ENB keeps SDR mode, and borrowed context state must release only the class
// instances returned.
void CheckClassInstanceOverrun(Device& device)
{
    auto destination = CreateTexture(*device.device.Get(), DXGI_FORMAT_R8G8B8A8_UNORM,
        D3D11_BIND_RENDER_TARGET);
    g_foreignInstance.releases = 0;
    {
        // Without context1 the borrowed scope stays within the base interface's slots.
        const OverrunningShaderGetters overrun(device.context.Get());
        BorrowedFullscreenState saved(device.context.Get(), nullptr, destination.texture.Get());
        FO4HDR_WARP_CHECK(saved.Ready());
    }
    FO4HDR_WARP_CHECK(g_foreignInstance.releases == 0);
}

}  // namespace

void VerifySdrOperatorPresentation(Device& device)
{
    CheckRetainedOperatorBinding(device);
    CheckDitheredLutStore(device);
    CheckWeatherResponseConstants(device);
    CheckFadedDrawConstants(device);
    CheckDeferredOperator(device);
    CheckProfileSwitchRetiresPendingTable(device);
    CheckRetainedTableAfterNativeCurve(device);
    CheckRevertLeavingSigmoid(device);
    CheckPerPixelOperatorsQueueNoTable(device);
    CheckTablePublishedDuringDrag(device);
    CheckFailedTableUpload(device);
    CheckFailedSdrShaderBuild(device);
    CheckEnbKeepsGameShaders(device);
    CheckHostHdrKeepsGameShaders(device);
    CheckHostedModeFollowsHost(device);
    CheckGamutExpansionLane(device);
    CheckGameLightGains(device);
    CheckClassInstanceOverrun(device);
}

}  // namespace fo4hdr::tests::gpu
