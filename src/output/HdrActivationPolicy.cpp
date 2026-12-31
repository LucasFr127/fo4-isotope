// SPDX-License-Identifier: LicenseRef-FO4Isotope-GPL-3.0-or-later-with-CommonLibF4-Exceptions

#include "FO4Isotope/output/HdrActivationPolicy.hpp"

#include <array>
#include <cstddef>

namespace fo4hdr {
namespace {

[[nodiscard]] HdrActivationDecision Reject(
    HdrActivationReason reason) noexcept
{
    return {
        .mode = HdrActivationMode::vanillaSdr,
        .reason = reason,
        .hdrActive = false,
        .production = false
    };
}

[[nodiscard]] HdrActivationReason CheckHdrPath(
    const HdrPathCapabilities& capabilities) noexcept
{
    const struct Requirement
    {
        bool met;
        HdrActivationReason failure;
    } requirements[]{
        {capabilities.runtimeAuthorized, HdrActivationReason::runtimeUnauthorized},
        {capabilities.signalContractReady, HdrActivationReason::signalContractNotReady},
        {capabilities.fp16WorkingImage, HdrActivationReason::workingFormatUnavailable},
        {capabilities.r10g10b10a2Presentation, HdrActivationReason::presentationFormatUnavailable},
        {capabilities.flipModel, HdrActivationReason::flipModelRequired},
        {capabilities.bufferCount >= 2, HdrActivationReason::insufficientBufferCount},
        {capabilities.pqBt2020PresentSupported, HdrActivationReason::colorSpaceUnsupported},
        {capabilities.pqBt2020Applied, HdrActivationReason::colorSpaceApplicationFailed},
        {capabilities.resourcesReady, HdrActivationReason::resourcesUnavailable}
    };
    for (const auto& requirement : requirements)
    {
        if (!requirement.met) return requirement.failure;
    }
    return HdrActivationReason::allowed;
}

}  // namespace

HdrActivationDecision DecideHdrActivation(
    const HdrActivationRequest& request,
    const HdrPathCapabilities& capabilities) noexcept
{
    if (!request.enabled) return Reject(HdrActivationReason::disabled);
    const auto failure = CheckHdrPath(capabilities);
    if (failure != HdrActivationReason::allowed) return Reject(failure);

    if (request.productionRequested && !capabilities.productionToneMapperReady)
        return Reject(HdrActivationReason::productionToneMapperUnavailable);
    if (request.productionRequested)
    {
        return {
            .mode = HdrActivationMode::productionHdr10,
            .reason = HdrActivationReason::allowed,
            .hdrActive = true,
            .production = true
        };
    }

    if (!request.developerReferenceRequested) return Reject(HdrActivationReason::disabled);
    if (!request.developerMode) return Reject(HdrActivationReason::developerModeRequired);
    return {
        .mode = HdrActivationMode::developerReferenceHdr10,
        .reason = HdrActivationReason::allowed,
        .hdrActive = true,
        .production = false
    };
}

bool DeviceCreationBypassed(bool importHookInstalled,
    std::uint64_t deviceCreateCount, bool engineDeviceReady) noexcept
{
    return importHookInstalled && engineDeviceReady && deviceCreateCount == 0;
}

HdrCandidateDecision DecideHdrCandidate(const HdrCandidateInputs& inputs) noexcept
{
    if (inputs.enbDetected) return HdrCandidateDecision::enbDetected;
    if (!inputs.displayHdr10) return HdrCandidateDecision::displayNotHdr10;
    if (inputs.upscalingCustomDetected) return HdrCandidateDecision::upscalingCustomDetected;
    // The developer reference path presents without the application facade.
    if (inputs.facadeRequired && !inputs.facadeDescriptorSupported)
        return HdrCandidateDecision::descriptorUnsupported;
    return HdrCandidateDecision::attempt;
}

namespace {

// An HDR-requested owner chain without an HDR descriptor.
[[nodiscard]] SdrModeReason HdrUnavailableReason(const SdrModeInputs& inputs) noexcept
{
    switch (inputs.hdrCandidate)
    {
    case HdrCandidateDecision::enbDetected: return SdrModeReason::enbDetected;
    case HdrCandidateDecision::displayNotHdr10: return SdrModeReason::displayNotHdr10;
    case HdrCandidateDecision::upscalingCustomDetected: return SdrModeReason::upscalingCustomDetected;
    case HdrCandidateDecision::descriptorUnsupported: return SdrModeReason::descriptorUnsupported;
    case HdrCandidateDecision::attempt: break;
    }
    return inputs.hdrInstallFailed ? SdrModeReason::hdrInstallFailed :
        SdrModeReason::hdrCandidateRejected;
}

constexpr std::array kSdrModeReasonNames{"none", "hdr-off", "configuration-defaults",
    "enb-detected", "display-not-hdr10", "upscaling-custom-detected", "swapchain-descriptor-unsupported",
    "hdr-candidate-rejected", "hdr-install-failed", "hosted-presentation",
    "host-presents-sdr", "host-not-found", "host-format-unknown", "host-presents-hdr"};
static_assert(kSdrModeReasonNames.size() ==
    static_cast<std::size_t>(SdrModeReason::hostPresentsHdr) + 1U);

// HDR off under hosted presentation is the user's choice; a missing or SDR host is not.
[[nodiscard]] SdrModeReason HostedSdrReason(const SdrModeInputs& inputs) noexcept
{
    if (!inputs.hostedHdrRequested) return SdrModeReason::hostedPresentation;
    return inputs.hostAnswered ? SdrModeReason::hostPresentsSdr : SdrModeReason::hostNotFound;
}

}  // namespace

SdrModeReason DecideSdrModeReason(const SdrModeInputs& inputs) noexcept
{
    if (!inputs.requested || inputs.hdrChainCreated) return SdrModeReason::none;
    if (inputs.hostedHdr) return SdrModeReason::none;
    if (inputs.configurationDefaults) return SdrModeReason::configurationDefaults;
    // ENB prevents the HDR attempt but not SDR mode.
    if (inputs.enbDetected) return SdrModeReason::enbDetected;
    if (inputs.hostedPresentation) return HostedSdrReason(inputs);
    return inputs.hdrPathRequested ? HdrUnavailableReason(inputs) : SdrModeReason::hdrOff;
}

bool HostReportsHdr(const HostHdrOutputState* answer) noexcept
{
    if (answer == nullptr || answer->size < sizeof(HostHdrOutputState)) return false;
    // A NaN paper white fails both comparisons.
    const bool whiteUsable = answer->paperWhiteNits > 0.0F && answer->paperWhiteNits <= 10000.0F;
    return answer->hdrActive != 0U && whiteUsable;
}

bool HostFormatSupported(const HostHdrOutputState* answer) noexcept
{
    constexpr auto kSignedGamma22 =
        static_cast<std::uint32_t>(CS_HdrLutOutputEncoding_SignedGamma22PaperWhite);
    return answer != nullptr && answer->size >= sizeof(HostHdrOutputState) &&
        answer->lutOutputEncoding == kSignedGamma22;
}

HostOutput ClassifyHostOutput(const HostHdrOutputState* answer) noexcept
{
    if (answer == nullptr || answer->size < sizeof(HostHdrOutputState)) return HostOutput::sdr;
    if (answer->hdrActive == 0U) return HostOutput::sdr;
    return HostFormatSupported(answer) ? HostOutput::hdr : HostOutput::hdrUnknownFormat;
}

SdrModeReason SdrModeReasonForHost(SdrModeReason latched, HostOutput host) noexcept
{
    const bool hostedSdr = latched == SdrModeReason::hostedPresentation ||
        latched == SdrModeReason::hostPresentsSdr || latched == SdrModeReason::hostNotFound;
    if (!hostedSdr || host == HostOutput::sdr) return latched;
    // With HDR off the host's format changes nothing Isotope does.
    if (host == HostOutput::hdr || latched == SdrModeReason::hostedPresentation)
        return SdrModeReason::hostPresentsHdr;
    return SdrModeReason::hostFormatUnknown;
}

bool HostedHdrAvailable(const HostedHdrInputs& inputs) noexcept
{
    const bool blocked =
        inputs.enbDetected || inputs.configurationDefaults || !inputs.hostFormatSupported;
    const bool container = inputs.chainRgba8Unorm && inputs.backBufferFp16;
    return inputs.hostedHdrRequested && !blocked && container;
}

bool DecideHostedHdr(const HostedHdrInputs& inputs) noexcept
{
    return HostedHdrAvailable(inputs) && inputs.hostReportsHdr;
}

namespace {

// Nothing substitutes in a failed generation, so rebuilding for a switch gains nothing.
[[nodiscard]] bool HostedSwitchReady(const HostedSwitchInputs& inputs) noexcept
{
    const bool settled = !inputs.commitPending && !inputs.failed;
    return inputs.available && inputs.threadCompatible && settled;
}

}  // namespace

HostedSwitch DecideHostedSwitch(const HostedSwitchInputs& inputs) noexcept
{
    if (!HostedSwitchReady(inputs)) return HostedSwitch::hold;
    if (inputs.hostedHdr) return inputs.hostShowsSdr ? HostedSwitch::toSdr : HostedSwitch::hold;
    return inputs.hostReportsHdr ? HostedSwitch::toHdr : HostedSwitch::hold;
}

const char* SdrModeReasonName(SdrModeReason reason) noexcept
{
    const auto index = static_cast<std::size_t>(reason);
    return index < kSdrModeReasonNames.size() ? kSdrModeReasonNames[index] : "unknown";
}

namespace {

[[nodiscard]] bool IsPresentingState(HdrRendererState state) noexcept
{
    return state == HdrRendererState::vanillaSdr || state == HdrRendererState::hdr10Ready;
}

[[nodiscard]] bool CanLoseDevice(HdrRendererState state) noexcept
{
    switch (state)
    {
    case HdrRendererState::deviceLost:
    case HdrRendererState::detached:
    case HdrRendererState::disabled:
        return false;
    default:
        return true;
    }
}

}  // namespace

void HdrRendererLifecycle::InvalidateResources() noexcept
{
    ++snapshot_.resourceGeneration;
    snapshot_.resourcesPublished = false;
    snapshot_.hdrActive = false;
}

bool HdrRendererLifecycle::BindDeviceAndSwapChain() noexcept
{
    if (snapshot_.state != HdrRendererState::detached &&
        snapshot_.state != HdrRendererState::deviceLost)
    {
        return false;
    }

    ++snapshot_.deviceGeneration;
    ++snapshot_.swapChainGeneration;
    InvalidateResources();
    snapshot_.state = HdrRendererState::vanillaSdr;
    return true;
}

bool HdrRendererLifecycle::PublishHdrResources() noexcept
{
    if (snapshot_.state != HdrRendererState::vanillaSdr)
        return false;
    ++snapshot_.resourceGeneration;
    snapshot_.resourcesPublished = true;
    snapshot_.hdrActive = true;
    snapshot_.state = HdrRendererState::hdr10Ready;
    return true;
}

bool HdrRendererLifecycle::PauseHdrPresentation() noexcept
{
    if (snapshot_.state != HdrRendererState::hdr10Ready ||
        !snapshot_.resourcesPublished)
        return false;
    snapshot_.hdrActive = false;
    return true;
}

bool HdrRendererLifecycle::ResumeHdrPresentation() noexcept
{
    if (snapshot_.state != HdrRendererState::hdr10Ready ||
        !snapshot_.resourcesPublished)
        return false;
    snapshot_.hdrActive = true;
    return true;
}

bool HdrRendererLifecycle::DeactivateToSdr() noexcept
{
    if (snapshot_.state == HdrRendererState::vanillaSdr) return true;
    if (snapshot_.state != HdrRendererState::hdr10Ready) return false;
    RetireTo(HdrRendererState::vanillaSdr);
    return true;
}

bool HdrRendererLifecycle::BeginResize() noexcept
{
    if (!IsPresentingState(snapshot_.state)) return false;
    RetireTo(HdrRendererState::resizePending);
    return true;
}

bool HdrRendererLifecycle::CompleteResize(
    bool resizeSucceeded,
    bool hdrResourcesReady) noexcept
{
    if (snapshot_.state != HdrRendererState::resizePending)
        return false;
    if (!resizeSucceeded)
    {
        // Resize failure does not itself prove that the D3D device was lost.
        // BeginResize already retired the old publication; remain in bounded
        // SDR until a later successful resize, or let the explicit removed/
        // reset HRESULT path call OnDeviceLost().
        snapshot_.state = HdrRendererState::vanillaSdr;
        return false;
    }

    ++snapshot_.swapChainGeneration;
    if (hdrResourcesReady)
    {
        ++snapshot_.resourceGeneration;
        snapshot_.resourcesPublished = true;
        snapshot_.hdrActive = true;
        snapshot_.state = HdrRendererState::hdr10Ready;
    }
    else
    {
        snapshot_.state = HdrRendererState::vanillaSdr;
    }
    return true;
}

void HdrRendererLifecycle::OnDisplayChange() noexcept
{
    ++snapshot_.displayGeneration;
    if (IsPresentingState(snapshot_.state))
    {
        RetireTo(HdrRendererState::vanillaSdr);
    }
}

bool HdrRendererLifecycle::OnGameReset(std::uint64_t resetEpoch) noexcept
{
    if (resetEpoch == 0 || resetEpoch <= snapshot_.gameResetEpoch)
        return false;

    snapshot_.gameResetEpoch = resetEpoch;
    if (IsPresentingState(snapshot_.state))
    {
        // A Fallout gameplay/load reset invalidates scene lineage and temporal
        // history, not the unchanged DXGI device, swap chain, or plugin-owned
        // presentation resources. Advance the semantic generation and pause;
        // actual D3D retirement remains owned by resize/display/device events.
        ++snapshot_.resourceGeneration;
        snapshot_.hdrActive = false;
    }
    return true;
}

void HdrRendererLifecycle::OnDeviceLost() noexcept
{
    if (!CanLoseDevice(snapshot_.state)) return;
    InvalidateResources();
    ++snapshot_.deviceGeneration;
    ++snapshot_.swapChainGeneration;
    snapshot_.state = HdrRendererState::deviceLost;
}

void HdrRendererLifecycle::Disable() noexcept
{
    if (snapshot_.state == HdrRendererState::disabled) return;
    RetireTo(HdrRendererState::disabled);
}

void HdrRendererLifecycle::Detach() noexcept
{
    if (snapshot_.state == HdrRendererState::detached) return;
    RetireTo(HdrRendererState::detached);
}

void HdrRendererLifecycle::RetireTo(HdrRendererState state) noexcept
{
    InvalidateResources();
    snapshot_.state = state;
}

namespace {

GraphicsLifecyclePublisher g_graphicsLifecyclePublisher;

}  // namespace

GraphicsLifecyclePublication GraphicsLifecyclePublisher::Publish(
    bool gameplayReady,
    bool advanceResetEpoch) noexcept
{
    auto observed = packed_.load(std::memory_order_relaxed);
    for (;;)
    {
        const auto current = Decode(observed);
        const auto nextEpoch = advanceResetEpoch &&
                current.resetEpoch < kMaximumResetEpoch ?
            current.resetEpoch + 1 : current.resetEpoch;
        const auto desired =
            (nextEpoch << 2) |
            (current.presentationBlocked ? kPresentationBlockedMask : 0) |
            (gameplayReady ? kReadyMask : 0);
        if (desired == observed)
            return current;
        if (packed_.compare_exchange_weak(
                observed,
                desired,
                std::memory_order_release,
                std::memory_order_relaxed))
        {
            return Decode(desired);
        }
    }
}

GraphicsLifecyclePublication
GraphicsLifecyclePublisher::PublishPresentationBlocked(
    bool presentationBlocked) noexcept
{
    auto observed = packed_.load(std::memory_order_relaxed);
    for (;;)
    {
        const auto current = Decode(observed);
        const auto desired =
            (current.resetEpoch << 2) |
            (presentationBlocked ? kPresentationBlockedMask : 0) |
            (current.gameplayReady ? kReadyMask : 0);
        if (desired == observed) return current;
        if (packed_.compare_exchange_weak(
                observed,
                desired,
                std::memory_order_release,
                std::memory_order_relaxed))
            return Decode(desired);
    }
}

GraphicsLifecyclePublication GraphicsLifecyclePublisher::Read() const noexcept
{
    return Decode(packed_.load(std::memory_order_acquire));
}

void PublishGraphicsLifecycle(
    bool gameplayReady,
    bool advanceResetEpoch) noexcept
{
    (void)g_graphicsLifecyclePublisher.Publish(
        gameplayReady,
        advanceResetEpoch);
}

void PublishGraphicsPresentationBlocked(bool presentationBlocked) noexcept
{
    (void)g_graphicsLifecyclePublisher.PublishPresentationBlocked(
        presentationBlocked);
}

GraphicsLifecyclePublication ReadGraphicsLifecycle() noexcept
{
    return g_graphicsLifecyclePublisher.Read();
}

}  // namespace fo4hdr
