// SPDX-License-Identifier: LicenseRef-FO4Isotope-GPL-3.0-or-later-with-CommonLibF4-Exceptions

#pragma once

#include "GpuHarness.hpp"
#include "hooks/ContextHooks.hpp"
#include "hooks/DeviceHooks.hpp"
#include "hooks/HookRecords.hpp"
#include "passes/PresentationPass.hpp"
#include "passes/ObservedDraw.hpp"
#include "resources/PresentationResources.hpp"
#include "resources/ScenePromotionPolicy.hpp"
#include "resources/SceneResources.hpp"
#include "resources/ArmorCompositionResources.hpp"
#include "RendererLifetime.hpp"
#include "PresentFrame.hpp"
#include "SharedUiFrame.hpp"
#include "SharedSdrFrame.hpp"
#include "ShaderRegistry.hpp"
#include "DisplayDiscovery.hpp"
#include "GraphicsDiagnostics.hpp"
#include "LiveSettings.hpp"
#include "resources/ReplacementShaders.hpp"
#include "FO4Isotope/output/Hdr10Color.hpp"

#include <algorithm>
#include <array>
#include <atomic>
#include <chrono>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <functional>
#include <stdexcept>

namespace fo4hdr::tests::gpu {

template <class Value, std::size_t Count>
struct ContextAtomicRestore
{
    std::array<std::atomic<Value>*, Count> fields;
    std::array<Value, Count> saved{};

    explicit ContextAtomicRestore(std::array<std::atomic<Value>*, Count> values) : fields(values)
    {
        for (std::size_t index = 0; index < Count; ++index) saved[index] = fields[index]->load();
    }
    ~ContextAtomicRestore()
    {
        for (std::size_t index = 0; index < Count; ++index) fields[index]->store(saved[index]);
    }
};

// Reports an HDR10 monitor for the scope's lifetime, whatever the machine's
// Windows HDR setting, so presentation tests do not depend on the desktop.
struct SyntheticHdr10Display
{
    DisplayCapabilities capabilities{};

    explicit SyntheticHdr10Display(HWND window) noexcept
    {
        capabilities.known = true;
        capabilities.description.Monitor = MonitorFromWindow(window, MONITOR_DEFAULTTOPRIMARY);
        capabilities.description.ColorSpace = DXGI_COLOR_SPACE_RGB_FULL_G2084_NONE_P2020;
        OverrideDisplayCapabilities(&capabilities);
    }
    ~SyntheticHdr10Display() { OverrideDisplayCapabilities(nullptr); }
    SyntheticHdr10Display(const SyntheticHdr10Display&) = delete;
    SyntheticHdr10Display& operator=(const SyntheticHdr10Display&) = delete;
};

struct PresentationContextFixture
{
    Device& device;
    RendererDevice savedDevice{g_rendererDevice};
    PresentationResources savedPresentation{g_presentation};
    SceneResources savedScene{g_scene};
    ArmorCompositionResources savedArmor{g_armor};
    PipelineHeartbeat savedHeartbeat{g_heartbeat};
    PluginConfiguration savedConfiguration{g_configuration};
    HdrSettings savedSettings{g_activeSettings};
    bool savedHealthy{g_referenceHealthy.load()};
    bool savedProductionHealthy{g_productionHealthy.load()};
    bool savedGameplay{g_gameplayReadyApplied.load()};
    DXGI_FORMAT savedSceneFormat{LatchedSceneTargetFormat()};
    ContextRecord* record{};
    PresentationWindow window;
    ComPtr<IDXGISwapChain1> chain;
    Texture output, proxy;

    explicit PresentationContextFixture(Device& value);
    ~PresentationContextFixture();
    void PrepareResources();
    void InstallHooks();
    // An image in the format that the game's scene targets have in this generation.
    [[nodiscard]] Texture CreateSceneImage(
        UINT flags = D3D11_BIND_RENDER_TARGET | D3D11_BIND_SHADER_RESOURCE) const;
    // The constants a production draw into this image takes. For 11 bits they are the copy that dithers.
    [[nodiscard]] static ID3D11Buffer* ConstantsFor(const Texture& image);
};

struct SharedPresentationContextFixture : PresentationContextFixture
{
    HdrRendererLifecycle savedLifecycle{g_lifecycle};
    GraphicsLifecyclePublication savedGame{ReadGraphicsLifecycle()};
    ReplacementShaderSet savedReplacements{g_replacements};
    HMONITOR savedMonitor{ActiveDisplayMonitor()};
    int savedHdrState{ActiveDisplayHdrState()};
    SyntheticHdr10Display display{window.handle};
    std::uint64_t savedFrame{g_frame};
    bool savedCorrection{ArmorUiCorrectionEnabled()};
    bool savedPauseResources{SharedUiPauseResourcesReady()};
    ContextAtomicRestore<std::uint64_t, 3> generations{std::array{
        &g_evidence.resourceGeneration, &g_evidence.colorDomainGeneration, &g_evidence.gameResetEpoch}};
    ContextAtomicRestore<DWORD, 3> threads{std::array{&g_observedPresentThread,
        &g_currentFrameQualifiedDrawThread, &g_observedQualifiedDrawThread}};
    ContextAtomicRestore<bool, 8> states{std::array{&g_liveSettingsThreadCompatible,
        &g_currentFrameQualifiedDrawThreadConflict, &g_evidence.hdrColorSpaceActive,
        &g_evidence.hdrChainActive, &g_evidence.productionActive,
        &g_evidence.presentationPaused, &g_evidence.heartbeatReady, &g_evidence.gameplayReady}};
    ContextAtomicRestore<std::uint32_t, 2> observations{std::array{
        &g_evidence.colorDomain, &g_evidence.failure}};
    ComPtr<ID3D11PixelShader> hudShader;
    ComPtr<ID3D11Buffer> hudConstants;

    struct HudConstants
    {
        UINT width{kWidth}, height{kHeight}, operation{};
        float uiWhite{203}, sceneWhite{203};
        std::array<float, 3> reserved{};
        Float4 color{0.5F, 0.5F, 0.5F, 1};
        Float4 rectangle{0, 0, kWidth, kHeight};
    };

    explicit SharedPresentationContextFixture(Device& value);
    ~SharedPresentationContextFixture();
    // The boundary order production installs for power armor inside the shared image.
    static void ArmorBoundary(const ArmorUiScopeToken& token, bool entering) noexcept;
    void CreateHudDraw();
    void BindHud();
    void PrepareScene();
    void DrawHud(bool write = true, ArmorUiOwner owner = ArmorUiOwner::hud,
        std::uint32_t targetArgument = 0);
    void CheckEncodedSeed(const Texture& source);
    void PresentEncodedUi(double linear, float white = 203);
    void CheckFrozenWhitePresentation();
    std::array<std::array<std::uint16_t, 4>, kWidth> ReadPublicPixels();
    std::uint32_t ReadPresentationPixel(ID3D11Texture2D* texture);
    void PresentReadable(double linear, float white = 203);
    void PresentBlack(bool hdr = true);
    void CheckOutputCode(std::uint16_t expected, UINT x = 0, UINT y = 0);
    // Draws the bound pass into the game's own 11-bit scene format. The draw must reach the
    // device with this shader and the constants that dither for that format.
    void CheckDitheredSceneDraw(ID3D11PixelShader* ours);
    // The frame buffer that the bound LUT pass writes itself where no anti-aliasing follows it. The look
    // takes a flat 0.6 to 127.5, so a pass that weakens the look stores other codes.
    Texture StoreFlatLut(ID3D11ShaderResourceView* look, DXGI_FORMAT format = DXGI_FORMAT_R8G8B8A8_UNORM);
};

// Fails one device creation method while alive. Like a production shadow, the
// object points at a copy of its table that keeps the original RTTI header.
class FailingDeviceCreation
{
public:
    FailingDeviceCreation(ID3D11Device* device, std::size_t slot, void* failure) noexcept :
        object_(reinterpret_cast<void***>(device)), original_(*object_)
    {
        std::copy_n(original_ - kShadowHeaderSlots, table_.size(), table_.begin());
        table_[kShadowHeaderSlots + slot] = failure;
        *object_ = table_.data() + kShadowHeaderSlots;
    }
    ~FailingDeviceCreation() { *object_ = original_; }
    FailingDeviceCreation(const FailingDeviceCreation&) = delete;
    FailingDeviceCreation& operator=(const FailingDeviceCreation&) = delete;

private:
    void*** object_;
    void** original_;
    std::array<void*, kShadowHeaderSlots + kDeviceBaseSlots> table_{};
};

struct ObservedConstantProbe
{
    ID3D11DeviceContext* context;
    ID3D11Buffer* expected;
    UINT calls{};

    static void Invoke(void* arguments);
};

void PrepareObservedProductionBindings(Device& device);
// Runs a suite in each format that the game's scene targets can have in production HDR.
void ForEachSceneFormat(const std::function<void()>& suite);
// Rethrows what the work throws, because an exception that leaves its thread ends the process.
void RunOnOtherThread(const std::function<void()>& work);
Device CreateNativeContextDevice(Device& source);

// Verifies the shader and b13 that a hooked draw forwards to the device.
struct NativeReplacementDrawProbe
{
    ContextRecord& record;
    Draw next;
    ID3D11PixelShader* expectedShader;
    ID3D11Buffer* expectedConstants;
    // When set, the draw must also see this operator table at t7 with a sampler at s7.
    ID3D11ShaderResourceView* expectedLut{};
    UINT calls{};
    static inline thread_local NativeReplacementDrawProbe* active{};

    NativeReplacementDrawProbe(ContextRecord& observation, ID3D11PixelShader* shader,
        ID3D11Buffer* constants, ID3D11ShaderResourceView* lut = nullptr) :
        record(observation), next(record.nextDraw), expectedShader(shader),
        expectedConstants(constants), expectedLut(lut)
    {
        FO4HDR_WARP_CHECK(active == nullptr);
        active = this;
        record.nextDraw = Invoke;
    }
    ~NativeReplacementDrawProbe()
    {
        record.nextDraw = next;
        active = nullptr;
    }
    static void STDMETHODCALLTYPE Invoke(ID3D11DeviceContext* context, UINT count, UINT start)
    {
        auto& probe = *active;
        ComPtr<ID3D11PixelShader> shader;
        ComPtr<ID3D11Buffer> constants;
        context->PSGetShader(&shader, nullptr, nullptr);
        context->PSGetConstantBuffers(kProductionOperatorConstantSlot, 1, &constants);
        FO4HDR_WARP_CHECK(shader.Get() == probe.expectedShader);
        FO4HDR_WARP_CHECK(constants.Get() == probe.expectedConstants);
        if (probe.expectedLut != nullptr) CheckLutBinding(*context, probe.expectedLut);
        ++probe.calls;
        probe.next(context, count, start);
    }

    static void CheckLutBinding(ID3D11DeviceContext& context, ID3D11ShaderResourceView* expected)
    {
        ComPtr<ID3D11ShaderResourceView> lut;
        ComPtr<ID3D11SamplerState> sampler;
        context.PSGetShaderResources(kProductionOperatorLutSlot, 1, &lut);
        context.PSGetSamplers(kProductionOperatorSamplerSlot, 1, &sampler);
        FO4HDR_WARP_CHECK(lut.Get() == expected && sampler);
    }
};

} // namespace fo4hdr::tests::gpu
