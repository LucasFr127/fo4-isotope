# SPDX-License-Identifier: LicenseRef-FO4Isotope-GPL-3.0-or-later-with-CommonLibF4-Exceptions
[CmdletBinding()]
param()

$ErrorActionPreference = 'Stop'
$repoRoot = Split-Path (Split-Path $PSScriptRoot -Parent) -Parent
$tempBase = [IO.Path]::GetFullPath([IO.Path]::GetTempPath())
$fixture = Join-Path $tempBase ('FO4Isotope-deploy-test-' + [Guid]::NewGuid().ToString('N'))
$project = Join-Path $fixture 'project'
$destination = Join-Path $fixture 'FO4Isotope-mod'
$game = Join-Path $fixture 'game'
$stage = Join-Path $project 'dist/universal/Data'
$deploy = Join-Path $project 'scripts/deploy.ps1'
function Get-DeploymentEnvironment {
    $saved = @{}
    foreach ($name in @('FO4_ROOT', 'FO4_MOD_ROOT')) {
        $saved[$name] = [Environment]::GetEnvironmentVariable($name, 'Process')
    }
    return $saved
}

$savedEnvironment = Get-DeploymentEnvironment

function Assert-DeployRejected {
    param([string]$Reason)
    try { & $deploy -Confirm:$false }
    catch {
        if ($_.Exception.Message.Contains($Reason, [StringComparison]::Ordinal)) { return }
        throw
    }
    throw "Deployment unexpectedly accepted: $Reason"
}

function Test-DeploymentRejections {
    & $deploy -WhatIf
    if ((Test-Path $destination) -or -not (Test-Path (Join-Path $project 'metadata-checked'))) {
        throw 'WhatIf must validate metadata without creating a deployment.'
    }
    $extraFile = Join-Path $stage 'unexpected.txt'
    [IO.File]::WriteAllText($extraFile, 'extra')
    Assert-DeployRejected 'Staged plugin file set is not exact.'
    Remove-Item -LiteralPath $extraFile
    New-Item -ItemType Directory -Path (Join-Path $stage 'F4SE/Plugins/FO4Isotope') -Force | Out-Null
    # The plugin generates its INI at first launch, so no INI may ship.
    foreach ($relative in @('F4SE/Plugins/FO4Isotope.ini', 'F4SE/Plugins/FO4Isotope/Default.ini',
            'F4SE/Plugins/FO4Isotope/Personal.ini', 'F4SE/Plugins/FO4Isotope/Weather.ini')) {
        $iniStage = Join-Path $stage $relative
        [IO.File]::WriteAllText($iniStage, 'must not ship')
        Assert-DeployRejected 'Staged plugin file set is not exact.'
        Remove-Item -LiteralPath $iniStage
    }
    $requiredFile = Join-Path $stage $relativeFiles[0]
    Remove-Item -LiteralPath $requiredFile
    Assert-DeployRejected 'Staged plugin file set is not exact.'
    [IO.File]::WriteAllText($requiredFile, "fixture: $($relativeFiles[0])")
    $rejection = Join-Path $project 'reject-metadata'
    [IO.File]::WriteAllText($rejection, 'reject')
    Assert-DeployRejected 'Fixture metadata rejection.'
    Remove-Item -LiteralPath $rejection
    if (Test-Path $destination) { throw 'Rejected staging created a deployment.' }

    $env:FO4_MOD_ROOT = Join-Path $project 'FO4Isotope-mod'
    Assert-DeployRejected 'Deployment destination must not be inside the repository.'
    $env:FO4_MOD_ROOT = Join-Path $game 'FO4Isotope-mod'
    Assert-DeployRejected 'Deployment destination must not be inside FO4_ROOT.'
    $env:FO4_MOD_ROOT = $destination

}

function Test-DeploymentOwnedFiles {
    New-Item -ItemType Directory -Path $destination | Out-Null
    $unrelated = Join-Path $destination 'unrelated.txt'
    $obsolete = Join-Path $destination 'obsolete.txt'
    $personal = Join-Path $destination 'F4SE/Plugins/FO4Isotope/Personal.ini'
    $default = Join-Path $destination 'F4SE/Plugins/FO4Isotope/Default.ini'
    $weather = Join-Path $destination 'F4SE/Plugins/FO4Isotope/Weather.ini'
    $settings = Join-Path $destination 'F4SE/Plugins/FO4Isotope.ini'
    New-Item -ItemType Directory -Path (Split-Path $personal) -Force | Out-Null
    [IO.File]::WriteAllText($unrelated, 'keep')
    [IO.File]::WriteAllText($obsolete, 'owned')
    [IO.File]::WriteAllText($personal, 'personal')
    [IO.File]::WriteAllText($settings, 'user settings')
    $sidecarBytes = [byte[]](0xEF, 0xBB, 0xBF, 0x23, 0x0D, 0x0A, 0xFF)
    [IO.File]::WriteAllBytes($default, $sidecarBytes)
    [IO.File]::WriteAllBytes($weather, $sidecarBytes)
    # Earlier deployments owned the shipped INI; the user's copy must survive.
    $ownedManifest = Join-Path $destination '.fo4isotope-owned-files.json'
    [IO.File]::WriteAllText($ownedManifest,
        '{"files":["obsolete.txt","F4SE\\Plugins\\FO4Isotope.ini","F4SE/Plugins/FO4Isotope/Personal.ini","F4SE\\Plugins\\FO4Isotope\\Default.ini","F4SE/Plugins/FO4Isotope/Weather.ini"]}')
    & $deploy -Confirm:$false
    Assert-PreservedDeploymentFiles
    Assert-DeployedFiles $ownedManifest
}

function Assert-PreservedDeploymentFiles {
    $unrelated = Join-Path $destination 'unrelated.txt'
    $obsolete = Join-Path $destination 'obsolete.txt'
    $personal = Join-Path $destination 'F4SE/Plugins/FO4Isotope/Personal.ini'
    $default = Join-Path $destination 'F4SE/Plugins/FO4Isotope/Default.ini'
    $weather = Join-Path $destination 'F4SE/Plugins/FO4Isotope/Weather.ini'
    $settings = Join-Path $destination 'F4SE/Plugins/FO4Isotope.ini'
    $sidecarBytes = [byte[]](0xEF, 0xBB, 0xBF, 0x23, 0x0D, 0x0A, 0xFF)
    $preserved = [IO.File]::ReadAllText($unrelated) -ceq 'keep' -and
        [IO.File]::ReadAllText($personal) -ceq 'personal' -and
        [IO.File]::ReadAllText($settings) -ceq 'user settings'
    foreach ($sidecar in @($default, $weather)) {
        $preserved = $preserved -and (Test-Path -LiteralPath $sidecar) -and
            ([Convert]::ToHexString($sidecarBytes) -ceq
                [Convert]::ToHexString([IO.File]::ReadAllBytes($sidecar)))
    }
    if ((Test-Path $obsolete) -or -not $preserved) {
        throw 'Deployment must preserve unrelated files and all retired sidecar INI bytes.'
    }
}

function Assert-DeployedFiles {
    param([string]$OwnedManifest)
    foreach ($relative in $relativeFiles) {
        if ([IO.File]::ReadAllText((Join-Path $destination $relative)) -cne "fixture: $relative") {
            throw "Deployment did not copy the expected bytes: $relative"
        }
    }
    $recordedFiles = @((Get-Content -LiteralPath $ownedManifest -Raw | ConvertFrom-Json).files |
        ForEach-Object { $_.Replace('\', '/') })
    if (Compare-Object $relativeFiles $recordedFiles) { throw 'Owned-file manifest differs from deployment.' }
}

function Remove-DeploymentFixture {
    param([hashtable]$SavedEnvironment, [string]$Fixture, [string]$TempBase)
    foreach ($entry in $savedEnvironment.GetEnumerator()) {
        [Environment]::SetEnvironmentVariable($entry.Key, $entry.Value, 'Process')
    }
    $resolved = [IO.Path]::GetFullPath($fixture)
    if (-not $resolved.StartsWith($tempBase, [StringComparison]::OrdinalIgnoreCase) -or
        (Split-Path $resolved -Leaf) -notlike 'FO4Isotope-deploy-test-*') {
        throw 'Refusing to remove an unexpected test fixture path.'
    }
    if (Test-Path -LiteralPath $resolved) { Remove-Item -LiteralPath $resolved -Recurse -Force }
}

function Test-ReleasePackage {
    $release = Join-Path $fixture 'release'
    # A relative output follows the PowerShell location, not the process directory.
    $processDirectory = [Environment]::CurrentDirectory
    Push-Location $fixture
    try {
        [Environment]::CurrentDirectory = $project
        & (Join-Path $project 'scripts/package-release.ps1') -Version '1.4.0-test' -OutputDirectory 'release'
    }
    finally {
        [Environment]::CurrentDirectory = $processDirectory
        Pop-Location
    }
    if ([IO.File]::ReadAllText((Join-Path $project 'metadata-checked')) -cne 'releasedbg') {
        throw 'Release packaging must verify the ReleaseDbg build.'
    }
    $packaged = @($relativeFiles | Where-Object { $_ -notlike '*.pdb' } | ForEach-Object { "Data/$_" })
    Assert-ZipEntries (Join-Path $release 'FO4Isotope-1.4.0-test.zip') $packaged
    Assert-ZipEntries (Join-Path $release 'FO4Isotope-1.4.0-test-symbols.zip') @('FO4Isotope.pdb')
}

function Assert-ZipEntries {
    param([string]$Path, [string[]]$Expected)
    Add-Type -AssemblyName System.IO.Compression.FileSystem
    $zip = [IO.Compression.ZipFile]::OpenRead($Path)
    try { $entries = @($zip.Entries | ForEach-Object FullName) }
    finally { $zip.Dispose() }
    $differences = @(Compare-Object $Expected $entries | ForEach-Object { "$($_.SideIndicator) $($_.InputObject)" })
    if ($differences.Count) { throw "Release archive entries differ: $Path; $($differences -join ', ')" }
}

function Copy-DeploymentScripts {
    New-Item -ItemType Directory -Path (Join-Path $project 'scripts/internal'), $game -Force | Out-Null
    # The staged notices follow the public LICENSES directory.
    New-Item -ItemType Directory -Path (Join-Path $project 'LICENSES') -Force | Out-Null
    foreach ($license in @('CC-BY-SA-4.0.txt', 'MIT.txt')) {
        [IO.File]::WriteAllText((Join-Path $project "LICENSES/$license"), $license)
    }
    foreach ($script in @('deploy.ps1', 'package-release.ps1', 'internal/Project.Common.ps1', 'internal/Project.Process.ps1',
        'internal/Project.Toolchain.ps1', 'internal/Project.Runtime.ps1', 'internal/Project.Runtime.Binary.ps1',
        'internal/Project.Runtime.Profiles.ps1', 'internal/Project.Files.ps1',
        'internal/Project.Source.ps1')) {
        Copy-Item -LiteralPath (Join-Path $repoRoot "scripts/$script") -Destination (Join-Path $project "scripts/$script")
    }
}

function Write-RuntimeValidationStub {
    # Game/PE/toolchain checks are stubbed; cleanup, stage validation and copying use the real scripts.
    # Deployment must not depend on the exact-hash runtime audit.
    [IO.File]::WriteAllText((Join-Path $project 'scripts/validate-runtime.ps1'),
        "throw 'Deployment ran the exact-hash runtime audit.'")
}

function Write-MetadataValidationStub {
    [IO.File]::WriteAllText((Join-Path $project 'scripts/verify-plugin-metadata.ps1'), @"
param([string]`$Mode, [switch]`$StageOnly)
if (-not `$StageOnly -and `$Mode -cne 'releasedbg') { throw 'Expected stage-only or ReleaseDbg metadata verification.' }
if (Test-Path (Join-Path `$PSScriptRoot '../reject-metadata')) { throw 'Fixture metadata rejection.' }
[IO.File]::WriteAllText((Join-Path `$PSScriptRoot '../metadata-checked'), `$(if (`$StageOnly) { 'stage' } else { `$Mode }))
"@)
}

function Initialize-DeploymentStage {
    foreach ($relative in $relativeFiles) {
        $file = Join-Path $stage $relative
        New-Item -ItemType Directory -Path (Split-Path $file) -Force | Out-Null
        [IO.File]::WriteAllText($file, "fixture: $relative")
    }
}

$relativeFiles = @(
    'F4SE/Plugins/FO4Isotope.dll',
    'F4SE/Plugins/FO4Isotope.pdb',
    'F4SE/Plugins/FO4Isotope/THIRD_PARTY_NOTICES.md',
    'F4SE/Plugins/FO4Isotope/COPYING.GPL-3.0-or-later',
    'F4SE/Plugins/FO4Isotope/COPYING.CommonLib-Exceptions',
    'F4SE/Plugins/FO4Isotope/LICENSES/CC-BY-SA-4.0.txt',
    'F4SE/Plugins/FO4Isotope/LICENSES/MIT.txt',
    'F4SE/Plugins/FO4Isotope/LICENSES/spektrafilm/CC-BY-SA-4.0.txt',
    'F4SE/Plugins/FO4Isotope/LICENSES/spektrafilm/SPEKTRAFILM_LICENSE.txt',
    'F4SE/Plugins/FO4Isotope/LICENSES/spektrafilm/CHANGELOG.txt'
)

try {
    Copy-DeploymentScripts
    Write-RuntimeValidationStub
    Write-MetadataValidationStub
    Initialize-DeploymentStage
    $env:FO4_ROOT = $game
    $env:FO4_MOD_ROOT = $destination

    Test-DeploymentRejections
    Test-DeploymentOwnedFiles
    Test-ReleasePackage
}
finally {
    Remove-DeploymentFixture $savedEnvironment $fixture $tempBase
}
Write-Host 'Deployment staging, validation, WhatIf, owned-file and release-package tests passed.'
