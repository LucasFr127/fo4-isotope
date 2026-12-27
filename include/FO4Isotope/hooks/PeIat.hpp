// SPDX-License-Identifier: LicenseRef-FO4Isotope-GPL-3.0-or-later-with-CommonLibF4-Exceptions
#pragma once

#include <cstddef>
#include <filesystem>
#include <span>
#include <string>
#include <string_view>

namespace fo4hdr {

enum class PeIatStatus
{
    success,
    invalidArgument,
    invalidDos,
    invalidNt,
    notPe32PlusAmd64,
    importsUnavailable,
    malformedImports,
    moduleNotFound,
    symbolNotFound,
    nullTarget,
    duplicateSymbol
};

struct PeIatResult
{
    PeIatStatus status{PeIatStatus::invalidArgument};
    void** slot{};
};

[[nodiscard]] PeIatResult FindPe32PlusIatSlot(
    std::span<std::byte> image,
    std::string_view importedModule,
    std::string_view importedSymbol) noexcept;

// The range of the PE32+ AMD64 image loaded at base, read from its headers
// alone, or empty. Pages inside it may be unreadable; the lookups here check
// every read and fail instead of faulting.
[[nodiscard]] std::span<std::byte> LoadedPe32PlusImage(void* base) noexcept;

// The loaded module holding address as "<file name>+0x<offset>", or the bare
// address outside every module. Only the file name is kept: a full path can name
// the user's folders in a shared log.
[[nodiscard]] std::string ModuleOffsetName(const void* address);

// Whether an aligned cell of the loaded image holds pointer; a null one never counts.
// The search ends at a page that cannot be read.
[[nodiscard]] bool ImageHoldsPointer(
    std::span<const std::byte> image, const void* pointer) noexcept;

enum class PeExportStatus
{
    found,
    notFound,
    malformed
};

// Looks up an exact export name in an image laid out by RVA. An image for
// another machine type never exports it.
[[nodiscard]] PeExportStatus FindPe32PlusExport(
    std::span<const std::byte> image, std::string_view symbol) noexcept;

enum class PluginExportScan
{
    found,
    absent,
    unknown
};

// Whether a DLL directly inside directory exports symbol, read without running
// it. A file or directory that cannot be read makes an otherwise absent result
// unknown.
[[nodiscard]] PluginExportScan ScanPluginExports(
    const std::filesystem::path& directory, std::string_view symbol) noexcept;

}  // namespace fo4hdr
