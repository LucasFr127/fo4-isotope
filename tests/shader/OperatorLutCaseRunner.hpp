// SPDX-License-Identifier: LicenseRef-FO4Isotope-GPL-3.0-or-later-with-CommonLibF4-Exceptions
#pragma once
#ifndef NOMINMAX
#define NOMINMAX
#endif

#include "FO4Isotope/tonemap/OperatorLut.hpp"

#include <d3d11.h>
#include <wrl/client.h>

#include <algorithm>
#include <array>
#include <chrono>
#include <cstddef>
#include <cstdint>
#include <exception>
#include <execution>
#include <memory>
#include <numeric>
#include <span>
#include <vector>

namespace fo4hdr
{
struct OperatorLutLatticeRequest;
}

using OperatorLutPixel = std::array<float, 4>;
// A corpus lies in rows of this many texels.
inline constexpr UINT kOperatorLutBatchWidth{256};

// spektrafilm's HDR tables of one parameter set at one edge share one bake of
// their prints: each run of such neighbouring requests prepares one cache with
// the first of its bakes and releases it after the last. Every other request
// bakes as usual. Bakes may run concurrently, each on `threads` threads, the
// same tables at any count.
class OperatorLutBakes
{
public:
    explicit OperatorLutBakes(std::vector<fo4hdr::OperatorLutLatticeRequest> requests, std::uint32_t threads = 1U);
    OperatorLutBakes(const OperatorLutBakes &) = delete;
    OperatorLutBakes &operator=(const OperatorLutBakes &) = delete;
    ~OperatorLutBakes();

    [[nodiscard]] fo4hdr::OperatorLutData Bake(std::size_t index, fo4hdr::OperatorLutCancellation cancellation = {});

private:
    struct Group;

    std::vector<fo4hdr::OperatorLutLatticeRequest> requests_;
    std::vector<std::unique_ptr<Group>> groups_;
    // Each request's group, or null.
    std::vector<Group *> groupOf_;
    std::uint32_t threads_;
};

// One table sampling a corpus laid out in rows of kOperatorLutBatchWidth texels.
struct OperatorLutDispatch
{
    const fo4hdr::OperatorLutData &lut;
    double peak;
    std::span<const OperatorLutPixel> input;
    std::size_t count;
    bool benchmark;
};

struct OperatorLutReadback
{
    std::vector<OperatorLutPixel> output;
    std::chrono::steady_clock::time_point uploadStart, uploadEnd;
    double gpuMilliseconds{};
};

// The HDR and SDR operator sampling shaders and the production-style sampler,
// on a device and immediate context that only the calling thread uses.
class OperatorLutSampler
{
public:
    OperatorLutSampler(ID3D11Device &device, ID3D11DeviceContext &context);

    // Uploads the table, samples the corpus and reads each color back; a
    // benchmark dispatch also times the isolated compute wrapper.
    [[nodiscard]] OperatorLutReadback Sample(const OperatorLutDispatch &dispatch) const;

private:
    ID3D11Device &device_;
    ID3D11DeviceContext &context_;
    Microsoft::WRL::ComPtr<ID3D11ComputeShader> shader_, sdrShader_;
    Microsoft::WRL::ComPtr<ID3D11SamplerState> sampler_;
};

// The cases in flight at once: one in a benchmark run, so that each case's
// timings are its own, otherwise twice the hardware threads.
[[nodiscard]] std::size_t OperatorLutPipelineBatch(bool benchmark) noexcept;

// Runs one pipeline stage for a batch's cases, starting at the first. A case
// whose stage throws keeps its exception and skips its later stages.
template <class Policy, class Stage>
void RunOperatorLutStage(Policy &&policy, std::size_t first, std::span<std::exception_ptr> errors, Stage &&stage)
{
    std::vector<std::size_t> positions(errors.size());
    std::iota(positions.begin(), positions.end(), std::size_t{});
    std::for_each(policy, positions.begin(), positions.end(), [&](std::size_t position) {
        if (errors[position])
            return;
        try {
            stage(first + position);
        } catch (...) {
            errors[position] = std::current_exception();
        }
    });
}

// Runs a run's cases in batches: Prepare in parallel, Sample one at a time on
// the calling thread, Finish in parallel, then reports them in case order. A
// failed case's exception is rethrown in its turn, after every earlier case
// has reported.
template <class Run, class Report>
void RunOperatorLutPipeline(Run &run, std::size_t count, std::size_t batch, Report &&report)
{
    for (std::size_t first = 0; first < count; first += batch) {
        std::vector<std::exception_ptr> errors(std::min(batch, count - first));
        RunOperatorLutStage(std::execution::par, first, errors, [&](std::size_t index) { run.Prepare(index); });
        RunOperatorLutStage(std::execution::seq, first, errors, [&](std::size_t index) { run.Sample(index); });
        RunOperatorLutStage(std::execution::par, first, errors, [&](std::size_t index) { run.Finish(index); });
        for (std::size_t position = 0; position < errors.size(); ++position) {
            if (errors[position])
                std::rethrow_exception(errors[position]);
            report(first + position);
        }
    }
}
