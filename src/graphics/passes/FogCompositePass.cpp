// SPDX-License-Identifier: LicenseRef-FO4Isotope-GPL-3.0-or-later-with-CommonLibF4-Exceptions

#include "FogCompositePass.hpp"

#include "../DrawObservation.hpp"
#include "../DxbcChecksum.hpp"
#include "../resources/ReplacementShaders.hpp"
#include "SceneLightPass.hpp"

#include <algorithm>
#include <array>
#include <bit>
#include <cstring>
#include <optional>
#include <utility>

namespace fo4hdr {
namespace {
using Microsoft::WRL::ComPtr;

constexpr GUID kFogLimitedCopy{0x5b0d3c1e, 0x2f64, 0x4c0b, {0x9d, 0x1a, 0x6e, 0x53, 0x8f, 0x27, 0xb4, 0xc9}};

// Pale walls in the sun reach a mean of about 2, so up to there the picture stays the game's.
constexpr float kFogMeanLimit{2.0F};

// A container's words: its tag, four of checksum, one, its size in bytes, the number of its chunks and where
// each lies in bytes. A chunk's: its tag, its size in bytes past these two, and for the program its version
// and its length in words from the version on, then the instructions.
constexpr std::size_t kSizeWord{6}, kChunkCountWord{7}, kFirstChunkWord{8}, kInstructionsWord{4};
constexpr std::uint32_t kContainerTag{0x43425844U}, kProgramTag{0x58454853U};

constexpr std::uint32_t kDotProduct3{16U}, kLess{49U}, kCustomData{53U}, kMoveIf{55U}, kDeclareRegisters{104U};
// The operands' kinds: a register of which one channel is written, a register read through one swizzle, and
// one or four numbers.
constexpr std::uint32_t kWrittenRegister{0x00100002U}, kWriteMask{0xF0U}, kFirstChannel{0x10U};
constexpr std::uint32_t kReadRegister{0x00100006U}, kOneNumber{0x00004001U}, kFourNumbers{0x00004002U};

// The row of the game's constants of the frame that holds the most its fog may hide.
constexpr std::uint32_t kFogLimitRow{43U};

struct Program
{
    std::size_t chunk{}, end{};
};

// Where the instruction that forms the mean ends, and the word that holds the number of registers.
struct MeanPlace
{
    std::size_t end{}, registers{};
};

[[nodiscard]] std::optional<Program> FindProgram(std::span<const std::uint32_t> words) noexcept
{
    if (words.size() < kFirstChunkWord) return std::nullopt;
    const std::array whole{words[0] == kContainerTag, words[kSizeWord] == words.size_bytes(),
        words[kChunkCountWord] <= words.size() - kFirstChunkWord};
    if (std::ranges::find(whole, false) != whole.end()) return std::nullopt;
    for (const auto offset : words.subspan(kFirstChunkWord, words[kChunkCountWord]))
    {
        const std::size_t chunk = offset / sizeof(std::uint32_t);
        if (chunk + kInstructionsWord > words.size()) return std::nullopt;
        if (words[chunk] != kProgramTag) continue;
        const std::size_t end = chunk + 2 + words[chunk + 3];
        return end <= words.size() ? std::optional{Program{chunk, end}} : std::nullopt;
    }
    return std::nullopt;
}

// Whether an instruction writes the mean of three channels to one channel of a register.
[[nodiscard]] bool FormsMean(std::span<const std::uint32_t> instruction) noexcept
{
    constexpr auto kThird = std::bit_cast<std::uint32_t>(1.0F / 3.0F);
    constexpr std::array kMean{kFourNumbers, kThird, kThird, kThird};
    if (instruction.size() != 10) return false;
    const std::array form{(instruction[0] & 0x7FFU) == kDotProduct3,
        (instruction[1] & ~kWriteMask) == kWrittenRegister, std::has_single_bit(instruction[1] & kWriteMask),
        std::ranges::equal(instruction.subspan(5, kMean.size()), kMean)};
    return std::ranges::find(form, false) == form.end();
}

// The words of the instruction at the start of the program's rest; none where that is malformed.
[[nodiscard]] std::size_t InstructionLength(std::span<const std::uint32_t> rest) noexcept
{
    const bool custom = (rest[0] & 0x7FFU) == kCustomData;
    if (custom && rest.size() < 2) return 0;
    const std::size_t length = custom ? rest[1] : rest[0] >> 24 & 0x7FU;
    return length <= rest.size() ? length : 0;
}

// Whether a program knows the game's fog. The first word on the constants of the frame declares how many rows of them
// it knows.
[[nodiscard]] bool KnowsFog(std::span<const std::uint32_t> words, const Program& program) noexcept
{
    constexpr std::array kFrameConstants{0x00208E46U, 12U};
    const auto instructions = words.subspan(program.chunk, program.end - program.chunk);
    const auto rest = std::ranges::search(instructions, kFrameConstants).end();
    return rest != instructions.end() && *rest > kFogLimitRow;
}

// The place of the only such instruction.
[[nodiscard]] std::optional<MeanPlace> FindMean(
    std::span<const std::uint32_t> words, const Program& program) noexcept
{
    MeanPlace place{};
    std::size_t means{};
    for (std::size_t at = program.chunk + kInstructionsWord; at < program.end;)
    {
        const auto length = InstructionLength(words.subspan(at, program.end - at));
        if (length == 0) return std::nullopt;
        if (words[at] == (kDeclareRegisters | 2U << 24)) place.registers = at + 1;
        const bool mean = FormsMean(words.subspan(at, length));
        at += length;
        if (!mean) continue;
        place.end = at;
        ++means;
    }
    return means == 1 && place.registers != 0 ? std::optional{place} : std::nullopt;
}

// `lt spare.x, limit, mean` and `movc mean, spare.x, limit, mean`. A minimum would turn a mean that is no
// number into the limit, and a broken pixel into a bright one.
[[nodiscard]] std::array<std::uint32_t, 16> LimitInstructions(
    std::uint32_t written, std::uint32_t mean, std::uint32_t spare) noexcept
{
    constexpr auto kLimit = std::bit_cast<std::uint32_t>(kFogMeanLimit);
    const auto channel = static_cast<std::uint32_t>(std::countr_zero((written & kWriteMask) >> 4));
    const std::uint32_t read = kReadRegister | channel * 0x55U << 4;
    return {kLess | 7U << 24, kWrittenRegister | kFirstChannel, spare, kOneNumber, kLimit, read, mean,
        kMoveIf | 9U << 24, written, mean, kReadRegister, spare, kOneNumber, kLimit, read, mean};
}

[[nodiscard]] ComPtr<ID3D11PixelShader> FogLimitedCopy(ID3D11PixelShader* composite) noexcept
{
    ComPtr<ID3D11PixelShader> limited;
    UINT size = sizeof(ID3D11PixelShader*);
    if (composite == nullptr ||
        FAILED(composite->GetPrivateData(kFogLimitedCopy, &size, limited.GetAddressOf())))
        return nullptr;
    return limited;
}

} // namespace

std::vector<std::uint32_t> LimitFogMean(std::span<const std::byte> composite)
{
    std::vector<std::uint32_t> words(composite.size() / sizeof(std::uint32_t));
    std::memcpy(words.data(), composite.data(), words.size() * sizeof(std::uint32_t));
    const auto program = FindProgram(words);
    // No shader has both but the game's composites with fog and other mods' versions of them.
    const auto place = program && KnowsFog(words, *program) ? FindMean(words, *program) : std::nullopt;
    if (!place) return {};

    // The first register past the program's own is free.
    const auto spare = words[place->registers]++;
    const auto limit = LimitInstructions(words[place->end - 9], words[place->end - 8], spare);
    constexpr auto kAddedWords = static_cast<std::uint32_t>(limit.size());
    constexpr auto kAddedBytes = static_cast<std::uint32_t>(sizeof(limit));
    words[kSizeWord] += kAddedBytes;
    words[program->chunk + 1] += kAddedBytes;
    words[program->chunk + 3] += kAddedWords;
    for (auto& offset : std::span{words}.subspan(kFirstChunkWord, words[kChunkCountWord]))
        if (offset / sizeof(std::uint32_t) > program->chunk) offset += kAddedBytes;
    words.insert(words.begin() + static_cast<std::ptrdiff_t>(place->end), limit.begin(), limit.end());
    std::ranges::copy(ComputeDxbcChecksum(std::as_bytes(std::span{words})), words.begin() + 1);
    return words;
}

void KeepFogLimitedCopy(ID3D11PixelShader* composite, ID3D11PixelShader* limited) noexcept
{
    (void)composite->SetPrivateDataInterface(kFogLimitedCopy, limited);
}

ScopedFogLimit::ScopedFogLimit(ID3D11DeviceContext* context, bool indexedTriangle) noexcept
{
    if (!indexedTriangle) return;
    ComPtr<ID3D11PixelShader> bound;
    context->PSGetShader(&bound, nullptr, nullptr);
    const auto limited = FogLimitedCopy(bound.Get());
    if (!limited || !SettingsShapePicture()) return;
    BindOriginalPixelShader(context, limited.Get());
    context_ = context;
    composite_ = std::move(bound);
    ObserveLimitedFog();
}

ScopedFogLimit::~ScopedFogLimit() noexcept
{
    if (composite_) BindOriginalPixelShader(context_, composite_.Get());
}

} // namespace fo4hdr
