# SPDX-License-Identifier: LicenseRef-FO4Isotope-GPL-3.0-or-later-with-CommonLibF4-Exceptions
function Test-Fo4HdrAcesIdentityMismatch {
    return (-not (Test-Fo4HdrIdentityFields $aces2Lmt $expectedIdentity) -or
        [double]$aces2Lmt.inputShaperCenter -ne 2.4 -or
        [double]$aces2Lmt.inputShaperWidth -ne 3.0)
}

function Test-Fo4HdrSmoothTetraIdentityMismatch {
    return (-not (Test-Fo4HdrIdentityFields $smoothTetra $expectedIdentity) -or
        @($smoothTetra.sourceFiles).Count -ne 1 -or
        $smoothTetra.sourceFiles[0].path -cne
        "Effects/Smooth Tetra Skin.dctl" -or
        $smoothTetra.sourceFiles[0].sha256 -cne
        "3ab675ed68e3e2ea3f8d92dbeeb271a09b03183d303d5bc302ab37202a090497")
}

function Test-Fo4HdrGt7ManifestMismatch {
    return ($lock.gt7.status -ne "imported" -or
        $lock.gt7.sourceUrl -ne $officialGt7Url -or
        $lock.gt7.expectedSha256.ToLowerInvariant() -ne $gt7Hash -or
        $lock.gt7.importedSha256.ToLowerInvariant() -ne $gt7Hash)
}

function Test-Fo4HdrGt7LockMismatch {
    return ($gt7.sourceUrl -ne $officialGt7Url -or
        $gt7.finalUrl -ne $officialGt7Url -or
        $gt7.license -ne "MIT")
}

function Test-Fo4HdrIdentityFields {
    param($Actual, [Collections.IDictionary]$Expected)
    foreach ($field in $Expected.Keys) {
        if ($Actual.$field -cne $Expected[$field]) { return $false }
    }
    return $true
}

function Assert-Fo4HdrLicenseTextHash {
    param([string]$Path, [string]$Expected, [string]$Failure)
    if ((Get-Fo4HdrCanonicalTextSha256 $Path) -ne $Expected) { throw $Failure }
}

function Assert-Fo4HdrAcesNotices {
    $aces2LmtNoticeIdentities = @(
        "ACES 2.0 Contrast LMT",
        "Copyright Contributors to the ACES Project",
        "Apache-2.0"
    )
    foreach ($identity in $aces2LmtNoticeIdentities) {
        if (-not $noticesText.Contains($identity, [StringComparison]::Ordinal)) {
            throw "ACES 2.0 Contrast LMT notice is missing: $identity"
        }
    }

}

function Assert-Fo4HdrAcesAuthority {
    $expectedAces2Core = "069b0bc3e1f6c62820f19fdae2fecec3f4fc0f80"
    $expectedAces2Output = "6d8f9071a67b044bac0fbcb3d51ad0543f065e66"
    $expectedAces2Lmt = "dc79dd74554e73a9e1518ec5f00ae0c1725f1686"
    $expectedAces2LmtSourceHash =
    "b5b1022c46758c02edd4c3967375d6daa0cd022e78c85962004a2f628318711f"
    $expectedAces2LmtLicenseHash =
    "43070e2d4e532684de521b885f385d0841030efa2b1a20bafb76133a5e1379c1"
    if ($lock.aces2.acesCoreCommit -cne $expectedAces2Core -or
        $lock.aces2.acesOutputCommit -cne $expectedAces2Output) {
        throw "The locked Academy ACES 2.0 source authority changed."
    }
    $aces2Lmt = $lock.aces2.contrastLmt
    $expectedIdentity = [ordered]@{
        status = "adapted"
        sourceRepository = "https://github.com/scottdyer/aces-look.git"
        sourceBranch = "dctl-contrast-lmt"
        sourceCommit = $expectedAces2Lmt
        sourcePath = "contrast/LMT_Test_OCIO_options.dctl"
        sourceSha256 = $expectedAces2LmtSourceHash
        license = "Apache-2.0"
        licensePath = "LICENSE"
        licenseSha256 = $expectedAces2LmtLicenseHash
        selectedVariant = "J curve 2 + M curve 2"
    }
    if (Test-Fo4HdrAcesIdentityMismatch) {
        throw "The locked ACES 2.0 Contrast LMT authority changed."
    }
    Assert-Fo4HdrAcesNotices
    foreach ($relative in @(
            "include/FO4Isotope/tonemap/Aces2Lmt.hpp",
            "src/tonemap/Aces2Lmt.cpp",
            "tests/support/reference/Aces2LmtSourceOracle.hpp",
            "tests/support/reference/Aces2LmtSourceOracle.cpp"
    )) {
        if (-not (Test-Path -LiteralPath (
                    Join-Path $auditRoot $relative
                ) -PathType Leaf)) {
            throw "ACES 2.0 Contrast LMT corresponding-source file is missing: $relative"
        }
    }
}

function Assert-Fo4HdrAgxNotices {
    foreach ($identity in @(
            "CustomToneMappingURP",
            "Copyright (c) 2025 Akihiro Noguchi",
            "Copyright 2013 Colour Developers",
            "Copyright Contributors to the OpenColorIO Project.",
            "MIT",
            "BSD-3-Clause"
    )) {
        if (-not $noticesText.Contains($identity, [StringComparison]::OrdinalIgnoreCase)) {
            throw "AgX notice is missing: $identity"
        }

    }
}

function Assert-Fo4HdrAgxAuthority {
    $expectedAgxFiles = @(
        @{
            Path = "Runtime/Baker/AgX/AgXToneMapping.cs"
            Blob = "f061e30054fcc24f149844ad7f863ba9e65cb903"
        },
        @{
            Path = "Runtime/Baker/AgX/AgXConstants.cs"
            Blob = "a418ed74a31780284f162477ce238b12412ddbb9"
        },
        @{
            Path = "Runtime/Baker/AgX/Sigmoid.cs"
            Blob = "64e64537c4fed400e71b404dfd2df53caac8149f"
        },
        @{
            Path = "Runtime/Baker/ColorUtility.cs"
            Blob = "533b91c279e8929cc9f2097edd647568de4e0685"
        },
        @{
            Path = "Runtime/Baker/AgX/AgXLook.cs"
            Blob = "056c7c3ae44329f4c3885a566c1ea626c9717815"
        }
    )
    $expectedIdentity = [ordered]@{
        status = "adapted"
        sourceRepository = "https://github.com/aki-null/CustomToneMappingURP.git"
        sourceTag = "1.2.4"
        sourceCommit = "ba6c68b5deafe4896115500d12cf976169d402ff"
    }
    if (-not (Test-Fo4HdrIdentityFields $lock.agx $expectedIdentity)) {
        throw "The locked CustomToneMappingURP AgX authority changed."
    }
    $lockedAgxFiles = @($lock.agx.sourceFiles)
    if ($lockedAgxFiles.Count -ne $expectedAgxFiles.Count) {
        throw "The locked CustomToneMappingURP AgX file set changed."
    }
    foreach ($expected in $expectedAgxFiles) {
        $entry = @($lockedAgxFiles | Where-Object {
                $_.path -ceq $expected.Path
        })
        if ($entry.Count -ne 1 -or
            $entry[0].gitBlobSha1 -cne $expected.Blob) {
            throw "The locked CustomToneMappingURP AgX blob changed: $($expected.Path)"
        }
    }
    Assert-Fo4HdrAgxNotices
}

function Assert-Fo4HdrSmoothTetraAuthority {
    $smoothTetra = $lock.smoothTetraSelectiveColor
    $expectedIdentity = [ordered]@{
        status = "adapted"
        sourceRepository = "https://github.com/thatcherfreeman/utility-dctls.git"
        sourceCommit = "a495531de3e4704a0a6e0113daa69be303172ed0"
        license = "MIT"
        licensePath = "LICENSE"
        licenseSha256 = "3b78284da28dedb1c33ff27961a9dede3e030bc3fdfeae2400afe4b22e6f87aa"
    }
    if (Test-Fo4HdrSmoothTetraIdentityMismatch) {
        throw "The locked Smooth Tetra selective-color authority changed."
    }
    foreach ($identity in @(
            "Smooth Tetra",
            "Copyright (c) 2023 Thatcher Freeman",
            "Juan Pablo Zambrano",
            "MIT"
    )) {
        if (-not $noticesText.Contains($identity,
                [StringComparison]::OrdinalIgnoreCase)) {
            throw "Smooth Tetra notice is missing: $identity"
        }
    }
}

function Test-Fo4HdrSourceFilesMismatch {
    param($Actual, [object[]]$Expected)
    $files = @($Actual.sourceFiles)
    if ($files.Count -ne $Expected.Count) { return $true }
    for ($index = 0; $index -lt $Expected.Count; ++$index) {
        if ($files[$index].path -cne $Expected[$index].Path -or
            $files[$index].sha256 -cne $Expected[$index].Sha256) { return $true }
    }
    return $false
}

function Assert-Fo4HdrNoticeIdentities {
    param([string]$Name, [string[]]$Identities)
    foreach ($identity in $Identities) {
        if (-not $noticesText.Contains($identity, [StringComparison]::Ordinal)) {
            throw "$Name notice is missing: $identity"
        }
    }
}

function Assert-Fo4HdrPinnedAdaptation {
    param([string]$Name, $Actual, [Collections.IDictionary]$Identity, [object[]]$Files)
    if (-not (Test-Fo4HdrIdentityFields $Actual $Identity) -or
        (Test-Fo4HdrSourceFilesMismatch $Actual $Files)) {
        throw "The locked $Name authority changed."
    }
}

# Ottosson's gamut clipping, which bounds the image controls' Perceptual saturation and ends
# Kinematic, Dynamic and 3DCF.
function Assert-Fo4HdrOklabGamutClippingAuthority {
    $page = "posts/gamutclipping/index.html"
    $pageSha256 = "94dfab2f7eabd1f11e7c01fe7b3951772b21811f95907415f75158b1f0dcd707"
    Assert-Fo4HdrPinnedAdaptation "Oklab gamut clipping" $lock.oklabGamutClipping ([ordered]@{
            status = "adapted"
            sourceRepository = "https://github.com/bottosson/bottosson.github.io.git"
            sourceCommit = "7561fbab5c8b982020ed212aebb0b8620c44b228"
            license = "MIT"
            licensePath = $page
            licenseSha256 = $pageSha256
        }) @(@{ Path = $page; Sha256 = $pageSha256 })
    Assert-Fo4HdrNoticeIdentities "Oklab gamut clipping" @(
        $page, "Copyright (c) 2021 Bj$([char]0xF6)rn Ottosson")
}

# The NVIDIA RTX Remix local tonemapper that Local Tone Mapping adapts.
function Assert-Fo4HdrRtxRemixLocalToneMappingAuthority {
    Assert-Fo4HdrPinnedAdaptation "RTX Remix local tone mapping" $lock.rtxRemixLocalToneMapping `
        ([ordered]@{
            status = "adapted"
            sourceRepository = "https://github.com/NVIDIAGameWorks/dxvk-remix.git"
            sourceCommit = "7a96c4d300859651656444a0f3d5650a7076a909"
            license = "MIT"
            licensePath = "src/dxvk/shaders/rtx/pass/local_tonemap/final_combine.comp.slang"
            licenseSha256 = "435c5c47a926e90671ef96ed3b63946145ab3d1407de52481fc4895e34db024b"
        }) @(
        @{ Path = "src/dxvk/rtx_render/rtx_local_tone_mapping.h"; Sha256 = "61000b572e1234e890a97b75f6c878b65e7bb5172b4aa6d8b92b452302a9995f" },
        @{ Path = "src/dxvk/shaders/rtx/pass/image_utils/generate_mipmap.comp.slang"; Sha256 = "50684d10a4b7c02b3e7e6175ccde3d5cf43bf18de230fef48a9332fd2fa8bf13" },
        @{ Path = "src/dxvk/shaders/rtx/pass/local_tonemap/blend.comp.slang"; Sha256 = "f7a5deffed6b03de8f061171e195f297369be81494bb0c5357cab195f1113ab0" },
        @{ Path = "src/dxvk/shaders/rtx/pass/local_tonemap/blend_laplacian.comp.slang"; Sha256 = "993555aedd45902b49be73b29cdcfb810d9d400f2e78ede01405c2d039a19ef5" },
        @{ Path = "src/dxvk/shaders/rtx/pass/local_tonemap/exposure_weight.comp.slang"; Sha256 = "1ebfc8cc92e9dfa27e11c29cc465187f530e671b07fdf7016cc48bca6bdca87c" },
        @{ Path = "src/dxvk/shaders/rtx/pass/local_tonemap/final_combine.comp.slang"; Sha256 = "435c5c47a926e90671ef96ed3b63946145ab3d1407de52481fc4895e34db024b" },
        @{ Path = "src/dxvk/shaders/rtx/pass/local_tonemap/luminance.comp.slang"; Sha256 = "013c5beb3360c4ebb64ca45f4abf88eb9575245cdd75203e71665bc9f7edfbd1" },
        @{ Path = "src/dxvk/shaders/rtx/pass/tonemap/tonemapping.slangh"; Sha256 = "fcc6acabb3c5305be8ad6aa48cf651fb6f035f6f3cc9eba2dfff6ba0b5ef8a5a" })
    Assert-Fo4HdrNoticeIdentities "RTX Remix local tone mapping" @(
        "NVIDIAGameWorks/dxvk-remix", "Copyright (c) 2022-2026, NVIDIA CORPORATION")
}

# The image controls' utility-dctls, SweetFX and Oklab gamut-clipping sources.
function Assert-Fo4HdrImageControlAuthorities {
    Assert-Fo4HdrPinnedAdaptation "utility-dctls image-control" $lock.utilityDctlsImageControls `
        ([ordered]@{
            status = "adapted"
            sourceRepository = "https://github.com/thatcherfreeman/utility-dctls.git"
            sourceCommit = "e78315c3600e23409f0f0cd7e1212af73323cbcb"
            license = "MIT"
            licensePath = "LICENSE"
            licenseSha256 = "3b78284da28dedb1c33ff27961a9dede3e030bc3fdfeae2400afe4b22e6f87aa"
        }) @(
        @{ Path = "Operations/Luminance Qualifier.dctl"
            Sha256 = "b4330096862817c4298a5892d10ada8cadcdb84802e66cd98734f3cfbe446f78" },
        @{ Path = "Effects/Subtractive Saturation.dctl"
            Sha256 = "762741f372d13e42d0e9b6b25d240548d45e52dd59155ebb98752d8729f1cbb8" },
        @{ Path = "Effects/LGGO Temperature Tint.dctl"
            Sha256 = "377cb4d6e55e5a63cd843cb2e066db8c409233fc45eb26a6c5970ae378a90faa" })
    Assert-Fo4HdrNoticeIdentities "utility-dctls image-control" @(
        "Subtractive Saturation.dctl", "Luminance Qualifier.dctl",
        "LGGO Temperature Tint.dctl", "Copyright (c) 2023 Thatcher Freeman")
    Assert-Fo4HdrPinnedAdaptation "SweetFX Vibrance" $lock.sweetFxVibrance ([ordered]@{
            status = "adapted"
            sourceRepository = "https://github.com/CeeJayDK/SweetFX.git"
            sourceCommit = "93ddf39b357f5da534ed6d34ba4ec8cc7dcfa361"
            license = "MIT"
            licensePath = "LICENSE"
            licenseSha256 = "9b2e0b3ff53493f211e39390947716cd16ee559303dac0713ad4b12228dbce51"
        }) @(
        @{ Path = "Shaders/SweetFX/Vibrance.fx"
            Sha256 = "b9189a28ca4a645a0e188f8396c81889d217e3c706e8900dfe6594d43e7c33eb" })
    Assert-Fo4HdrNoticeIdentities "SweetFX Vibrance" @(
        "Shaders/SweetFX/Vibrance.fx", "Copyright (c) 2014 CeeJayDK", "The MIT License (MIT)")
    Assert-Fo4HdrOklabGamutClippingAuthority
}

# The pinned sources of the OpenDRT, sigmoid and flim tone mappers, and of Color Processing's and
# Dithering's adaptations, by lock key: the
# locked identity, the adapted files and the identities their notices name.
$Fo4HdrToneMapperPins = @{
    openDrt = @{
        Name = "OpenDRT"
        Identity = [ordered]@{
            status = "adapted"
            sourceRepository = "https://github.com/jedypod/open-display-transform.git"
            sourceCommit = "d6e81ea69be2bea68ad93fc08bf4b711d1460395"
            license = "GPL-3.0-only"
            licensePath = "LICENSE"
            licenseSha256 = "3972dc9744f6499f0f9b2dbf76696f2ae7ad8af9b23dde66d6af86c9dfb36986"
        }
        Files = @(
            @{ Path = "display-transforms/opendrt/OpenDRT.dctl"
                Sha256 = "645ba89745691742c5403f8de5964b5934cd1c59bf06fb1f1a1f6b45f54830a1" })
        Notices = @("OpenDRT v1.1.0, written by Jed Smith", "https://github.com/jedypod/open-display-transform")
    }
    # darktable's sigmoid and its primaries helpers.
    darktableSigmoid = @{
        Name = "darktable sigmoid"
        Identity = [ordered]@{
            status = "adapted"
            sourceRepository = "https://github.com/darktable-org/darktable.git"
            sourceCommit = "71da58bafcb96a4309f6d40055c706daf8af0560"
            license = "GPL-3.0-only"
            licensePath = "LICENSE"
            licenseSha256 = "8ceb4b9ee5adedde47b31e975c1d90c73ad27b6b165a1dcd80c7c545eb65b903"
        }
        Files = @(
            @{ Path = "src/iop/sigmoid.c"
                Sha256 = "604f64efc7d8f1af29145fcdcbd8bc43c200ef0d956e03030fe366df66029cd2" },
            @{ Path = "src/common/custom_primaries.c"
                Sha256 = "f20becf0c57c5bcb27188af8b8a1b9cb1a6786468171d6425ef094658edfb866" },
            @{ Path = "src/common/colorspaces.c"
                Sha256 = "6321a48a761c690ca5b4165da0c57e8cc0ff1455e70b7006a657627019efd9b0" })
        Notices = @("src/iop/sigmoid.c", "src/common/custom_primaries.c", "src/common/colorspaces.c",
            "https://github.com/darktable-org/darktable")
    }
    # flim v1.2.0: its chain, helpers, curve and presets.
    flim = @{
        Name = "flim"
        Identity = [ordered]@{
            status = "adapted"
            sourceRepository = "https://github.com/bean-mhm/flim.git"
            sourceTag = "v1.2.0"
            sourceCommit = "e096cb9b2ea18988a323843e6c4a344aa6cb7962"
            license = "AGPL-3.0-only"
            licensePath = "LICENSE"
            licenseSha256 = "8486a10c4393cee1c25392769ddd3b2d6c242d6ec7928e1414efff7dfb2f07ef"
        }
        Files = @(
            @{ Path = "flim.py"
                Sha256 = "fa7b4a32ff61d225d3d52da91c44846e736b91f141588cbf41193fca7b3e048a" },
            @{ Path = "utils.py"
                Sha256 = "e4eecbb3a852c75d4a5c7920d58a51169f33a2e427b1df832ef16836462aac46" },
            @{ Path = "super_sigmoid.py"
                Sha256 = "d3a43748bac5b137ff103cb3d940f7c829acc8b87ff6fce1defb20f7f4e0b334" },
            @{ Path = "main.py"
                Sha256 = "e19aabb89fc744e8f6a912a557dc67e8445834f157ac436a1506bd1b7e581359" })
        Notices = @("flim.py", "utils.py", "super_sigmoid.py", "main.py", "https://github.com/bean-mhm/flim",
            "Hadi Farid")
    }
    # libre-dt-lab's base curve workflows and 3DCF, and their JzAzBz helpers.
    libreDtLab = @{
        Name = "libre-dt-lab"
        Identity = [ordered]@{
            status = "adapted"
            sourceRepository = "https://github.com/Christian-Bouhon/libre-dt-lab.git"
            sourceCommit = "8da5085f871653571ae31085672624bb909cb83f"
            license = "GPL-3.0-only"
            licensePath = "LICENSE"
            licenseSha256 = "8ceb4b9ee5adedde47b31e975c1d90c73ad27b6b165a1dcd80c7c545eb65b903"
        }
        Files = @(
            @{ Path = "src/iop/basecurve.c"
                Sha256 = "356da8126714095de4af1fa4e5fe0bbcf8767cd805e7f5d5250e253a5e392938" },
            @{ Path = "src/iop/3dcf.c"
                Sha256 = "c81c3c48caea4ba3418c8f53fe5c07d997732957cda934317962c1d2da1aae95" },
            @{ Path = "src/common/colorspaces_inline_conversions.h"
                Sha256 = "3b2abd590ac854da3f9735b172e3990e2bbc251bbfa8bcd3780b6fcea84e29dd" },
            @{ Path = "src/common/curve_tools.c"; Sha256 = "61c02e9dd5b887da96661fdb9c5e7dcb591d2c4c7d6f51b8aa336d3507a29e41" },
            @{ Path = "src/develop/imageop_math.h"; Sha256 = "232dca0854e1926ac5bcf679b5b38ce58086d3aefb31e7543cce75edbef6d844" })
        Notices = @("src/iop/basecurve.c", "src/iop/3dcf.c", "src/common/colorspaces_inline_conversions.h",
            "src/common/curve_tools.c", "src/develop/imageop_math.h", "Shawn Freeman, Udi Fuchs",
            "https://github.com/Christian-Bouhon/libre-dt-lab", "Christian Bouhon", "Copyright (c) 2016 MJP",
            "lib/Lib.Academy.Tonescale.ctl")
    }
    # Filament's triangular noise, which Dithering adapts; not a tone mapper, but checked alike.
    filamentDithering = @{
        Name = "Filament dithering"
        Identity = [ordered]@{
            status = "adapted"
            sourceRepository = "https://github.com/google/filament.git"
            sourceCommit = "57d1760b7e6ec403304fa27baccdbd26be5f12a8"
            license = "Apache-2.0"
            licensePath = "LICENSE"
            licenseSha256 = "02d70b593dd8e9355dd8e1ca8d13c303bee5bcaf3065b66ff6e4f534e1e6a2c1"
        }
        Files = @(
            @{ Path = "shaders/src/inline_dithering.fs"
                Sha256 = "508df201537e952829f7830e3e2328ea6d75dfdbcadbc8c1beae3a9ae6f49549" })
        Notices = @("google/filament", "Copyright (C) 2020 The Android Open Source Project")
    }
    # Filament's EVILS luminance scaling, which Color Processing adapts.
    filamentEvils = @{
        Name = "Filament EVILS"
        Identity = [ordered]@{
            status = "adapted"
            sourceRepository = "https://github.com/google/filament.git"
            sourceCommit = "95f846f183181632922ebd81d78c853d46ffa649"
            license = "Apache-2.0"
            licensePath = "LICENSE"
            licenseSha256 = "02d70b593dd8e9355dd8e1ca8d13c303bee5bcaf3065b66ff6e4f534e1e6a2c1"
        }
        Files = @(
            @{ Path = "filament/src/details/ColorGrading.cpp"
                Sha256 = "4f59b2deb66deb8d63f4cab04e46da15db11e3618f5bdae79f6d43b83f17d488" })
        Notices = @("google/filament", "Copyright (C) 2020 The Android Open Source Project")
    }
    # AMD FidelityFX LPM's mapping step, which Color Processing adapts.
    fidelityFxLpm = @{
        Name = "AMD FidelityFX LPM"
        Identity = [ordered]@{
            status = "adapted"
            sourceRepository = "https://github.com/GPUOpen-Effects/FidelityFX-LPM.git"
            sourceCommit = "ed6ecd5b8963d2ec24603809b90ecfa00a1c3614"
            license = "MIT"
            licensePath = "ffx-lpm/ffx_lpm.h"
            licenseSha256 = "7a7c0f376c89bcecd51fe8a5d8ba3b34ec59841e9915cb5b3e16ee87e9448c4d"
        }
        Files = @(
            @{ Path = "ffx-lpm/ffx_lpm.h"
                Sha256 = "7a7c0f376c89bcecd51fe8a5d8ba3b34ec59841e9915cb5b3e16ee87e9448c4d" })
        Notices = @("GPUOpen-Effects/FidelityFX-LPM", "Copyright (c) 2017-2019 Advanced Micro Devices, Inc.")
    }
}

# The SPDX expression each adapted source file carries, by expression. The audit rejects a
# listed file whose own expression differs, so relabelling an adaptation fails.
$Fo4HdrSourceSpdxPins = @{
    'AGPL-3.0-only' = @(
        'shaders/tonemap/Flim.hlsli'
        'src/tonemap/Flim.cpp'
    )
    'Apache-2.0' = @(
        'shaders/output/TriangleNoise.hlsli'
        'shaders/tonemap/ColorProcessingEvils.hlsli'
        'src/tonemap/Aces2.cpp'
        'src/tonemap/aces2/Aces2ColorAppearance.cpp'
        'src/tonemap/aces2/Aces2Model.hpp'
        'src/tonemap/aces2/Aces2Tables.cpp'
        'tests/support/reference/Aces2LmtSourceOracle.cpp'
        'tests/support/reference/Aces2LmtSourceOracle.hpp'
    )
    'CC-BY-SA-4.0' = @(
        'src/tonemap/film/stocks/fujifilm_crystal_archive_typeii.generated.cpp'
        'src/tonemap/film/stocks/kodak_2383.generated.cpp'
        'src/tonemap/film/stocks/kodak_2393.generated.cpp'
        'src/tonemap/film/stocks/kodak_ektacolor_edge.generated.cpp'
        'src/tonemap/film/stocks/kodak_endura_premier.generated.cpp'
        'src/tonemap/film/stocks/kodak_portra_endura.generated.cpp'
        'src/tonemap/film/stocks/kodak_supra_endura.generated.cpp'
        'src/tonemap/film/stocks/kodak_ultra_endura.generated.cpp'
    )
    'CC-BY-SA-4.0 AND GPL-3.0-only' = @(
        'src/tonemap/film/stocks/fujifilm_c200.generated.cpp'
        'src/tonemap/film/stocks/fujifilm_pro_400h.generated.cpp'
        'src/tonemap/film/stocks/fujifilm_xtra_400.generated.cpp'
        'src/tonemap/film/stocks/kodak_ektar_100.generated.cpp'
        'src/tonemap/film/stocks/kodak_gold_200.generated.cpp'
        'src/tonemap/film/stocks/kodak_portra_160.generated.cpp'
        'src/tonemap/film/stocks/kodak_portra_400.generated.cpp'
        'src/tonemap/film/stocks/kodak_portra_800.generated.cpp'
        'src/tonemap/film/stocks/kodak_portra_800_push1.generated.cpp'
        'src/tonemap/film/stocks/kodak_portra_800_push2.generated.cpp'
        'src/tonemap/film/stocks/kodak_ultramax_400.generated.cpp'
        'src/tonemap/film/stocks/kodak_verita_200d.generated.cpp'
        'src/tonemap/film/stocks/kodak_vision3_200t.generated.cpp'
        'src/tonemap/film/stocks/kodak_vision3_250d.generated.cpp'
        'src/tonemap/film/stocks/kodak_vision3_500t.generated.cpp'
        'src/tonemap/film/stocks/kodak_vision3_50d.generated.cpp'
    )
    'CC-BY-SA-4.0 AND GPL-3.0-only AND BSD-3-Clause' = @(
        'src/tonemap/film/FilmData.generated.hpp'
    )
    'GPL-3.0-only' = @(
        'shaders/tonemap/Basecurve.hlsli'
        'shaders/tonemap/Dcf.hlsli'
        'shaders/tonemap/Sigmoid.hlsli'
        'src/tonemap/Basecurve.cpp'
        'src/tonemap/BasecurveCurve.cpp'
        'src/tonemap/Dcf.cpp'
        'src/tonemap/OpenDrt.cpp'
        'src/tonemap/Sigmoid.cpp'
        'src/tonemap/Spektrafilm.cpp'
        'src/tonemap/film/FilmChain.cpp'
        'src/tonemap/film/FilmGamut.cpp'
        'src/tonemap/film/FilmGrain.cpp'
        'src/tonemap/film/FilmHdr.cpp'
        'src/tonemap/film/FilmModel.hpp'
        'src/tonemap/film/FilmStocks.cpp'
        'src/tonemap/film/FilmStocks.hpp'
        'src/tonemap/film/Halation.cpp'
        'src/ui/BasecurveSettings.cpp'
        'src/ui/ColorPages.cpp'
        'src/ui/ColorProcessingPage.cpp'
        'src/ui/DcfSettings.cpp'
        'src/ui/DiagnosticsPage.cpp'
        'src/ui/DisplayPages.cpp'
        'src/ui/FlimSettings.cpp'
        'src/ui/SettingsFields.cpp'
        'src/ui/SettingsMenu.cpp'
        'src/ui/SettingsPages.hpp'
        'src/ui/SigmoidSettings.cpp'
        'src/ui/WeatherResponsePage.cpp'
        'tests/unit/ui/ChoiceOrderTests.cpp'
        'tests/unit/ui/ColorProcessingPageTests.cpp'
        'tests/unit/ui/LibreDtLabSettingsTests.cpp'
        'tests/unit/ui/SettingsPageTests.cpp'
        'tests/unit/ui/SettingsTestPage.hpp'
    )
    'MIT' = @(
        'shaders/armor/EncodedComposition.cs.hlsl'
        'shaders/fallout4/CreativeGradeLut.ps.hlsl'
        'shaders/fallout4/CreativeGradeLutSdr.ps.hlsl'
        'shaders/fallout4/Fxaa.ps.hlsl'
        'shaders/fallout4/GameDepthOfField.ps.hlsl'
        'shaders/fallout4/ImageControls.hlsli'
        'shaders/fallout4/PerHue.hlsli'
        'shaders/fallout4/TemporalAa.ps.hlsl'
        'shaders/fallout4/TemporalAa2.ps.hlsl'
        'shaders/fallout4/TemporalIntermediate.hlsli'
        'shaders/fallout4/ToneMapA.ps.hlsl'
        'shaders/fallout4/ToneMapASdr.ps.hlsl'
        'shaders/fallout4/ToneMapB.ps.hlsl'
        'shaders/fallout4/ToneMapBSdr.ps.hlsl'
        'shaders/fallout4/ToneMapBypassCommon.hlsli'
        'shaders/fallout4/ToneMapNewA.ps.hlsl'
        'shaders/fallout4/ToneMapNewASdr.ps.hlsl'
        'shaders/fallout4/ToneMapNewB.ps.hlsl'
        'shaders/fallout4/ToneMapNewBSdr.ps.hlsl'
        'shaders/fallout4/Video.ps.hlsl'
        'shaders/tonemap/ColorProcessingLpm.hlsli'
        'shaders/tonemap/OklabGamutClip.hlsli'
        'shaders/tonemap/Gt7.hlsli'
        'src/graphics/RenoDxShaderIdentity.hpp'
        'src/graphics/resources/HdrResourcePolicy.hpp'
        'src/output/PerHue.cpp'
        'src/tonemap/Gt7.cpp'
        'src/tonemap/OklabGamutClip.cpp'
        'src/tonemap/OklabGamutClip.hpp'
        'tests/support/reference/PerHueSourceOracle.cpp'
        'tests/support/reference/PerHueSourceOracle.hpp'
    )
}

# A tone mapper's pinned adaptation, by its lock key in $Fo4HdrToneMapperPins.
function Assert-Fo4HdrToneMapperAuthority {
    param([string]$Key)
    $pin = $Fo4HdrToneMapperPins[$Key]
    Assert-Fo4HdrPinnedAdaptation $pin.Name $lock.$Key $pin.Identity $pin.Files
    Assert-Fo4HdrNoticeIdentities $pin.Name $pin.Notices
}

# spektrafilm's chain: its pin, license texts and adapted modules.
function Assert-Fo4HdrSpektrafilmAuthority {
    Assert-Fo4HdrPinnedAdaptation "spektrafilm" $lock.spektrafilm ([ordered]@{
            status = "adapted"
            sourceRepository = "https://github.com/andreavolpato/spektrafilm.git"
            sourceCommit = "3bb2c2d2801ff68b92019cf1dbcbb133d60832bc"
            license = "GPL-3.0-only"
            licensePath = "LICENSE"
            licenseSha256 = "3972dc9744f6499f0f9b2dbf76696f2ae7ad8af9b23dde66d6af86c9dfb36986"
            dataLicense = "CC-BY-SA-4.0"
            dataLicensePath = "SPEKTRAFILM_LICENSE.txt"
            dataLicenseSha256 = "76d629501783ae52e8d63aee1e054c1e1a9713b9fe7d36fb306e25b1d14b24e9"
        }) @(
        @{ Path = "src/spektrafilm/model/color_filters.py"
            Sha256 = "175aa801e228484880805e84af66bf1005fe916860fa4c36b955b4f5967579a7" },
        @{ Path = "src/spektrafilm/model/couplers.py"
            Sha256 = "706a1832cdfa0399b45e9a246b4c29ef669d42bf4d679080fb0346cf6ec5fcf3" },
        @{ Path = "src/spektrafilm/model/density_curves.py"
            Sha256 = "dc29948e4982112ecc900acad5e980514288cfd9f2caa5722a72eb5f37ffc692" },
        @{ Path = "src/spektrafilm/model/develop.py"
            Sha256 = "41dfe710e89188dcdc87b5ad87c56095efa44f3dbc9393095f95762e2c1d0c83" },
        @{ Path = "src/spektrafilm/model/diffusion.py"; Sha256 = "33358f7830e81f6e81e7c4d424f78bac877fefb2bf70511527ab1e0f75c3043b" },
        @{ Path = "src/spektrafilm/model/grain.py"; Sha256 = "110a702d1f03d08935e2f138e7c9c77ee8d44ef4af65956c323495fd70cb3f62" },
        @{ Path = "src/spektrafilm/runtime/params_builder.py"
            Sha256 = "edc4537e2b1e021eea4a46e746550185525f9bcc25610ae577f936ad513d99c2" },
        @{ Path = "src/spektrafilm/runtime/params_schema.py"; Sha256 = "3373d4cbc31476041dd5ae071ff00445313ac1a2d9d5e3517cf13dc5e87e18fa" },
        @{ Path = "src/spektrafilm/runtime/pipeline.py"
            Sha256 = "22d3772529270f936363ddfc5ae8f30e4ee2fa2a8d562ef359242d6de728f4e8" },
        @{ Path = "src/spektrafilm/runtime/services/color_reference.py"
            Sha256 = "ba893811bf5e88c75f324c6362cf66e2020afeeca86083c7158932486185219f" },
        @{ Path = "src/spektrafilm/runtime/stages/filming.py"
            Sha256 = "e5f7acc4a5d90b1452ff08cb8aee13dbeb28d08e9c6a31eff4471df5dcc6aa3e" },
        @{ Path = "src/spektrafilm/runtime/stages/printing.py"
            Sha256 = "6d47514f230c65ed60b0012be93277057bac4d3dd16089123aaa0ce99c0a25b0" },
        @{ Path = "src/spektrafilm/runtime/stages/scanning.py"
            Sha256 = "30078ef985e731b4b0150ed310ec1e2870fc6f7e037f5876c9afa2188b2cc99f" },
        @{ Path = "src/spektrafilm/utils/fast_interp_lut.py"
            Sha256 = "520c649ee63c4131ac178b45f363dc6e83130a5c0b03dc259d46347dabbe4e2f" },
        @{ Path = "src/spektrafilm/utils/gamut_compression.py"
            Sha256 = "4f7e6b48f8fd582c5ed3bb9559cf55a2c32be8b637cf90532b7979719fd13924" },
        @{ Path = "src/spektrafilm/utils/morph_curves.py"
            Sha256 = "f082d40c69f8f8c70f4d94ae947becf907609f2f56426c2fa7b9dd3006d4a6c9" },
        @{ Path = "src/spektrafilm/utils/spectral_upsampling.py"
            Sha256 = "6c51273383c6aa5538c3c742dfd46a6660300c8211936bfbbc498c64e60ef6ea" })
}

# spektrafilm's retained profiles and neutral print filters.
function Assert-Fo4HdrSpektrafilmData {
    $dataFiles = @(
        @{ Path = "src/spektrafilm/data/profiles/fujifilm_c200.json"; Sha256 = "30db07d88090aadc62e03d18c2c51f67a20a1673390c69f99933b7ed5406d2c8" },
        @{ Path = "src/spektrafilm/data/profiles/fujifilm_crystal_archive_typeii.json"; Sha256 = "0db98e5b8e2ed5248696e62bc39b7f21459a8812d64049b1275d7be995af873b" },
        @{ Path = "src/spektrafilm/data/profiles/fujifilm_pro_400h.json"; Sha256 = "da1be731ab79fb5535c43042494fa7298c942179abb68270b928aa012c629b31" },
        @{ Path = "src/spektrafilm/data/profiles/fujifilm_xtra_400.json"; Sha256 = "5f2a3642c7c8db5e750d7366c34b47d24b89ad78d2abe41da4b5282fd4286e58" },
        @{ Path = "src/spektrafilm/data/profiles/kodak_2383.json"; Sha256 = "eb7fdfa3b75a909bf5c400802f7401160c8017ed1ac3e8e0d1c8448d56fbe184" },
        @{ Path = "src/spektrafilm/data/profiles/kodak_2393.json"; Sha256 = "b564aece5e9fe43a5c7878d661a8c260c9f73a647a55899596c78487c79678dc" },
        @{ Path = "src/spektrafilm/data/profiles/kodak_ektacolor_edge.json"; Sha256 = "5db23694d478c35cc0f96d42f94da79e552b2f8eb0853767449a24ac0f0f890e" },
        @{ Path = "src/spektrafilm/data/profiles/kodak_ektar_100.json"; Sha256 = "60acbd46c75005771569eafb97f534a4495e9d4e1e9c1e419b90cea2676ec7cf" },
        @{ Path = "src/spektrafilm/data/profiles/kodak_endura_premier.json"; Sha256 = "fd37807d61eb730cda54e85d36640e35a0f8da58666bfc6aa83db888b2e364c2" },
        @{ Path = "src/spektrafilm/data/profiles/kodak_gold_200.json"; Sha256 = "aa8a0c1c7851fface3752f968cdf6c6d74a26fc9756a4460d3155d2382506b7c" },
        @{ Path = "src/spektrafilm/data/profiles/kodak_portra_160.json"; Sha256 = "1bc9b65a6940f3a4381e8d14d0ac43594aff9495051992ce4d7408e761549992" },
        @{ Path = "src/spektrafilm/data/profiles/kodak_portra_400.json"; Sha256 = "b5cdc73dbec8f462f488bca70bedf23fd13ce79969c0457e8ac2a2565d92bf5d" },
        @{ Path = "src/spektrafilm/data/profiles/kodak_portra_800_push1.json"; Sha256 = "dac9cbcd2442442d9dee90bd2d6a28dcc4b996635dcac0b44ac8ecd32c4b3a4f" },
        @{ Path = "src/spektrafilm/data/profiles/kodak_portra_800_push2.json"; Sha256 = "5ee01e4a00c157721738314313a43b46fcd5dae62ed3a7e4730f9054b66f6282" },
        @{ Path = "src/spektrafilm/data/profiles/kodak_portra_800.json"; Sha256 = "5b0c6e861c6273a2ecdf552525e80738037918e650a0dc206e095acfd02f8b43" },
        @{ Path = "src/spektrafilm/data/profiles/kodak_portra_endura.json"; Sha256 = "e3bb6069e02d088d8080d38ce28035816038f62786e2aff9176bf4aeeb4820a0" },
        @{ Path = "src/spektrafilm/data/profiles/kodak_supra_endura.json"; Sha256 = "3a0928013effbb33e81acd01db426937faa3a12021a267c54b4d96e916286bd6" },
        @{ Path = "src/spektrafilm/data/profiles/kodak_ultra_endura.json"; Sha256 = "319fa2514e9a6809fd09ce587c4f714effc035e7f9ebaeb3b55d9bc1b52c2a72" },
        @{ Path = "src/spektrafilm/data/profiles/kodak_ultramax_400.json"; Sha256 = "248b78bdcc4fdbe864e30f193f900059ecd98cbdb276c88ad8f6f5b520137901" },
        @{ Path = "src/spektrafilm/data/profiles/kodak_verita_200d.json"; Sha256 = "5d71a3f544721a71cfa0b0671ce1b5eda6dc1e6a09273810793d4bc821b272fc" },
        @{ Path = "src/spektrafilm/data/profiles/kodak_vision3_200t.json"; Sha256 = "4a28f049fd6bad67be98efdb058b413c6b3c022e2932b357b346d902c4c393c8" },
        @{ Path = "src/spektrafilm/data/profiles/kodak_vision3_250d.json"; Sha256 = "9ab85c8627c0533beb925b747e441e93beabe9e98c2429695b0a53866b56fcc7" },
        @{ Path = "src/spektrafilm/data/profiles/kodak_vision3_500t.json"; Sha256 = "d7beca68bf16db88dbb7373fd13a6a1150a57a911a54bb0309a760a6f9883329" },
        @{ Path = "src/spektrafilm/data/profiles/kodak_vision3_50d.json"; Sha256 = "fd426abc9de911682080db222020978dee4e8df7ca939bfcd5c9d0f6df249fa1" },
        @{ Path = "src/spektrafilm/data/filters/neutral_print_filters.json"; Sha256 = "8bbf8d8db76aecdc9e94bc0b1e31f3329553eeda56d210ab36294fa5e4bf3b13" })
    $locked = [pscustomobject]@{ sourceFiles = $lock.spektrafilm.dataFiles }
    if (Test-Fo4HdrSourceFilesMismatch $locked $dataFiles) {
        throw "The locked spektrafilm data files changed."
    }
}

# SpektraLab's HDR gain curve and CAM16 code, and the Colour data version.
function Assert-Fo4HdrSpektraLabAndColourAuthorities {
    Assert-Fo4HdrPinnedAdaptation "SpektraLab" $lock.spektraLab ([ordered]@{
            status = "adapted"
            sourceRepository = "https://github.com/JamesQiu2005/SpektraLab.git"
            sourceCommit = "e6fdcdb79c9b1e114e38f2ab12a505152d6e632f"
            license = "GPL-3.0-only"
            licensePath = "license/LICENSE"
            licenseSha256 = "3972dc9744f6499f0f9b2dbf76696f2ae7ad8af9b23dde66d6af86c9dfb36986"
        }) @(
        @{ Path = "app/SpektraLab/tools/gen_catalog.py"; Sha256 = "b09a2022c13c1056fbd2c72f9882fab9aa9d9175bfe80444acaa144a864dbd2f" },
        @{ Path = "engine/src/core/cam16.cpp"
            Sha256 = "478e4c0e412d86c2d723ff3f7d072ac2e2734b08c17b100337ea7f810b2fbb90" },
        @{ Path = "engine/src/core/hdr_curves.cpp"
            Sha256 = "d3b2f74977214a192f67519e72e926cad5bb554adb4755bd6675c5bedb6bb5cc" },
        @{ Path = "engine/src/pipeline/engine.cpp"
            Sha256 = "d9e0dfedad43b7d9646f0ef70717b1aadfd7152ec7b53b6933cc906d344a12db" })
    $colour = [ordered]@{
        status = "derived"
        package = "colour-science"
        version = "0.4.7"
        sourceRepository = "https://github.com/colour-science/colour.git"
        license = "BSD-3-Clause"
        licenseSha256 = "cd9efcd4b6ac5218189d90ffc25f9766f8411e62c5526c452145e1cc8b19baf7"
    }
    if (-not (Test-Fo4HdrIdentityFields $lock.colourScience $colour)) {
        throw "The locked Colour authority changed."
    }
}

# The spektrafilm tone mapper's sources, data and notices.
function Assert-Fo4HdrSpektrafilmToneMapperAuthorities {
    Assert-Fo4HdrSpektrafilmAuthority
    Assert-Fo4HdrSpektrafilmData
    Assert-Fo4HdrSpektraLabAndColourAuthorities
    Assert-Fo4HdrNoticeIdentities "spektrafilm" @(
        "Derived from spektrafilm by Andrea Volpato",
        "https://github.com/andreavolpato/spektrafilm",
        "Licensed CC BY-SA 4.0",
        "https://github.com/JamesQiu2005/SpektraLab",
        "Hanze Qiu",
        "Copyright 2013 Colour Developers")
}
function Assert-Fo4HdrGt7SourceFiles {
    foreach ($requiredPath in @(
            $gt7SourceRelative,
            "src/tonemap/Gt7.cpp",
            "shaders/tonemap/Gt7.hlsli"
    )) {
        if (-not (Test-Path -LiteralPath (
                    Join-Path $auditRoot $requiredPath
                ) -PathType Leaf)) {
            throw "GT7 corresponding-source file is missing: $requiredPath"
        }

    }
}

function Assert-Fo4HdrGt7Import {
    if (-not (Test-Path $gt7Source)) { return }
    if (-not $noticesText.Contains('Copyright (c) 2025 Polyphony Digital Inc.', [StringComparison]::Ordinal)) {
        throw "GT7 copyright is missing from notices."
    }
    $gt7 = Get-Content $gt7Lock -Raw | ConvertFrom-Json
    if (-not $gt7.reviewed) {
        throw "GT7 source is present but not marked reviewed."
    }
    $gt7Hash = (Get-Sha256 $gt7Source).ToLowerInvariant()
    if ($gt7Hash -ne $gt7.sha256.ToLowerInvariant()) {
        throw "GT7 source hash does not match its reviewed lock."
    }
    if (Test-Fo4HdrGt7LockMismatch) {
        throw "GT7 reviewed lock does not identify the official MIT source."
    }
    if (Test-Fo4HdrGt7ManifestMismatch) {
        throw "GT7 source, upstream lock, and versions.lock.json disagree."
    }
    Assert-Fo4HdrGt7SourceFiles
}

function Assert-Fo4HdrCommonLibCommitLocks {
    if ($lock.commonlib.commit -notmatch '^[0-9a-fA-F]{40}$') {
        throw "CommonLibF4 submodule exists but its commit is not locked."
    }

    if ($lock.commonlib.commonlibSharedCommit -notmatch
        '^[0-9a-fA-F]{40}$') {
        throw "commonlib-shared exists but its commit is not locked."
    }
    if ($lock.commonlib.dearModdingUiApiCommit -notmatch
        '^[0-9a-fA-F]{40}$') {
        throw "DearModdingUI API exists but its commit is not locked."
    }
}

function Assert-Fo4HdrCommonLibLicenseTexts {
    $commonLicense = Join-Path $commonlib "LICENSE"
    if (-not (Test-Path $commonLicense)) {
        throw "Pinned CommonLibF4 LICENSE file is missing."
    }

    Assert-Fo4HdrLicenseTextHash $commonLicense `
    ($lock.commonlib.licenseSha256.ToLowerInvariant()) `
    "CommonLibF4 LICENSE hash differs from versions.lock.json."
    Assert-Fo4HdrLicenseTextHash $commonLicense `
    ($expectedGplHash) `
    "Dear-Modding CommonLibF4 GPL license identity is invalid."
    $commonExceptions = Join-Path $commonlib "EXCEPTIONS"
    Assert-Fo4HdrLicenseTextHash $commonExceptions `
    ($lock.commonlib.exceptionsSha256.ToLowerInvariant()) `
    "CommonLibF4 EXCEPTIONS differs from versions.lock.json."
    Assert-Fo4HdrLicenseTextHash $commonExceptions `
    ((Get-Fo4HdrCanonicalTextSha256 $localExceptions)) `
    "Project exception text differs from pinned CommonLibF4."
    $commonOriginalMitLicense = Join-Path $commonlib "res\license\MIT"
    Assert-Fo4HdrLicenseTextHash $commonOriginalMitLicense `
    ($lock.commonlib.originalMitLicenseSha256.ToLowerInvariant()) `
    "CommonLibF4 original MIT license differs from versions.lock.json."
}

function Assert-Fo4HdrCommonLibLicense {
    $commonlib = Join-Path $auditRoot "lib\commonlibf4"
    if (Test-Path $commonlib) {
        Assert-Fo4HdrCommonLibCommitLocks

        if ($PackageRoot) {
            Assert-Fo4HdrCommonLibRepositoryDeclarations `
            -RepoRoot $auditRoot `
            -Lock $lock
        } else {
            Assert-Fo4HdrCommonLibGitIntegrity `
            -RepoRoot $auditRoot `
            -Lock $lock

        }

        Assert-Fo4HdrCommonLibLicenseTexts

        $sharedRoot =
        Join-Path $commonlib "lib\commonlib-shared"
        $sharedLicense = Join-Path $sharedRoot "LICENSE"
        Assert-Fo4HdrLicenseTextHash $sharedLicense `
        ($lock.commonlib.commonlibSharedLicenseSha256.ToLowerInvariant()) `
        "commonlib-shared LICENSE hash differs from versions.lock.json."
        Assert-Fo4HdrLicenseTextHash $sharedLicense `
        ((Get-Fo4HdrCanonicalTextSha256 $localGpl)) `
        "Project GPL text differs from pinned commonlib-shared."

        $sharedExceptions = Join-Path $sharedRoot "EXCEPTIONS"
        Assert-Fo4HdrLicenseTextHash $sharedExceptions `
        ($lock.commonlib.commonlibSharedExceptionsSha256.ToLowerInvariant()) `
        "commonlib-shared EXCEPTIONS differs from versions.lock.json."
        Assert-Fo4HdrLicenseTextHash $sharedExceptions `
        ((Get-Fo4HdrCanonicalTextSha256 $localExceptions)) `
        "Project exception text differs from pinned commonlib-shared."

        $dearModdingUiApiRoot =
        Join-Path $commonlib "lib\dearmoddingui-api"
        $dearModdingUiApiLicense =
        Join-Path $dearModdingUiApiRoot "LICENSE"
        Assert-Fo4HdrLicenseTextHash $dearModdingUiApiLicense `
        ($lock.commonlib.dearModdingUiApiLicenseSha256.ToLowerInvariant()) `
        "DearModdingUI API LICENSE differs from versions.lock.json."
    }
}
