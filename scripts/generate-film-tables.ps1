# SPDX-License-Identifier: LicenseRef-FO4Isotope-GPL-3.0-or-later-with-CommonLibF4-Exceptions
# Compiles the spektrafilm tone mapper's reviewed data, spektrafilm's profile JSON and
# the derived tables under third_party/spektrafilm, into one C++ header.
[CmdletBinding()]
param(
    [string]$OutputPath,

    [switch]$Check
)

$ErrorActionPreference = "Stop"
. (Join-Path $PSScriptRoot "internal/Project.Common.ps1")

$repoRoot = Get-Fo4HdrRepoRoot
if (-not $OutputPath) {
    $OutputPath = Join-Path $repoRoot "src/tonemap/film/FilmData.generated.hpp"
}
$upstream = Join-Path $repoRoot "third_party/spektrafilm/upstream/src/spektrafilm/data"
$derived = Join-Path $repoRoot "third_party/spektrafilm/derived"
$filmStock = "kodak_portra_400"
$paperStock = "kodak_portra_endura"
$enlargerIlluminant = "TH-KG3"

function Read-Json([string]$Path) {
    return Get-Content -LiteralPath $Path -Raw | ConvertFrom-Json -AsHashtable
}

$invariant = [Globalization.CultureInfo]::InvariantCulture

function Format-Number($Value, [switch]$Float) {
    if ($null -eq $Value) {
        if ($Float) { throw "Float tables hold no missing values." }
        return "kNan"
    }
    $number = [double]$Value
    if ([double]::IsNaN($number) -or [double]::IsInfinity($number)) {
        throw "Tables hold only finite numbers or JSON null."
    }
    $text = $number.ToString("R", $invariant)
    if ($text -notmatch '[.Ee]') { $text += ".0" }
    if ($Float) { return $text + "f" }
    return $text
}

# Row-major values of a nested array, checked against the expected shape.
function Get-Flat($Value, [int[]]$Shape, [string]$Name) {
    $flat = [Collections.Generic.List[object]]::new()
    function Add-Level($Item, [int]$Depth) {
        if ($Depth -eq $Shape.Count) {
            $flat.Add($Item)
            return
        }
        if ($Item -isnot [Collections.IList] -or $Item.Count -ne $Shape[$Depth]) {
            throw "$Name does not have shape $($Shape -join 'x')."
        }
        foreach ($element in $Item) { Add-Level $element ($Depth + 1) }
    }
    Add-Level $Value 0
    return $flat
}

function Format-Array([string]$Name, [string]$Type, [Collections.Generic.List[object]]$Values,
    [string]$Comment, [int]$PerLine = 6) {
    $float = $Type -eq "float"
    $builder = [Text.StringBuilder]::new()
    if ($Comment) { [void]$builder.Append("// $Comment`n") }
    [void]$builder.Append("inline constexpr std::array<$Type, $($Values.Count)> $Name{`n")
    for ($index = 0; $index -lt $Values.Count; $index += $PerLine) {
        $count = [Math]::Min($PerLine, $Values.Count - $index)
        $items = for ($offset = 0; $offset -lt $count; ++$offset) {
            Format-Number $Values[$index + $offset] -Float:$float
        }
        [void]$builder.Append("    ").Append(($items -join ", ")).Append(",`n")
    }
    [void]$builder.Append("};`n")
    return $builder.ToString()
}

# The input layouts the header's constants assume.
function Assert-FilmInputs($Paper, $Tc, $Constants) {
    if ($Paper["density_curves_model"]["model_type"] -ne "cdfs") {
        throw "The print's density model must be cdfs."
    }
    if (@($Tc["shape"]) -join "x" -ne "192x192x3") { throw "The tc_lut must be 192x192x3." }
    $wavelengths = Get-Flat $Constants["wavelengths"] @(81) "wavelengths"
    if ([double]$wavelengths[0] -ne 380.0 -or [double]$wavelengths[80] -ne 780.0) {
        throw "Spectra must sample 380-780 nm in 5 nm steps."
    }
}

# A flat table of exactly $Count values.
function Get-FlatTable($Values, [int]$Count, [string]$Name) {
    $table = [Collections.Generic.List[object]]::new()
    $table.AddRange([object[]]$Values)
    if ($table.Count -ne $Count) { throw "$Name holds $($table.Count) values, not $Count." }
    return , $table
}

$film = (Read-Json (Join-Path $upstream "profiles/$filmStock.json"))["data"]
$paper = (Read-Json (Join-Path $upstream "profiles/$paperStock.json"))["data"]
$neutral = (Read-Json (Join-Path $upstream "filters/neutral_print_filters.json"))[$paperStock][$enlargerIlluminant][$filmStock]
$tc = Read-Json (Join-Path $derived "$filmStock.hanatos2025-tc-lut.json")
$constants = Read-Json (Join-Path $derived "film-constants.json")

Assert-FilmInputs $paper $tc $constants
$model = $paper["density_curves_model"]
$tcValues = Get-FlatTable $tc["values"] (192 * 192 * 3) "The tc_lut"
$cmax = $constants["cam16ucsCmax"]
$cmax709 = Get-FlatTable $cmax["ITU-R BT.709"]["values"] (64 * 720) "The BT.709 C_max table"
$cmax2020 = Get-FlatTable $cmax["ITU-R BT.2020"]["values"] (64 * 720) "The BT.2020 C_max table"

$sections = @(
    (Format-Array "kFilmLogExposure" "double" (Get-Flat $film["log_exposure"] @(256) "film log_exposure") `
        "$filmStock log10 exposure grid of its characteristic curves"),
    (Format-Array "kFilmDensityCurves" "double" (Get-Flat $film["density_curves"] @(256, 3) "film density_curves") `
        "$filmStock characteristic curves, [sample][channel]"),
    (Format-Array "kFilmChannelDensity" "double" (Get-Flat $film["channel_density"] @(81, 3) "film channel_density") `
        "$filmStock dye spectral densities, [wavelength][channel]; kNan where the data sheet has none"),
    (Format-Array "kFilmBaseDensity" "double" (Get-Flat $film["base_density"] @(81) "film base_density") `
        "$filmStock base spectral density"),
    (Format-Array "kPaperLogExposure" "double" (Get-Flat $paper["log_exposure"] @(256) "paper log_exposure") `
        "$paperStock log10 exposure grid"),
    (Format-Array "kPaperDensityCurves" "double" (Get-Flat $paper["density_curves"] @(256, 3) "paper density_curves") `
        "$paperStock sampled characteristic curves, [sample][channel]"),
    (Format-Array "kPaperCurveCenters" "double" (Get-Flat $model["centers"] @(3, 3) "paper model centers") `
        "$paperStock CDF-sum curve model, [channel][layer]"),
    (Format-Array "kPaperCurveAmplitudes" "double" (Get-Flat $model["amplitudes"] @(3, 3) "paper model amplitudes")),
    (Format-Array "kPaperCurveSigmas" "double" (Get-Flat $model["sigmas"] @(3, 3) "paper model sigmas")),
    (Format-Array "kPaperChannelDensity" "double" (Get-Flat $paper["channel_density"] @(81, 3) "paper channel_density") `
        "$paperStock dye spectral densities, [wavelength][channel]; kNan where the data sheet has none"),
    (Format-Array "kPaperBaseDensity" "double" (Get-Flat $paper["base_density"] @(81) "paper base_density") `
        "$paperStock base spectral density"),
    (Format-Array "kPaperLogSensitivity" "double" (Get-Flat $paper["log_sensitivity"] @(81, 3) "paper log_sensitivity") `
        "$paperStock log10 spectral sensitivities, [wavelength][channel]"),
    (Format-Array "kNeutralPrintFiltersCmy" "double" (Get-Flat $neutral @(3) "neutral print filters") `
        "Neutral enlarger pack, Kodak CC C/M/Y, for $filmStock on $paperStock under $enlargerIlluminant"),
    (Format-Array "kCmfs" "double" (Get-Flat $constants["cmfs"] @(81, 3) "cmfs") `
        "CIE 1931 2-degree colour-matching functions, [wavelength][x, y, z]"),
    (Format-Array "kScanIlluminant" "double" (Get-Flat $constants["illuminants"]["D50"] @(81) "D50") `
        "D50, normalised to a mean of 1: the paper's viewing illuminant"),
    (Format-Array "kEnlargerIlluminant" "double" (Get-Flat $constants["illuminants"][$enlargerIlluminant] @(81) "TH-KG3") `
        "TH-KG3, a 3400 K blackbody through a Schott KG3 heat filter, normalised to a mean of 1"),
    (Format-Array "kScannerLevels" "double" ([Collections.Generic.List[object]]@(
        $constants["scannerLevels"]["white"], $constants["scannerLevels"]["black"])) `
        "The scanner's white and black levels after spektrafilm's sRGB decode"),
    (Format-Array "kRgbToXyzBt709D55" "double" (Get-Flat $constants["rgbToXyzCat16"]["ITU-R BT.709/D55"] @(3, 3) "BT.709 to XYZ") `
        "Linear BT.709 to XYZ, CAT16-adapted to the film's D55 reference, row-major"),
    (Format-Array "kRgbToXyzSrgbD55" "double" (Get-Flat $constants["rgbToXyzCat16"]["sRGB/D55"] @(3, 3) "sRGB to XYZ") `
        "colour's sRGB matrix to XYZ, CAT16-adapted to D55: the mid-grey print reference"),
    (Format-Array "kXyzToBt709D50" "double" (Get-Flat $constants["xyzToRgbCat02"]["D50/ITU-R BT.709"] @(3, 3) "XYZ to BT.709") `
        "XYZ under the scan's D50 to linear BT.709, CAT02, row-major"),
    (Format-Array "kXyzToBt2020D50" "double" (Get-Flat $constants["xyzToRgbCat02"]["D50/ITU-R BT.2020"] @(3, 3) "XYZ to BT.2020") `
        "XYZ under the scan's D50 to linear BT.2020, CAT02, row-major"),
    (Format-Array "kBt709ToXyz" "double" (Get-Flat $constants["rgbToXyz"]["ITU-R BT.709"] @(3, 3) "BT.709 RGB to XYZ") `
        "Colour's BT.709 and BT.2020 matrices at their D65 whitepoint, row-major"),
    (Format-Array "kXyzToBt709" "double" (Get-Flat $constants["xyzToRgb"]["ITU-R BT.709"] @(3, 3) "XYZ to BT.709 RGB")),
    (Format-Array "kBt2020ToXyz" "double" (Get-Flat $constants["rgbToXyz"]["ITU-R BT.2020"] @(3, 3) "BT.2020 RGB to XYZ")),
    (Format-Array "kXyzToBt2020" "double" (Get-Flat $constants["xyzToRgb"]["ITU-R BT.2020"] @(3, 3) "XYZ to BT.2020 RGB")),
    (Format-Array "kCam16WhiteXyz" "double" (Get-Flat $constants["cam16ucsCmax"]["ITU-R BT.709"]["whiteXyz"] @(3) "white XYZ") `
        "The output spaces' D65 whitepoint XYZ at Y = 1, the CAM16 adapting white"),
    (Format-Array "kTcLut" "float" $tcValues `
        "$filmStock hanatos2025 film exposure per (tc, b), [x][y][channel]" 8),
    (Format-Array "kCmaxBt709" "float" $cmax709 "CAM16-UCS C_max for BT.709, [J'][hue]: J' 1 to 110, 720 hues from -pi" 8),
    (Format-Array "kCmaxBt2020" "float" $cmax2020 "CAM16-UCS C_max for BT.2020, [J'][hue]" 8)
)

$header = @(
    # REUSE-IgnoreStart
    "// SPDX-License-Identifier: CC-BY-SA-4.0 AND GPL-3.0-only AND BSD-3-Clause",
    "// SPDX-FileCopyrightText: Andrea Volpato",
    "// SPDX-FileCopyrightText: Colour Developers",
    # REUSE-IgnoreEnd
    "// Upstream: andreavolpato/spektrafilm@3bb2c2d2801ff68b92019cf1dbcbb133d60832bc/src/spektrafilm/data/profiles/$filmStock.json",
    "// Generated by scripts/generate-film-tables.ps1. Do not edit.",
    "//",
    "// Derived from spektrafilm by Andrea Volpato",
    "// https://github.com/andreavolpato/spektrafilm",
    "// Licensed CC BY-SA 4.0",
    "// Modified by FO4Isotope: the $filmStock and $paperStock profiles and the",
    "// neutral print filters sampled into C++ tables, with tables computed by",
    "// spektrafilm and Colour (BSD-3-Clause, Copyright 2013 Colour Developers).",
    "// third_party/spektrafilm/CHANGELOG.txt lists the changes.",
    "#pragma once",
    "",
    "#include <array>",
    "#include <cstddef>",
    "#include <limits>",
    "",
    "namespace fo4hdr::film::data {",
    "",
    "inline constexpr double kNan = std::numeric_limits<double>::quiet_NaN();",
    "inline constexpr std::size_t kWavelengthCount{81};",
    "inline constexpr std::size_t kCurveSampleCount{256};",
    "inline constexpr std::size_t kTcLutSide{192};",
    "inline constexpr std::size_t kCmaxLightnessCount{64};",
    "inline constexpr std::size_t kCmaxHueCount{720};",
    ""
) -join "`n"
$generated = $header + "`n" + ($sections -join "`n") + "`n}  // namespace fo4hdr::film::data`n"

# -Check verifies the tracked header; otherwise it is written.
function Complete-FilmTables([string]$Path, [string]$Text, [bool]$CheckOnly) {
    if (-not $CheckOnly) {
        Write-Fo4HdrCanonicalUtf8Text -Path $Path -Text $Text
        Write-Host "Wrote $Path"
        return
    }
    if (-not (Test-Path -LiteralPath $Path -PathType Leaf)) {
        throw "Generated film tables are missing: $Path"
    }
    if ((Read-Fo4HdrCanonicalUtf8Text $Path) -ne $Text) {
        throw "Generated film tables are stale. Run scripts/generate-film-tables.ps1."
    }
    Write-Host "Generated film tables are current."
}

Complete-FilmTables $OutputPath $generated $Check.IsPresent
