# SPDX-License-Identifier: LicenseRef-FO4Isotope-GPL-3.0-or-later-with-CommonLibF4-Exceptions
[CmdletBinding()]
param(
    [ValidateSet('1.10.163', '1.10.984', '1.11.240')]
    [string[]]$Runtimes = @('1.10.163', '1.10.984', '1.11.240')
)

$ErrorActionPreference = "Stop"
$repoRoot = Split-Path (Split-Path $PSScriptRoot -Parent) -Parent
. (Join-Path $repoRoot "scripts\internal\Project.Common.ps1")

function Assert-Rejected {
    param([Parameter(Mandatory)][scriptblock]$Action, [string]$Case)
    try { & $Action } catch { return }
    throw "Runtime pinning policy accepted a forbidden case: $Case"
}

# This script has the helpers already. Loading them again took most of each of the hundreds of
# validator runs below.
function Get-ValidatorWithoutHelpers {
    $loadHelpers = '. (Join-Path $PSScriptRoot "internal/Project.Common.ps1")'
    $text = (Get-Content -LiteralPath (
        Join-Path $repoRoot 'scripts\validate-manifests.ps1') -Raw).Replace($loadHelpers, '')
    if ($text.Contains('$PSScriptRoot')) {
        throw 'validate-manifests.ps1 uses $PSScriptRoot again, which is empty in a script block.'
    }
    return [scriptblock]::Create($text)
}

function Assert-ManifestProfileRejected {
    param([string]$Fixture, [string]$Profile, [string]$Case, [scriptblock]$Mutate)
    foreach ($runtime in $Runtimes) {
        $manifestPath = Join-Path $Fixture "runtime\$runtime\manifest.json"
        $sourcePath = Join-Path $repoRoot "runtime\$runtime\manifest.json"
        $identityManifest = Get-Content -LiteralPath $sourcePath -Raw | ConvertFrom-Json
        $selectedProfile = $identityManifest
        foreach ($part in $Profile.Split('.')) { $selectedProfile = $selectedProfile.$part }
        & $Mutate $selectedProfile
        Write-Fo4HdrCanonicalUtf8Text -Path $manifestPath `
            -Text (($identityManifest | ConvertTo-Json -Depth 32).Replace("`r`n", "`n") + "`n")
        $lockPath = Join-Path $Fixture 'versions.lock.json'
        $identityLock = Get-Content (Join-Path $repoRoot 'versions.lock.json') -Raw | ConvertFrom-Json
        $identityLock.runtimes.$runtime.runtimeManifestCanonicalSha256 =
            Get-Fo4HdrCanonicalTextSha256 $manifestPath
        Write-Fo4HdrCanonicalUtf8Text -Path $lockPath `
            -Text (($identityLock | ConvertTo-Json -Depth 32).Replace("`r`n", "`n") + "`n")
        Assert-Rejected { & $validator -RepoRoot $Fixture } "$runtime $Case"
        Copy-Item -LiteralPath $sourcePath -Destination $manifestPath -Force
        Copy-Item -LiteralPath (Join-Path $repoRoot 'versions.lock.json') -Destination $lockPath -Force
    }
}

function Assert-EagerRendererKeysRejected {
    param([string]$Fixture)
    foreach ($profile in @('workshopRendererIdentity', 'containerItemRendererIdentity',
            'workbenchItemRendererIdentity')) {
        Assert-ManifestProfileRejected $Fixture "experimentalArmorUiObserver.$profile" "$profile promoted status" {
            param($key) $key.status = 'runtime-validated'
        }
        Assert-ManifestProfileRejected $Fixture "experimentalArmorUiObserver.$profile" "$profile missing storage mapping" {
            param($key) $key.PSObject.Properties.Remove('keyStorageAddressLibraryId')
        }
        Assert-ManifestProfileRejected $Fixture "experimentalArmorUiObserver.$profile" "$profile executable storage" {
            param($key) $key.keyStorageSection = '.text'
        }
        Assert-ManifestProfileRejected $Fixture "experimentalArmorUiObserver.$profile" "$profile incomplete fingerprint" {
            param($key) $key.keyInitializerExpectedBytes = @($key.keyInitializerExpectedBytes[0..37])
        }
        Assert-ManifestProfileRejected $Fixture "experimentalArmorUiObserver.$profile" "$profile addresses another key" {
            param($key) $key.keyInitializerExpectedBytes[14] = $key.keyInitializerExpectedBytes[14] -bxor 1
        }
        Assert-ManifestProfileRejected $Fixture "experimentalArmorUiObserver.$profile" "$profile reuses one mapping" {
            param($key) $key.keyInitializerAddressLibraryId = $key.keyStorageAddressLibraryId
        }
    }
}

Assert-Fo4HdrExactRuntimeFileVersion -Runtime "1.10.163" -FileVersion "1.10.163.0"
Assert-Rejected {
    Assert-Fo4HdrExactRuntimeFileVersion `
        -Runtime "1.10.163" `
        -FileVersion "1.10.1639.0"
} "prefix-near-match file version"

$locked = [pscustomobject]@{
    platform = "steam"
    exeSha256 = "a"
    f4seVersion = "0.6.23"
    f4seLoaderSha256 = "b"
    f4seRuntimeDllSha256 = "c"
    addressLibraryFile = "version-1-10-163-0.bin"
    addressLibrarySha256 = "d"
    shaderManifestSha256 = "FILL_AFTER_CAPTURE"
}
$observed = [pscustomobject]@{
    platform = "steam"
    fallout4Exe = [pscustomobject]@{ sha256 = "a" }
    f4seLoader = [pscustomobject]@{ sha256 = "b" }
    f4seRuntime = [pscustomobject]@{ version = "0.6.23"; sha256 = "c" }
    addressLibrary = [pscustomobject]@{
        file = "version-1-10-163-0.bin"; sha256 = "d"
    }
}
if (Test-Fo4HdrRuntimeIdentityChanged -LockedEntry $locked -Observation $observed) {
    throw "Identical runtime identity was reported as changed."
}
$observed.platform = "gog"
if (-not (Test-Fo4HdrRuntimeIdentityChanged -LockedEntry $locked -Observation $observed)) {
    throw "Runtime platform identity change was not detected."
}
$observed.platform = "steam"
$observed.addressLibrary.file = "version-1-10-984-0.bin"
if (-not (Test-Fo4HdrRuntimeIdentityChanged -LockedEntry $locked -Observation $observed)) {
    throw "Address Library semantic identity change was not detected."
}

$manifest = [pscustomobject]@{
    semanticStages = @()
    shaders = @()
    resourceRules = @()
}
if (Test-Fo4HdrIdentityBoundEvidencePresent -LockedEntry $locked -Manifest $manifest) {
    throw "Empty runtime evidence was reported as retained evidence."
}
$manifest | Add-Member -NotePropertyName commonlibObservation -NotePropertyValue (
    [pscustomobject]@{ status = "runtime-validated" })
if (-not (Test-Fo4HdrIdentityBoundEvidencePresent -LockedEntry $locked -Manifest $manifest)) {
    throw "CommonLib runtime evidence was not recognized as identity-bound."
}
$tempRoot = Join-Path `
    ([IO.Path]::GetTempPath()) `
    ("fo4hdr-runtime-pinning-" + [Guid]::NewGuid().ToString('N'))
try {
    $fixture = Join-Path $tempRoot "manifest-fixture"
    New-Item -ItemType Directory -Path $fixture -Force | Out-Null
    Copy-Item -LiteralPath (Join-Path $repoRoot "schemas") `
        -Destination $fixture -Recurse
    Copy-Item -LiteralPath (Join-Path $repoRoot "versions.lock.json") `
        -Destination $fixture
    $thirdPartyRoot = Join-Path $fixture "third_party"
    New-Item -ItemType Directory -Path $thirdPartyRoot | Out-Null
    Copy-Item -LiteralPath (
        Join-Path $repoRoot "third_party\xmake-source-manifest.json"
    ) -Destination $thirdPartyRoot
    foreach ($runtime in @("1.10.163", "1.10.984", "1.11.240")) {
        $runtimeRoot = Join-Path $fixture "runtime\$runtime"
        New-Item -ItemType Directory -Path $runtimeRoot | Out-Null
        Copy-Item -LiteralPath (
            Join-Path $repoRoot "runtime\$runtime\manifest.json"
        ) -Destination $runtimeRoot
    }
    $validator = Get-ValidatorWithoutHelpers
    & $validator -RepoRoot $fixture

    Assert-ManifestProfileRejected $fixture 'imageSpaceObserver' 'ImageSpace wrong CALL target' {
        param($profile) $profile.calls[0].expectedBytes[1] = $profile.calls[0].expectedBytes[1] -bxor 1
    }
    Assert-ManifestProfileRejected $fixture 'imageSpaceObserver' 'ImageSpace missing caller' {
        param($profile) $profile.calls[0].PSObject.Properties.Remove('callerAddressLibraryId')
    }

    foreach ($profile in @('hudRendererIdentity', 'flatRendererIdentity',
            'armorRendererIdentity', 'rainRendererIdentity', 'scopeRendererIdentity')) {
        Assert-ManifestProfileRejected $fixture "experimentalArmorUiObserver.$profile" "$profile promoted status" {
            param($key) $key.status = 'runtime-validated'
        }
        Assert-ManifestProfileRejected $fixture "experimentalArmorUiObserver.$profile" "$profile missing storage mapping" {
            param($key) $key.PSObject.Properties.Remove('keyStorageAddressLibraryId')
        }
        Assert-ManifestProfileRejected $fixture "experimentalArmorUiObserver.$profile" "$profile executable storage" {
            param($key) $key.keyStorageSection = '.text'
        }
        Assert-ManifestProfileRejected $fixture "experimentalArmorUiObserver.$profile" "$profile incomplete fingerprint" {
            param($key) $key.keyGetterExpectedBytes = @($key.keyGetterExpectedBytes[0..24])
        }
        Assert-ManifestProfileRejected $fixture "experimentalArmorUiObserver.$profile" "$profile addresses another key" {
            param($key)
            $displacement = $key.keyStorageReferenceOffset + 3
            $key.keyGetterExpectedBytes[$displacement] = $key.keyGetterExpectedBytes[$displacement] -bxor 1
        }
        Assert-ManifestProfileRejected $fixture "experimentalArmorUiObserver.$profile" "$profile reuses one mapping" {
            param($key) $key.keyGetterAddressLibraryId = $key.keyStorageAddressLibraryId
        }
    }

    Assert-EagerRendererKeysRejected $fixture

    Assert-ManifestProfileRejected $fixture 'nativeUiResources' 'pause allocation mode changed' {
        param($profile) $profile.mode = 0
    }
    Assert-ManifestProfileRejected $fixture 'nativeUiResources' 'pause allocation format changed' {
        param($profile) $profile.promotedFormat = 24
    }
    Assert-ManifestProfileRejected $fixture 'nativeUiResources' 'pause allocation ABI changed' {
        param($profile) $profile.abi = 'void()'
    }
    Assert-ManifestProfileRejected $fixture 'nativeUiResources' 'pause allocation missing mapping' {
        param($profile) $profile.target.PSObject.Properties.Remove('addressLibraryId')
    }
    Assert-ManifestProfileRejected $fixture 'nativeUiResources' 'pause allocation wrong CALL target' {
        param($profile) $profile.calls[0].expectedBytes[1] = $profile.calls[0].expectedBytes[1] -bxor 1
    }
    Assert-ManifestProfileRejected $fixture 'nativeUiResources' 'pause allocation duplicate CALL' {
        param($profile) $profile.calls[1].rva = $profile.calls[0].rva
    }
    Assert-ManifestProfileRejected $fixture 'nativeUiResources' 'pause allocation reversed slots' {
        param($profile) $profile.calls[0].slot = 25
    }

    Assert-ManifestProfileRejected $fixture 'lightingTargets' 'lighting registration scope changed' {
        param($profile) $profile.scope = 'dedicated-pause-blur-fp16'
    }
    Assert-ManifestProfileRejected $fixture 'lightingTargets' 'lighting registration format changed' {
        param($profile) $profile.sourceFormat = 10
    }
    Assert-ManifestProfileRejected $fixture 'lightingTargets' 'lighting registration ABI changed' {
        param($profile) $profile.abi = 'void()'
    }
    Assert-ManifestProfileRejected $fixture 'lightingTargets' 'lighting registration wrong CALL target' {
        param($profile) $profile.calls[0].expectedBytes[1] = $profile.calls[0].expectedBytes[1] -bxor 1
    }
    Assert-ManifestProfileRejected $fixture 'lightingTargets' 'lighting registration duplicate CALL' {
        param($profile) $profile.calls[1].rva = $profile.calls[0].rva
    }
    Assert-ManifestProfileRejected $fixture 'lightingTargets' 'lighting registration reversed slots' {
        param($profile) $profile.calls[0].slot = 34
    }
    Assert-ManifestProfileRejected $fixture 'lightingTargets' 'lighting registration other initializer' {
        param($profile) $profile.calls[0].callerRva = $profile.calls[0].rva
    }

    Assert-ManifestProfileRejected $fixture 'effectMaterial' 'effect material ABI changed' {
        param($profile) $profile.abi = 'void()'
    }
    Assert-ManifestProfileRejected $fixture 'effectMaterial' 'effect material missing mapping' {
        param($profile) $profile.target.PSObject.Properties.Remove('addressLibraryId')
    }
    Assert-ManifestProfileRejected $fixture 'effectMaterial' 'effect material incomplete fingerprint' {
        param($profile) $profile.target.expectedBytes = @($profile.target.expectedBytes[0..18])
    }
    Assert-ManifestProfileRejected $fixture 'effectMaterial' 'effect material code loads another offset' {
        param($profile) $profile.techniqueOffset = $profile.techniqueOffset + 8
    }

    Assert-ManifestProfileRejected $fixture 'characterLight' 'character light ABI changed' {
        param($profile) $profile.abi = 'void()'
    }
    Assert-ManifestProfileRejected $fixture 'characterLight' 'character light missing mapping' {
        param($profile) $profile.target.PSObject.Properties.Remove('addressLibraryId')
    }
    Assert-ManifestProfileRejected $fixture 'characterLight' 'character light incomplete fingerprint' {
        param($profile) $profile.target.expectedBytes = @($profile.target.expectedBytes[0..22])
    }

    Assert-ManifestProfileRejected $fixture 'skyUpdate' 'sky update ABI changed' {
        param($profile) $profile.abi = 'void()'
    }
    Assert-ManifestProfileRejected $fixture 'skyUpdate' 'sky update missing mapping' {
        param($profile) $profile.target.PSObject.Properties.Remove('addressLibraryId')
    }
    Assert-ManifestProfileRejected $fixture 'skyUpdate' 'sky update incomplete fingerprint' {
        param($profile) $profile.target.expectedBytes = @($profile.target.expectedBytes[0..22])
    }
    Assert-ManifestProfileRejected $fixture 'skyUpdate' 'sky update code of another function' {
        param($profile) $profile.target.expectedBytes[2] = 0xC9
    }
    Assert-ManifestProfileRejected $fixture 'skyUpdate' 'sky update clouds of another size' {
        param($profile) $profile.cloudColorsOffset = $profile.cloudColorsOffset + 12
    }
    Assert-ManifestProfileRejected $fixture 'skyUpdate' 'sky update without the sun glow setting' {
        param($profile) $profile.PSObject.Properties.Remove('sunGlowSettingId')
    }

    Assert-ManifestProfileRejected $fixture 'experimentalScreenUiObserver' 'screen UI ABI changed' {
        param($profile) $profile.abi = 'void(UI*,uint32_t)'
    }
    Assert-ManifestProfileRejected $fixture 'experimentalScreenUiObserver' 'screen UI missing mapping' {
        param($profile) $profile.calls[3].PSObject.Properties.Remove('callerAddressLibraryId')
    }
    Assert-ManifestProfileRejected $fixture 'experimentalScreenUiObserver' 'screen UI wrong CALL target' {
        param($profile) $profile.calls[0].expectedBytes[1] = $profile.calls[0].expectedBytes[1] -bxor 1
    }
    Assert-ManifestProfileRejected $fixture 'experimentalScreenUiObserver' 'screen UI duplicate CALL' {
        param($profile) $profile.calls[3].rva = $profile.calls[0].rva
    }
    Assert-ManifestProfileRejected $fixture 'experimentalScreenUiObserver' 'screen UI incomplete fingerprint' {
        param($profile) $profile.target.expectedBytes = @($profile.target.expectedBytes[0..30])
    }

    Assert-ManifestProfileRejected $fixture 'sceneCompositeObserver' 'scene composite ABI changed' {
        param($profile) $profile.abi = 'void(BSRenderPass*,uint32_t)'
    }
    Assert-ManifestProfileRejected $fixture 'sceneCompositeObserver' 'scene composite missing offset' {
        param($profile) $profile.calls[0].PSObject.Properties.Remove('offset')
    }
    Assert-ManifestProfileRejected $fixture 'sceneCompositeObserver' 'scene composite zero offset' {
        param($profile) $profile.calls[0].offset = '0x0000'
    }
    Assert-ManifestProfileRejected $fixture 'sceneCompositeObserver' 'scene composite not a CALL' {
        param($profile) $profile.calls[1].expectedBytes[0] = 233
    }
    Assert-ManifestProfileRejected $fixture 'sceneCompositeObserver' 'scene composite missing CALL' {
        param($profile) $profile.calls = @($profile.calls[1])
    }
    Assert-ManifestProfileRejected $fixture 'sceneCompositeObserver' 'scene composite wrong CALL target' {
        param($profile) $profile.calls[0].expectedBytes[1] = $profile.calls[0].expectedBytes[1] -bxor 1
    }
    Assert-ManifestProfileRejected $fixture 'sceneCompositeObserver' 'scene composite duplicate CALL' {
        param($profile) $profile.calls[0] = $profile.calls[1]
    }

    Assert-ManifestProfileRejected $fixture 'nativeLutObserver' 'FXAA target missing' {
        param($profile) $profile.PSObject.Properties.Remove('fxaaTarget')
    }
    Assert-ManifestProfileRejected $fixture 'nativeLutObserver' 'FXAA target repeats the shared Render' {
        param($profile) $profile.fxaaTarget.addressLibraryId = $profile.target.addressLibraryId
    }
    Assert-ManifestProfileRejected $fixture 'nativeLutObserver' 'FXAA target at the shared RVA' {
        param($profile) $profile.fxaaTarget.rva = $profile.target.rva
    }

    $fixtureLock = Join-Path $fixture "versions.lock.json"
    $invalidLock = Get-Content -LiteralPath $fixtureLock -Raw |
        ConvertFrom-Json
    $invalidLock.runtimes.'1.10.163'.f4seLoaderSha256 = "UNVALIDATED"
    [IO.File]::WriteAllText(
        $fixtureLock,
        ($invalidLock | ConvertTo-Json -Depth 32),
        [Text.UTF8Encoding]::new($false)
    )
    Assert-Rejected {
        & $validator -RepoRoot $fixture
    } "runtime with a placeholder identity"
    Copy-Item -LiteralPath (Join-Path $repoRoot "versions.lock.json") `
        -Destination $fixtureLock -Force

    $mismatchedManifestPath = Join-Path $fixture "runtime\1.10.984\manifest.json"
    $mismatchedManifest = Get-Content -LiteralPath $mismatchedManifestPath -Raw |
        ConvertFrom-Json
    $mismatchedManifest.runtime.f4seVersion = "0.7.3"
    Write-Fo4HdrJsonFile `
        -Value $mismatchedManifest `
        -Path $mismatchedManifestPath `
        -SchemaPath (Join-Path $fixture "schemas\runtime-manifest.schema.json")
    Assert-Rejected {
        & $validator -RepoRoot $fixture
    } "runtime manifest that differs from the lock"
}
finally {
    if (Test-Path -LiteralPath $tempRoot) {
        Remove-Item -LiteralPath $tempRoot -Recurse -Force
    }
}

$savedRuntime = $env:FO4HDR_RUNTIME
try {
    # Parameter defaults bypass ValidateSet, so an unknown environment runtime reaches the script guard.
    $env:FO4HDR_RUNTIME = '0.0.0'
    $message = ''
    try {
        & (Join-Path $repoRoot 'scripts/test.ps1') -Mode debug -SkipConfigure -Scope compiled
    } catch { $message = $_.Exception.Message }
    if ($message -notlike 'Specify -Runtime or set FO4HDR_RUNTIME*') {
        throw "Compiled tests did not reject an unknown runtime before execution: $message"
    }
} finally { $env:FO4HDR_RUNTIME = $savedRuntime }

Write-Host "Runtime pinning policy regression tests passed."
