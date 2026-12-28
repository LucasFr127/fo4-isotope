# SPDX-License-Identifier: LicenseRef-FO4Isotope-GPL-3.0-or-later-with-CommonLibF4-Exceptions
[CmdletBinding()]
param(
    [ValidateSet("1.10.163", "1.10.984", "1.11.240")]
    [string]$Runtime = "1.10.163",

    [string]$OutputPath,

    [switch]$Check
)

$ErrorActionPreference = "Stop"
. (Join-Path $PSScriptRoot "internal/Project.Common.ps1")

$repoRoot = Get-Fo4HdrRepoRoot
$lock = Get-Content (
    Join-Path $repoRoot "versions.lock.json"
) -Raw | ConvertFrom-Json
$entry = $lock.runtimes.$Runtime
$definition = Get-Fo4HdrRuntimeDefinition $Runtime
$manifestPath =
    Join-Path $repoRoot "runtime\$Runtime\manifest.json"
$manifest = Get-Content $manifestPath -Raw | ConvertFrom-Json

$sceneComposites = @($manifest.shaders | Where-Object {
    [string]$_.name -eq "native-scene-composite"
})
if ($sceneComposites.Count -gt 1 -or
    ($Runtime -eq '1.10.163' -and $sceneComposites.Count -ne 1)) {
    throw "Runtime manifest must contain one native-scene-composite shader."
}
$sceneCompositeHashWords = @('0x00000000u', '0x00000000u', '0x00000000u', '0x00000000u')
if ($sceneComposites.Count -eq 1) {
    $sceneComposite = $sceneComposites[0]
    $sceneCompositeHash = [string]$sceneComposite.dxbcHash
    if ($sceneComposite.stage -ne "pixel" -or
        $sceneComposite.signal -ne "linear-bt709-relative" -or
        $sceneComposite.draw.kind -ne "indexed" -or
        $sceneComposite.draw.indexCount -ne 3 -or
        $sceneComposite.target.format -ne "R16G16B16A16_FLOAT" -or
        $sceneComposite.target.extent -ne "presentation" -or
        $sceneComposite.role -ne "initialize-depth-tested-scene-target" -or
        $sceneCompositeHash -notmatch '^[0-9a-f]{8}(-[0-9a-f]{8}){3}$') {
        throw "The native scene composite shader fact is incomplete or malformed."
    }
    $sceneCompositeHashWords = @($sceneCompositeHash.Split("-") | ForEach-Object {
        "0x$($_)u"
    })
}

$lateGameUiShaders = @($manifest.shaders | Where-Object {
    [string]$_.name -eq "late-game-ui-composite"
})
if ($lateGameUiShaders.Count -ne 1) {
    throw "Runtime manifest must contain one late-game-ui-composite shader."
}
$lateGameUiShader = $lateGameUiShaders[0]
$lateGameUiHash = [string]$lateGameUiShader.dxbcHash
if ($lateGameUiShader.stage -ne "pixel" -or
    $lateGameUiShader.signal -ne "straight-srgb-rgba" -or
    $lateGameUiShader.sourceTexture.format -ne "R8G8B8A8_UNORM" -or
    $lateGameUiShader.sourceTexture.extent -ne "presentation" -or
    $lateGameUiShader.role -ne "final-native-ui-composite" -or
    $lateGameUiHash -notmatch '^[0-9a-f]{8}(-[0-9a-f]{8}){3}$') {
    throw "The late-game UI shader fact is incomplete or malformed."
}
$lateGameUiHashWords = @($lateGameUiHash.Split("-") | ForEach-Object {
    "0x$($_)u"
})

$lateGameUiBackdropShaders = @($manifest.shaders | Where-Object {
    [string]$_.name -eq "late-game-ui-gamma-backdrop"
})
if ($lateGameUiBackdropShaders.Count -ne 1) {
    throw "Runtime manifest must contain one late-game-ui-gamma-backdrop shader."
}
$lateGameUiBackdropShader = $lateGameUiBackdropShaders[0]
$lateGameUiBackdropHash = [string]$lateGameUiBackdropShader.dxbcHash
if ($lateGameUiBackdropShader.stage -ne "pixel" -or
    $lateGameUiBackdropShader.signal -ne
        "sdr-display-code-rgb-with-coverage-alpha" -or
    $lateGameUiBackdropShader.draw.kind -ne "indexed" -or
    $lateGameUiBackdropShader.draw.indexCount -ne 6 -or
    $lateGameUiBackdropShader.draw.depth -ne "none" -or
    $lateGameUiBackdropShader.role -ne
        "late-native-ui-gamma-backdrop" -or
    $lateGameUiBackdropHash -notmatch '^[0-9a-f]{8}(-[0-9a-f]{8}){3}$') {
    throw "The late-game UI backdrop shader fact is incomplete or malformed."
}
$lateGameUiBackdropHashWords = @(
    $lateGameUiBackdropHash.Split("-") | ForEach-Object {
        "0x$($_)u"
    }
)

# In the order of kManifestShaders in RenderPipelineContract.hpp.
$replacedShaders = @(
    @{ Name = "sky-dome"; Signal = "linear-scene-rgb-with-8x8-dither"; Role = "sky-gradient" }
    @{ Name = "sky-dome-textured"; Signal = "linear-scene-rgb-with-8x8-dither"; Role = "sky-gradient" }
    @{ Name = "bloom-bright-pass"; Signal = "linear-scene-rgb"; Role = "bloom-threshold-and-vertical-blur" }
    @{ Name = "scene-downsample"; Signal = "linear-scene-rgb"; Role = "quarter-size-average" }
    @{ Name = "scene-blur-3"; Signal = "linear-scene-rgb"; Role = "gaussian-blur-step" }
    @{ Name = "scene-blur-5"; Signal = "linear-scene-rgb"; Role = "gaussian-blur-step" }
    @{ Name = "scene-blur-7"; Signal = "linear-scene-rgb"; Role = "gaussian-blur-step" }
    @{ Name = "scene-blur-9"; Signal = "linear-scene-rgb"; Role = "gaussian-blur-step" }
    @{ Name = "scene-blur-11"; Signal = "linear-scene-rgb"; Role = "gaussian-blur-step" }
    @{ Name = "scene-blur-13"; Signal = "linear-scene-rgb"; Role = "gaussian-blur-step" }
    @{ Name = "scene-blur-15"; Signal = "linear-scene-rgb"; Role = "gaussian-blur-step" }
    @{ Name = "scene-luminance"; Signal = "linear-scene-rgb"; Role = "light-meter-luminance-step" }
    @{ Name = "eye-adaptation"; Signal = "scene-luminance"; Role = "eye-adaptation-step" }
)
# In the order of NeonTubeResources::programs.
$neonTubeShaders = @(
    @{ Name = "untextured-effect-light"; Signal = "linear-scene-rgb"; Role = "neon-tube" }
    @{ Name = "untextured-effect-light-vertex-color"; Signal = "linear-scene-rgb"; Role = "neon-tube" }
    @{ Name = "textured-effect-light"; Signal = "linear-scene-rgb"; Role = "neon-tube" }
    @{ Name = "textured-effect-light-vertex-color"; Signal = "linear-scene-rgb"; Role = "neon-tube" }
)
$sceneCopyShader = @{ Name = "scene-copy"; Signal = "source-texture-rgba"; Role = "plain-copy" }
# In the order of RuntimeProfile::renoDxShaderHashes.
$renoDxShaders = @(
    @{ Name = "distance-blur"; Signal = "linear-scene-rgb"; Role = "distant-blur-blend" }
    @{ Name = "temporal-aa"; Signal = "sdr-display-code-rgb"; Role = "temporal-anti-aliasing" }
    @{ Name = "temporal-aa-2"; Signal = "sdr-display-code-rgb"; Role = "temporal-anti-aliasing" }
)
$manifestShaderHashRows = foreach ($expected in $replacedShaders + $neonTubeShaders + $renoDxShaders + $sceneCopyShader) {
    $shaders = @($manifest.shaders | Where-Object { [string]$_.name -eq $expected.Name })
    if ($shaders.Count -ne 1 -or $shaders[0].stage -ne "pixel" -or
        $shaders[0].signal -ne $expected.Signal -or $shaders[0].role -ne $expected.Role -or
        [string]$shaders[0].dxbcHash -notmatch '^[0-9a-f]{8}(-[0-9a-f]{8}){3}$') {
        throw "Runtime manifest must contain one complete $($expected.Name) shader."
    }
    $words = @($shaders[0].dxbcHash.Split("-") | ForEach-Object { "0x$($_)u" })
    "    {$($words -join ', ')}"
}

if (-not $OutputPath) {
    $OutputPath = Join-Path `
        $repoRoot `
        "runtime\$Runtime\RuntimeIdentity.generated.hpp"
}

$manifestVersion = [string]$manifest.runtime.version
if ($manifestVersion -ne "$Runtime.0" -or
    $manifest.runtime.f4seVersion -ne $entry.f4seVersion -or
    $manifest.runtime.platform -ne $entry.platform -or
    $manifest.runtime.exeSha256 -ne $entry.exeSha256 -or
    $manifest.runtime.addressLibraryFile -ne
        $entry.addressLibraryFile) {
    throw (
        "Runtime manifest and versions.lock.json disagree for $Runtime."
    )
}
if ($entry.f4seVersion -ne $definition.F4SEVersion -or
    $entry.addressLibraryFile -ne $definition.AddressLibraryFile -or
    $entry.platform -notin (
        $definition.AllowedPlatforms |
        ForEach-Object { $_.ToLowerInvariant() }
    )) {
    throw "Runtime lock differs from the project runtime definition."
}

$manifestHash =
    Get-Fo4HdrCanonicalTextSha256 $manifestPath
if ($entry.runtimeManifestCanonicalSha256 -notmatch
        '^[0-9a-f]{64}$' -or
    $manifestHash -ne
        $entry.runtimeManifestCanonicalSha256) {
    throw (
        "The canonical runtime manifest hash is not locked for $Runtime."
    )
}

foreach ($property in @(
    "exeSha256",
    "f4seLoaderSha256",
    "f4seRuntimeDllSha256",
    "addressLibrarySha256"
)) {
    if ([string]$entry.$property -notmatch '^[0-9a-f]{64}$') {
        throw "Runtime identity '$property' is not initialized for $Runtime."
    }
}
if ($lock.commonlib.commit -notmatch '^[0-9a-f]{40}$') {
    throw "CommonLibF4 commit is not initialized."
}

if ($Runtime -eq '1.10.163') {
    if ($manifest.commonlibObservation.status -ne
            "implementation-pending-runtime-validation" -and
        $manifest.commonlibObservation.status -ne "runtime-validated") {
        throw "CommonLib observation status is missing or invalid for $Runtime."
    }
    $null = Assert-Fo4HdrCommonLibRelocationProfile `
        -Observation $manifest.commonlibObservation `
        -CommonLibLock $lock.commonlib
    $imageSpaceProfile = Assert-Fo4HdrImageSpaceProfile `
        $manifest.commonlibObservation.imageSpaceProfile
    $imageSpaceLayout = $imageSpaceProfile.layout
    if ([string]$imageSpaceProfile.sources.commonlib.repository -ne
            [string]$lock.commonlib.repository -or
        [string]$imageSpaceProfile.sources.commonlib.commit -ne
            [string]$lock.commonlib.commit) {
        throw (
            "The image-space profile CommonLib source differs from the " +
            "active dependency lock."
        )
    }
    $activeAliasesByName = @{}
    foreach ($field in $imageSpaceProfile.activeData) {
        $activeAliasesByName[[string]$field.field] =
            if ($null -eq $field.PSObject.Properties["xeditAlias"]) {
                ""
            } else {
                [string]$field.xeditAlias
            }
    }
    $activeFieldOrder = @(
        "eyeAdaptSpeed",
        "bloomBlurRadius",
        "bloomThreshold",
        "bloomScale",
        "receiveBloomThreshold",
        "white",
        "sunlightScale",
        "skyScale",
        "eyeAdaptStrength",
        "cinematicSaturation",
        "cinematicBrightness",
        "cinematicContrast"
    )
    $activeSemanticLines = @(
        for ($index = 0; $index -lt $activeFieldOrder.Count; ++$index) {
            $field = $activeFieldOrder[$index]
            $suffix = if ($index -eq $activeFieldOrder.Count - 1) { "" } else { "," }
            "    ImageSpaceActiveDataSemantic{`"$field`", `"$($activeAliasesByName[$field])`"}$suffix"
        }
    )
}

$armor = $manifest.experimentalArmorUiObserver
$armorCallCount = if ($Runtime -eq '1.10.163') { 2 } else { 1 }
if ($armor.status -ne 'unvalidated' -or
    $armor.scope -ne 'power-armor-encoded-peak-composition' -or
    $armor.abi -ne 'void(Renderer*,uint32_t)' -or @($armor.calls).Count -ne $armorCallCount -or
    @($armor.target.expectedBytes).Count -ne 23) {
    throw 'The armor submission observer contract is incomplete.'
}
$armorLines = @(
    "inline constexpr std::uintptr_t kArmorUiTargetRva = $($armor.target.rva);",
    "inline constexpr std::uint64_t kArmorUiTargetId = $($armor.target.addressLibraryId);",
    "inline constexpr std::array<std::uint8_t, 23> kArmorUiTargetBytes{{ $($armor.target.expectedBytes -join ', ') }};",
    "inline constexpr std::array<std::uintptr_t, $armorCallCount> kArmorUiCallerRvas{{ $($armor.calls.callerRva -join ', ') }};",
    "inline constexpr std::array<std::uint64_t, $armorCallCount> kArmorUiCallerIds{{ $($armor.calls.callerAddressLibraryId -join ', ') }};",
    "inline constexpr std::array<std::uintptr_t, $armorCallCount> kArmorUiCallRvas{{ $($armor.calls.rva -join ', ') }};",
    "inline constexpr std::array<std::array<std::uint8_t, 5>, $armorCallCount> kArmorUiCallBytes{{"
)
foreach ($call in $armor.calls) {
    if (@($call.expectedBytes).Count -ne 5 -or $call.expectedBytes[0] -ne 232) {
        throw 'The armor observer requires exact direct CALL fingerprints.'
    }
    $armorLines += "    {{ $($call.expectedBytes -join ', ') }},"
}
$armorLines += '}};'
$rendererKeys = [ordered]@{
    Hud = $armor.hudRendererIdentity
    Flat = $armor.flatRendererIdentity
    Armor = $armor.armorRendererIdentity
    Rain = $armor.rainRendererIdentity
    Scope = $armor.scopeRendererIdentity
}
foreach ($key in $rendererKeys.GetEnumerator()) {
    $identity = $key.Value
    $getterSize = @($identity.keyGetterExpectedBytes).Count
    if ($identity.status -ne 'static-reviewed-native-unvalidated' -or
        $identity.comparison -ne 'non-null-native-pooled-entry-pointer' -or
        $identity.keyStorageSection -ne '.data' -or
        $getterSize -lt 26 -or $getterSize -gt 130) {
        throw "The native $($key.Key) pooled-key identity contract is incomplete."
    }
    $prefix = "k$($key.Key)UiKey"
    $armorLines += @(
        "inline constexpr std::uintptr_t $($prefix)StorageRva = $($identity.keyStorageRva);",
        "inline constexpr std::uint64_t $($prefix)StorageId = $($identity.keyStorageAddressLibraryId);",
        "inline constexpr std::uintptr_t $($prefix)GetterRva = $($identity.keyGetterRva);",
        "inline constexpr std::uint64_t $($prefix)GetterId = $($identity.keyGetterAddressLibraryId);",
        "inline constexpr std::array<std::uint8_t, $getterSize> $($prefix)GetterBytes{{ $($identity.keyGetterExpectedBytes -join ', ') }};"
    )
}

$eagerRendererKeys = [ordered]@{
    Workshop = $armor.workshopRendererIdentity
    ContainerItem = $armor.containerItemRendererIdentity
    WorkbenchItem = $armor.workbenchItemRendererIdentity
}
foreach ($key in $eagerRendererKeys.GetEnumerator()) {
    $identity = $key.Value
    if ($identity.status -ne 'static-reviewed-native-unvalidated' -or
        $identity.comparison -ne 'non-null-native-pooled-entry-pointer' -or
        $identity.keyStorageSection -ne '.data' -or
        @($identity.keyInitializerExpectedBytes).Count -ne 39) {
        throw "The native $($key.Key) pooled-key initializer contract is incomplete."
    }
    $prefix = "k$($key.Key)UiKey"
    $armorLines += @(
        "inline constexpr std::uintptr_t $($prefix)StorageRva = $($identity.keyStorageRva);",
        "inline constexpr std::uint64_t $($prefix)StorageId = $($identity.keyStorageAddressLibraryId);",
        "inline constexpr std::uintptr_t $($prefix)InitializerRva = $($identity.keyInitializerRva);",
        "inline constexpr std::uint64_t $($prefix)InitializerId = $($identity.keyInitializerAddressLibraryId);",
        "inline constexpr std::array<std::uint8_t, 39> $($prefix)InitializerBytes{{ $($identity.keyInitializerExpectedBytes -join ', ') }};"
    )
}

$screenUi = $manifest.experimentalScreenUiObserver
if ($screenUi.status -ne 'unvalidated' -or
    $screenUi.scope -ne 'screen-space-ui-encoded-entry' -or
    $screenUi.abi -ne 'void(UI*)' -or @($screenUi.calls).Count -ne 4 -or
    @($screenUi.target.expectedBytes).Count -ne 32) {
    throw 'The screen-space UI entry contract is incomplete.'
}
$screenUiLines = @(
    "inline constexpr std::uintptr_t kScreenUiTargetRva = $($screenUi.target.rva);",
    "inline constexpr std::uint64_t kScreenUiTargetId = $($screenUi.target.addressLibraryId);",
    "inline constexpr std::array<std::uint8_t, 32> kScreenUiTargetBytes{{ $($screenUi.target.expectedBytes -join ', ') }};",
    "inline constexpr std::array<std::uintptr_t, 4> kScreenUiCallerRvas{{ $($screenUi.calls.callerRva -join ', ') }};",
    "inline constexpr std::array<std::uint64_t, 4> kScreenUiCallerIds{{ $($screenUi.calls.callerAddressLibraryId -join ', ') }};",
    "inline constexpr std::array<std::uintptr_t, 4> kScreenUiCallRvas{{ $($screenUi.calls.rva -join ', ') }};",
    'inline constexpr std::array<std::array<std::uint8_t, 5>, 4> kScreenUiCallBytes{{'
)
foreach ($call in $screenUi.calls) {
    if (@($call.expectedBytes).Count -ne 5 -or $call.expectedBytes[0] -ne 232) {
        throw 'The screen-space UI entry requires four exact direct CALL fingerprints.'
    }
    $screenUiLines += "    {{ $($call.expectedBytes -join ', ') }},"
}
$screenUiLines += '}};'

$composite = $manifest.sceneCompositeObserver
if ($composite.status -notin @('unvalidated', 'runtime-validated') -or
    $composite.scope -ne 'deferred-scene-composite-pass' -or
    $composite.abi -ne 'void(BSRenderPass*,uint32_t,bool)' -or
    @($composite.calls).Count -ne 2) {
    throw 'The deferred scene composite pass contract is incomplete.'
}
foreach ($call in $composite.calls) {
    if (@($call.expectedBytes).Count -ne 5 -or $call.expectedBytes[0] -ne 232) {
        throw 'The deferred scene composite pass requires two exact direct CALL fingerprints.'
    }
}
# Pinned CommonLibF4 maps the caller and target; only the calls' offsets are runtime facts.
$compositeLines = @(
    "inline constexpr std::array<std::uintptr_t, 2> kSceneCompositeCallOffsets{{ $($composite.calls.offset -join ', ') }};"
)

$nativeUiLines = @()
$nativeUiProfile = 'nullptr'
if ($null -ne $manifest.PSObject.Properties['nativeUiResources']) {
    $nativeUi = $manifest.nativeUiResources
    if ($nativeUi.status -ne 'unvalidated' -or
        $nativeUi.scope -ne 'dedicated-pause-blur-fp16' -or
        $nativeUi.abi -ne 'void(RenderTargetManager*,int32_t,const RenderTargetProperties*,uint8_t)' -or
        $nativeUi.propertiesSize -ne 32 -or $nativeUi.formatOffset -ne 8 -or
        $nativeUi.sourceFormat -ne 24 -or $nativeUi.promotedFormat -ne 10 -or
        $nativeUi.mode -ne 1 -or @($nativeUi.calls).Count -ne 2 -or
        @($nativeUi.target.expectedBytes).Count -ne 16) {
        throw 'The native pause resource allocation contract is incomplete.'
    }
    $nativeUiLines = Get-Fo4HdrRegistrationProfileLines $nativeUi 'NativeUi' 24 `
        'The native pause allocation call order/fingerprint is invalid.'
    $nativeUiProfile = '&kNativeUiProfile'
}

$lightingLines = @()
$lightingProfile = 'nullptr'
if ($null -ne $manifest.PSObject.Properties['lightingTargets']) {
    $lighting = $manifest.lightingTargets
    Assert-Fo4HdrLightingTargetsContract $lighting
    $lightingLines = Get-Fo4HdrRegistrationProfileLines $lighting 'Lighting' 33 `
        'The lighting-target registration call order/fingerprint is invalid.'
    $lightingProfile = '&kLightingProfile'
}

$effectLines = @()
$effectProfile = 'nullptr'
if ($null -ne $manifest.PSObject.Properties['effectMaterial']) {
    $effect = $manifest.effectMaterial
    Assert-Fo4HdrEffectMaterialContract $effect
    $effectLines = @(
        "inline constexpr EffectMaterialProfile kEffectMaterialProfile{",
        "    $($effect.target.addressLibraryId), {{ $($effect.target.expectedBytes -join ', ') }},",
        "    $($effect.techniqueOffset)};"
    )
    $effectProfile = '&kEffectMaterialProfile'
}

$characterLightLines = @()
$characterLightProfile = 'nullptr'
if ($null -ne $manifest.PSObject.Properties['characterLight']) {
    $characterLight = $manifest.characterLight
    Assert-Fo4HdrCharacterLightContract $characterLight
    $characterLightLines = @(
        "inline constexpr CharacterLightProfile kCharacterLightProfile{",
        "    $($characterLight.target.addressLibraryId), {{ $($characterLight.target.expectedBytes -join ', ') }}};"
    )
    $characterLightProfile = '&kCharacterLightProfile'
}

$skyLines = @()
$skyProfile = 'nullptr'
if ($null -ne $manifest.PSObject.Properties['skyUpdate']) {
    $sky = $manifest.skyUpdate
    Assert-Fo4HdrSkyUpdateContract $sky
    $skyLines = @(
        "inline constexpr SkyUpdateProfile kSkyUpdateProfile{",
        "    $($sky.target.addressLibraryId), {{ $($sky.target.expectedBytes -join ', ') }},",
        "    $($sky.cloudColorsOffset), $($sky.cloudCountOffset), $($sky.propertyColorOffset), $($sky.sunGlowSettingId)};"
    )
    $skyProfile = '&kSkyUpdateProfile'
}

$lut = $manifest.nativeLutObserver
if ($lut.status -notin @('unvalidated', 'runtime-validated') -or
    $lut.scope -ne 'synchronous-gamma-correct-lut-render' -or
    $lut.abi -ne 'void(ImageSpaceEffect*,BSTriShape*,ImageSpaceEffectParam*)' -or
    $lut.effectSubobjectOffset -le 0 -or
    @($lut.target.expectedBytes).Count -ne 25) {
    throw 'The native LUT observation contract is incomplete.'
}
$lutLines = @(
    "inline constexpr std::uintptr_t kNativeLutRenderRva = $($lut.target.rva);",
    "inline constexpr std::uint64_t kNativeLutRenderId = $($lut.target.addressLibraryId);",
    "inline constexpr std::size_t kNativeLutEffectSubobjectOffset = $($lut.effectSubobjectOffset);",
    "inline constexpr std::array<std::uint8_t, 25> kNativeLutRenderBytes{{ $($lut.target.expectedBytes -join ', ') }};",
    "inline constexpr std::uintptr_t kNativeFxaaRenderRva = $($lut.fxaaTarget.rva);",
    "inline constexpr std::uint64_t kNativeFxaaRenderId = $($lut.fxaaTarget.addressLibraryId);"
)

$imageSpaceLines = @()
$weatherGradeLines = @()
$imageSpaceDiagnosticLines = @()
$imageSpaceRuntimeProfile = 'nullptr'
if ($null -ne $manifest.PSObject.Properties['imageSpaceObserver']) {
    $imageSpace = $manifest.imageSpaceObserver
    $weatherGrade = $imageSpace.weatherGrade
    $weatherGradeLines = @(
        "inline constexpr std::size_t kWeatherGradeSunlightColorIndex = $($weatherGrade.sunlightColorIndex);",
        "inline constexpr std::size_t kWeatherGradeGlareColorIndex = $($weatherGrade.glareColorIndex);",
        "inline constexpr std::array<std::uint8_t, 3> kWeatherGradeColorShifts{{ $($weatherGrade.rgbByteShifts -join ', ') }};"
    )
    $targetNames = @('Weather', 'Accumulate', 'RoomBlend', 'SetLut')
    $targetAbis = @('void(Sky*)', 'void(ImageSpaceBaseData*,const ImageSpaceBaseData*,float)',
        'void(ImageSpaceBaseData*,const ImageSpaceBaseData*,const ImageSpaceBaseData*,float)',
        'void(ImageSpaceManager*,const ImageSpaceLUTData*)')
    if ($imageSpace.status -ne 'unvalidated' -or
        $imageSpace.scope -ne 'weather-imagespace-provenance' -or
        @($imageSpace.targets).Count -ne 4 -or @($imageSpace.calls).Count -ne 11) {
        throw 'The ImageSpace provenance contract is incomplete.'
    }
    $imageSpaceLines = @()
    for ($index = 0; $index -lt 4; ++$index) {
        $target = $imageSpace.targets[$index]
        if ($target.name -cne $targetNames[$index] -or $target.abi -cne $targetAbis[$index]) {
            throw 'The ImageSpace provenance target order/ABI is invalid.'
        }
        $prefix = 'kImageSpace' + $target.name
        $imageSpaceLines += @(
            "inline constexpr std::uintptr_t $($prefix)Rva = $($target.rva);",
            "inline constexpr std::uint64_t $($prefix)Id = $($target.addressLibraryId);",
            "inline constexpr std::array<std::uint8_t, $(@($target.expectedBytes).Count)> $($prefix)Bytes{{ $($target.expectedBytes -join ', ') }};"
        )
    }
    foreach ($name in @('Lut', 'Base')) {
        $global = $imageSpace.globals.($name.ToLowerInvariant())
        $imageSpaceLines += @(
            "inline constexpr std::uintptr_t kImageSpaceGlobal$($name)Rva = $($global.rva);",
            "inline constexpr std::uint64_t kImageSpaceGlobal$($name)Id = $($global.addressLibraryId);"
        )
    }
    $imageSpaceLines += @(
        "inline constexpr std::array<std::uintptr_t, 11> kImageSpaceCallRvas{{ $($imageSpace.calls.rva -join ', ') }};",
        "inline constexpr std::array<std::uintptr_t, 11> kImageSpaceCallerRvas{{ $($imageSpace.calls.callerRva -join ', ') }};",
        "inline constexpr std::array<std::uint64_t, 11> kImageSpaceCallerIds{{ $($imageSpace.calls.callerAddressLibraryId -join ', ') }};",
        "inline constexpr std::array<std::uint32_t, 11> kImageSpaceCallTargetIndices{{ $($imageSpace.calls.targetIndex -join ', ') }};",
        'inline constexpr std::array<std::array<std::uint8_t, 5>, 11> kImageSpaceCallBytes{{'
    )
    $expectedTargetIndices = @(0, 0, 0, 1, 1, 1, 1, 2, 3, 3, 3)
    for ($index = 0; $index -lt 11; ++$index) {
        $call = $imageSpace.calls[$index]
        if ($call.targetIndex -ne $expectedTargetIndices[$index] -or
            @($call.expectedBytes).Count -ne 5 -or $call.expectedBytes[0] -ne 232) {
            throw 'The ImageSpace provenance call order/fingerprint is invalid.'
        }
        $imageSpaceLines += "    {{ $($call.expectedBytes -join ', ') }},"
    }
    $imageSpaceLines += '}};'
    $weatherGradeLines += @(
        'inline constexpr ImageSpaceRuntimeProfile kImageSpaceProfile{',
        '    {kImageSpaceWeatherRva, kImageSpaceAccumulateRva, kImageSpaceRoomBlendRva, kImageSpaceSetLutRva},',
        '    {kImageSpaceWeatherId, kImageSpaceAccumulateId, kImageSpaceRoomBlendId, kImageSpaceSetLutId},',
        '    {kImageSpaceWeatherBytes, kImageSpaceAccumulateBytes, kImageSpaceRoomBlendBytes, kImageSpaceSetLutBytes},',
        '    kImageSpaceGlobalLutRva, kImageSpaceGlobalBaseRva, kImageSpaceGlobalLutId, kImageSpaceGlobalBaseId,',
        '    kImageSpaceCallRvas, kImageSpaceCallerRvas, kImageSpaceCallerIds,',
        '    kImageSpaceCallTargetIndices, kImageSpaceCallBytes,',
        '    kWeatherGradeSunlightColorIndex, kWeatherGradeGlareColorIndex, kWeatherGradeColorShifts};'
    )
    $imageSpaceRuntimeProfile = '&kImageSpaceProfile'
}

if ($Runtime -eq '1.10.163') {
    $imageSpaceDiagnosticLines = @(
        "struct ImageSpaceActiveDataSemantic",
        "{",
        "    std::string_view field;",
        "    std::string_view xeditAlias;",
        "};",
        "",
        "inline constexpr std::size_t kImageSpacePrimitiveArraySize = $($imageSpaceLayout.primitiveArray.size);",
        "inline constexpr std::size_t kImageSpacePrimitiveArrayDataOffset = $($imageSpaceLayout.primitiveArray.dataOffset);",
        "inline constexpr std::size_t kImageSpacePrimitiveArrayCapacityOffset = $($imageSpaceLayout.primitiveArray.capacityOffset);",
        "inline constexpr std::size_t kImageSpacePrimitiveArrayFreeIndexOffset = $($imageSpaceLayout.primitiveArray.freeIndexOffset);",
        "inline constexpr std::size_t kImageSpacePrimitiveArraySizeOffset = $($imageSpaceLayout.primitiveArray.sizeOffset);",
        "inline constexpr std::array<ImageSpaceActiveDataSemantic, 12>",
        "    kImageSpaceActiveDataSemantics{{"
    ) + $activeSemanticLines + @("    }};", "")
}

$profileNamespace = switch ($Runtime) {
    '1.10.163' { 'og' }
    '1.10.984' { 'ng' }
    '1.11.240' { 'ae' }
}
$lines = @(
    # REUSE-IgnoreStart
    "// SPDX-License-Identifier: LicenseRef-FO4Isotope-GPL-3.0-or-later-with-CommonLibF4-Exceptions",
    # REUSE-IgnoreEnd
    "// Generated by scripts/generate-runtime-identity.ps1. Do not edit.",
    "#pragma once",
    "",
    "#include <array>",
    "#include <cstddef>",
    "#include <cstdint>",
    "#include <string_view>",
    '#include "FO4Isotope/runtime/RuntimeProfile.hpp"',
    "",
    "namespace fo4hdr::generated::$profileNamespace {",
    ($armorLines -join "`n"),
    ($screenUiLines -join "`n"),
    ($compositeLines -join "`n"),
    ($nativeUiLines -join "`n"),
    ($lightingLines -join "`n"),
    ($effectLines -join "`n"),
    ($characterLightLines -join "`n"),
    ($skyLines -join "`n"),
    ($lutLines -join "`n"),
    ($imageSpaceLines -join "`n"),
    ($weatherGradeLines -join "`n"),
    "",
    "inline constexpr std::string_view kRuntimeVersion = `"$manifestVersion`";",
    "inline constexpr std::uint32_t kRuntimePackedVersion = $(ConvertTo-Fo4HdrPackedPluginVersion $Runtime)u;",
    "inline constexpr std::uint32_t kF4sePackedVersion = $(ConvertTo-Fo4HdrPackedPluginVersion $entry.f4seVersion)u;",
    "inline constexpr std::string_view kExecutableSha256 = `"$($entry.exeSha256)`";",
    "inline constexpr std::string_view kF4seVersion = `"$($entry.f4seVersion)`";",
    "inline constexpr std::string_view kF4seLoaderSha256 = `"$($entry.f4seLoaderSha256)`";",
    "inline constexpr std::string_view kF4seRuntimeFile = `"$($definition.RuntimeDll)`";",
    "inline constexpr std::string_view kF4seRuntimeSha256 = `"$($entry.f4seRuntimeDllSha256)`";",
    "inline constexpr std::string_view kAddressLibraryFile = `"$($entry.addressLibraryFile)`";",
    "inline constexpr std::string_view kAddressLibrarySha256 = `"$($entry.addressLibrarySha256)`";",
    "inline constexpr std::string_view kManifestSha256 = `"$manifestHash`";",
    "inline constexpr std::string_view kCommonLibCommit = `"$($lock.commonlib.commit)`";",
    "inline constexpr bool kHasNativeSceneComposite = $(($sceneComposites.Count -eq 1).ToString().ToLowerInvariant());",
    "inline constexpr std::array<std::uint32_t, 4> kNativeSceneCompositeDxbcHash{{",
    "    $($sceneCompositeHashWords -join ', ')",
    "}};",
    "inline constexpr std::array<std::uint32_t, 4> kLateGameUiCompositeDxbcHash{{",
    "    $($lateGameUiHashWords -join ', ')",
    "}};",
    "inline constexpr std::array<std::uint32_t, 4> kLateGameUiBackdropDxbcHash{{",
    "    $($lateGameUiBackdropHashWords -join ', ')",
    "}};",
    "inline constexpr std::array<std::array<std::uint32_t, 4>, $($replacedShaders.Count)> kManifestShaderDxbcHashes{{",
    (($manifestShaderHashRows | Select-Object -First $replacedShaders.Count) -join ",`n"),
    "}};",
    "inline constexpr std::array<std::array<std::uint32_t, 4>, $($neonTubeShaders.Count)> kNeonTubeShaderDxbcHashes{{",
    (($manifestShaderHashRows | Select-Object -Skip $replacedShaders.Count -First $neonTubeShaders.Count) -join ",`n"),
    "}};",
    "inline constexpr std::array<std::array<std::uint32_t, 4>, $($renoDxShaders.Count)> kRenoDxShaderDxbcHashes{{",
    (($manifestShaderHashRows | Select-Object -Skip ($replacedShaders.Count + $neonTubeShaders.Count) -First $renoDxShaders.Count) -join ",`n"),
    "}};",
    "inline constexpr std::array<std::uint32_t, 4> kSceneCopyDxbcHash{$($manifestShaderHashRows[-1].Trim())};",
    ($imageSpaceDiagnosticLines -join "`n"),
    "",
    'inline constexpr RuntimeProfile kProfile{',
    "    .key = `"$Runtime`",",
    '    .identity = {kRuntimeVersion, kExecutableSha256, kF4seVersion,',
    '        kF4seLoaderSha256, kF4seRuntimeSha256, kAddressLibraryFile,',
    '        kAddressLibrarySha256},',
    '    .manifestSha256 = kManifestSha256,',
    '    .f4seRuntimeFile = kF4seRuntimeFile,',
    '    .commonLibCommit = kCommonLibCommit,',
    '    .runtimeVersion = kRuntimePackedVersion,',
    '    .f4seVersion = kF4sePackedVersion,',
    '    .hasNativeSceneComposite = kHasNativeSceneComposite,',
    '    .nativeSceneCompositeHash = kNativeSceneCompositeDxbcHash,',
    '    .lateGameUiCompositeHash = kLateGameUiCompositeDxbcHash,',
    '    .lateGameUiBackdropHash = kLateGameUiBackdropDxbcHash,',
    '    .manifestShaderHashes = kManifestShaderDxbcHashes,',
    '    .neonTubeShaderHashes = kNeonTubeShaderDxbcHashes,',
    '    .renoDxShaderHashes = kRenoDxShaderDxbcHashes,',
    '    .sceneCopyHash = kSceneCopyDxbcHash,',
    "    .nativeUi = $nativeUiProfile,",
    "    .lightingTargets = $lightingProfile,",
    "    .effectMaterial = $effectProfile,",
    "    .characterLight = $characterLightProfile,",
    "    .skyUpdate = $skyProfile,",
    "    .imageSpace = $imageSpaceRuntimeProfile",
    '};',
    "}  // namespace fo4hdr::generated::$profileNamespace",
    ""
)
$generated = $lines -join "`n"

if ($Check) {
    if (-not (Test-Path -LiteralPath $OutputPath -PathType Leaf)) {
        throw "Generated runtime identity is missing: $OutputPath"
    }
    $current = Read-Fo4HdrCanonicalUtf8Text $OutputPath
    if ($current -ne $generated) {
        throw (
            "Generated runtime identity is stale. Run " +
            "scripts/generate-runtime-identity.ps1 -Runtime $Runtime."
        )
    }
    Write-Host "Generated runtime identity is current for $Runtime."
    return
}

Write-Fo4HdrCanonicalUtf8Text `
    -Path $OutputPath `
    -Text $generated
Write-Host "Generated runtime identity: $OutputPath"
