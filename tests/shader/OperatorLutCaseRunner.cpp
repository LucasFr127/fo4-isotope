// SPDX-License-Identifier: LicenseRef-FO4Isotope-GPL-3.0-or-later-with-CommonLibF4-Exceptions
#include "OperatorLutCaseRunner.hpp"

#include "FO4Isotope/TestShaders.generated.hpp"
#include "OperatorLutLattice.hpp"

#include <algorithm>
#include <array>
#include <atomic>
#include <cstdint>
#include <mutex>
#include <source_location>
#include <stdexcept>
#include <string>
#include <thread>
#include <utility>

namespace
{

using Microsoft::WRL::ComPtr;
using Algorithm = fo4hdr::ProductionToneMapperAlgorithm;
using Clock = std::chrono::steady_clock;
using Pixel = OperatorLutPixel;
constexpr UINT kWidth = kOperatorLutBatchWidth;

void Require(HRESULT result, const char *operation,
             const std::source_location location = std::source_location::current())
{
    if (FAILED(result)) {
        throw std::runtime_error(std::string(location.file_name()) + ':' + std::to_string(location.line()) + ": " +
                                 operation + " failed: " + std::to_string(result));
    }
}

UINT ProductionMode(Algorithm algorithm)
{
    // Each operator's production mode, mode 1 first.
    constexpr std::array modes{Algorithm::aces2, Algorithm::agX, Algorithm::gt7, Algorithm::openDrt,
        Algorithm::spektrafilm, Algorithm::sigmoid, Algorithm::flim, Algorithm::kinematic, Algorithm::dynamic,
        Algorithm::cinematicDrt, Algorithm::dcf};
    const auto found = std::ranges::find(modes, algorithm);
    return found == modes.end() ? 0U : static_cast<UINT>(found - modes.begin()) + 1U;
}

struct BatchConstants
{
    UINT width;
    UINT count;
    UINT mode;
    float shaperAngleGain;
    float shaperBias;
    float displayPeakNits;
    std::array<float, 2> shaperParameters{};
    // The per-pixel operators' constants, sigmoid's, flim's, 3DCF's, the base curve
    // workflows' and GT7's, which no table reads.
    std::array<float, 32> sigmoid{};
    std::array<float, 320> flim{};
    std::array<float, 32> dcf{};
    std::array<float, 352> basecurve{};
    std::array<float, 12> gt7{};
};
static_assert(sizeof(BatchConstants) == 3024);

struct BatchTextureSpec
{
    UINT height, bindFlags;
    const Pixel *initialData = nullptr;
    bool staging = false;
};

ComPtr<ID3D11Texture2D> CreateBatchTexture(ID3D11Device &device, const BatchTextureSpec &spec)
{
    const auto &[height, bindFlags, initialData, staging] = spec;
    D3D11_TEXTURE2D_DESC descriptor{};
    descriptor.Width = kWidth;
    descriptor.Height = height;
    descriptor.MipLevels = 1;
    descriptor.ArraySize = 1;
    descriptor.Format = DXGI_FORMAT_R32G32B32A32_FLOAT;
    descriptor.SampleDesc.Count = 1;
    descriptor.Usage = staging ? D3D11_USAGE_STAGING : D3D11_USAGE_DEFAULT;
    descriptor.BindFlags = bindFlags;
    descriptor.CPUAccessFlags = staging ? D3D11_CPU_ACCESS_READ : 0;
    D3D11_SUBRESOURCE_DATA data{};
    data.pSysMem = initialData;
    data.SysMemPitch = kWidth * sizeof(Pixel);
    ComPtr<ID3D11Texture2D> texture;
    Require(device.CreateTexture2D(&descriptor, initialData != nullptr ? &data : nullptr, &texture),
            "Create float32 operator test batch");
    return texture;
}

template <class T> T ReadQuery(ID3D11DeviceContext &context, ID3D11Query &query)
{
    T value{};
    const auto deadline = Clock::now() + std::chrono::seconds(5);
    for (;;) {
        const auto result = context.GetData(&query, &value, static_cast<UINT>(sizeof(value)), 0);
        if (result == S_OK)
            return value;
        Require(result, "Read operator GPU timer");
        if (Clock::now() >= deadline) {
            throw std::runtime_error("Operator GPU timer exceeded five seconds");
        }
        std::this_thread::yield();
    }
}

// Measures the isolated compute wrapper and input/output traffic; excludes
// the creative-grade pixel shader and gameplay rendering.
double MeasureDispatchMilliseconds(ID3D11Device &device, ID3D11DeviceContext &context, UINT height)
{
    ComPtr<ID3D11Query> disjoint;
    ComPtr<ID3D11Query> start;
    ComPtr<ID3D11Query> end;
    D3D11_QUERY_DESC query{D3D11_QUERY_TIMESTAMP_DISJOINT, 0};
    Require(device.CreateQuery(&query, &disjoint), "Create disjoint query");
    query.Query = D3D11_QUERY_TIMESTAMP;
    Require(device.CreateQuery(&query, &start), "Create start timestamp");
    Require(device.CreateQuery(&query, &end), "Create end timestamp");
    for (UINT warmup = 0; warmup < 4; ++warmup) {
        context.Dispatch(kWidth / 64, height, 1);
    }
    constexpr UINT repetitions = 128;
    context.Begin(disjoint.Get());
    context.End(start.Get());
    for (UINT iteration = 0; iteration < repetitions; ++iteration) {
        context.Dispatch(kWidth / 64, height, 1);
    }
    context.End(end.Get());
    context.End(disjoint.Get());
    context.Flush();
    const auto frequency = ReadQuery<D3D11_QUERY_DATA_TIMESTAMP_DISJOINT>(context, *disjoint.Get());
    if (frequency.Disjoint || frequency.Frequency == 0) {
        throw std::runtime_error("Operator GPU timing was disjoint; rerun required");
    }
    const auto first = ReadQuery<UINT64>(context, *start.Get());
    const auto last = ReadQuery<UINT64>(context, *end.Get());
    return static_cast<double>(last - first) * 1000.0 / static_cast<double>(frequency.Frequency) / repetitions;
}

struct UploadedOperatorLut
{
    ComPtr<ID3D11Texture3D> lutTexture;
    ComPtr<ID3D11ShaderResourceView> lutView;

    UploadedOperatorLut(ID3D11Device &device, const fo4hdr::OperatorLutData &lut)
    {
        D3D11_TEXTURE3D_DESC lutDescriptor{};
        lutDescriptor.Width = lut.textureEdge;
        lutDescriptor.Height = lut.textureEdge;
        lutDescriptor.Depth = lut.textureEdge;
        lutDescriptor.MipLevels = 1;
        lutDescriptor.Format = DXGI_FORMAT_R16G16B16A16_FLOAT;
        lutDescriptor.Usage = D3D11_USAGE_IMMUTABLE;
        lutDescriptor.BindFlags = D3D11_BIND_SHADER_RESOURCE;
        D3D11_SUBRESOURCE_DATA lutData{};
        lutData.pSysMem = lut.rgba16.data();
        lutData.SysMemPitch = lut.textureEdge * 4 * sizeof(std::uint16_t);
        lutData.SysMemSlicePitch = lutData.SysMemPitch * lut.textureEdge;
        Require(device.CreateTexture3D(&lutDescriptor, &lutData, &lutTexture), "Upload production operator LUT");
        Require(device.CreateShaderResourceView(lutTexture.Get(), nullptr, &lutView),
                "Create production operator view");
    }
};

struct OperatorBatch
{
    ComPtr<ID3D11Texture2D> input, output, staging;
    ComPtr<ID3D11ShaderResourceView> inputView;
    ComPtr<ID3D11UnorderedAccessView> outputView;

    OperatorBatch(ID3D11Device &device, std::span<const Pixel> pixels, UINT height)
    {
        input = CreateBatchTexture(device, {height, D3D11_BIND_SHADER_RESOURCE, pixels.data()});
        output = CreateBatchTexture(device, {height, D3D11_BIND_UNORDERED_ACCESS});
        staging = CreateBatchTexture(device, {height, 0, nullptr, true});
        Require(device.CreateShaderResourceView(input.Get(), nullptr, &inputView), "Create operator test input view");
        Require(device.CreateUnorderedAccessView(output.Get(), nullptr, &outputView),
                "Create operator test output view");
    }
};

ComPtr<ID3D11Buffer> CreateConstants(ID3D11Device &device, const OperatorLutDispatch &dispatch)
{
    const auto &[lut, peak, input, count, benchmark] = dispatch;
    const auto shaper = fo4hdr::OperatorLutShaperParameters(lut.algorithm, peak);
    const BatchConstants constants{kWidth,
                                   static_cast<UINT>(count),
                                   ProductionMode(lut.algorithm),
                                   shaper[0],
                                   shaper[1],
                                   static_cast<float>(peak),
                                   {shaper[2], shaper[3]}};
    D3D11_BUFFER_DESC bufferDescriptor{};
    bufferDescriptor.ByteWidth = sizeof(constants);
    bufferDescriptor.Usage = D3D11_USAGE_IMMUTABLE;
    bufferDescriptor.BindFlags = D3D11_BIND_CONSTANT_BUFFER;
    D3D11_SUBRESOURCE_DATA bufferData{&constants, 0, 0};
    ComPtr<ID3D11Buffer> buffer;
    Require(device.CreateBuffer(&bufferDescriptor, &bufferData, &buffer), "Create operator test constants");
    return buffer;
}

// spektrafilm's HDR tables, whose prints no display peak changes.
bool SharesPrints(const fo4hdr::OperatorLutLatticeRequest &request)
{
    return request.algorithm == Algorithm::spektrafilm && request.target == fo4hdr::OperatorLutTarget::hdr10;
}

// Whether two such requests bake one table, at any peaks.
bool SameTable(const fo4hdr::OperatorLutLatticeRequest &first, const fo4hdr::OperatorLutLatticeRequest &second)
{
    return first.parameters == second.parameters && first.edge == second.edge;
}

void ReadBack(ID3D11DeviceContext &context, ID3D11Texture2D &staging, std::vector<Pixel> &output)
{
    D3D11_MAPPED_SUBRESOURCE mapped{};
    Require(context.Map(&staging, 0, D3D11_MAP_READ, 0, &mapped), "Read direct production LUT sampling");
    for (std::size_t index = 0; index < output.size(); ++index) {
        const auto *row = static_cast<const std::byte *>(mapped.pData) + (index / kWidth) * mapped.RowPitch;
        output[index] = reinterpret_cast<const Pixel *>(row)[index % kWidth];
    }
    context.Unmap(&staging, 0);
}

} // namespace

struct OperatorLutBakes::Group
{
    std::once_flag once;
    fo4hdr::OperatorLutPeakCache cache;
    std::atomic<std::size_t> remaining{};
};

OperatorLutBakes::~OperatorLutBakes() = default;

OperatorLutBakes::OperatorLutBakes(std::vector<fo4hdr::OperatorLutLatticeRequest> requests, std::uint32_t threads)
    : requests_(std::move(requests)), groupOf_(requests_.size()), threads_(threads)
{
    for (std::size_t index = 0; index < requests_.size(); ++index) {
        if (!SharesPrints(requests_[index]))
            continue;
        // A request joining its neighbour's run joins the newest group.
        const bool joins = index > 0U && groupOf_[index - 1U] != nullptr &&
                           SameTable(requests_[index - 1U], requests_[index]);
        if (!joins)
            groups_.push_back(std::make_unique<Group>());
        groupOf_[index] = groups_.back().get();
        ++groupOf_[index]->remaining;
    }
}

fo4hdr::OperatorLutData OperatorLutBakes::Bake(std::size_t index, fo4hdr::OperatorLutCancellation cancellation)
{
    const auto &request = requests_[index];
    auto *group = groupOf_[index];
    const fo4hdr::OperatorLutBakeControl control{cancellation, threads_};
    if (group == nullptr)
        return fo4hdr::BuildOperatorLutAtEdge(request, control);
    std::call_once(group->once, [&] { (void)group->cache.Prepare(request, control); });
    auto lut = fo4hdr::BuildOperatorLutAtEdge(request, group->cache, control);
    // The last bake of a run has no neighbour left to share its prints with.
    if (--group->remaining == 0U)
        group->cache = {};
    return lut;
}

OperatorLutSampler::OperatorLutSampler(ID3D11Device &device, ID3D11DeviceContext &context)
    : device_(device), context_(context)
{
    const auto &bytecode = fo4hdr::generated::test::kOperatorLutCs;
    Require(device.CreateComputeShader(bytecode.data(), bytecode.size(), nullptr, &shader_),
            "Create build-time operator LUT test shader");
    D3D11_SAMPLER_DESC descriptor{};
    descriptor.Filter = D3D11_FILTER_MIN_MAG_MIP_LINEAR;
    descriptor.AddressU = D3D11_TEXTURE_ADDRESS_CLAMP;
    descriptor.AddressV = D3D11_TEXTURE_ADDRESS_CLAMP;
    descriptor.AddressW = D3D11_TEXTURE_ADDRESS_CLAMP;
    descriptor.MaxLOD = D3D11_FLOAT32_MAX;
    Require(device.CreateSamplerState(&descriptor, &sampler_), "Create production-style LUT sampler");
    const auto &sdrBytecode = fo4hdr::generated::test::kSdrOperatorLutCs;
    Require(device.CreateComputeShader(sdrBytecode.data(), sdrBytecode.size(), nullptr, &sdrShader_),
            "Create build-time SDR operator LUT test shader");
}

OperatorLutReadback OperatorLutSampler::Sample(const OperatorLutDispatch &dispatch) const
{
    const auto &[lut, peak, input, count, benchmark] = dispatch;
    const auto height = static_cast<UINT>(input.size() / kWidth);
    const OperatorBatch batch(device_, input, height);
    OperatorLutReadback readback;
    readback.output.resize(count);
    readback.uploadStart = Clock::now();
    const UploadedOperatorLut uploaded(device_, lut);
    readback.uploadEnd = Clock::now();
    const auto buffer = CreateConstants(device_, dispatch);

    ID3D11ShaderResourceView *inputPointer = batch.inputView.Get();
    ID3D11ShaderResourceView *lutPointer = uploaded.lutView.Get();
    ID3D11UnorderedAccessView *outputPointer = batch.outputView.Get();
    ID3D11Buffer *bufferPointer = buffer.Get();
    ID3D11SamplerState *samplerPointer = sampler_.Get();
    context_.CSSetShader(lut.target == fo4hdr::OperatorLutTarget::sdr ? sdrShader_.Get() : shader_.Get(), nullptr, 0);
    context_.CSSetShaderResources(0, 1, &inputPointer);
    context_.CSSetShaderResources(7, 1, &lutPointer);
    context_.CSSetSamplers(7, 1, &samplerPointer);
    context_.CSSetConstantBuffers(0, 1, &bufferPointer);
    context_.CSSetUnorderedAccessViews(0, 1, &outputPointer, nullptr);
    context_.Dispatch(kWidth / 64, height, 1);
    readback.gpuMilliseconds = benchmark ? MeasureDispatchMilliseconds(device_, context_, height) : 0.0;
    // This runner exclusively owns the device/context, not a borrowed game
    // context. Unbind before copying and before the other tests run.
    context_.ClearState();
    context_.CopyResource(batch.staging.Get(), batch.output.Get());
    ReadBack(context_, *batch.staging.Get(), readback.output);
    return readback;
}

std::size_t OperatorLutPipelineBatch(bool benchmark) noexcept
{
    return benchmark ? 1U : 2U * std::max(1U, std::thread::hardware_concurrency());
}
