# SPDX-License-Identifier: LicenseRef-FO4Isotope-GPL-3.0-or-later-with-CommonLibF4-Exceptions
[CmdletBinding()]
param(
    [ValidateSet("1.10.163", "1.10.984", "1.11.240")]
    [string]$Runtime = $(if ($env:FO4HDR_RUNTIME) { $env:FO4HDR_RUNTIME } else { "1.10.163" }),

    [ValidateSet("debug", "releasedbg")]
    [string]$Mode = "debug",

    [ValidateSet("all", "compiled", "repository")]
    [string]$Scope = "all",

    [switch]$SkipConfigure,

    [ValidateRange(1, 2147483)]
    [int]$TestTimeoutSeconds = 600,

    [ValidateSet("all", "unit", "shader")]
    [string]$Suite = "all",

    [ValidateNotNullOrEmpty()]
    [string[]]$Filter,

    [switch]$List
)

$ErrorActionPreference = "Stop"
. (Join-Path $PSScriptRoot "internal/Project.Common.ps1")

$repoRoot = Get-Fo4HdrRepoRoot
$runCompiled = $Scope -in @("all", "compiled")
$runRepository = $Scope -in @("all", "repository")

function Assert-RuntimeOption {
    if ($runCompiled -and $Runtime -notin @('1.10.163', '1.10.984', '1.11.240')) {
        throw 'Specify -Runtime or set FO4HDR_RUNTIME to a pinned runtime for compiled tests.'
    }
}

function Assert-SelectionOptions {
    $selects = $Suite -ne "all" -or $Filter -or $List
    if ($selects -and $Scope -ne "compiled") {
        throw "-Suite, -Filter and -List require -Scope compiled."
    }
    $excludesFilter = $Suite -eq "all" -or $List
    if ($Filter -and $excludesFilter) {
        throw "-Filter requires -Suite unit or shader and cannot be combined with -List."
    }
}

function Get-ExpectedConfiguration {
    param($Lock)
    return [ordered]@{
        arch = '"x64"'
        plat = '"windows"'
        toolchain = '"msvc"'
        vs_toolset = '"' + (Get-Fo4HdrMsvcToolset -Lock $Lock) + '"'
        vs_sdkver = '"' + $Lock.toolchain.observed.windowsSdk.version + '"'
        mode = '"' + $Mode + '"'
        fo4hdr_build_tests = 'true'
        commonlib_ini = 'false'
        commonlib_json = 'false'
        commonlib_toml = 'false'
        commonlib_xbyak = 'false'
    }
}

function Assert-ExistingConfiguration {
    $configurationPath = Join-Path `
        $repoRoot `
        ".xmake\windows\x64\xmake.conf"
    if (-not (Test-Path -LiteralPath $configurationPath -PathType Leaf)) {
        throw "-SkipConfigure requires an existing x64 XMake configuration."
    }
    $configuration = Get-Content -LiteralPath $configurationPath -Raw
    $lock = Get-Content (Join-Path $repoRoot "versions.lock.json") -Raw | ConvertFrom-Json
    foreach ($entry in (Get-ExpectedConfiguration $lock).GetEnumerator()) {
        $pattern = '(?m)^\s*' + [regex]::Escape($entry.Key) +
            '\s*=\s*' + [regex]::Escape($entry.Value) + '\s*,?\s*$'
        if ($configuration -notmatch $pattern) {
            throw (
                "Existing XMake configuration does not match " +
                "$($entry.Key)=$($entry.Value). Run build.ps1 for " +
                "the requested configuration before test.ps1 " +
                "-SkipConfigure."
            )
        }
    }
    Assert-Fo4HdrConfiguredMsvc -Lock $lock
}

function Initialize-TestConfiguration {
    if ($SkipConfigure) {
        Assert-ExistingConfiguration
        return
    }
    & (Join-Path $PSScriptRoot "configure.ps1") -Mode $Mode
}
function Get-TestTargets {
    switch ($Suite) {
        "unit" { "fo4hdr-tests" }
        "shader" { "fo4hdr-shader-tests" }
        "all" { "fo4hdr-tests"; "fo4hdr-shader-tests" }
    }
}

function Get-TestExecutable {
    param([string]$Target)
    $targetInfo = xmake show -t $Target --format=json
    if ($LASTEXITCODE -ne 0) { throw "Unable to inspect test target: $Target" }
    $targetFile = ($targetInfo -join "`n" | ConvertFrom-Json).targetfile
    if (-not $targetFile) { throw "Test target has no executable: $Target" }
    return [IO.Path]::GetFullPath($targetFile, $repoRoot)
}

function Get-RuntimeArguments {
    param([string]$Target)
    if ($Target -ne 'fo4hdr-shader-tests') { return @() }
    if ($Runtime -eq '1.11.240') { return @('--ae-runtime') }
    if ($Runtime -eq '1.10.984') { return @('--ng-runtime') }
    return @()
}

# Adds a step for each section a plain run includes, or lists the sections.
function Add-CompiledSections {
    param([string]$Target)
    xmake build $Target
    if ($LASTEXITCODE -ne 0) { throw "Test build failed: $Target" }
    # Launch the resolved executable directly to preserve its skip exit code.
    $executable = Get-TestExecutable $Target
    $sections = @(& $executable --list)
    if ($LASTEXITCODE -ne 0 -or -not $sections) { throw "Unable to list test sections: $Target" }
    if ($List) { return $sections }
    $selected = if ($Filter) { @($Filter) } else { @($sections -notlike '* (opt-in)') }
    foreach ($section in $selected) {
        $steps.Add(@{
            FilePath = $executable
            Arguments = @('--filter', $section) + @(Get-RuntimeArguments $Target)
            AllowSkip = $Target -eq 'fo4hdr-shader-tests'
        })
    }
}

function Add-RepositoryCheck {
    param([string]$Script, [string[]]$Arguments = @())
    $steps.Add(@{
        FilePath = $approvedPowerShell
        Arguments = @('-NoProfile', '-NonInteractive', '-File', (Join-Path $repoRoot $Script)) + $Arguments
    })
}

function Add-RepositoryChecks {
    $approvedPowerShell = Get-Fo4HdrPowerShellPath
    foreach ($pinnedRuntime in @('1.10.163', '1.10.984', '1.11.240')) {
        Add-RepositoryCheck "tests\runtime\RuntimePinning.Tests.ps1" @('-Runtimes', $pinnedRuntime)
    }
    foreach ($relativePath in @(
        "tests\runtime\AddressLibraryV0.Tests.ps1",
        "tests\license\CanonicalLicense.Tests.ps1",
        "tests\source\SourceText.Tests.ps1",
        "tests\source\StagePolicy.Tests.ps1",
        "tests\runtime\ImageSpaceProfile.Tests.ps1",
        "tests\runtime\CommonLibRelocationProfile.Tests.ps1",
        "tests\runtime\CommonLibIntegrity.Tests.ps1",
        "tests\source\PluginBoundarySource.Tests.ps1",
        "tests\source\ArchitectureLayout.Tests.ps1",
        "tests\source\SourceTree.Tests.ps1",
        "tests\source\SourceArchive.Tests.ps1",
        "tests\source\TestProcess.Tests.ps1",
        "tests\source\ToolchainPolicy.Tests.ps1",
        "tests\runtime\MonitorNativeSession.Tests.ps1"
    )) {
        Add-RepositoryCheck $relativePath
    }
    Add-RepositoryCheck "tests\source\ArchitectureLayout.Tests.ps1" @('-SelfTest')
    Add-RepositoryCheck "scripts\verify-plugin-metadata.ps1" @('-SelfTest')
    Add-RepositoryCheck "scripts\audit-f4se-project.ps1" @('-SelfTest')
    Add-RepositoryCheck "scripts\audit-f4se-project.ps1" @(
        '-Root', $repoRoot, '-FailOn', 'high', '-ReRoot', 'src/game',
        '-F4seFile', (
            "src/plugin/PluginMain.cpp," +
            "runtime/PluginVersion.cpp"
        ), '-PluginPchFile', 'src/plugin/PluginPch.hpp')
}

# The longest check and two that mostly wait start first, then the other long steps, so that
# nothing runs on alone at the end.
function Get-StepRank {
    param([hashtable]$Step)
    if ($Step.Arguments -match 'CommonLibIntegrity|TestProcess|MonitorNativeSession') { return 0 }
    $long = 'RuntimePinning|ArchitectureLayout|SourceTree|audit-f4se|tone-mapping|^operator-lut$|' +
        'shipping-pixel-shaders|scene-light|presentation-state'
    if ($Step.Arguments -match $long) { return 1 }
    return 2
}

Assert-RuntimeOption
Assert-SelectionOptions
if ($runCompiled) {
    Initialize-TestConfiguration
} elseif ($SkipConfigure) {
    throw "-SkipConfigure is unnecessary with -Scope repository."
}

$steps = [Collections.Generic.List[hashtable]]::new()
Push-Location $repoRoot
try {
    if ($runCompiled) {
        foreach ($target in Get-TestTargets) { Add-CompiledSections $target }
    }

    if ($runRepository) { Add-RepositoryChecks }

    if ($steps.Count) {
        Invoke-Fo4HdrTestSteps -Steps ($steps | Sort-Object -Stable { Get-StepRank $_ }) `
            -WorkingDirectory $repoRoot -TimeoutSeconds $TestTimeoutSeconds
    }
}
finally {
    Pop-Location
}
