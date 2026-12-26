# SPDX-License-Identifier: LicenseRef-FO4Isotope-GPL-3.0-or-later-with-CommonLibF4-Exceptions

Set-StrictMode -Version Latest

function Test-Fo4HdrRelocationSourceIdentity {
    param($Source, $CommonLibLock)
    return -not ($null -eq $source -or
        @($source.PSObject.Properties.Name).Count -ne 3 -or
        [string]$source.repository -ne [string]$CommonLibLock.repository -or
        [string]$source.commit -ne [string]$CommonLibLock.commit -or
        [string]$source.path -ne "include/RE/IDs.h")
}

function Assert-Fo4HdrRelocationSourceIdentity {
    param($Observation, $CommonLibLock)
    $source = $Observation.relocationSource
    if (-not (Test-Fo4HdrRelocationSourceIdentity $source $CommonLibLock)) {
        throw "CommonLib relocation source identity is invalid."
    }

}

function Get-Fo4HdrRequiredRelocationProfile {
    return @(
        [pscustomobject]@{
            Provider = "image-space-manager"
            Kind = "pointer-storage"
            Symbol = "RE::ID::ImageSpaceManager::Singleton"
        },
        [pscustomobject]@{
            Provider = "renderer-data"
            Kind = "pointer-storage"
            Symbol = "RE::ID::BSGraphics::GetRendererData"
        },
        [pscustomobject]@{
            Provider = "render-target-manager"
            Kind = "direct-object"
            Symbol = "RE::ID::BSGraphics::RenderTargetManager::Singleton"
        },
        [pscustomobject]@{
            Provider = "ui"
            Kind = "pointer-storage"
            Symbol = "RE::ID::UI::Singleton"
        },
        [pscustomobject]@{
            Provider = "ui-event-spin-lock"
            Kind = "function"
            Symbol = "RE::ID::BSSpinLock::lock"
        },
        [pscustomobject]@{
            Provider = "ui-event-memory-manager"
            Kind = "function"
            Symbol = "RE::ID::MemoryManager::Singleton"
        },
        [pscustomobject]@{
            Provider = "ui-event-memory-allocate"
            Kind = "function"
            Symbol = "RE::ID::MemoryManager::Allocate"
        },
        [pscustomobject]@{
            Provider = "ui-event-memory-deallocate"
            Kind = "function"
            Symbol = "RE::ID::MemoryManager::Deallocate"
        },
        [pscustomobject]@{
            Provider = "deferred-scene-composite"
            Kind = "function"
            Symbol = "RE::ID::DrawWorld::DeferredComposite"
        },
        [pscustomobject]@{
            Provider = "deferred-composite-render-pass"
            Kind = "function"
            Symbol = "RE::ID::BSBatchRenderer::RenderPassImmediately"
        }
    )
}

function Test-Fo4HdrRelocationRowIdentity {
    param($Row, $Identity)
    return -not (@($row.PSObject.Properties.Name).Count -ne 5 -or
        [string]$row.provider -ne $identity.Provider -or
        [string]$row.kind -ne $identity.Kind -or
        [string]$row.commonlibSymbol -ne $identity.Symbol)
}

function Assert-Fo4HdrRelocationRowIdentity {
    param($Row, $Identity)
    if (-not (Test-Fo4HdrRelocationRowIdentity $row $identity)) {
        throw "CommonLib relocation provider/symbol/kind binding is invalid."
    }
}

function Register-Fo4HdrRelocationIdentity {
    param([uint64]$Id, [uint64]$Rva, $Identity, $Seen)
    $providers = $Seen.Providers
    $symbols = $Seen.Symbols
    $ids = $Seen.Ids
    return -not ($id -eq 0 -or $rva -eq 0 -or
        -not $providers.Add($identity.Provider) -or
        -not $symbols.Add($identity.Symbol) -or
        -not $ids.Add($id))
}

function Register-Fo4HdrRelocationProfileRow {
    param($Row, $Identity, $Seen)
    Assert-Fo4HdrRelocationRowIdentity $Row $Identity
    try {
        $id = [UInt64]$row.id
        $rva = [UInt64]$row.rva
    }
    catch {
        throw "CommonLib relocation ID or RVA is invalid."
    }
    if (-not (Register-Fo4HdrRelocationIdentity $id $rva $identity $Seen)) {
        throw "CommonLib relocation profile is incomplete or duplicated."
    }
}

function Assert-Fo4HdrCommonLibRelocationProfile {
    param(
        [Parameter(Mandatory = $true)]
        [psobject]$Observation,

        [Parameter(Mandatory = $true)]
        [psobject]$CommonLibLock
    )

    Assert-Fo4HdrRelocationSourceIdentity $Observation $CommonLibLock

    $expected = @(Get-Fo4HdrRequiredRelocationProfile)
    $actual = @($Observation.relocations)
    if ($actual.Count -ne $expected.Count) {
        throw "CommonLib relocation profile must contain exactly ten rows."
    }

    $providers = [Collections.Generic.HashSet[string]]::new(
        [StringComparer]::Ordinal)
    $symbols = [Collections.Generic.HashSet[string]]::new(
        [StringComparer]::Ordinal)
    $ids = [Collections.Generic.HashSet[UInt64]]::new()
    $seen = @{Providers=$providers; Symbols=$symbols; Ids=$ids}
    for ($index = 0; $index -lt $expected.Count; ++$index) {
        $row = $actual[$index]
        $identity = $expected[$index]
        Register-Fo4HdrRelocationProfileRow $row $identity $seen
    }

    return $actual
}

function Assert-Fo4HdrImageSpaceProfile {
    param(
        [Parameter(Mandatory = $true)]
        [psobject]$Profile
    )

    Assert-Fo4HdrImageSpaceSourceIdentity $Profile

    Assert-Fo4HdrImageSpaceLayout $Profile

    Assert-Fo4HdrImageSpaceActiveFields $Profile

    return $Profile
}

function Test-Fo4HdrImageSpaceCommonLibSource {
    param($CommonLibSource, $ExpectedCommonLibPaths)
    return -not ($commonLibSource.repository -ne
            "https://github.com/Dear-Modding-FO4/commonlibf4.git" -or
        $commonLibSource.commit -ne
            "2ac026b6b31a6ef517641be081b2a7b6b585a125" -or
        (Compare-Object `
            -ReferenceObject $expectedCommonLibPaths `
            -DifferenceObject @($commonLibSource.paths) `
            -SyncWindow 0))
}

function Assert-Fo4HdrImageSpaceSourceIdentity {
    param([psobject]$Profile)
    $commonLibSource = $Profile.sources.commonlib
    $expectedCommonLibPaths = @(
        "include/RE/I/ImageSpaceManager.h",
        "include/RE/I/ImageSpaceBaseData.h",
        "include/RE/I/ImageSpaceData.h",
        "include/RE/I/ImageSpaceEffect.h",
        "include/RE/I/ImageSpaceLUTData.h",
        "include/RE/N/NiTArray.h"
    )
    if (-not (Test-Fo4HdrImageSpaceCommonLibSource $commonLibSource $expectedCommonLibPaths)) {
        throw "Image-space semantic source identity is invalid."
    }

}

function Assert-Fo4HdrImageSpaceLayoutSection {
    param($Layout, [string]$SectionName, $ExpectedSection)
    $sectionProperty = $Layout.PSObject.Properties[$sectionName]
    if ($null -eq $sectionProperty) {
        throw "Image-space structural layout is incomplete."
    }
    $section = $sectionProperty.Value
    $actualNames = @($section.PSObject.Properties.Name)
    if ($actualNames.Count -ne $expectedSection.Count -or
        (Compare-Object `
            -ReferenceObject @($expectedSection.Keys) `
            -DifferenceObject $actualNames `
            -SyncWindow 0)) {
        throw "Image-space structural layout is incomplete."
    }
    foreach ($propertyName in $expectedSection.Keys) {
        if ([uint64]$section.$propertyName -ne
            [uint64]$expectedSection[$propertyName]) {
            throw "Image-space structural layout is invalid."
        }
    }
}

function Assert-Fo4HdrImageSpaceLayout {
    param([psobject]$Profile)
    $expectedLayout = [ordered]@{
        primitiveArray = [ordered]@{
            size = 0x18
            dataOffset = 0x08
            capacityOffset = 0x10
            freeIndexOffset = 0x12
            sizeOffset = 0x14
        }
    }
    $actualLayoutSections = @($Profile.layout.PSObject.Properties.Name)
    if ($actualLayoutSections.Count -ne $expectedLayout.Count -or
        (Compare-Object `
            -ReferenceObject @($expectedLayout.Keys) `
            -DifferenceObject $actualLayoutSections `
            -SyncWindow 0)) {
        throw "Image-space structural layout is incomplete."
    }
    foreach ($sectionName in $expectedLayout.Keys) {
        Assert-Fo4HdrImageSpaceLayoutSection $Profile.layout $sectionName $expectedLayout[$sectionName]
    }

}

function Test-Fo4HdrImageSpaceActiveField {
    param($Field, $Expected, $ActualAlias, $ActiveFields)
    $name = [string]$Field.field
    return -not ($activeFields.ContainsKey($name) -or
        $actualAlias -ne $expected.xeditAlias)
}

function Register-Fo4HdrImageSpaceActiveField {
    param($Field, $ExpectedFields, $ActiveFields)
    $name = [string]$field.field
    if (-not $expectedFields.Contains($name)) {
        throw "Image-space active-data semantics are invalid."
    }
    $expected = $expectedFields[$name]
    $actualAlias = if ($null -eq $field.PSObject.Properties["xeditAlias"]) {
        $null
    } else {
        [string]$field.xeditAlias
    }
    if (-not (Test-Fo4HdrImageSpaceActiveField $field $expected $actualAlias $activeFields)) {
        throw "Image-space active-data semantics are invalid."
    }
    $activeFields[$name] = $true
}

function Assert-Fo4HdrImageSpaceActiveFields {
    param([psobject]$Profile)
    $expectedFields = [ordered]@{
        "eyeAdaptSpeed" = @{ xeditAlias = $null }
        "bloomBlurRadius" = @{ xeditAlias = "Tonemap E" }
        "bloomThreshold" = @{ xeditAlias = $null }
        "bloomScale" = @{ xeditAlias = $null }
        "receiveBloomThreshold" = @{
            xeditAlias = "Auto Exposure Max"
        }
        "white" = @{ xeditAlias = "Auto Exposure Min" }
        "sunlightScale" = @{ xeditAlias = $null }
        "skyScale" = @{ xeditAlias = $null }
        "eyeAdaptStrength" = @{ xeditAlias = "Middle Gray" }
        "cinematicSaturation" = @{ xeditAlias = $null }
        "cinematicBrightness" = @{ xeditAlias = $null }
        "cinematicContrast" = @{ xeditAlias = $null }
    }
    if ($Profile.activeData.Count -ne $expectedFields.Count) {
        throw "Image-space active-data profile has the wrong field count."
    }
    $activeFields = @{}
    foreach ($field in $Profile.activeData) {
        Register-Fo4HdrImageSpaceActiveField $field $expectedFields $activeFields
    }
    foreach ($name in $expectedFields.Keys) {
        if (-not $activeFields.ContainsKey($name)) {
            throw "Image-space active-data semantics are incomplete."
        }
    }

}

# A five-byte rel32 CALL (E8) recorded for the expected render-target slot.
function Test-Fo4HdrRegistrationCall {
    param($Call, [int]$Slot)
    if ($Call.slot -ne $Slot) { return $false }
    return @($Call.expectedBytes).Count -eq 5 -and $Call.expectedBytes[0] -eq 232
}

# The generated RenderTargetRegistrationProfile for a registrar and its two ordered
# initializer calls, which register consecutive slots from FirstSlot.
function Get-Fo4HdrRegistrationProfileLines {
    param($Section, [string]$Prefix, [int]$FirstSlot, [string]$Failure)
    $result = @(
        "inline constexpr std::uintptr_t k$($Prefix)TargetRva = $($Section.target.rva);",
        "inline constexpr std::uint64_t k$($Prefix)TargetId = $($Section.target.addressLibraryId);",
        "inline constexpr std::array<std::uint8_t, 16> k$($Prefix)TargetBytes{{ $($Section.target.expectedBytes -join ', ') }};",
        "inline constexpr std::array<std::uintptr_t, 2> k$($Prefix)CallerRvas{{ $($Section.calls.callerRva -join ', ') }};",
        "inline constexpr std::array<std::uint64_t, 2> k$($Prefix)CallerIds{{ $($Section.calls.callerAddressLibraryId -join ', ') }};",
        "inline constexpr std::array<std::uintptr_t, 2> k$($Prefix)CallRvas{{ $($Section.calls.rva -join ', ') }};",
        "inline constexpr std::array<std::array<std::uint8_t, 5>, 2> k$($Prefix)CallBytes{{"
    )
    for ($index = 0; $index -lt 2; ++$index) {
        $call = $Section.calls[$index]
        if (-not (Test-Fo4HdrRegistrationCall $call ($FirstSlot + $index))) { throw $Failure }
        $result += "    {{ $($call.expectedBytes -join ', ') }},"
    }
    $result += '}};'
    $result += @(
        "inline constexpr RenderTargetRegistrationProfile k$($Prefix)Profile{",
        "    k$($Prefix)TargetRva, k$($Prefix)TargetId, k$($Prefix)TargetBytes,",
        "    k$($Prefix)CallerRvas, k$($Prefix)CallerIds, k$($Prefix)CallRvas, k$($Prefix)CallBytes};"
    )
    return $result
}

# The effect-material section's fixed contract. The recorded code must load the technique, MOV EAX,[RCX+disp32],
# from the recorded offset.
function Assert-Fo4HdrEffectMaterialContract {
    param($Section)
    $code = [BitConverter]::ToString([byte[]]@($Section.target.expectedBytes))
    $load = [BitConverter]::ToString([byte[]]@(0x8B, 0x81) + [BitConverter]::GetBytes([int]$Section.techniqueOffset))
    $valid = @(
        $Section.status -eq 'unvalidated'
        $Section.scope -eq 'light-effect-brightness'
        $Section.abi -eq 'void(BSEffectShader*,const BSShaderMaterial*)'
        @($Section.target.expectedBytes).Count -eq 20
        $code.Contains($load)
    )
    if ($valid -contains $false) { throw "The effect-material contract is incomplete." }
}

# The character-light section's fixed contract. The recorded code must begin by storing its two arguments,
# MOV RAX,RSP, MOV [RAX+10h],RDX and MOV [RAX+8],RCX.
function Assert-Fo4HdrCharacterLightContract {
    param($Section)
    $code = [BitConverter]::ToString([byte[]]@($Section.target.expectedBytes))
    $valid = @(
        $Section.status -eq 'unvalidated'
        $Section.scope -eq 'character-light-strengths'
        $Section.abi -eq 'void(BSDFLightShader*,BSRenderPass*)'
        @($Section.target.expectedBytes).Count -eq 24
        $code.StartsWith('48-8B-C4-48-89-50-10-48-89-48-08-')
    )
    if ($valid -contains $false) { throw "The character-light contract is incomplete." }
}

# The sky-update section's fixed contract. The recorded code must begin with a test of its second argument, the Sky,
# TEST RDX,RDX, and the clouds keep 32 colors and 32 opacities, both as floats, in front of their count.
function Assert-Fo4HdrSkyUpdateContract {
    param($Section)
    $code = [BitConverter]::ToString([byte[]]@($Section.target.expectedBytes))
    $valid = @(
        $Section.status -eq 'unvalidated'
        $Section.scope -eq 'sky-fog-and-water-colors'
        $Section.abi -eq 'void(Atmosphere*,Sky*,float)'
        @($Section.target.expectedBytes).Count -eq 24
        $code.StartsWith('48-85-D2-')
        $Section.cloudCountOffset - $Section.cloudColorsOffset -eq 32 * 4 * 4
    )
    if ($valid -contains $false) { throw "The sky-update contract is incomplete." }
}

# The lighting-target section's fixed contract; its calls are checked when their
# profile lines are generated.
function Assert-Fo4HdrLightingTargetsContract {
    param($Section)
    $expected = [ordered]@{
        status = "unvalidated"; scope = "vanilla-precision-lighting-accumulation"
        abi = "void(RenderTargetManager*,int32_t,const RenderTargetProperties*,uint8_t)"
        sourceFormat = 26; mode = 1
    }
    $complete = @($Section.calls).Count -eq 2 -and @($Section.target.expectedBytes).Count -eq 16
    foreach ($name in $expected.Keys) {
        $complete = $complete -and $Section.$name -eq $expected[$name]
    }
    if (-not $complete) { throw "The lighting-target registration contract is incomplete." }
}
