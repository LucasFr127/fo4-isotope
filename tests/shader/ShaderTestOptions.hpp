// SPDX-License-Identifier: LicenseRef-FO4Isotope-GPL-3.0-or-later-with-CommonLibF4-Exceptions
#pragma once

#include <optional>
#include <span>
#include <string_view>

namespace fo4hdr::tests::gpu {

struct ShaderTestOptions
{
    bool hardware{};
    bool debugLayer{};
    bool aeRuntime{};
    bool ngRuntime{};
    bool list{};
    bool filtering{};
    bool armorEncodedOnly{};
    bool armorEncodedBenchmark{};
    bool operatorLutBenchmark{};
    bool presentationBenchmark{};
    bool overlayBenchmark{};
    bool gradeBenchmark{};
    std::string_view filter;
    // Limits the LUT qualification runs to one operator; empty runs them all.
    std::string_view operatorName;
    // A DXGI adapter index for --hardware; empty uses the driver's default.
    std::string_view adapter;
    bool armorEncodedMode{};

    bool Parse(int argumentCount, char** arguments);
    bool ValidateModes() const;
    [[nodiscard]] std::optional<unsigned> AdapterIndex() const;

private:
    bool SetFlag(std::string_view argument);
    bool ParseValue(std::string_view argument, std::span<char*> arguments, int& index);
    bool UnknownOperator() const;
    bool InvalidAdapter() const;
    bool Benchmark() const;
    bool ConflictingModes() const;
    bool SelectionConflicts() const;
};

}  // namespace fo4hdr::tests::gpu
