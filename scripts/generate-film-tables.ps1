# SPDX-License-Identifier: LicenseRef-FO4Isotope-GPL-3.0-or-later-with-CommonLibF4-Exceptions
# Compiles the spektrafilm tone mapper's reviewed data, spektrafilm's profile JSON and
# the derived tables under third_party/spektrafilm, into C++: a header of
# shared constants, a registry header and one source file per film and paper.
[CmdletBinding()]
param(
    [string]$OutputRoot,

    [switch]$Check
)

$ErrorActionPreference = "Stop"
. (Join-Path $PSScriptRoot "internal/Project.Common.ps1")

$repoRoot = Get-Fo4HdrRepoRoot
if (-not $OutputRoot) {
    $OutputRoot = Join-Path $repoRoot "src/tonemap/film"
}
$upstream = Join-Path $repoRoot "third_party/spektrafilm/upstream/src/spektrafilm/data"
$derived = Join-Path $repoRoot "third_party/spektrafilm/derived"

# Every configuration checks the tables, which takes much longer than hashing them. A check that
# passed is repeated only after its data, its output or the scripts change.
$passedCheck = Join-Path $repoRoot "build/film-tables-check.sha256"

# Keeps the state from before the check, so an edit made during it is checked next time.
function Test-CheckPassed {
    $files = Get-ChildItem -LiteralPath $upstream, $derived, $OutputRoot, $PSCommandPath,
        (Join-Path $PSScriptRoot "internal") -Recurse -File
    $script:checkedState = ($files | Get-FileHash | ForEach-Object { "$($_.Hash) $($_.Path)" }) -join "`n"
    return (Test-Path -LiteralPath $passedCheck) -and
        [IO.File]::ReadAllText($passedCheck) -ceq $checkedState
}

if ($Check -and (Test-CheckPassed)) {
    Write-Host "Generated film tables are unchanged since their last check."
    return
}

$pin = "andreavolpato/spektrafilm@3bb2c2d2801ff68b92019cf1dbcbb133d60832bc"
# The stocks in SpektrafilmFilm's and SpektrafilmPrint's order
# (include/FO4Isotope/config/HdrSettings.hpp).
$films = @(
    "fujifilm_c200", "fujifilm_pro_400h", "fujifilm_xtra_400", "kodak_ektar_100", "kodak_gold_200",
    "kodak_ultramax_400", "kodak_portra_160", "kodak_portra_400", "kodak_portra_800",
    "kodak_portra_800_push1", "kodak_portra_800_push2", "kodak_verita_200d", "kodak_vision3_50d",
    "kodak_vision3_200t", "kodak_vision3_250d", "kodak_vision3_500t")
$prints = @(
    "kodak_ultra_endura", "kodak_endura_premier", "kodak_ektacolor_edge", "kodak_supra_endura",
    "kodak_portra_endura", "fujifilm_crystal_archive_typeii", "kodak_2383", "kodak_2393")
$enlargerIlluminant = "TH-KG3"
# Each reference illuminant's BT.709 and sRGB matrices, and each viewing
# illuminant's spectrum and output matrices, by their names in the header.
$referenceTables = @{
    "D55" = @("kRgbToXyzBt709D55", "kRgbToXyzSrgbD55")
    "T" = @("kRgbToXyzBt709T", "kRgbToXyzSrgbT")
}
$viewingTables = @{
    "D50" = @("kViewingIlluminantD50", "kXyzToBt709D50", "kXyzToBt2020D50")
    "K75P" = @("kViewingIlluminantK75P", "kXyzToBt709K75P", "kXyzToBt2020K75P")
}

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

# A stock file's tables stay inside it; the shared header's are inline.
function Format-Array([string]$Name, [string]$Type, [Collections.Generic.List[object]]$Values,
    [string]$Comment, [int]$PerLine = 6, [string]$Declaration = "inline constexpr") {
    $float = $Type -eq "float"
    $builder = [Text.StringBuilder]::new()
    if ($Comment) { [void]$builder.Append("// $Comment`n") }
    [void]$builder.Append("$Declaration std::array<$Type, $($Values.Count)> $Name{`n")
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

# A film's tc_lut as its JSON writes it, eight floats to a line. Python wrote each
# value's shortest round-trip digits, the same digits Format-Number's "R" gives,
# so the floats are the same; formatting 110592 values one by one takes seconds.
$floatToken = '-?(?:\d+\.\d+(?:[eE][-+]?\d+)?|\d+[eE][-+]?\d+)'
$tcValuesPattern = [regex]::new("^$floatToken(?:,$floatToken)*$")
$tcLineBreak = [regex]::new('((?:\S+ ){7}\S+) ')
function Format-TcLut([string]$Path, [string]$Stock, [string]$Comment, [string]$Declaration) {
    $text = [IO.File]::ReadAllText($Path)
    if (-not $text.Contains("`"stock`":`"$Stock`"") -or -not $text.Contains('"shape":[192,192,3]')) {
        throw "$Stock's tc_lut must be its own 192x192x3 table."
    }
    $key = '"values":['
    $start = $text.IndexOf($key, [StringComparison]::Ordinal)
    $end = if ($start -ge 0) { $text.IndexOf(']', $start, [StringComparison]::Ordinal) } else { -1 }
    if ($end -lt 0) { throw "$Path holds no values." }
    $values = $text.Substring($start + $key.Length, $end - $start - $key.Length)
    if (-not $tcValuesPattern.IsMatch($values)) { throw "$Path holds a value C++ cannot read as a float." }
    $tokens = $values.Split(',')
    if ($tokens.Count -ne 192 * 192 * 3) { throw "$Path holds $($tokens.Count) values, not $(192 * 192 * 3)." }
    # Eight floats to a line, the breaks put in by one regex pass.
    $lines = $tcLineBreak.Replace([string]::Join('f, ', $tokens) + 'f,', "`$1`n    ")
    return "// $Comment`n$Declaration std::array<float, $($tokens.Count)> kTcLut{`n    $lines`n};`n"
}

# A flat table of exactly $Count values.
function Get-FlatTable($Values, [int]$Count, [string]$Name) {
    $table = [Collections.Generic.List[object]]::new()
    $table.AddRange([object[]]$Values)
    if ($table.Count -ne $Count) { throw "$Name holds $($table.Count) values, not $Count." }
    return , $table
}

function Assert-Spectra($Constants) {
    $wavelengths = Get-Flat $Constants["wavelengths"] @(81) "wavelengths"
    if ([double]$wavelengths[0] -ne 380.0 -or [double]$wavelengths[80] -ne 780.0) {
        throw "Spectra must sample 380-780 nm in 5 nm steps."
    }
}

function Read-Profile([string]$Stock, [string]$Stage) {
    $profile = Read-Json (Join-Path $upstream "profiles/$Stock.json")
    $info = $profile["info"]
    if ($info["stock"] -ne $Stock) { throw "profiles/$Stock.json names another stock." }
    if ($info["type"] -ne "negative" -or $info["stage"] -ne $Stage) {
        throw "$Stock must be a negative-working $Stage profile."
    }
    return $profile
}

# The licence and attribution block every generated file carries.
function Get-DataHeader([string]$License, [string[]]$Holders, [string]$Source, [string[]]$Modified) {
    $lines = @(
        # REUSE-IgnoreStart
        "// SPDX-License-Identifier: $License"
    )
    foreach ($holder in $Holders) { $lines += "// SPDX-FileCopyrightText: $holder" }
    # REUSE-IgnoreEnd
    $lines += @(
        "// Upstream: $pin/$Source",
        "// Generated by scripts/generate-film-tables.ps1. Do not edit.",
        "//",
        "// Derived from spektrafilm by Andrea Volpato",
        "// https://github.com/andreavolpato/spektrafilm",
        "// Licensed CC BY-SA 4.0")
    $lines += $Modified | ForEach-Object { "// $_" }
    $lines += "// third_party/spektrafilm/CHANGELOG.txt lists the changes."
    return $lines
}

$constants = Read-Json (Join-Path $derived "film-constants.json")
$neutral = Read-Json (Join-Path $upstream "filters/neutral_print_filters.json")
Assert-Spectra $constants

# --- Shared constants -----------------------------------------------------------

function Format-NeutralFilters {
    $builder = [Text.StringBuilder]::new()
    [void]$builder.Append("// The neutral enlarger pack in Kodak CC C/M/Y for each film on each paper under $enlargerIlluminant,`n")
    [void]$builder.Append("// [paper][film] in the settings' order`n")
    [void]$builder.Append("inline constexpr std::array<std::array<std::array<double, 3>, $($films.Count)>, $($prints.Count)> kNeutralPrintFilters{{`n")
    foreach ($print in $prints) {
        $pack = $neutral[$print][$enlargerIlluminant]
        $rows = foreach ($film in $films) {
            if ($null -eq $pack -or -not $pack.Contains($film)) { throw "No neutral filters for $film on $print." }
            $values = (Get-Flat $pack[$film] @(3) "neutral filters") | ForEach-Object { Format-Number $_ }
            "{" + ($values -join ", ") + "}"
        }
        [void]$builder.Append("    {{").Append(($rows -join ", ")).Append("}},`n")
    }
    [void]$builder.Append("}};`n")
    return $builder.ToString()
}

$cmax = $constants["cam16ucsCmax"]
$cmax709 = Get-FlatTable $cmax["ITU-R BT.709"]["values"] (64 * 720) "The BT.709 C_max table"
$cmax2020 = Get-FlatTable $cmax["ITU-R BT.2020"]["values"] (64 * 720) "The BT.2020 C_max table"
$rgbToXyz = $constants["rgbToXyzCat16"]
$xyzToRgb = $constants["xyzToRgbCat02"]

$sharedSections = @(
    (Format-Array "kCmfs" "double" (Get-Flat $constants["cmfs"] @(81, 3) "cmfs") `
        "CIE 1931 2-degree colour-matching functions, [wavelength][x, y, z]"),
    (Format-Array "kViewingIlluminantD50" "double" (Get-Flat $constants["illuminants"]["D50"] @(81) "D50") `
        "D50, normalised to a mean of 1: the papers' viewing illuminant"),
    (Format-Array "kViewingIlluminantK75P" "double" (Get-Flat $constants["illuminants"]["K75P"] @(81) "K75P") `
        "K75P, normalised to a mean of 1: the cine print films' projection illuminant"),
    (Format-Array "kEnlargerIlluminant" "double" (Get-Flat $constants["illuminants"][$enlargerIlluminant] @(81) "TH-KG3") `
        "TH-KG3, a 3400 K blackbody through a Schott KG3 heat filter, normalised to a mean of 1"),
    (Format-Array "kScannerLevels" "double" ([Collections.Generic.List[object]]@(
        $constants["scannerLevels"]["white"], $constants["scannerLevels"]["black"])) `
        "The scanner's default white and black levels after spektrafilm's sRGB decode"),
    (Format-Array "kSrgbToSrgb" "double" (Get-Flat $constants["srgbToSrgb"] @(3, 3) "sRGB to sRGB") `
        "colour's sRGB-to-sRGB matrix, which that decode applies after the sRGB EOTF, row-major"),
    (Format-Array "kRgbToXyzBt709D55" "double" (Get-Flat $rgbToXyz["ITU-R BT.709/D55"] @(3, 3) "BT.709 to XYZ") `
        "Linear BT.709 to XYZ, CAT16-adapted to a film's D55 reference, row-major"),
    (Format-Array "kRgbToXyzSrgbD55" "double" (Get-Flat $rgbToXyz["sRGB/D55"] @(3, 3) "sRGB to XYZ") `
        "colour's sRGB matrix to XYZ, CAT16-adapted to D55: the mid-grey print reference"),
    (Format-Array "kRgbToXyzBt709T" "double" (Get-Flat $rgbToXyz["ITU-R BT.709/T"] @(3, 3) "BT.709 to XYZ, T") `
        "The same two for a tungsten film's T reference"),
    (Format-Array "kRgbToXyzSrgbT" "double" (Get-Flat $rgbToXyz["sRGB/T"] @(3, 3) "sRGB to XYZ, T")),
    (Format-Array "kXyzToBt709D50" "double" (Get-Flat $xyzToRgb["D50/ITU-R BT.709"] @(3, 3) "XYZ to BT.709") `
        "XYZ under a scan's D50 to linear BT.709 and BT.2020, CAT02, row-major"),
    (Format-Array "kXyzToBt2020D50" "double" (Get-Flat $xyzToRgb["D50/ITU-R BT.2020"] @(3, 3) "XYZ to BT.2020")),
    (Format-Array "kXyzToBt709K75P" "double" (Get-Flat $xyzToRgb["K75P/ITU-R BT.709"] @(3, 3) "XYZ to BT.709, K75P") `
        "The same two from a cine print's K75P"),
    (Format-Array "kXyzToBt2020K75P" "double" (Get-Flat $xyzToRgb["K75P/ITU-R BT.2020"] @(3, 3) "XYZ to BT.2020, K75P")),
    (Format-Array "kBt709ToXyz" "double" (Get-Flat $constants["rgbToXyz"]["ITU-R BT.709"] @(3, 3) "BT.709 RGB to XYZ") `
        "Colour's BT.709 and BT.2020 matrices at their D65 whitepoint, row-major"),
    (Format-Array "kXyzToBt709" "double" (Get-Flat $constants["xyzToRgb"]["ITU-R BT.709"] @(3, 3) "XYZ to BT.709 RGB")),
    (Format-Array "kBt2020ToXyz" "double" (Get-Flat $constants["rgbToXyz"]["ITU-R BT.2020"] @(3, 3) "BT.2020 RGB to XYZ")),
    (Format-Array "kXyzToBt2020" "double" (Get-Flat $constants["xyzToRgb"]["ITU-R BT.2020"] @(3, 3) "XYZ to BT.2020 RGB")),
    (Format-Array "kCam16WhiteXyz" "double" (Get-Flat $cmax["ITU-R BT.709"]["whiteXyz"] @(3) "white XYZ") `
        "The output spaces' D65 whitepoint XYZ at Y = 1, the CAM16 adapting white"),
    (Format-NeutralFilters),
    (Format-Array "kCmaxBt709" "float" $cmax709 "CAM16-UCS C_max for BT.709, [J'][hue]: J' 1 to 110, 720 hues from -pi" 8),
    (Format-Array "kCmaxBt2020" "float" $cmax2020 "CAM16-UCS C_max for BT.2020, [J'][hue]" 8)
)

$sharedHeader = (Get-DataHeader "CC-BY-SA-4.0 AND GPL-3.0-only AND BSD-3-Clause" `
        @("Andrea Volpato", "Colour Developers") "src/spektrafilm/data/filters/neutral_print_filters.json" @(
        "Modified by FO4Isotope: the neutral print filters sampled into C++ tables, with",
        "tables computed by spektrafilm and Colour (BSD-3-Clause, Copyright 2013 Colour",
        "Developers). The films and papers are in stocks/.")) + @(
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
)
$outputs = [ordered]@{}
$outputs["FilmData.generated.hpp"] = ($sharedHeader -join "`n") + "`n" + ($sharedSections -join "`n") +
    "`n}  // namespace fo4hdr::film::data`n"

# --- Stocks ---------------------------------------------------------------------

function Get-StockSource([string]$Stock, [string[]]$Sections, [string]$Definition, [string[]]$Header) {
    return (($Header + @(
                "",
                "#include `"../FilmData.generated.hpp`"",
                "#include `"../FilmStocks.generated.hpp`"",
                "",
                "namespace fo4hdr::film::stocks::$Stock {",
                "namespace {",
                "",
                "using data::kNan;",
                "")) -join "`n") + "`n" + ($Sections -join "`n") + "`n}  // namespace`n`n" + $Definition +
        "`n}  // namespace fo4hdr::film::stocks::$Stock`n"
}

$local = "constexpr"

function Get-FilmSource([string]$Film) {
    $profile = Read-Profile $Film "filming"
    $data = $profile["data"]
    $reference = $profile["info"]["reference_illuminant"]
    if (-not $referenceTables.ContainsKey($reference)) { throw "$Film's reference $reference has no tables." }
    $target = $profile["info"]["target_print"]
    $targetIndex = [Array]::IndexOf($prints, $target)
    if ($targetIndex -lt 0) { throw "$Film's target print $target is not compiled in." }
    $use = $profile["info"]["use"]
    $antiHalation = $profile["info"]["antihalation"]
    if ($use -notin "still", "cine" -or $antiHalation -notin "strong", "weak") {
        throw "$Film is tagged $use with $antiHalation anti-halation, which FilmStocks.hpp does not know."
    }
    $sections = @(
        (Format-Array "kLogExposure" "double" (Get-Flat $data["log_exposure"] @(256) "$Film log_exposure") `
            "log10 exposure grid of the characteristic curves" -Declaration $local),
        (Format-Array "kDensityCurves" "double" (Get-Flat $data["density_curves"] @(256, 3) "$Film density_curves") `
            "characteristic curves, [sample][channel]" -Declaration $local),
        (Format-Array "kDensityCurveLayers" "double" `
            (Get-Flat $data["density_curves_layers"] @(256, 3, 3) "$Film density_curves_layers") `
            "the curves' three emulsion sub-layers, [sample][sub-layer][channel]" -Declaration $local),
        (Format-Array "kChannelDensity" "double" (Get-Flat $data["channel_density"] @(81, 3) "$Film channel_density") `
            "dye spectral densities, [wavelength][channel]; kNan where the data sheet has none" -Declaration $local),
        (Format-Array "kBaseDensity" "double" (Get-Flat $data["base_density"] @(81) "$Film base_density") `
            "base spectral density" -Declaration $local),
        (Format-TcLut (Join-Path $derived "$Film.hanatos2025-tc-lut.json") $Film `
            "hanatos2025 film exposure per (tc, b), [x][y][channel]" $local)
    )
    $matrices = $referenceTables[$reference]
    $definition = "const NegativeStock kStock{`"$Film`", kLogExposure, kDensityCurves, kDensityCurveLayers, kChannelDensity,`n" +
        "    kBaseDensity, kTcLut, data::$($matrices[0]), data::$($matrices[1]), SpektrafilmPrint{$targetIndex},`n" +
        "    FilmUse::$use, AntiHalation::$antiHalation};`n"
    $header = Get-DataHeader "CC-BY-SA-4.0 AND GPL-3.0-only" @("Andrea Volpato") `
        "src/spektrafilm/data/profiles/$Film.json" @(
        "Modified by FO4Isotope: the $Film profile sampled into C++ tables, with",
        "its hanatos2025 table computed by spektrafilm. Its reference illuminant is $reference.",
        "Its target print is $target.")
    return Get-StockSource $Film $sections $definition $header
}

# A paper's viewing illuminant, after checking the profile is one the chain reads.
function Get-ViewingIlluminant([string]$Print, $Profile) {
    if ($Profile["data"]["density_curves_model"]["model_type"] -ne "cdfs") { throw "$Print's density model must be cdfs." }
    $info = $Profile["info"]
    if ($info["reference_illuminant"] -ne $enlargerIlluminant) { throw "$Print must be printed under $enlargerIlluminant." }
    $viewing = $info["viewing_illuminant"]
    if (-not $viewingTables.ContainsKey($viewing)) { throw "$Print's viewing illuminant $viewing has no tables." }
    return $viewing
}

function Get-PaperSource([string]$Print) {
    $profile = Read-Profile $Print "printing"
    $viewing = Get-ViewingIlluminant $Print $profile
    $data = $profile["data"]
    $model = $data["density_curves_model"]
    $sections = @(
        (Format-Array "kLogExposure" "double" (Get-Flat $data["log_exposure"] @(256) "$Print log_exposure") `
            "log10 exposure grid" -Declaration $local),
        (Format-Array "kDensityCurves" "double" (Get-Flat $data["density_curves"] @(256, 3) "$Print density_curves") `
            "sampled characteristic curves, [sample][channel]" -Declaration $local),
        (Format-Array "kCurveCenters" "double" (Get-Flat $model["centers"] @(3, 3) "$Print model centers") `
            "CDF-sum curve model, [channel][layer]" -Declaration $local),
        (Format-Array "kCurveAmplitudes" "double" (Get-Flat $model["amplitudes"] @(3, 3) "$Print model amplitudes") `
            -Declaration $local),
        (Format-Array "kCurveSigmas" "double" (Get-Flat $model["sigmas"] @(3, 3) "$Print model sigmas") `
            -Declaration $local),
        (Format-Array "kChannelDensity" "double" (Get-Flat $data["channel_density"] @(81, 3) "$Print channel_density") `
            "dye spectral densities, [wavelength][channel]; kNan where the data sheet has none" -Declaration $local),
        (Format-Array "kBaseDensity" "double" (Get-Flat $data["base_density"] @(81) "$Print base_density") `
            "base spectral density" -Declaration $local),
        (Format-Array "kLogSensitivity" "double" (Get-Flat $data["log_sensitivity"] @(81, 3) "$Print log_sensitivity") `
            "log10 spectral sensitivities, [wavelength][channel]" -Declaration $local)
    )
    $tables = $viewingTables[$viewing]
    $definition = "const PrintStock kStock{`"$Print`", kLogExposure, kDensityCurves, kCurveCenters, kCurveAmplitudes,`n" +
        "    kCurveSigmas, kChannelDensity, kBaseDensity, kLogSensitivity, data::$($tables[0]),`n" +
        "    data::$($tables[1]), data::$($tables[2])};`n"
    $header = Get-DataHeader "CC-BY-SA-4.0" @("Andrea Volpato") "src/spektrafilm/data/profiles/$Print.json" @(
        "Modified by FO4Isotope: the $Print profile sampled into C++ tables. It is",
        "viewed under $viewing.")
    return Get-StockSource $Print $sections $definition $header
}

# --- Registry -------------------------------------------------------------------

function Get-Registry {
    $registry = @(
        # REUSE-IgnoreStart
        "// SPDX-License-Identifier: LicenseRef-FO4Isotope-GPL-3.0-or-later-with-CommonLibF4-Exceptions",
        # REUSE-IgnoreEnd
        "// Generated by scripts/generate-film-tables.ps1. Do not edit.",
        "// The films and papers the spektrafilm tone mapper compiles in, one per file in",
        "// stocks/, in SpektrafilmFilm's and SpektrafilmPrint's order.",
        "#pragma once",
        "",
        "#include `"FilmStocks.hpp`"",
        "",
        "#include <array>",
        "",
        "namespace fo4hdr::film::stocks {",
        "")
    $registry += $films | ForEach-Object { "namespace $_ { extern const NegativeStock kStock; }" }
    $registry += $prints | ForEach-Object { "namespace $_ { extern const PrintStock kStock; }" }
    $registry += @(
        "",
        "inline constexpr std::array<const NegativeStock*, $($films.Count)> kNegatives{")
    $registry += ($films | ForEach-Object { "    &$_::kStock," })
    $registry += @("};", "inline constexpr std::array<const PrintStock*, $($prints.Count)> kPrints{")
    $registry += ($prints | ForEach-Object { "    &$_::kStock," })
    $registry += @("};", "", "}  // namespace fo4hdr::film::stocks", "")
    return $registry -join "`n"
}

# --- Output ---------------------------------------------------------------------

# The stocks/ files no current stock writes.
function Get-StaleStocks($Outputs) {
    $expected = @($Outputs.Keys | Where-Object { $_ -like "stocks/*" } | ForEach-Object { Split-Path $_ -Leaf })
    return @(Get-ChildItem -LiteralPath (Join-Path $OutputRoot "stocks") -Filter "*.generated.cpp" -File `
            -ErrorAction SilentlyContinue | Where-Object { $expected -notcontains $_.Name })
}

# -Check: every tracked file current, and stocks/ holds no other generated file.
function Assert-FilmTablesCurrent($Outputs) {
    foreach ($relative in $Outputs.Keys) {
        $path = Join-Path $OutputRoot $relative
        if (-not (Test-Path -LiteralPath $path -PathType Leaf)) { throw "Generated film tables are missing: $path" }
        if ((Read-Fo4HdrCanonicalUtf8Text $path) -ne $Outputs[$relative]) {
            throw "Generated film tables are stale. Run scripts/generate-film-tables.ps1."
        }
    }
    $stale = @(Get-StaleStocks $Outputs)
    if ($stale.Count -gt 0) {
        throw "Generated film tables are stale: $($stale.Name -join ', '). Run scripts/generate-film-tables.ps1."
    }
    New-Item -ItemType Directory -Force (Split-Path $passedCheck) | Out-Null
    [IO.File]::WriteAllText($passedCheck, $checkedState)
    Write-Host "Generated film tables are current."
}

# Writes every file and removes a stale stock file.
function Write-FilmTables($Outputs) {
    New-Item -ItemType Directory -Force -Path (Join-Path $OutputRoot "stocks") | Out-Null
    foreach ($relative in $Outputs.Keys) {
        Write-Fo4HdrCanonicalUtf8Text -Path (Join-Path $OutputRoot $relative) -Text $Outputs[$relative]
    }
    foreach ($stale in (Get-StaleStocks $Outputs)) { Remove-Item -LiteralPath $stale.FullName }
    Write-Host "Wrote $($Outputs.Count) film table files under $OutputRoot"
}

foreach ($film in $films) { $outputs["stocks/$film.generated.cpp"] = Get-FilmSource $film }
foreach ($print in $prints) { $outputs["stocks/$print.generated.cpp"] = Get-PaperSource $print }
$outputs["FilmStocks.generated.hpp"] = Get-Registry
if ($Check) { Assert-FilmTablesCurrent $outputs } else { Write-FilmTables $outputs }
