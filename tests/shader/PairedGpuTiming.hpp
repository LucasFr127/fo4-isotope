// SPDX-License-Identifier: LicenseRef-FO4Isotope-GPL-3.0-or-later-with-CommonLibF4-Exceptions
#pragma once

#include "d3d11/GpuHarness.hpp"
#include <algorithm>
#include <array>
#include <chrono>
#include <stdexcept>

namespace fo4hdr::tests::gpu {

// Times two arms back to back in every sample, alternating which goes first,
// inside one disjoint query.
class PairedGpuTiming
{
public:
    static constexpr UINT kSamples = 64;

    explicit PairedGpuTiming(Device& device) : context_(*device.context.Get())
    {
        const D3D11_QUERY_DESC disjoint{D3D11_QUERY_TIMESTAMP_DISJOINT, 0};
        const D3D11_QUERY_DESC timestamp{D3D11_QUERY_TIMESTAMP, 0};
        CheckHresult(device.device->CreateQuery(&disjoint, &disjoint_), "Create grade disjoint query");
        for (auto& query : queries_)
            CheckHresult(device.device->CreateQuery(&timestamp, &query), "Create grade timestamp");
    }

    template <class Draw>
    void Measure(const Draw& draw)
    {
        for (UINT warmup = 0; warmup < 16; ++warmup)
        {
            draw(0U);
            draw(1U);
        }
        context_.Begin(disjoint_.Get());
        for (UINT sample = 0; sample < kSamples; ++sample)
            for (UINT order = 0; order < 2; ++order)
            {
                const UINT arm = (sample + order) % 2;
                context_.End(queries_[Slot(sample, arm)].Get());
                draw(arm);
                context_.End(queries_[Slot(sample, arm) + 1].Get());
            }
        context_.End(disjoint_.Get());
        context_.Flush();
        Collect();
    }

    // The arm's median and 95th-percentile GPU time in milliseconds.
    [[nodiscard]] std::array<double, 2> Percentiles(UINT arm) const
    {
        auto sorted = milliseconds_[arm];
        std::ranges::sort(sorted);
        return {(sorted[kSamples / 2 - 1] + sorted[kSamples / 2]) * 0.5,
            sorted[kSamples * 95 / 100]};
    }

private:
    [[nodiscard]] static UINT Slot(UINT sample, UINT arm) noexcept { return sample * 4 + arm * 2; }

    void Read(ID3D11Query* query, void* data, UINT bytes,
        std::chrono::steady_clock::time_point deadline) const
    {
        HRESULT status{};
        // Without a swap chain, Flush alone may leave the work queued; GetData flushes.
        while ((status = context_.GetData(query, data, bytes, 0)) == S_FALSE)
        {
            if (std::chrono::steady_clock::now() >= deadline)
                throw std::runtime_error("Grade timestamp query timed out");
            Sleep(1);
        }
        CheckHresult(status, "Read grade timestamp query");
    }

    void Collect()
    {
        const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(10);
        D3D11_QUERY_DATA_TIMESTAMP_DISJOINT timing{};
        Read(disjoint_.Get(), &timing, sizeof(timing), deadline);
        if (timing.Disjoint || timing.Frequency == 0)
            throw std::runtime_error("Grade timestamps were disjoint");
        for (UINT sample = 0; sample < kSamples; ++sample)
            for (UINT arm = 0; arm < 2; ++arm)
            {
                UINT64 start{};
                UINT64 end{};
                Read(queries_[Slot(sample, arm)].Get(), &start, sizeof(start), deadline);
                Read(queries_[Slot(sample, arm) + 1].Get(), &end, sizeof(end), deadline);
                milliseconds_[arm][sample] =
                    static_cast<double>(end - start) * 1000.0 / static_cast<double>(timing.Frequency);
            }
    }

    ID3D11DeviceContext& context_;
    ComPtr<ID3D11Query> disjoint_;
    std::array<ComPtr<ID3D11Query>, kSamples * 4> queries_;
    std::array<std::array<double, kSamples>, 2> milliseconds_{};
};

}  // namespace fo4hdr::tests::gpu
