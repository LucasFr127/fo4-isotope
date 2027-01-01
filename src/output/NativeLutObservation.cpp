// SPDX-License-Identifier: LicenseRef-FO4Isotope-GPL-3.0-or-later-with-CommonLibF4-Exceptions
#include "FO4Isotope/output/NativeLutObservation.hpp"

#include <algorithm>
#include <atomic>
#include <cmath>

namespace fo4hdr {
namespace {
std::atomic<NativeLutObserverStatus> g_status{};
std::atomic<bool> g_imageSpaceReady{};
std::atomic<std::uint64_t> g_imageSpaceRevision{1};
std::atomic<std::uint64_t> g_generation{1};
std::atomic<bool> g_countLutCopies{};
std::atomic<std::uint64_t> g_lutCopies{};
std::atomic<std::uint64_t> g_reinstalledLutCopies{};
std::atomic<std::uint64_t> g_lutCopyThreadChanges{};
std::atomic<std::uint32_t> g_lastLutCopyThread{};
thread_local NativeLutObservation g_current{};
thread_local std::uint64_t g_serial{};
thread_local std::uint32_t g_depth{};

bool CompleteWeatherGrade(const WeatherGradeAggregate& aggregate) noexcept
{
    if (aggregate.availability != WeatherGradeAvailability::complete) return false;
    if (aggregate.referenceCount == 0) return false;
    if (aggregate.referenceCount != aggregate.validReferenceCount) return false;
    return ValidateWeatherGradeFeatures(aggregate.features);
}
}

void SetNativeLutObserverStatus(NativeLutObserverStatus status) noexcept
{
    g_status.store(status, std::memory_order_release);
    if (status != NativeLutObserverStatus::ready) ResetNativeLutObservation();
}

NativeLutObserverStatus GetNativeLutObserverStatus() noexcept
{
    return g_status.load(std::memory_order_acquire);
}

void ResetNativeLutObservation() noexcept
{
    g_generation.fetch_add(1, std::memory_order_acq_rel);
}

std::uint64_t NativeLutObservationGeneration() noexcept
{
    return g_generation.load(std::memory_order_acquire);
}

void SetImageSpaceObservationReady(bool ready) noexcept
{
    g_imageSpaceReady.store(ready, std::memory_order_release);
}

bool IsImageSpaceObservationReady() noexcept
{
    return g_imageSpaceReady.load(std::memory_order_acquire);
}

std::uint64_t CurrentImageSpaceObservationRevision() noexcept
{
    return g_imageSpaceRevision.load(std::memory_order_acquire);
}

std::uint64_t InvalidateImageSpaceObservation() noexcept
{
    return g_imageSpaceRevision.fetch_add(1, std::memory_order_acq_rel) + 1;
}

void EnableImageSpaceCopyCounts(bool enabled) noexcept
{
    g_countLutCopies.store(enabled, std::memory_order_relaxed);
}

void CountImageSpaceCopy(bool reinstalled, std::uint32_t threadId) noexcept
{
    if (!g_countLutCopies.load(std::memory_order_relaxed)) return;
    g_lutCopies.fetch_add(1, std::memory_order_relaxed);
    if (reinstalled) g_reinstalledLutCopies.fetch_add(1, std::memory_order_relaxed);
    const auto previous = g_lastLutCopyThread.exchange(threadId, std::memory_order_relaxed);
    if (previous != 0 && previous != threadId)
        g_lutCopyThreadChanges.fetch_add(1, std::memory_order_relaxed);
}

ImageSpaceCopyCounts ReadImageSpaceCopyCounts() noexcept
{
    return {g_lutCopies.load(std::memory_order_relaxed),
        g_reinstalledLutCopies.load(std::memory_order_relaxed),
        g_lutCopyThreadChanges.load(std::memory_order_relaxed)};
}

std::uint32_t EligibleImageSpaceSlots(
    const NativeLutObservation& observation, std::uint32_t validatedLuts) noexcept
{
    return IsImageSpaceObservationReady() &&
        observation.imageSpaceStatus == ImageSpaceObservationStatus::matched &&
        observation.imageSpaceRevision != 0 &&
        observation.imageSpaceRevision == CurrentImageSpaceObservationRevision() &&
        observation.generation == NativeLutObservationGeneration() ?
        observation.imageSpaceValidSlots & validatedLuts & 15U : 0U;
}

std::uint32_t EligibleWeatherGradeSlots(
    const NativeLutObservation& observation, std::uint32_t validatedLuts) noexcept
{
    auto eligible = EligibleImageSpaceSlots(observation, validatedLuts) &
        observation.weatherGradeValidSlots;
    for (std::size_t slot = 0; slot < observation.weatherGrades.size(); ++slot)
    {
        const auto& aggregate = observation.weatherGrades[slot];
        if (!CompleteWeatherGrade(aggregate))
        {
            eligible &= ~(1U << slot);
        }
    }
    return eligible;
}

float FadeToBlack(float amount, const std::array<float, 3>& color) noexcept
{
    const float share = amount * (1.0F - std::max({color[0], color[1], color[2]}));
    return std::isfinite(share) ? std::clamp(share, 0.0F, 1.0F) : 0.0F;
}

const NativeLutObservation& CurrentNativeLutObservation() noexcept
{
    return g_current;
}

bool IsCurrentNativeLutObservation(
    const NativeLutObservation& observation, std::uint32_t threadId) noexcept
{
    return GetNativeLutObserverStatus() == NativeLutObserverStatus::ready &&
        observation.serial != 0 && observation.serial == g_current.serial &&
        observation.threadId == threadId && threadId != 0 &&
        observation.generation == g_generation.load(std::memory_order_acquire);
}

NativeLutScope::NativeLutScope(const NativeLutObservation& observation) noexcept :
    previous_(g_current)
{
    g_current = {};
    ++g_depth;
    if (g_depth > 8 || GetNativeLutObserverStatus() != NativeLutObserverStatus::ready)
        return;
    g_current = observation;
    if (++g_serial == 0) ++g_serial;
    g_current.serial = g_serial;
    if (g_current.generation == 0)
        g_current.generation = g_generation.load(std::memory_order_acquire);
}

NativeLutScope::~NativeLutScope()
{
    g_current = previous_.generation == g_generation.load(std::memory_order_acquire) ?
        previous_ : NativeLutObservation{};
    --g_depth;
}

}  // namespace fo4hdr
