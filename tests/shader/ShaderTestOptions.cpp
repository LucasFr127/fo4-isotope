// SPDX-License-Identifier: LicenseRef-FO4Isotope-GPL-3.0-or-later-with-CommonLibF4-Exceptions

#include "ShaderTestOptions.hpp"

#include "FO4Isotope/config/HdrSettings.hpp"

#include <algorithm>
#include <array>
#include <charconv>
#include <cstddef>
#include <iostream>
#include <iterator>
#include <utility>

namespace fo4hdr::tests::gpu {

bool ShaderTestOptions::SetFlag(std::string_view argument)
{
    const std::pair<std::string_view, bool*> flags[]{
        {"--hardware", &hardware}, {"--debug-layer", &debugLayer}, {"--ae-runtime", &aeRuntime},
        {"--ng-runtime", &ngRuntime},
        {"--list", &list}, {"--armor-encoded-only", &armorEncodedOnly},
        {"--armor-encoded-benchmark", &armorEncodedBenchmark},
        {"--operator-lut-benchmark", &operatorLutBenchmark},
        {"--presentation-benchmark", &presentationBenchmark},
        {"--overlay-benchmark", &overlayBenchmark},
        {"--grade-benchmark", &gradeBenchmark}};
    const auto selected = std::ranges::find(flags, argument,
        &std::pair<std::string_view, bool*>::first);
    if (selected == std::end(flags)) return false;
    *selected->second = true;
    return true;
}
bool ShaderTestOptions::Parse(int argumentCount, char** arguments)
{
    for (int index = 1; index < argumentCount; ++index) {
        const std::string_view argument{arguments[index]};
        if (SetFlag(argument)) continue;
        if (ParseValue(argument, {arguments, static_cast<std::size_t>(argumentCount)}, index)) continue;
        std::cerr << "Usage: fo4hdr-shader-tests [--hardware [--adapter <index>]] [--debug-layer] "
                     "[--ae-runtime|--ng-runtime] "
                     "[--list|--filter <section> [--operator <ACES2|AgX|GT7|OpenDRT|spektrafilm|Sigmoid> "
                     "[--film <id>] [--print <id>]]] "
                     "[--presentation-benchmark|--overlay-benchmark|--operator-lut-benchmark|"
                     "--grade-benchmark|--armor-encoded-only|--armor-encoded-benchmark]\n";
        return false;
    }
    armorEncodedMode = armorEncodedOnly || armorEncodedBenchmark;
    return true;
}
bool ShaderTestOptions::ParseValue(std::string_view argument, std::span<char*> arguments, int& index)
{
    const std::pair<std::string_view, std::string_view*> values[]{
        {"--filter", &filter}, {"--operator", &operatorName}, {"--film", &film}, {"--print", &print},
        {"--adapter", &adapter}};
    const auto selected = std::ranges::find(values, argument,
        &std::pair<std::string_view, std::string_view*>::first);
    if (selected == std::end(values)) return false;
    if (static_cast<std::size_t>(index + 1) >= arguments.size()) return false;
    filtering = filtering || selected->second == &filter;
    *selected->second = arguments[++index];
    return true;
}
bool ShaderTestOptions::UnknownOperator() const
{
    // The names the qualification runs print.
    constexpr std::array<std::string_view, 6> names{
        "ACES2", "AgX", "GT7", "OpenDRT", "spektrafilm", "Sigmoid"};
    return !operatorName.empty() && std::ranges::find(names, operatorName) == names.end();
}
bool ShaderTestOptions::UnknownFilm() const
{
    return !film.empty() && std::ranges::find(fo4hdr::kSpektrafilmFilmIds, film) == fo4hdr::kSpektrafilmFilmIds.end();
}
bool ShaderTestOptions::UnknownPrint() const
{
    return !print.empty() &&
        std::ranges::find(fo4hdr::kSpektrafilmPrintIds, print) == fo4hdr::kSpektrafilmPrintIds.end();
}
bool ShaderTestOptions::PairWithoutSpektrafilm() const
{
    return (!film.empty() || !print.empty()) && operatorName != "spektrafilm";
}
std::optional<unsigned> ShaderTestOptions::AdapterIndex() const
{
    if (adapter.empty()) return std::nullopt;
    unsigned index{};
    const auto* end = adapter.data() + adapter.size();
    const auto [stop, error] = std::from_chars(adapter.data(), end, index);
    if (error != std::errc{} || stop != end) return std::nullopt;
    return index;
}
bool ShaderTestOptions::InvalidAdapter() const
{
    return !adapter.empty() && !AdapterIndex();
}
bool ShaderTestOptions::Benchmark() const
{
    return std::ranges::count(std::array{presentationBenchmark,
        overlayBenchmark, operatorLutBenchmark, armorEncodedBenchmark, gradeBenchmark}, true) != 0;
}
bool ShaderTestOptions::ConflictingModes() const
{
    return std::ranges::count(std::array{armorEncodedOnly,
        armorEncodedBenchmark, operatorLutBenchmark,
        presentationBenchmark, overlayBenchmark, gradeBenchmark}, true) > 1;
}
bool ShaderTestOptions::SelectionConflicts() const
{
    return (list || filtering) && (Benchmark() || armorEncodedMode);
}
bool ShaderTestOptions::ValidateModes() const
{
    const std::pair<bool, std::string_view> errors[]{
        {aeRuntime && ngRuntime, "AE and NG runtime selections are mutually exclusive.\n"},
        {ConflictingModes(), "Benchmark and armor-only modes are mutually exclusive.\n"},
        {Benchmark() && !hardware, "Benchmarks require --hardware.\n"},
        {debugLayer && Benchmark(), "Benchmarks require the debug layer disabled.\n"},
        {list && filtering, "--list and --filter are mutually exclusive.\n"},
        {SelectionConflicts(), "Selection and benchmark/armor-only modes are mutually exclusive.\n"},
        {UnknownOperator(), "--operator takes ACES2, AgX, GT7, OpenDRT, spektrafilm or Sigmoid.\n"},
        {!operatorName.empty() && !filtering, "--operator needs --filter.\n"},
        {PairWithoutSpektrafilm(), "--film and --print need --operator spektrafilm.\n"},
        {UnknownFilm(), "--film takes a spektrafilm film id.\n"},
        {UnknownPrint(), "--print takes a spektrafilm print id.\n"},
        {InvalidAdapter(), "--adapter takes a DXGI adapter index.\n"},
        {!adapter.empty() && !hardware, "--adapter needs --hardware.\n"}};
    const auto error = std::ranges::find(errors, true,
        &std::pair<bool, std::string_view>::first);
    if (error == std::end(errors)) return true;
    std::cerr << error->second;
    return false;
}

}  // namespace fo4hdr::tests::gpu
