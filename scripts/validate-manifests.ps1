# SPDX-License-Identifier: LicenseRef-FO4Isotope-GPL-3.0-or-later-with-CommonLibF4-Exceptions
[CmdletBinding()]
param(
    [string]$RepoRoot
)

$ErrorActionPreference = "Stop"
. (Join-Path $PSScriptRoot "internal/Project.Common.ps1")

function Get-NativeRendererKeyStorage {
    param([long]$Getter, [byte[]]$Bytes, [int]$Offset)
    if ($offset -lt 0 -or $offset + 7 -gt $bytes.Count) {
        throw 'Native renderer key reference lies outside its fingerprint.'
    }
    $opcode = @($bytes[$offset], $bytes[$offset + 1], ($bytes[$offset + 2] -band 0xC7))
    if (($opcode -join ',') -ne '72,141,5') {
        throw 'Native renderer key getter requires a RIP-relative canonical-storage instruction.'
    }
    return $getter + $offset + 7 + [BitConverter]::ToInt32($bytes, $offset + 3)
}

function Assert-NativeRendererKeyRelationship {
    param([Parameter(Mandatory)]$Identity)
    $getter = [Convert]::ToInt64($Identity.keyGetterRva.Substring(2), 16)
    $storage = [Convert]::ToInt64($Identity.keyStorageRva.Substring(2), 16)
    if ($Identity.keyStorageAddressLibraryId -eq $Identity.keyGetterAddressLibraryId) {
        throw 'Native renderer key storage and getter require distinct mappings.'
    }
    $referencedStorage = Get-NativeRendererKeyStorage $getter `
        ([byte[]]@($Identity.keyGetterExpectedBytes)) ([int]$Identity.keyStorageReferenceOffset)
    if ($referencedStorage -ne $storage) {
        throw 'Native renderer key getter does not address its canonical pooled-key storage.'
    }
}

function Assert-EagerRendererKeyRelationship {
    param([Parameter(Mandatory)]$Identity, [Parameter(Mandatory)][string]$Name)
    $initializer = [Convert]::ToInt64($Identity.keyInitializerRva.Substring(2), 16)
    $storage = [Convert]::ToInt64($Identity.keyStorageRva.Substring(2), 16)
    $bytes = [byte[]]@($Identity.keyInitializerExpectedBytes)
    if ($Identity.keyStorageAddressLibraryId -eq $Identity.keyInitializerAddressLibraryId) {
        throw "$Name renderer key storage and initializer require distinct mappings."
    }
    if (($bytes[11..13] -join ',') -ne '72,141,13') {
        throw "$Name renderer key initializer requires a RIP-relative canonical-storage instruction."
    }
    if ($initializer + 18 + [BitConverter]::ToInt32($bytes, 14) -ne $storage) {
        throw "$Name renderer key initializer does not address its canonical pooled-key storage."
    }
}

function Assert-JsonSchemaFile {
    param($Check)
    if (-not (Test-Path $check.Json)) {
        throw "Missing JSON file: $($check.Json)"
    }
    if (-not (Test-Path $check.Schema)) {
        throw "Missing JSON schema: $($check.Schema)"
    }
    $jsonText = Get-Content $check.Json -Raw
    $valid = $jsonText | Test-Json -SchemaFile $check.Schema
    if (-not $valid) {
        throw "Schema validation failed: $($check.Json)"
    }
    Write-Host "Validated: $($check.Json)"
}

function Assert-MirrorValues {
    param([string]$Runtime, $Mirrors)
    foreach ($mirror in $mirrors.GetEnumerator()) {
        if ($mirror.Value[0] -cne $mirror.Value[1]) {
            throw (
                "Runtime $runtime manifest and lock disagree on " +
                "'$($mirror.Key)'."
            )
        }
    }
}

function Assert-RuntimeMirrors {
    param([string]$Runtime, $Manifest, $Entry, $Definition)
    $mirrors = [ordered]@{
        version = @([string]$manifest.runtime.version, "$runtime.0")
        platform = @([string]$manifest.runtime.platform, [string]$entry.platform)
        f4seVersion = @(
            [string]$manifest.runtime.f4seVersion,
            [string]$entry.f4seVersion
        )
        exeSha256 = @(
            [string]$manifest.runtime.exeSha256,
            [string]$entry.exeSha256
        )
        addressLibraryFile = @(
            [string]$manifest.runtime.addressLibraryFile,
            [string]$entry.addressLibraryFile
        )
    }
    Assert-MirrorValues $runtime $mirrors
    if ($entry.f4seVersion -cne $definition.F4SEVersion -or
        $entry.addressLibraryFile -cne $definition.AddressLibraryFile) {
        throw "Runtime $runtime lock differs from its project definition."
    }
}

function Assert-LockedRuntimeIdentity {
    param([string]$Runtime, [string]$ManifestPath, $Entry, $Definition)
    if ($entry.platform -notin @(
            $definition.AllowedPlatforms |
                ForEach-Object { $_.ToLowerInvariant() }
        )) {
        throw "Runtime $runtime has an unapproved platform '$($entry.platform)'."
    }
    if ((Get-Fo4HdrCanonicalTextSha256 $manifestPath) -cne
        [string]$entry.runtimeManifestCanonicalSha256) {
        throw "Runtime $runtime manifest canonical identity differs from the lock."
    }
}

function Test-ObserverCallRelationship {
    param($Call, [long]$Target, [hashtable]$Seen)
    $site = [Convert]::ToInt64($Call.rva.Substring(2), 16)
    $caller = [Convert]::ToInt64($Call.callerRva.Substring(2), 16)
    $bytes = [byte[]]@($Call.expectedBytes)
    if ($bytes.Count -ne 5 -or $bytes[0] -ne 232) { return $false }
    if ($site + 5 + [BitConverter]::ToInt32($bytes, 1) -ne $Target) { return $false }
    return $site -gt $caller -and -not $Seen.ContainsKey($site)
}

function Assert-ImageSpaceRuntime {
    param($Manifest)
    $imageSpaceProperty = $manifest.PSObject.Properties['imageSpaceObserver']
    if ($null -eq $imageSpaceProperty) { return }
    $imageSpace = $imageSpaceProperty.Value
    $seenCalls = @{}
    foreach ($call in $imageSpace.calls) {
        $target = [Convert]::ToInt64($imageSpace.targets[$call.targetIndex].rva.Substring(2), 16)
        if (-not (Test-ObserverCallRelationship $call $target $seenCalls)) {
            throw 'ImageSpace provenance CALL identity/target/caller relationship is invalid.'
        }
        $seenCalls[[Convert]::ToInt64($call.rva.Substring(2), 16)] = $true
    }
}

function Assert-RegistrationCallSequence {
    param($Profile, [int]$FirstSlot, [string]$Name)
    $target = [Convert]::ToInt64($profile.target.rva.Substring(2), 16)
    $seenCalls = @{}
    for ($index = 0; $index -lt 2; ++$index) {
        $call = $profile.calls[$index]
        if ($call.slot -ne ($FirstSlot + $index) -or
            -not (Test-ObserverCallRelationship $call $target $seenCalls)) {
            throw "$Name CALL order/target/caller relationship is invalid."
        }
        $seenCalls[[Convert]::ToInt64($call.rva.Substring(2), 16)] = $true
    }
}

function Assert-NativeUiResourcesRuntime {
    param($Manifest)
    $profileProperty = $Manifest.PSObject.Properties['nativeUiResources']
    if ($null -eq $profileProperty) { return }
    Assert-RegistrationCallSequence $profileProperty.Value 24 'Native pause allocation'
}

function Assert-LightingTargetsRuntime {
    param($Manifest)
    $profileProperty = $Manifest.PSObject.Properties['lightingTargets']
    if ($null -eq $profileProperty) { return }
    $lighting = $profileProperty.Value
    Assert-RegistrationCallSequence $lighting 33 'Lighting-target registration'
    # Both sections name the same registrar and initializer.
    $nativeUi = $Manifest.PSObject.Properties['nativeUiResources']
    if ($null -ne $nativeUi -and
        (Get-RegistrationAnchor $nativeUi.Value) -ne (Get-RegistrationAnchor $lighting)) {
        throw 'Lighting-target registration must share the native pause registrar and initializer.'
    }
}

# The registrar and initializer one registration section names.
function Get-RegistrationAnchor {
    param($Profile)
    return "$($Profile.target.addressLibraryId)|$($Profile.target.rva)|$($Profile.calls[0].callerRva)"
}

function Assert-EffectMaterialRuntime {
    param($Manifest)
    $profileProperty = $Manifest.PSObject.Properties['effectMaterial']
    if ($null -ne $profileProperty) { Assert-Fo4HdrEffectMaterialContract $profileProperty.Value }
}

function Assert-CharacterLightRuntime {
    param($Manifest)
    $profileProperty = $Manifest.PSObject.Properties['characterLight']
    if ($null -ne $profileProperty) { Assert-Fo4HdrCharacterLightContract $profileProperty.Value }
}

function Assert-SkyUpdateRuntime {
    param($Manifest)
    $profileProperty = $Manifest.PSObject.Properties['skyUpdate']
    if ($null -ne $profileProperty) { Assert-Fo4HdrSkyUpdateContract $profileProperty.Value }
}

function Assert-ScreenUiRuntime {
    param($Manifest)
    $profileProperty = $Manifest.PSObject.Properties['experimentalScreenUiObserver']
    if ($null -eq $profileProperty) { return }
    $profile = $profileProperty.Value
    $target = [Convert]::ToInt64($profile.target.rva.Substring(2), 16)
    $seenCalls = @{}
    foreach ($call in $profile.calls) {
        if (-not (Test-ObserverCallRelationship $call $target $seenCalls)) {
            throw 'Screen-space UI CALL identity/target/caller relationship is invalid.'
        }
        $seenCalls[[Convert]::ToInt64($call.rva.Substring(2), 16)] = $true
    }
}

# The call's target relative to its caller, whose address only pinned CommonLibF4 maps.
function Get-SceneCompositeCallTarget {
    param($Call)
    # The schema fixes the five-byte shape; the site needs an offset and a rel32 CALL opcode.
    $offset = [Convert]::ToInt64($Call.offset.Substring(2), 16)
    if ($offset -le 0 -or $Call.expectedBytes[0] -ne 232) {
        throw 'Deferred scene composite CALL offset or fingerprint is invalid.'
    }
    return $offset + 5 + [BitConverter]::ToInt32([byte[]]@($Call.expectedBytes), 1)
}

function Assert-SceneCompositeRuntime {
    param($Manifest)
    $profileProperty = $Manifest.PSObject.Properties['sceneCompositeObserver']
    if ($null -eq $profileProperty) { return }
    $first, $second = $profileProperty.Value.calls
    if ((Get-SceneCompositeCallTarget $first) -ne (Get-SceneCompositeCallTarget $second)) {
        throw 'The deferred scene composite CALLs reach different targets.'
    }
    if ([Convert]::ToInt64($first.offset.Substring(2), 16) -ge [Convert]::ToInt64($second.offset.Substring(2), 16)) {
        throw 'The deferred scene composite CALLs are repeated or out of order.'
    }
}

function Assert-NativeLutRuntime {
    param($Manifest)
    # FXAA overrides the shared image-space Render, so its target is a different function.
    $lut = $Manifest.nativeLutObserver
    $sharedId = $lut.fxaaTarget.addressLibraryId -eq $lut.target.addressLibraryId
    if ($sharedId -or $lut.fxaaTarget.rva -eq $lut.target.rva) {
        throw 'The FXAA Render target repeats the shared image-space Render.'
    }
}

function Assert-ArmorUiContract {
    param([string]$Runtime, $Armor)
    $validStatus = $armor.status -eq 'unvalidated' -and
        $armor.scope -eq 'power-armor-encoded-peak-composition'
    if (-not $validStatus) {
        throw 'Armor observer status or scope is invalid.'
    }
    $expectedCalls = if ($runtime -eq '1.10.163') { 2 } else { 1 }
    if (@($armor.calls).Count -ne $expectedCalls) {
        throw 'Armor observer call count differs from the qualified runtime boundary.'
    }
}

function Assert-ArmorUiRuntime {
    param([string]$Runtime, $Manifest)
    $armorProperty = $manifest.PSObject.Properties['experimentalArmorUiObserver']
    if ($null -eq $armorProperty) { return }
    $armor = $armorProperty.Value
    Assert-ArmorUiContract $runtime $armor
    Assert-NativeRendererKeyRelationship $armor.hudRendererIdentity
    Assert-NativeRendererKeyRelationship $armor.flatRendererIdentity
    Assert-NativeRendererKeyRelationship $armor.armorRendererIdentity
    Assert-NativeRendererKeyRelationship $armor.rainRendererIdentity
    Assert-NativeRendererKeyRelationship $armor.scopeRendererIdentity
    Assert-EagerRendererKeyRelationship $armor.workshopRendererIdentity 'Workshop'
    Assert-EagerRendererKeyRelationship $armor.containerItemRendererIdentity 'Container item'
    Assert-EagerRendererKeyRelationship $armor.workbenchItemRendererIdentity 'Workbench item'
    $target = [Convert]::ToInt64($armor.target.rva.Substring(2), 16)
    $seenCalls = @{}
    foreach ($call in $armor.calls) {
        if (-not (Test-ObserverCallRelationship $call $target $seenCalls)) {
            throw 'Armor observer CALL identity/target/caller relationship is invalid.'
        }
        $seenCalls[[Convert]::ToInt64($call.rva.Substring(2), 16)] = $true
    }
}

$repoRoot = if ($RepoRoot) {
    [IO.Path]::GetFullPath($RepoRoot)
} else {
    Get-Fo4HdrRepoRoot
}
if (-not (Test-Path -LiteralPath $repoRoot -PathType Container)) {
    throw "Repository root does not exist: $repoRoot"
}
$checks = @(
    @{
        Json = Join-Path $repoRoot "versions.lock.json"
        Schema = Join-Path $repoRoot "schemas\versions-lock.schema.json"
    },
    @{
        Json = Join-Path $repoRoot "third_party\xmake-source-manifest.json"
        Schema = Join-Path $repoRoot "schemas\xmake-source-manifest.schema.json"
    }
)

foreach ($runtime in @(
    "1.10.163",
    "1.10.984",
    "1.11.240"
)) {
    $checks += @{
        Json = Join-Path $repoRoot "runtime\$runtime\manifest.json"
        Schema = Join-Path $repoRoot "schemas\runtime-manifest.schema.json"
    }
}

foreach ($check in $checks) {
    Assert-JsonSchemaFile $check
}

$lock = Get-Content -LiteralPath (
    Join-Path $repoRoot "versions.lock.json"
) -Raw | ConvertFrom-Json
foreach ($runtime in @(
    "1.10.163",
    "1.10.984",
    "1.11.240"
)) {
    $manifestPath = Join-Path $repoRoot "runtime\$runtime\manifest.json"
    $manifest = Get-Content -LiteralPath $manifestPath -Raw |
        ConvertFrom-Json
    $entry = $lock.runtimes.$runtime
    $definition = Get-Fo4HdrRuntimeDefinition $runtime
    Assert-RuntimeMirrors $runtime $manifest $entry $definition
    Assert-LockedRuntimeIdentity $runtime $manifestPath $entry $definition
    Assert-ImageSpaceRuntime $manifest
    Assert-NativeUiResourcesRuntime $manifest
    Assert-LightingTargetsRuntime $manifest
    Assert-EffectMaterialRuntime $manifest
    Assert-CharacterLightRuntime $manifest
    Assert-SkyUpdateRuntime $manifest
    Assert-ScreenUiRuntime $manifest
    Assert-SceneCompositeRuntime $manifest
    Assert-NativeLutRuntime $manifest
    Assert-ArmorUiRuntime $runtime $manifest
}
