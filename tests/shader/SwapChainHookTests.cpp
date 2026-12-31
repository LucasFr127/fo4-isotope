// SPDX-License-Identifier: LicenseRef-FO4Isotope-GPL-3.0-or-later-with-CommonLibF4-Exceptions

#include "ShaderTestSuite.hpp"
#include "hooks/ContextHooks.hpp"
#include "hooks/DeviceHooks.hpp"
#include "hooks/HookRecords.hpp"
#include "hooks/SwapChainHooks.hpp"
#include "HostedPresentation.hpp"
#include "LiveSettings.hpp"
#include "RendererLifetime.hpp"
#include "GraphicsDiagnostics.hpp"
#include "d3d11/PresentationContextFixture.hpp"
#include "resources/PresentationResources.hpp"

#include <algorithm>
#include <array>
#include <string>
#include <string_view>
#include <vector>

namespace fo4hdr::tests::gpu {

struct PresentProbe
{
    IDXGISwapChain* chain{};
    UINT interval{}, flags{}, calls{};
    bool lower{};
};
PresentProbe g_presentProbe;

HRESULT STDMETHODCALLTYPE ProbePresent(IDXGISwapChain* chain, UINT interval, UINT flags)
{
    g_presentProbe = {chain, interval, flags, g_presentProbe.calls + 1, InsideLowerPresent()};
    return DXGI_STATUS_OCCLUDED;
}

void VerifyTestPresent(IDXGISwapChain* chain, SwapChainRecord& record)
{
    const auto next = record.nextPresent;
    const auto frame = g_frame;
    const auto count = g_evidence.presentCount.load();
    record.nextPresent = &ProbePresent;
    g_presentProbe = {};
    constexpr auto flags = DXGI_PRESENT_TEST | DXGI_PRESENT_DO_NOT_WAIT;
    const auto result = HookPresent(chain, 3, flags);
    record.nextPresent = next;
    FO4HDR_WARP_CHECK(result == DXGI_STATUS_OCCLUDED);
    FO4HDR_WARP_CHECK(g_presentProbe.chain == chain && g_presentProbe.calls == 1);
    FO4HDR_WARP_CHECK(g_presentProbe.lower && !InsideLowerPresent());
    FO4HDR_WARP_CHECK(g_presentProbe.interval == 3 && g_presentProbe.flags == flags);
    FO4HDR_WARP_CHECK(g_frame == frame && g_evidence.presentCount.load() == count);
}

// A retired record still forwards: through its shadow's original table while
// the object carries that shadow, then through the object's restored table.
void VerifyUnrecordedPresent(IDXGISwapChain* chain, SwapChainRecord& record)
{
    auto** object = reinterpret_cast<void***>(chain);
    auto** native = *object;
    std::array<void*, kSwapChainBaseSlots> original{};
    original[kSwapChainPresent] = reinterpret_cast<void*>(&ProbePresent);
    std::copy(native, native + kSwapChainBaseSlots, record.shadow.begin());
    record.shadow[kSwapChainPresent] = reinterpret_cast<void*>(&HookPresent);
    record.originalVtable = original.data();
    const auto generation = record.identity.Generation();
    FO4HDR_WARP_CHECK(record.identity.Retire(chain, generation));
    g_presentProbe = {};
    *object = record.shadow.data();
    const auto shadowed = HookPresent(chain, 2, DXGI_PRESENT_TEST);
    *object = native;
    const auto restored = HookPresent(chain, 2, DXGI_PRESENT_TEST);
    record.originalVtable = nullptr;
    record.shadow = {};
    FO4HDR_WARP_CHECK(record.identity.Publish(chain, generation));
    FO4HDR_WARP_CHECK(shadowed == DXGI_STATUS_OCCLUDED && g_presentProbe.calls == 1);
    FO4HDR_WARP_CHECK(g_presentProbe.chain == chain && g_presentProbe.interval == 2);
    FO4HDR_WARP_CHECK(SUCCEEDED(restored) && g_presentProbe.calls == 1);
    // The resolver never forwards a call back into the hook it serves.
    const auto self = HookAt(kSwapChainPresent, native[kSwapChainPresent]);
    FO4HDR_WARP_CHECK(ResolveUnrecordedNext(chain, self) == nullptr);
}

struct PresentationResizeHookScope
{
    IDXGISwapChain* chain;
    SwapChainRecord& record{g_swapChains.front()};
    PluginConfiguration configuration{g_configuration};
    HdrRendererLifecycle lifecycle{g_lifecycle};
    bool referenceHealthy{g_referenceHealthy.load()};

    explicit PresentationResizeHookScope(IDXGISwapChain* swapChain) : chain(swapChain)
    {
        FO4HDR_WARP_CHECK(record.identity.Publish(chain, 1));
        auto** vtable = *reinterpret_cast<void***>(chain);
        record.nextResizeBuffers = reinterpret_cast<ResizeBuffers>(vtable[kSwapChainResizeBuffers]);
        record.ownsRendererClaim = true;
        record.developerHdrDescriptor = true;
        g_configuration.enabled = true;
        g_configuration.productionRequested = true;
        FO4HDR_WARP_CHECK(g_lifecycle.BindDeviceAndSwapChain());
    }

    ~PresentationResizeHookScope()
    {
        ResetResources();
        (void)record.identity.Retire(chain, 1);
        record.nextResizeBuffers = nullptr;
        record.ownsRendererClaim = false;
        record.developerHdrDescriptor = false;
        g_configuration = configuration;
        g_lifecycle = lifecycle;
        g_referenceHealthy = referenceHealthy;
    }
};

void VerifyLoadedModules(Device& device)
{
    FO4HDR_WARP_CHECK(FindLoadedModuleExport("GetProcAddress") != nullptr);
    FO4HDR_WARP_CHECK(FindLoadedModuleExport("FO4IsotopeNoSuchExport") == nullptr);
    FO4HDR_WARP_CHECK(FindLoadedModuleExport(nullptr) == nullptr);
    // The suite's HDR coverage depends on running without the ENB SDK export.
    FO4HDR_WARP_CHECK(FindLoadedModuleExport("ENBGetSDKVersion") == nullptr);
    ComPtr<IDXGIDevice> dxgiDevice;
    ComPtr<IDXGIAdapter> adapter;
    CheckHresult(device.device.As(&dxgiDevice), "Query the DXGI device");
    CheckHresult(dxgiDevice->GetAdapter(&adapter), "Read the adapter");
    FO4HDR_WARP_CHECK(ModuleCreatesSwapChains(L"dxgi.dll", adapter.Get()));
    FO4HDR_WARP_CHECK(!ModuleCreatesSwapChains(L"d3d11.dll", adapter.Get()));
    FO4HDR_WARP_CHECK(!ModuleCreatesSwapChains(L"Upscaling.dll", adapter.Get()));
    FO4HDR_WARP_CHECK(!ModuleCreatesSwapChains(L"dxgi.dll", nullptr));
}

// Another mod's work in a state of its own neither sees the game's bindings nor changes them, and the record follows.
// Upscaling Custom puts the scene behind the interface that way, while the interface's image is the game's target.
void VerifyContextStateSwap(Device& device)
{
    PresentationContextFixture fixture(device);
    g_configuration.productionRequested = false;
    fixture.InstallHooks();
    auto* context = device.context.Get();
    const auto image = CreateTexture(*device.device.Get(), DXGI_FORMAT_R8G8B8A8_UNORM,
        D3D11_BIND_RENDER_TARGET | D3D11_BIND_SHADER_RESOURCE | D3D11_BIND_UNORDERED_ACCESS);
    const auto theirs = CreateTexture(*device.device.Get(), DXGI_FORMAT_R8G8B8A8_UNORM, D3D11_BIND_RENDER_TARGET);
    const auto& observed = *fixture.record;
    const auto target = [context] {
        ComPtr<ID3D11RenderTargetView> bound;
        context->OMGetRenderTargets(1, &bound, nullptr);
        return bound;
    };
    const auto output = [context] {
        ComPtr<ID3D11UnorderedAccessView> bound;
        context->CSGetUnorderedAccessViews(0, 1, &bound);
        return bound;
    };
    ComPtr<ID3D11Device1> device1;
    ComPtr<ID3D11DeviceContext1> context1;
    CheckHresult(device.device.As(&device1), "Query the D3D11.1 device");
    CheckHresult(device.context.As(&context1), "Query the D3D11.1 context");
    ComPtr<ID3DDeviceContextState> own;
    const auto level = device.device->GetFeatureLevel();
    CheckHresult(device1->CreateDeviceContextState(0, &level, 1, D3D11_SDK_VERSION, __uuidof(ID3D11Device), nullptr,
        &own), "Create another mod's state");
    context->OMSetRenderTargets(1, image.rtv.GetAddressOf(), nullptr);
    // Their target of the last time comes back with their state, and they need not ask which state they leave.
    const auto visit = [&](ID3D11RenderTargetView* last, ID3DDeviceContextState** left) {
        ComPtr<ID3DDeviceContextState> game;
        context1->SwapDeviceContextState(own.Get(), &game);
        FO4HDR_WARP_CHECK(game != nullptr);
        FO4HDR_WARP_CHECK(target().Get() == last);
        FO4HDR_WARP_CHECK(observed.currentPrimaryRtv == nullptr);
        context->OMSetRenderTargets(1, theirs.rtv.GetAddressOf(), nullptr);
        context->CSSetUnorderedAccessViews(0, 1, image.uav.GetAddressOf(), nullptr);
        FO4HDR_WARP_CHECK(output() == image.uav);
        FO4HDR_WARP_CHECK(observed.currentPrimaryRtv == theirs.rtv.Get());
        context1->SwapDeviceContextState(game.Get(), left);
        FO4HDR_WARP_CHECK(target() == image.rtv);
        FO4HDR_WARP_CHECK(output() == nullptr);
        FO4HDR_WARP_CHECK(observed.currentPrimaryRtv == image.rtv.Get());
        FO4HDR_WARP_CHECK(observed.gameState == nullptr);
    };
    visit(nullptr, nullptr);
    ComPtr<ID3DDeviceContextState> left;
    visit(theirs.rtv.Get(), left.GetAddressOf());
    FO4HDR_WARP_CHECK(left == own);
}

// An HDR add-on below the hook may answer the R10 request with an FP16 chain;
// classification names it before any display or color-space check runs.
void VerifyHdrCandidateRejection(Device& device)
{
    PresentationWindow window;
    auto upgraded = CreatePresentationChain(device, window.handle, 16, 8);
    CheckHresult(upgraded->ResizeBuffers(0, 0, 0, DXGI_FORMAT_R16G16B16A16_FLOAT, 0),
        "Upgrade the requested R10 chain to FP16");
    FO4HDR_WARP_CHECK(ClassifyCreatedHdrCandidate(upgraded.Get(), device.device.Get()) ==
        HdrCandidateRejection::descriptorChanged);
    FO4HDR_WARP_CHECK(ClassifyCreatedHdrCandidate(nullptr, device.device.Get()) ==
        HdrCandidateRejection::creationFailed);
    FO4HDR_WARP_CHECK(ClassifyCreatedHdrCandidate(upgraded.Get(), nullptr) ==
        HdrCandidateRejection::creationFailed);
    FO4HDR_WARP_CHECK(std::string_view{HdrCandidateRejectionName(
        HdrCandidateRejection::descriptorChanged)} == "descriptor");
}

struct ReportProbe
{
    std::vector<std::string> info, warnings;

    // The one line that starts with this text, or nothing.
    [[nodiscard]] static std::string Line(const std::vector<std::string>& lines, std::string_view start)
    {
        const auto starts = [start](const std::string& line) { return line.starts_with(start); };
        return std::ranges::count_if(lines, starts) == 1 ? *std::ranges::find_if(lines, starts) : std::string{};
    }
};
ReportProbe g_reports;

struct ReportScope
{
    ReportScope()
    {
        g_reports = {};
        SetGraphicsDiagnosticSinks({.info = [](std::string_view line) { g_reports.info.emplace_back(line); },
            .warning = [](std::string_view line) { g_reports.warnings.emplace_back(line); }});
    }
    ~ReportScope() { SetGraphicsDiagnosticSinks({}); }
};

void ThrowReport(std::string_view) { throw std::runtime_error("report failure"); }

// What a report of a wrong picture or a crash needs first is written without waiting for a
// lifecycle event, and never lets a failing log through to the game.
void VerifyOutputReport(Device& device)
{
    PresentationWindow window;
    const SyntheticHdr10Display display(window.handle);
    auto chain = CreatePresentationChain(device, window.handle, 16, 8);
    ContextAtomicRestore<std::uint8_t, 2> candidate{
        std::array{&g_evidence.hdrCandidateRejection, &g_evidence.hdrCandidateDecision}};
    ReportCreatedOutput(S_OK, device.device.Get(), chain.Get());
    const ReportScope scope;
    // Where the attempt at HDR and its retry both fail, each says why, and a later creation starts afresh.
    RecordHdrCandidateRejection(HdrCandidateRejection::creationFailed, DXGI_ERROR_UNSUPPORTED, nullptr);
    ReportCreatedOutput(E_FAIL, nullptr, nullptr);
    ReportLostDevice(nullptr);
    FO4HDR_WARP_CHECK(g_reports.info.empty() && g_reports.warnings.size() == 2);
    FO4HDR_WARP_CHECK(g_reports.warnings.front().starts_with("renderer hdr_active=false "
        "reason=hdr-candidate-rejected stage=creation result=0x887a0004 created_format=0 hint="));
    FO4HDR_WARP_CHECK(g_reports.warnings.back() == "graphics device_created=false result=0x80004005");
    RecordHdrCandidateDecision(HdrCandidateDecision::attempt, {});
    ReportCreatedOutput(S_OK, device.device.Get(), chain.Get());
    FO4HDR_WARP_CHECK(g_reports.info.size() == 2 && g_reports.warnings.size() == 2);
    const auto adapter = ReportProbe::Line(g_reports.info, "graphics adapter=\"");
    FO4HDR_WARP_CHECK(!adapter.starts_with("graphics adapter=\"\"") && adapter.contains("\" driver="));
    FO4HDR_WARP_CHECK(adapter.contains(" feature_level=11.") || adapter.contains(" feature_level=12."));
    const auto output = ReportProbe::Line(g_reports.info, "graphics output=");
    FO4HDR_WARP_CHECK(output.contains(" size=16x8 windowed=true swap_effect=4 "));
    FO4HDR_WARP_CHECK(output.contains(" display_hdr=true ") && !output.contains("reshade"));
    ReportLostDevice(device.device.Get());
    FO4HDR_WARP_CHECK(g_reports.warnings.back() == "graphics device_lost=true reason=0x0");
    SetGraphicsDiagnosticSinks({.info = &ThrowReport, .warning = &ThrowReport});
    ReportCreatedOutput(S_OK, device.device.Get(), chain.Get());
    ReportLostDevice(device.device.Get());
}

// Frame counts alone are no news between two checkpoints; a counter that rises for the first time is.
void VerifyStatusReport()
{
    ContextAtomicRestore<bool, 4> flags{std::array{&g_evidence.initialized,
        &g_evidence.hdrColorSpaceActive, &g_evidence.fullscreen, &g_hostedHdrActive}};
    ContextAtomicRestore<std::uint64_t, 4> counts{std::array{&g_evidence.presentCount,
        &g_evidence.failedPresentCount, &g_evidence.hdrCreationAttemptCount, &g_evidence.hdrCreationFallbackCount}};
    ContextAtomicRestore<std::uint32_t, 3> masks{std::array{
        &g_evidence.failure, &g_evidence.knownShaderMask, &g_evidence.foreignShaderMask}};
    ContextAtomicRestore<std::int32_t, 1> result{std::array{&g_evidence.lastPresentFailure}};
    const ReportScope scope;
    const auto report = [](bool checkpoint) {
        g_reports = {};
        ReportGraphicsLifecycle(checkpoint);
        return ReportProbe::Line(g_reports.info, "renderer ");
    };
    g_evidence.initialized = false;
    FO4HDR_WARP_CHECK(report(true).empty() && g_reports.info.empty() && g_reports.warnings.empty());
    g_evidence.initialized = true;
    g_evidence.presentCount = 0;
    FO4HDR_WARP_CHECK(report(false).empty());
    g_evidence.presentCount = 10;
    g_evidence.failedPresentCount = 0;
    g_evidence.hdrCreationAttemptCount = 1;
    g_evidence.hdrCreationFallbackCount = 0;
    g_evidence.hdrColorSpaceActive = true;
    g_evidence.fullscreen = false;
    g_evidence.failure = static_cast<std::uint32_t>(GraphicsObservationFailure::none);
    g_evidence.knownShaderMask = RenoDxShaderBit(RenoDxShaderPass::lut) | RenoDxShaderBit(RenoDxShaderPass::taa);
    g_evidence.foreignShaderMask = RenoDxShaderBit(RenoDxShaderPass::fxaa);
    const auto first = report(false);
    FO4HDR_WARP_CHECK(first.starts_with("renderer output=hdr10 failure=none presents=10 "));
    FO4HDR_WARP_CHECK(first.contains(" hdr_frames="));
    FO4HDR_WARP_CHECK(first.contains(" qualified_scene_frames=") && !first.contains("failed_presents"));
    FO4HDR_WARP_CHECK(ReportProbe::Line(g_reports.info, "known_shader ") == "known_shader pass=lut,taa");
    FO4HDR_WARP_CHECK(ReportProbe::Line(g_reports.info, "foreign_pass ") == "foreign_pass pass=fxaa");
    g_evidence.presentCount = 20;
    FO4HDR_WARP_CHECK(report(false).empty() && g_reports.info.empty());
    FO4HDR_WARP_CHECK(report(true).contains(" presents=20 "));
    g_evidence.hdrColorSpaceActive = false;
    FO4HDR_WARP_CHECK(report(false).contains(" failure=none hdr_color_space=false "));
    g_evidence.hdrColorSpaceActive = true;
    g_evidence.fullscreen = true;
    FO4HDR_WARP_CHECK(report(false).contains(" failure=none fullscreen=true presents=20 "));
    g_evidence.fullscreen = false;
    // A hosted session never asks for an HDR10 chain, and like one in SDR it does not split its frames.
    g_evidence.hdrCreationAttemptCount = 0;
    g_hostedHdrActive = true;
    const auto hosted = report(false);
    FO4HDR_WARP_CHECK(hosted.starts_with("renderer output=hosted-hdr failure=none presents=20 "));
    FO4HDR_WARP_CHECK(!hosted.contains("hdr_frames"));
    g_hostedHdrActive = false;
    const auto unattempted = report(false);
    FO4HDR_WARP_CHECK(unattempted.contains(" presents=20 "));
    FO4HDR_WARP_CHECK(!unattempted.contains("hdr_frames"));
    g_evidence.hdrCreationAttemptCount = 1;
    g_evidence.failedPresentCount = 2;
    g_evidence.lastPresentFailure = DXGI_ERROR_INVALID_CALL;
    FO4HDR_WARP_CHECK(report(false).contains(" failed_presents=2 present_hr=0x887a0001 presents=20 "));
    g_evidence.failure = static_cast<std::uint32_t>(GraphicsObservationFailure::deviceLost);
    FO4HDR_WARP_CHECK(report(false).empty() && g_reports.warnings.size() == 1);
    FO4HDR_WARP_CHECK(g_reports.warnings.front().starts_with("renderer output=hdr10 failure=device-lost "));
    // Told once, a failure is no longer a warning of its own, also when something else changes.
    FO4HDR_WARP_CHECK(report(true).contains(" failure=device-lost ") && g_reports.warnings.empty());
    g_evidence.failedPresentCount = 3;
    FO4HDR_WARP_CHECK(report(false).contains(" failure=device-lost failed_presents=3 "));
    FO4HDR_WARP_CHECK(g_reports.warnings.empty());
}

void VerifyRendererReports(Device& device)
{
    VerifyOutputReport(device);
    VerifyStatusReport();
}

void VerifyPresentationResize(Device& device)
{
    constexpr UINT width = 37, height = 19;
    PresentationWindow window;
    auto chain = CreatePresentationChain(device, window.handle, width, height);
    CheckHresult(chain->ResizeBuffers(3, width, height, DXGI_FORMAT_UNKNOWN, 0),
        "Create three-buffer resize baseline");
    ComPtr<IDXGISwapChain> base;
    CheckHresult(chain.As(&base), "Get base resize interface");
    PresentationResizeHookScope scope(base.Get());
    VerifyTestPresent(base.Get(), scope.record);
    VerifyUnrecordedPresent(base.Get(), scope.record);
    FO4HDR_WARP_CHECK(g_rendererDevice.activeDevice == nullptr);
    struct ResizeCase { UINT requested, expected; };
    for (const auto test : {ResizeCase{0, 3}, {1, 2}, {2, 2}, {3, 3}, {8, 8}, {0, 8}})
    {
        CheckHresult(HookResizeBuffers(base.Get(), test.requested, width, height,
            DXGI_FORMAT_R8G8B8A8_UNORM, 0), "Resize through production HDR hook");
        DXGI_SWAP_CHAIN_DESC actual{};
        CheckHresult(base->GetDesc(&actual), "Read production resize descriptor");
        FO4HDR_WARP_CHECK(actual.BufferCount == test.expected);
        FO4HDR_WARP_CHECK(actual.BufferDesc.Format == DXGI_FORMAT_R10G10B10A2_UNORM);
        FO4HDR_WARP_CHECK(actual.BufferDesc.Width == width && actual.BufferDesc.Height == height);
        FO4HDR_WARP_CHECK(actual.Flags == 0);
        FO4HDR_WARP_CHECK(!g_referenceHealthy.load());
    }
    auto retained = GetPresentationBuffer(device, *chain.Get());
    ComPtr<ID3D11InfoQueue> diagnostics;
    (void)device.device.As(&diagnostics);
    CheckDebugMessages(device);
    FO4HDR_WARP_CHECK(FAILED(HookResizeBuffers(base.Get(), 0, width, height,
        DXGI_FORMAT_UNKNOWN, 0)));
    if (diagnostics) diagnostics->ClearStoredMessages();
    retained = {};
    CheckHresult(HookResizeBuffers(base.Get(), 0, width, height, DXGI_FORMAT_UNKNOWN, 0),
        "Recover resize after releasing buffer references");
    DXGI_SWAP_CHAIN_DESC recovered{};
    CheckHresult(base->GetDesc(&recovered), "Read recovered resize descriptor");
    FO4HDR_WARP_CHECK(recovered.BufferCount == 8);
    CheckDebugMessages(device);
}

// An SDR or hosted chain keeps the game's format through a resize, and the presentation size,
// which Local Tone Mapping checks its draws against, follows the new buffers; a resize that
// fails publishes no size.
void VerifySdrPresentationResize(Device& device)
{
    constexpr UINT width = 37, height = 19, resizedWidth = 41, resizedHeight = 23;
    PresentationWindow window;
    auto chain = CreatePresentationChain(device, window.handle, width, height);
    ComPtr<IDXGISwapChain> base;
    CheckHresult(chain.As(&base), "Get base SDR resize interface");
    PresentationResizeHookScope scope(base.Get());
    scope.record.developerHdrDescriptor = false;
    g_presentation.width = width;
    g_presentation.height = height;
    CheckHresult(HookResizeBuffers(base.Get(), 0, resizedWidth, resizedHeight,
        DXGI_FORMAT_R8G8B8A8_UNORM, 0), "Resize an SDR chain through the hook");
    DXGI_SWAP_CHAIN_DESC actual{};
    CheckHresult(base->GetDesc(&actual), "Read SDR resize descriptor");
    FO4HDR_WARP_CHECK(actual.BufferDesc.Format == DXGI_FORMAT_R8G8B8A8_UNORM);
    FO4HDR_WARP_CHECK(g_presentation.width == resizedWidth && g_presentation.height == resizedHeight);
    auto retained = GetPresentationBuffer(device, *chain.Get());
    ComPtr<ID3D11InfoQueue> diagnostics;
    (void)device.device.As(&diagnostics);
    CheckDebugMessages(device);
    FO4HDR_WARP_CHECK(FAILED(HookResizeBuffers(base.Get(), 0, width, height, DXGI_FORMAT_UNKNOWN, 0)));
    FO4HDR_WARP_CHECK(g_presentation.width == 0 && g_presentation.height == 0);
    if (diagnostics) diagnostics->ClearStoredMessages();
    retained = {};
    CheckHresult(HookResizeBuffers(base.Get(), 0, width, height, DXGI_FORMAT_UNKNOWN, 0),
        "Recover SDR resize after releasing buffer references");
    FO4HDR_WARP_CHECK(g_presentation.width == width && g_presentation.height == height);
    CheckDebugMessages(device);
}

}  // namespace fo4hdr::tests::gpu
