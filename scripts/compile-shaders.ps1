# SPDX-License-Identifier: LicenseRef-FO4Isotope-GPL-3.0-or-later-with-CommonLibF4-Exceptions
[CmdletBinding()]
param(
    [string]$OutputDirectory,
    [string]$FxcPath,
    [switch]$PrintDependencyInfo
)

Set-StrictMode -Version Latest
$ErrorActionPreference = "Stop"

. (Join-Path $PSScriptRoot "internal/Project.Common.ps1")

$repoRoot = Get-Fo4HdrRepoRoot
$buildRoot = Join-Path $repoRoot "build"
if ([string]::IsNullOrWhiteSpace($OutputDirectory)) {
    $OutputDirectory = Join-Path $buildRoot "generated"
}
$OutputDirectory = [IO.Path]::GetFullPath($OutputDirectory)
if (-not (Test-IsSameOrChildPath $OutputDirectory $buildRoot)) {
    throw "Generated shaders must remain below the repository build directory."
}

$lock = Get-Content (Join-Path $repoRoot "versions.lock.json") -Raw |
    ConvertFrom-Json
$expectedSdk = [string]$lock.toolchain.observed.windowsSdk.version

function Test-ShaderSpecificationTestOnly {
    param([System.Collections.IDictionary]$Specification)
    return $Specification.Contains("TestOnly") -and $Specification.TestOnly
}
function Resolve-ValidatedFxcPath {
    param([string]$Candidate)
    $resolved = [IO.Path]::GetFullPath($candidate)
    if (-not (Test-Path -LiteralPath $resolved -PathType Leaf)) {
        throw "fxc.exe does not exist: $resolved"
    }
    if ($resolved -notmatch '(?i)[\\/]x64[\\/]fxc\.exe$') {
        throw "The approved x64 Windows SDK fxc.exe is required: $resolved"
    }

    $normalized = $resolved.Replace('/', '\')
    $versionSegment = "\bin\$expectedSdk\x64\fxc.exe"
    if (-not $normalized.EndsWith(
        $versionSegment,
        [StringComparison]::OrdinalIgnoreCase
    )) {
        throw (
            "fxc.exe is not from the locked Windows SDK $expectedSdk`: " +
            $resolved
        )
    }
    return $resolved
}

function Assert-RequiredShaderTokens {
    param([System.Collections.IDictionary]$Specification, [string]$ReflectionText)
    foreach ($token in @($specification.RequiredReflectionTokens)) {
        if (-not [string]::IsNullOrWhiteSpace($token) -and
            $reflectionText -notmatch [regex]::Escape($token)) {
            throw (
                "Reflection for $($specification.Source) is missing " +
                "required binding/signature token: $token"
            )
        }
    }
}

function Get-FxcCandidate {
    $candidate = $null
    if (-not [string]::IsNullOrWhiteSpace($FxcPath)) {
        $candidate = $FxcPath
    } elseif (-not [string]::IsNullOrWhiteSpace($env:FO4HDR_FXC)) {
        $candidate = $env:FO4HDR_FXC
    } else {
        $candidate = Get-Fo4HdrLockedFxcPath $expectedSdk
    }

    return $candidate
}

function Resolve-Fo4HdrFxc {
    $candidate = Get-FxcCandidate
    if ([string]::IsNullOrWhiteSpace($candidate)) {
        $command = Get-Command fxc.exe -CommandType Application `
            -ErrorAction SilentlyContinue | Select-Object -First 1
        if ($null -eq $command) {
            throw (
                "fxc.exe from Windows SDK $expectedSdk was not found. " +
                "Install that SDK or set FO4HDR_FXC to its x64 compiler."
            )
        }
        $candidate = $command.Source
    }

    return Resolve-ValidatedFxcPath $candidate
}

$fxc = Resolve-Fo4HdrFxc
$specifications = @(
    [ordered]@{ Name = "ArmorEncodedCompositionComputeShader"; Symbol = "kArmorEncodedCompositionComputeShader"; Source = "shaders/armor/EncodedComposition.cs.hlsl"; Profile = "cs_5_0"; RequiredReflectionTokens = @("dcl_constantbuffer CB13[1]", "dcl_uav_typed_texture2d (float,float,float,float) u0", "ld_uav_typed") },
    [ordered]@{ Name = "DeveloperExposureCaptureCs"; Symbol = "kDeveloperExposureCaptureCs"; Source = "shaders/diagnostics/DeveloperExposureCapture.cs.hlsl"; Profile = "cs_5_0"; RequiredReflectionTokens = @("dcl_constantbuffer CB2[2]", "dcl_resource_texture2d (float,float,float,float) t0", "dcl_uav_typed_texture2d (float,float,float,float) u0") },
    [ordered]@{ Name = "ToneMapA"; Symbol = "kToneMapA"; Source = "shaders/fallout4/ToneMapA.ps.hlsl"; Profile = "ps_5_0"; RequiredReflectionTokens = @("dcl_constantbuffer CB2[5]", "dcl_constantbuffer CB12[47]", "dcl_constantbuffer CB13[227]", "dcl_sampler s4", "dcl_resource_texture2d (float,float,float,float) t10", "dcl_resource_texture2d (float,float,float,float) t11", "dcl_resource_structured t8, 16", "dcl_resource_texture2d (float,float,float,float) t18", "dcl_resource_texture2d (float,float,float,float) t19", "dcl_resource_texture2d (float,float,float,float) t9", "dcl_resource_texture2d (float,float,float,float) t12", "dcl_resource_texture2d (float,float,float,float) t13", "dcl_resource_texture2d (float,float,float,float) t14", "dcl_resource_texture2d (float,float,float,float) t15", "dcl_resource_texture2d (float,float,float,float) t17", "dcl_output o0.xyzw") },
    [ordered]@{ Name = "ToneMapB"; Symbol = "kToneMapB"; Source = "shaders/fallout4/ToneMapB.ps.hlsl"; Profile = "ps_5_0"; RequiredReflectionTokens = @("dcl_constantbuffer CB2[6]", "dcl_constantbuffer CB12[47]", "dcl_constantbuffer CB13[227]", "dcl_sampler s4", "dcl_resource_texture2d (float,float,float,float) t10", "dcl_resource_texture2d (float,float,float,float) t11", "dcl_resource_structured t8, 16", "dcl_resource_texture2d (float,float,float,float) t18", "dcl_resource_texture2d (float,float,float,float) t19", "dcl_resource_texture2d (float,float,float,float) t9", "dcl_resource_texture2d (float,float,float,float) t12", "dcl_resource_texture2d (float,float,float,float) t13", "dcl_resource_texture2d (float,float,float,float) t14", "dcl_resource_texture2d (float,float,float,float) t15", "dcl_resource_texture2d (float,float,float,float) t17", "dcl_output o0.xyzw") },
    [ordered]@{ Name = "ToneMapNewA"; Symbol = "kToneMapNewA"; Source = "shaders/fallout4/ToneMapNewA.ps.hlsl"; Profile = "ps_5_0"; RequiredReflectionTokens = @("dcl_constantbuffer CB2[5]", "dcl_constantbuffer CB12[47]", "dcl_constantbuffer CB13[227]", "dcl_sampler s4", "dcl_resource_texture2d (float,float,float,float) t10", "dcl_resource_texture2d (float,float,float,float) t11", "dcl_resource_structured t8, 16", "dcl_resource_texture2d (float,float,float,float) t18", "dcl_resource_texture2d (float,float,float,float) t19", "dcl_resource_texture2d (float,float,float,float) t9", "dcl_resource_texture2d (float,float,float,float) t12", "dcl_resource_texture2d (float,float,float,float) t13", "dcl_resource_texture2d (float,float,float,float) t14", "dcl_resource_texture2d (float,float,float,float) t15", "dcl_resource_texture2d (float,float,float,float) t17", "dcl_output o0.xyzw") },
    [ordered]@{ Name = "ToneMapNewB"; Symbol = "kToneMapNewB"; Source = "shaders/fallout4/ToneMapNewB.ps.hlsl"; Profile = "ps_5_0"; RequiredReflectionTokens = @("dcl_constantbuffer CB2[6]", "dcl_constantbuffer CB12[47]", "dcl_constantbuffer CB13[227]", "dcl_sampler s4", "dcl_resource_texture2d (float,float,float,float) t10", "dcl_resource_texture2d (float,float,float,float) t11", "dcl_resource_structured t8, 16", "dcl_resource_texture2d (float,float,float,float) t18", "dcl_resource_texture2d (float,float,float,float) t19", "dcl_resource_texture2d (float,float,float,float) t9", "dcl_resource_texture2d (float,float,float,float) t12", "dcl_resource_texture2d (float,float,float,float) t13", "dcl_resource_texture2d (float,float,float,float) t14", "dcl_resource_texture2d (float,float,float,float) t15", "dcl_resource_texture2d (float,float,float,float) t17", "dcl_output o0.xyzw") },
    [ordered]@{ Name = "CreativeGradeLut"; Symbol = "kCreativeGradeLut"; Source = "shaders/fallout4/CreativeGradeLut.ps.hlsl"; Profile = "ps_5_0"; RequiredReflectionTokens = @("dcl_constantbuffer CB2[2]", "dcl_constantbuffer CB13[310]", "dcl_sampler s0", "dcl_sampler s3", "dcl_sampler s4", "dcl_sampler s5", "dcl_sampler s6", "dcl_sampler s7", "dcl_resource_texture2d (float,float,float,float) t0", "dcl_resource_texture3d (float,float,float,float) t3", "dcl_resource_texture3d (float,float,float,float) t4", "dcl_resource_texture3d (float,float,float,float) t5", "dcl_resource_texture3d (float,float,float,float) t6", "dcl_resource_texture3d (float,float,float,float) t7", "dcl_output o0.xyzw") },
    [ordered]@{ Name = "CreativeGradeLutInPlace"; Symbol = "kCreativeGradeLutInPlace"; Source = "shaders/fallout4/CreativeGradeLutInPlace.cs.hlsl"; EntryPoint = "mainInPlace"; Profile = "cs_5_0"; RequiredReflectionTokens = @("dcl_constantbuffer CB0[1]", "dcl_constantbuffer CB2[2]", "dcl_constantbuffer CB13[310]", "dcl_sampler s3", "dcl_sampler s4", "dcl_sampler s5", "dcl_sampler s6", "dcl_sampler s7", "dcl_resource_texture3d (float,float,float,float) t3", "dcl_resource_texture3d (float,float,float,float) t4", "dcl_resource_texture3d (float,float,float,float) t5", "dcl_resource_texture3d (float,float,float,float) t6", "dcl_resource_texture3d (float,float,float,float) t7", "dcl_uav_typed_texture2d (float,float,float,float) u0", "ld_uav_typed", "dcl_thread_group 8, 8, 1") },
    [ordered]@{ Name = "CreativeGradeLutHosted"; Symbol = "kCreativeGradeLutHosted"; Source = "shaders/fallout4/CreativeGradeLut.ps.hlsl"; EntryPoint = "mainHosted"; Profile = "ps_5_0"; RequiredReflectionTokens = @("dcl_constantbuffer CB2[2]", "dcl_constantbuffer CB13[310]", "dcl_sampler s0", "dcl_sampler s3", "dcl_sampler s4", "dcl_sampler s5", "dcl_sampler s6", "dcl_sampler s7", "dcl_resource_texture2d (float,float,float,float) t0", "dcl_resource_texture3d (float,float,float,float) t3", "dcl_resource_texture3d (float,float,float,float) t4", "dcl_resource_texture3d (float,float,float,float) t5", "dcl_resource_texture3d (float,float,float,float) t6", "dcl_resource_texture3d (float,float,float,float) t7", "dcl_output o0.xyzw") },
    [ordered]@{ Name = "CreativeGradeLutHostedGrain"; Symbol = "kCreativeGradeLutHostedGrain"; Source = "shaders/fallout4/CreativeGradeLut.ps.hlsl"; EntryPoint = "mainHosted"; Profile = "ps_5_0"; Defines = @("FO4HDR_FILM_GRAIN=1"); RequiredReflectionTokens = @("dcl_constantbuffer CB2[2]", "dcl_constantbuffer CB13[310]", "dcl_sampler s0", "dcl_sampler s3", "dcl_sampler s4", "dcl_sampler s5", "dcl_sampler s6", "dcl_sampler s7", "dcl_resource_texture2d (float,float,float,float) t0", "dcl_resource_texture3d (float,float,float,float) t3", "dcl_resource_texture3d (float,float,float,float) t4", "dcl_resource_texture3d (float,float,float,float) t5", "dcl_resource_texture3d (float,float,float,float) t6", "dcl_resource_texture3d (float,float,float,float) t7", "dcl_resource_texture2d (float,float,float,float) t17", "dcl_output o0.xyzw") },
    [ordered]@{ Name = "CreativeGradeLutHostedContained"; Symbol = "kCreativeGradeLutHostedContained"; Source = "shaders/fallout4/CreativeGradeLut.ps.hlsl"; EntryPoint = "mainHostedContained"; Profile = "ps_5_0"; RequiredReflectionTokens = @("dcl_constantbuffer CB2[2]", "dcl_constantbuffer CB13[310]", "dcl_sampler s0", "dcl_sampler s3", "dcl_sampler s4", "dcl_sampler s5", "dcl_sampler s6", "dcl_sampler s7", "dcl_resource_texture2d (float,float,float,float) t0", "dcl_resource_texture3d (float,float,float,float) t3", "dcl_resource_texture3d (float,float,float,float) t4", "dcl_resource_texture3d (float,float,float,float) t5", "dcl_resource_texture3d (float,float,float,float) t6", "dcl_resource_texture3d (float,float,float,float) t7", "dcl_output o0.xyzw") },
    [ordered]@{ Name = "CreativeGradeLutHostedContainedGrain"; Symbol = "kCreativeGradeLutHostedContainedGrain"; Source = "shaders/fallout4/CreativeGradeLut.ps.hlsl"; EntryPoint = "mainHostedContained"; Profile = "ps_5_0"; Defines = @("FO4HDR_FILM_GRAIN=1"); RequiredReflectionTokens = @("dcl_constantbuffer CB2[2]", "dcl_constantbuffer CB13[310]", "dcl_sampler s0", "dcl_sampler s3", "dcl_sampler s4", "dcl_sampler s5", "dcl_sampler s6", "dcl_sampler s7", "dcl_resource_texture2d (float,float,float,float) t0", "dcl_resource_texture3d (float,float,float,float) t3", "dcl_resource_texture3d (float,float,float,float) t4", "dcl_resource_texture3d (float,float,float,float) t5", "dcl_resource_texture3d (float,float,float,float) t6", "dcl_resource_texture3d (float,float,float,float) t7", "dcl_resource_texture2d (float,float,float,float) t17", "dcl_output o0.xyzw") },
    [ordered]@{ Name = "ToneMapASdr"; Symbol = "kToneMapASdr"; Source = "shaders/fallout4/ToneMapASdr.ps.hlsl"; Profile = "ps_5_0"; RequiredReflectionTokens = @("dcl_constantbuffer CB2[5]", "dcl_constantbuffer CB12[47]", "dcl_constantbuffer CB13[310]", "dcl_sampler s4", "dcl_sampler s7", "dcl_resource_texture2d (float,float,float,float) t3", "dcl_resource_texture2d (float,float,float,float) t10", "dcl_resource_texture2d (float,float,float,float) t11", "dcl_resource_structured t8, 16", "dcl_resource_texture2d (float,float,float,float) t18", "dcl_resource_texture2d (float,float,float,float) t19", "dcl_resource_texture2d (float,float,float,float) t9", "dcl_resource_texture2d (float,float,float,float) t12", "dcl_resource_texture2d (float,float,float,float) t13", "dcl_resource_texture2d (float,float,float,float) t14", "dcl_resource_texture2d (float,float,float,float) t15", "dcl_resource_texture3d (float,float,float,float) t7", "dcl_output o0.xyzw") },
    [ordered]@{ Name = "ToneMapBSdr"; Symbol = "kToneMapBSdr"; Source = "shaders/fallout4/ToneMapBSdr.ps.hlsl"; Profile = "ps_5_0"; RequiredReflectionTokens = @("dcl_constantbuffer CB2[6]", "dcl_constantbuffer CB12[47]", "dcl_constantbuffer CB13[310]", "dcl_sampler s4", "dcl_sampler s7", "dcl_resource_texture2d (float,float,float,float) t3", "dcl_resource_texture2d (float,float,float,float) t10", "dcl_resource_texture2d (float,float,float,float) t11", "dcl_resource_structured t8, 16", "dcl_resource_texture2d (float,float,float,float) t18", "dcl_resource_texture2d (float,float,float,float) t19", "dcl_resource_texture2d (float,float,float,float) t9", "dcl_resource_texture2d (float,float,float,float) t12", "dcl_resource_texture2d (float,float,float,float) t13", "dcl_resource_texture2d (float,float,float,float) t14", "dcl_resource_texture2d (float,float,float,float) t15", "dcl_resource_texture3d (float,float,float,float) t7", "dcl_output o0.xyzw") },
    [ordered]@{ Name = "ToneMapNewASdr"; Symbol = "kToneMapNewASdr"; Source = "shaders/fallout4/ToneMapNewASdr.ps.hlsl"; Profile = "ps_5_0"; RequiredReflectionTokens = @("dcl_constantbuffer CB2[5]", "dcl_constantbuffer CB12[47]", "dcl_constantbuffer CB13[310]", "dcl_sampler s4", "dcl_sampler s7", "dcl_resource_texture2d (float,float,float,float) t3", "dcl_resource_texture2d (float,float,float,float) t10", "dcl_resource_texture2d (float,float,float,float) t11", "dcl_resource_structured t8, 16", "dcl_resource_texture2d (float,float,float,float) t18", "dcl_resource_texture2d (float,float,float,float) t19", "dcl_resource_texture2d (float,float,float,float) t9", "dcl_resource_texture2d (float,float,float,float) t12", "dcl_resource_texture2d (float,float,float,float) t13", "dcl_resource_texture2d (float,float,float,float) t14", "dcl_resource_texture2d (float,float,float,float) t15", "dcl_resource_texture3d (float,float,float,float) t7", "dcl_output o0.xyzw") },
    [ordered]@{ Name = "ToneMapNewBSdr"; Symbol = "kToneMapNewBSdr"; Source = "shaders/fallout4/ToneMapNewBSdr.ps.hlsl"; Profile = "ps_5_0"; RequiredReflectionTokens = @("dcl_constantbuffer CB2[6]", "dcl_constantbuffer CB12[47]", "dcl_constantbuffer CB13[310]", "dcl_sampler s4", "dcl_sampler s7", "dcl_resource_texture2d (float,float,float,float) t3", "dcl_resource_texture2d (float,float,float,float) t10", "dcl_resource_texture2d (float,float,float,float) t11", "dcl_resource_structured t8, 16", "dcl_resource_texture2d (float,float,float,float) t18", "dcl_resource_texture2d (float,float,float,float) t19", "dcl_resource_texture2d (float,float,float,float) t9", "dcl_resource_texture2d (float,float,float,float) t12", "dcl_resource_texture2d (float,float,float,float) t13", "dcl_resource_texture2d (float,float,float,float) t14", "dcl_resource_texture2d (float,float,float,float) t15", "dcl_resource_texture3d (float,float,float,float) t7", "dcl_output o0.xyzw") },
    [ordered]@{ Name = "CreativeGradeLutSdr"; Symbol = "kCreativeGradeLutSdr"; Source = "shaders/fallout4/CreativeGradeLutSdr.ps.hlsl"; Profile = "ps_5_0"; RequiredReflectionTokens = @("dcl_constantbuffer CB2[2]", "dcl_constantbuffer CB13[28]", "dcl_sampler s0", "dcl_sampler s3", "dcl_sampler s4", "dcl_sampler s5", "dcl_sampler s6", "dcl_resource_texture2d (float,float,float,float) t0", "dcl_resource_texture3d (float,float,float,float) t3", "dcl_resource_texture3d (float,float,float,float) t4", "dcl_resource_texture3d (float,float,float,float) t5", "dcl_resource_texture3d (float,float,float,float) t6", "dcl_output o0.xyzw") },
    [ordered]@{ Name = "CreativeGradeLutSdrGrain"; Symbol = "kCreativeGradeLutSdrGrain"; Source = "shaders/fallout4/CreativeGradeLutSdr.ps.hlsl"; Profile = "ps_5_0"; Defines = @("FO4HDR_FILM_GRAIN=1"); RequiredReflectionTokens = @("dcl_constantbuffer CB2[2]", "dcl_constantbuffer CB13[221]", "dcl_sampler s0", "dcl_sampler s3", "dcl_sampler s4", "dcl_sampler s5", "dcl_sampler s6", "dcl_resource_texture2d (float,float,float,float) t0", "dcl_resource_texture3d (float,float,float,float) t3", "dcl_resource_texture3d (float,float,float,float) t4", "dcl_resource_texture3d (float,float,float,float) t5", "dcl_resource_texture3d (float,float,float,float) t6", "dcl_resource_texture2d (float,float,float,float) t17", "dcl_output o0.xyzw") },
    [ordered]@{ Name = "AffineGrade"; Symbol = "kAffineGrade"; Source = "shaders/fallout4/AffineGrade.ps.hlsl"; Profile = "ps_5_0"; RequiredReflectionTokens = @("dcl_constantbuffer CB2[2]", "dcl_constantbuffer CB13[310]", "dcl_sampler s0", "dcl_sampler s7", "dcl_resource_texture2d (float,float,float,float) t0", "dcl_resource_texture3d (float,float,float,float) t3", "dcl_resource_texture3d (float,float,float,float) t7", "dcl_output o0.xyzw") },
    [ordered]@{ Name = "AffinePrepare"; Symbol = "kAffinePrepare"; Source = "shaders/fallout4/AffinePrepare.cs.hlsl"; Profile = "cs_5_0"; RequiredReflectionTokens = @("dcl_constantbuffer CB2[2]", "dcl_resource_texture3d (float,float,float,float) t0", "dcl_resource_texture3d (float,float,float,float) t3", "dcl_uav_typed_texture3d (float,float,float,float) u0", "dcl_thread_group 8, 8, 8") },
    # One guide program per block side, so the base holds about 360 rows at every render size.
    [ordered]@{ Name = "LocalToneMappingPrepareBlock1Cs"; Symbol = "kLocalToneMappingPrepareBlock1Cs"; Source = "shaders/fallout4/LocalToneMappingPrepare.cs.hlsl"; Profile = "cs_5_0"; Defines = @("FO4HDR_LOCAL_TONE_MAPPING_BLOCK=1u"); RequiredReflectionTokens = @("dcl_constantbuffer CB0[9]", "dcl_constantbuffer CB2[2]", "dcl_resource_texture2d (float,float,float,float) t0", "dcl_resource_texture2d (float,float,float,float) t1", "dcl_resource_texture2d (float,float,float,float) t2", "dcl_resource_texture2d (float,float,float,float) t3", "dcl_uav_typed_texture2d (float,float,float,float) u0", "dcl_uav_typed_texture2d (float,float,float,float) u1", "dcl_uav_typed_texture2d (float,float,float,float) u2", "dcl_uav_typed_texture2d (uint,uint,uint,uint) u3", "dcl_uav_typed_texture2d (uint,uint,uint,uint) u4", "dcl_thread_group 8, 8, 1") },
    [ordered]@{ Name = "LocalToneMappingPrepareHalationBlock1Cs"; Symbol = "kLocalToneMappingPrepareHalationBlock1Cs"; Source = "shaders/fallout4/LocalToneMappingPrepare.cs.hlsl"; Profile = "cs_5_0"; Defines = @("FO4HDR_LOCAL_TONE_MAPPING_BLOCK=1u", "FO4HDR_HALATION=1"); RequiredReflectionTokens = @("dcl_constantbuffer CB0[9]", "dcl_constantbuffer CB2[2]", "dcl_resource_texture2d (float,float,float,float) t0", "dcl_resource_texture2d (float,float,float,float) t1", "dcl_resource_texture2d (float,float,float,float) t2", "dcl_resource_texture2d (float,float,float,float) t3", "dcl_uav_typed_texture2d (float,float,float,float) u0", "dcl_uav_typed_texture2d (float,float,float,float) u1", "dcl_uav_typed_texture2d (float,float,float,float) u2", "dcl_uav_typed_texture2d (uint,uint,uint,uint) u3", "dcl_uav_typed_texture2d (uint,uint,uint,uint) u4", "dcl_uav_typed_texture2d (float,float,float,float) u5", "dcl_uav_typed_texture2d (float,float,float,float) u6", "dcl_uav_typed_texture2d (float,float,float,float) u7", "dcl_thread_group 8, 8, 1") },
    [ordered]@{ Name = "LocalToneMappingPrepareBlock2Cs"; Symbol = "kLocalToneMappingPrepareBlock2Cs"; Source = "shaders/fallout4/LocalToneMappingPrepare.cs.hlsl"; Profile = "cs_5_0"; Defines = @("FO4HDR_LOCAL_TONE_MAPPING_BLOCK=2u"); RequiredReflectionTokens = @("dcl_constantbuffer CB0[9]", "dcl_constantbuffer CB2[2]", "dcl_resource_texture2d (float,float,float,float) t0", "dcl_resource_texture2d (float,float,float,float) t1", "dcl_resource_texture2d (float,float,float,float) t2", "dcl_resource_texture2d (float,float,float,float) t3", "dcl_uav_typed_texture2d (float,float,float,float) u0", "dcl_uav_typed_texture2d (float,float,float,float) u1", "dcl_uav_typed_texture2d (float,float,float,float) u2", "dcl_uav_typed_texture2d (uint,uint,uint,uint) u3", "dcl_uav_typed_texture2d (uint,uint,uint,uint) u4", "dcl_thread_group 8, 8, 1") },
    [ordered]@{ Name = "LocalToneMappingPrepareHalationBlock2Cs"; Symbol = "kLocalToneMappingPrepareHalationBlock2Cs"; Source = "shaders/fallout4/LocalToneMappingPrepare.cs.hlsl"; Profile = "cs_5_0"; Defines = @("FO4HDR_LOCAL_TONE_MAPPING_BLOCK=2u", "FO4HDR_HALATION=1"); RequiredReflectionTokens = @("dcl_constantbuffer CB0[9]", "dcl_constantbuffer CB2[2]", "dcl_resource_texture2d (float,float,float,float) t0", "dcl_resource_texture2d (float,float,float,float) t1", "dcl_resource_texture2d (float,float,float,float) t2", "dcl_resource_texture2d (float,float,float,float) t3", "dcl_uav_typed_texture2d (float,float,float,float) u0", "dcl_uav_typed_texture2d (float,float,float,float) u1", "dcl_uav_typed_texture2d (float,float,float,float) u2", "dcl_uav_typed_texture2d (uint,uint,uint,uint) u3", "dcl_uav_typed_texture2d (uint,uint,uint,uint) u4", "dcl_uav_typed_texture2d (float,float,float,float) u5", "dcl_uav_typed_texture2d (float,float,float,float) u6", "dcl_uav_typed_texture2d (float,float,float,float) u7", "dcl_thread_group 8, 8, 1") },
    [ordered]@{ Name = "LocalToneMappingPrepareBlock3Cs"; Symbol = "kLocalToneMappingPrepareBlock3Cs"; Source = "shaders/fallout4/LocalToneMappingPrepare.cs.hlsl"; Profile = "cs_5_0"; Defines = @("FO4HDR_LOCAL_TONE_MAPPING_BLOCK=3u"); RequiredReflectionTokens = @("dcl_constantbuffer CB0[9]", "dcl_constantbuffer CB2[2]", "dcl_resource_texture2d (float,float,float,float) t0", "dcl_resource_texture2d (float,float,float,float) t1", "dcl_resource_texture2d (float,float,float,float) t2", "dcl_resource_texture2d (float,float,float,float) t3", "dcl_uav_typed_texture2d (float,float,float,float) u0", "dcl_uav_typed_texture2d (float,float,float,float) u1", "dcl_uav_typed_texture2d (float,float,float,float) u2", "dcl_uav_typed_texture2d (uint,uint,uint,uint) u3", "dcl_uav_typed_texture2d (uint,uint,uint,uint) u4", "dcl_thread_group 8, 8, 1") },
    [ordered]@{ Name = "LocalToneMappingPrepareHalationBlock3Cs"; Symbol = "kLocalToneMappingPrepareHalationBlock3Cs"; Source = "shaders/fallout4/LocalToneMappingPrepare.cs.hlsl"; Profile = "cs_5_0"; Defines = @("FO4HDR_LOCAL_TONE_MAPPING_BLOCK=3u", "FO4HDR_HALATION=1"); RequiredReflectionTokens = @("dcl_constantbuffer CB0[9]", "dcl_constantbuffer CB2[2]", "dcl_resource_texture2d (float,float,float,float) t0", "dcl_resource_texture2d (float,float,float,float) t1", "dcl_resource_texture2d (float,float,float,float) t2", "dcl_resource_texture2d (float,float,float,float) t3", "dcl_uav_typed_texture2d (float,float,float,float) u0", "dcl_uav_typed_texture2d (float,float,float,float) u1", "dcl_uav_typed_texture2d (float,float,float,float) u2", "dcl_uav_typed_texture2d (uint,uint,uint,uint) u3", "dcl_uav_typed_texture2d (uint,uint,uint,uint) u4", "dcl_uav_typed_texture2d (float,float,float,float) u5", "dcl_uav_typed_texture2d (float,float,float,float) u6", "dcl_uav_typed_texture2d (float,float,float,float) u7", "dcl_thread_group 8, 8, 1") },
    [ordered]@{ Name = "LocalToneMappingPrepareBlock4Cs"; Symbol = "kLocalToneMappingPrepareBlock4Cs"; Source = "shaders/fallout4/LocalToneMappingPrepare.cs.hlsl"; Profile = "cs_5_0"; Defines = @("FO4HDR_LOCAL_TONE_MAPPING_BLOCK=4u"); RequiredReflectionTokens = @("dcl_constantbuffer CB0[9]", "dcl_constantbuffer CB2[2]", "dcl_sampler s0", "dcl_resource_texture2d (float,float,float,float) t0", "dcl_resource_texture2d (float,float,float,float) t1", "dcl_resource_texture2d (float,float,float,float) t2", "dcl_resource_texture2d (float,float,float,float) t3", "dcl_uav_typed_texture2d (float,float,float,float) u0", "dcl_uav_typed_texture2d (float,float,float,float) u1", "dcl_uav_typed_texture2d (float,float,float,float) u2", "dcl_uav_typed_texture2d (uint,uint,uint,uint) u3", "dcl_uav_typed_texture2d (uint,uint,uint,uint) u4", "dcl_thread_group 8, 8, 1") },
    [ordered]@{ Name = "LocalToneMappingPrepareAverageCs"; Symbol = "kLocalToneMappingPrepareAverageCs"; Source = "shaders/fallout4/LocalToneMappingPrepare.cs.hlsl"; Profile = "cs_5_0"; Defines = @("FO4HDR_LOCAL_TONE_MAPPING_BLOCK=4u", "FO4HDR_SCENE_AVERAGE=1"); RequiredReflectionTokens = @("dcl_constantbuffer CB0[9]", "dcl_constantbuffer CB2[2]", "dcl_sampler s0", "dcl_resource_texture2d (float,float,float,float) t0", "dcl_resource_texture2d (float,float,float,float) t1", "dcl_resource_texture2d (float,float,float,float) t2", "dcl_resource_texture2d (float,float,float,float) t3", "dcl_resource_texture2d (float,float,float,float) t4", "dcl_uav_typed_texture2d (float,float,float,float) u0", "dcl_uav_typed_texture2d (float,float,float,float) u1", "dcl_uav_typed_texture2d (float,float,float,float) u2", "dcl_uav_typed_texture2d (uint,uint,uint,uint) u3", "dcl_uav_typed_texture2d (uint,uint,uint,uint) u4", "dcl_thread_group 8, 8, 1") },
    [ordered]@{ Name = "LocalToneMappingPrepareHalationBlock4Cs"; Symbol = "kLocalToneMappingPrepareHalationBlock4Cs"; Source = "shaders/fallout4/LocalToneMappingPrepare.cs.hlsl"; Profile = "cs_5_0"; Defines = @("FO4HDR_LOCAL_TONE_MAPPING_BLOCK=4u", "FO4HDR_HALATION=1"); RequiredReflectionTokens = @("dcl_constantbuffer CB0[9]", "dcl_constantbuffer CB2[2]", "dcl_sampler s0", "dcl_resource_texture2d (float,float,float,float) t0", "dcl_resource_texture2d (float,float,float,float) t1", "dcl_resource_texture2d (float,float,float,float) t2", "dcl_resource_texture2d (float,float,float,float) t3", "dcl_uav_typed_texture2d (float,float,float,float) u0", "dcl_uav_typed_texture2d (float,float,float,float) u1", "dcl_uav_typed_texture2d (float,float,float,float) u2", "dcl_uav_typed_texture2d (uint,uint,uint,uint) u3", "dcl_uav_typed_texture2d (uint,uint,uint,uint) u4", "dcl_uav_typed_texture2d (float,float,float,float) u5", "dcl_uav_typed_texture2d (float,float,float,float) u6", "dcl_uav_typed_texture2d (float,float,float,float) u7", "dcl_thread_group 8, 8, 1") },
    [ordered]@{ Name = "LocalToneMappingPrepareBlock5Cs"; Symbol = "kLocalToneMappingPrepareBlock5Cs"; Source = "shaders/fallout4/LocalToneMappingPrepare.cs.hlsl"; Profile = "cs_5_0"; Defines = @("FO4HDR_LOCAL_TONE_MAPPING_BLOCK=5u"); RequiredReflectionTokens = @("dcl_constantbuffer CB0[9]", "dcl_constantbuffer CB2[2]", "dcl_sampler s0", "dcl_resource_texture2d (float,float,float,float) t0", "dcl_resource_texture2d (float,float,float,float) t1", "dcl_resource_texture2d (float,float,float,float) t2", "dcl_resource_texture2d (float,float,float,float) t3", "dcl_uav_typed_texture2d (float,float,float,float) u0", "dcl_uav_typed_texture2d (float,float,float,float) u1", "dcl_uav_typed_texture2d (float,float,float,float) u2", "dcl_uav_typed_texture2d (uint,uint,uint,uint) u3", "dcl_uav_typed_texture2d (uint,uint,uint,uint) u4", "dcl_thread_group 8, 8, 1") },
    [ordered]@{ Name = "LocalToneMappingPrepareHalationBlock5Cs"; Symbol = "kLocalToneMappingPrepareHalationBlock5Cs"; Source = "shaders/fallout4/LocalToneMappingPrepare.cs.hlsl"; Profile = "cs_5_0"; Defines = @("FO4HDR_LOCAL_TONE_MAPPING_BLOCK=5u", "FO4HDR_HALATION=1"); RequiredReflectionTokens = @("dcl_constantbuffer CB0[9]", "dcl_constantbuffer CB2[2]", "dcl_sampler s0", "dcl_resource_texture2d (float,float,float,float) t0", "dcl_resource_texture2d (float,float,float,float) t1", "dcl_resource_texture2d (float,float,float,float) t2", "dcl_resource_texture2d (float,float,float,float) t3", "dcl_uav_typed_texture2d (float,float,float,float) u0", "dcl_uav_typed_texture2d (float,float,float,float) u1", "dcl_uav_typed_texture2d (float,float,float,float) u2", "dcl_uav_typed_texture2d (uint,uint,uint,uint) u3", "dcl_uav_typed_texture2d (uint,uint,uint,uint) u4", "dcl_uav_typed_texture2d (float,float,float,float) u5", "dcl_uav_typed_texture2d (float,float,float,float) u6", "dcl_uav_typed_texture2d (float,float,float,float) u7", "dcl_thread_group 8, 8, 1") },
    [ordered]@{ Name = "LocalToneMappingPrepareBlock6Cs"; Symbol = "kLocalToneMappingPrepareBlock6Cs"; Source = "shaders/fallout4/LocalToneMappingPrepare.cs.hlsl"; Profile = "cs_5_0"; Defines = @("FO4HDR_LOCAL_TONE_MAPPING_BLOCK=6u"); RequiredReflectionTokens = @("dcl_constantbuffer CB0[9]", "dcl_constantbuffer CB2[2]", "dcl_sampler s0", "dcl_resource_texture2d (float,float,float,float) t0", "dcl_resource_texture2d (float,float,float,float) t1", "dcl_resource_texture2d (float,float,float,float) t2", "dcl_resource_texture2d (float,float,float,float) t3", "dcl_uav_typed_texture2d (float,float,float,float) u0", "dcl_uav_typed_texture2d (float,float,float,float) u1", "dcl_uav_typed_texture2d (float,float,float,float) u2", "dcl_uav_typed_texture2d (uint,uint,uint,uint) u3", "dcl_uav_typed_texture2d (uint,uint,uint,uint) u4", "dcl_thread_group 8, 8, 1") },
    [ordered]@{ Name = "LocalToneMappingPrepareHalationBlock6Cs"; Symbol = "kLocalToneMappingPrepareHalationBlock6Cs"; Source = "shaders/fallout4/LocalToneMappingPrepare.cs.hlsl"; Profile = "cs_5_0"; Defines = @("FO4HDR_LOCAL_TONE_MAPPING_BLOCK=6u", "FO4HDR_HALATION=1"); RequiredReflectionTokens = @("dcl_constantbuffer CB0[9]", "dcl_constantbuffer CB2[2]", "dcl_sampler s0", "dcl_resource_texture2d (float,float,float,float) t0", "dcl_resource_texture2d (float,float,float,float) t1", "dcl_resource_texture2d (float,float,float,float) t2", "dcl_resource_texture2d (float,float,float,float) t3", "dcl_uav_typed_texture2d (float,float,float,float) u0", "dcl_uav_typed_texture2d (float,float,float,float) u1", "dcl_uav_typed_texture2d (float,float,float,float) u2", "dcl_uav_typed_texture2d (uint,uint,uint,uint) u3", "dcl_uav_typed_texture2d (uint,uint,uint,uint) u4", "dcl_uav_typed_texture2d (float,float,float,float) u5", "dcl_uav_typed_texture2d (float,float,float,float) u6", "dcl_uav_typed_texture2d (float,float,float,float) u7", "dcl_thread_group 8, 8, 1") },
    [ordered]@{ Name = "LocalToneMappingPrepareBlock7Cs"; Symbol = "kLocalToneMappingPrepareBlock7Cs"; Source = "shaders/fallout4/LocalToneMappingPrepare.cs.hlsl"; Profile = "cs_5_0"; Defines = @("FO4HDR_LOCAL_TONE_MAPPING_BLOCK=7u"); RequiredReflectionTokens = @("dcl_constantbuffer CB0[9]", "dcl_constantbuffer CB2[2]", "dcl_sampler s0", "dcl_resource_texture2d (float,float,float,float) t0", "dcl_resource_texture2d (float,float,float,float) t1", "dcl_resource_texture2d (float,float,float,float) t2", "dcl_resource_texture2d (float,float,float,float) t3", "dcl_uav_typed_texture2d (float,float,float,float) u0", "dcl_uav_typed_texture2d (float,float,float,float) u1", "dcl_uav_typed_texture2d (float,float,float,float) u2", "dcl_uav_typed_texture2d (uint,uint,uint,uint) u3", "dcl_uav_typed_texture2d (uint,uint,uint,uint) u4", "dcl_thread_group 8, 8, 1") },
    [ordered]@{ Name = "LocalToneMappingPrepareHalationBlock7Cs"; Symbol = "kLocalToneMappingPrepareHalationBlock7Cs"; Source = "shaders/fallout4/LocalToneMappingPrepare.cs.hlsl"; Profile = "cs_5_0"; Defines = @("FO4HDR_LOCAL_TONE_MAPPING_BLOCK=7u", "FO4HDR_HALATION=1"); RequiredReflectionTokens = @("dcl_constantbuffer CB0[9]", "dcl_constantbuffer CB2[2]", "dcl_sampler s0", "dcl_resource_texture2d (float,float,float,float) t0", "dcl_resource_texture2d (float,float,float,float) t1", "dcl_resource_texture2d (float,float,float,float) t2", "dcl_resource_texture2d (float,float,float,float) t3", "dcl_uav_typed_texture2d (float,float,float,float) u0", "dcl_uav_typed_texture2d (float,float,float,float) u1", "dcl_uav_typed_texture2d (float,float,float,float) u2", "dcl_uav_typed_texture2d (uint,uint,uint,uint) u3", "dcl_uav_typed_texture2d (uint,uint,uint,uint) u4", "dcl_uav_typed_texture2d (float,float,float,float) u5", "dcl_uav_typed_texture2d (float,float,float,float) u6", "dcl_uav_typed_texture2d (float,float,float,float) u7", "dcl_thread_group 8, 8, 1") },
    [ordered]@{ Name = "LocalToneMappingPrepareBlock8Cs"; Symbol = "kLocalToneMappingPrepareBlock8Cs"; Source = "shaders/fallout4/LocalToneMappingPrepare.cs.hlsl"; Profile = "cs_5_0"; Defines = @("FO4HDR_LOCAL_TONE_MAPPING_BLOCK=8u"); RequiredReflectionTokens = @("dcl_constantbuffer CB0[9]", "dcl_constantbuffer CB2[2]", "dcl_sampler s0", "dcl_resource_texture2d (float,float,float,float) t0", "dcl_resource_texture2d (float,float,float,float) t1", "dcl_resource_texture2d (float,float,float,float) t2", "dcl_resource_texture2d (float,float,float,float) t3", "dcl_uav_typed_texture2d (float,float,float,float) u0", "dcl_uav_typed_texture2d (float,float,float,float) u1", "dcl_uav_typed_texture2d (float,float,float,float) u2", "dcl_uav_typed_texture2d (uint,uint,uint,uint) u3", "dcl_uav_typed_texture2d (uint,uint,uint,uint) u4", "dcl_thread_group 8, 8, 1") },
    [ordered]@{ Name = "LocalToneMappingPrepareAverageBlock8Cs"; Symbol = "kLocalToneMappingPrepareAverageBlock8Cs"; Source = "shaders/fallout4/LocalToneMappingPrepare.cs.hlsl"; Profile = "cs_5_0"; Defines = @("FO4HDR_LOCAL_TONE_MAPPING_BLOCK=8u", "FO4HDR_SCENE_AVERAGE=1"); RequiredReflectionTokens = @("dcl_constantbuffer CB0[9]", "dcl_constantbuffer CB2[2]", "dcl_sampler s0", "dcl_resource_texture2d (float,float,float,float) t0", "dcl_resource_texture2d (float,float,float,float) t1", "dcl_resource_texture2d (float,float,float,float) t2", "dcl_resource_texture2d (float,float,float,float) t3", "dcl_resource_texture2d (float,float,float,float) t4", "dcl_uav_typed_texture2d (float,float,float,float) u0", "dcl_uav_typed_texture2d (float,float,float,float) u1", "dcl_uav_typed_texture2d (float,float,float,float) u2", "dcl_uav_typed_texture2d (uint,uint,uint,uint) u3", "dcl_uav_typed_texture2d (uint,uint,uint,uint) u4", "dcl_thread_group 8, 8, 1") },
    [ordered]@{ Name = "LocalToneMappingPrepareHalationBlock8Cs"; Symbol = "kLocalToneMappingPrepareHalationBlock8Cs"; Source = "shaders/fallout4/LocalToneMappingPrepare.cs.hlsl"; Profile = "cs_5_0"; Defines = @("FO4HDR_LOCAL_TONE_MAPPING_BLOCK=8u", "FO4HDR_HALATION=1"); RequiredReflectionTokens = @("dcl_constantbuffer CB0[9]", "dcl_constantbuffer CB2[2]", "dcl_sampler s0", "dcl_resource_texture2d (float,float,float,float) t0", "dcl_resource_texture2d (float,float,float,float) t1", "dcl_resource_texture2d (float,float,float,float) t2", "dcl_resource_texture2d (float,float,float,float) t3", "dcl_uav_typed_texture2d (float,float,float,float) u0", "dcl_uav_typed_texture2d (float,float,float,float) u1", "dcl_uav_typed_texture2d (float,float,float,float) u2", "dcl_uav_typed_texture2d (uint,uint,uint,uint) u3", "dcl_uav_typed_texture2d (uint,uint,uint,uint) u4", "dcl_uav_typed_texture2d (float,float,float,float) u5", "dcl_uav_typed_texture2d (float,float,float,float) u6", "dcl_uav_typed_texture2d (float,float,float,float) u7", "dcl_thread_group 8, 8, 1") },
    [ordered]@{ Name = "HalationGatherCs"; Symbol = "kHalationGatherCs"; Source = "shaders/fallout4/HalationGather.cs.hlsl"; Profile = "cs_5_0"; RequiredReflectionTokens = @("dcl_constantbuffer CB0[9]", "dcl_resource_texture2d (float,float,float,float) t0", "dcl_resource_texture2d (float,float,float,float) t1", "dcl_resource_texture2d (float,float,float,float) t2", "dcl_resource_texture2d (float,float,float,float) t3", "dcl_uav_typed_texture2d (float,float,float,float) u0", "dcl_thread_group 8, 8, 1") },
    [ordered]@{ Name = "HalationBlurRowsCs"; Symbol = "kHalationBlurRowsCs"; Source = "shaders/fallout4/HalationBlur.cs.hlsl"; Profile = "cs_5_0"; RequiredReflectionTokens = @("dcl_constantbuffer CB0[9]", "dcl_sampler s0", "dcl_resource_texture2d (float,float,float,float) t0", "dcl_uav_typed_texture2d (float,float,float,float) u0", "dcl_thread_group 8, 8, 1") },
    [ordered]@{ Name = "HalationBlurColumnsCs"; Symbol = "kHalationBlurColumnsCs"; Source = "shaders/fallout4/HalationBlur.cs.hlsl"; Profile = "cs_5_0"; Defines = @("FO4HDR_HALATION_COLUMNS=1"); RequiredReflectionTokens = @("dcl_constantbuffer CB0[9]", "dcl_sampler s0", "dcl_resource_texture2d (float,float,float,float) t0", "dcl_uav_typed_texture2d (float,float,float,float) u0", "dcl_thread_group 8, 8, 1") },
    [ordered]@{ Name = "SceneLightMeasureCs"; Symbol = "kSceneLightMeasureCs"; Source = "shaders/fallout4/SceneLightMeasure.cs.hlsl"; Profile = "cs_5_0"; RequiredReflectionTokens = @("dcl_constantbuffer CB0[3]", "dcl_resource_texture2d (float,float,float,float) t0", "dcl_resource_texture2d (float,float,float,float) t1", "dcl_uav_structured u0, 16", "dcl_thread_group 32, 32, 1") },
    [ordered]@{ Name = "CharacterLightLevelCs"; Symbol = "kCharacterLightLevelCs"; Source = "shaders/fallout4/CharacterLightLevel.cs.hlsl"; Profile = "cs_5_0"; RequiredReflectionTokens = @("dcl_constantbuffer CB0[1]", "dcl_resource_texture2d (float,float,float,float) t0", "dcl_uav_typed_texture2d (float,float,float,float) u0", "dcl_thread_group 1, 1, 1") },
    [ordered]@{ Name = "LightMeterCs"; Symbol = "kLightMeterCs"; Source = "shaders/fallout4/LightMeter.cs.hlsl"; Profile = "cs_5_0"; RequiredReflectionTokens = @("dcl_sampler s0", "dcl_resource_texture2d (float,float,float,float) t0", "dcl_uav_typed_texture2d (uint,uint,uint,uint) u0", "dcl_thread_group 8, 8, 1") },
    [ordered]@{ Name = "EyeAdaptationCs"; Symbol = "kEyeAdaptationCs"; Source = "shaders/fallout4/EyeAdaptation.cs.hlsl"; Profile = "cs_5_0"; RequiredReflectionTokens = @("dcl_constantbuffer CB0[1]", "dcl_constantbuffer CB2[24], dynamicIndexed", "dcl_sampler s0", "dcl_resource_texture2d (float,float,float,float) t0", "dcl_resource_texture2d (float,float,float,float) t1", "dcl_resource_texture2d (uint,uint,uint,uint) t2", "dcl_uav_typed_texture2d (float,float,float,float) u0", "dcl_uav_typed_texture2d (float,float,float,float) u1", "dcl_uav_typed_texture2d (float,float,float,float) u2", "dcl_thread_group 1, 1, 1") },
    [ordered]@{ Name = "ToneCurveHistogramCountCs"; Symbol = "kToneCurveHistogramCountCs"; Source = "shaders/fallout4/ToneCurveHistogram.cs.hlsl"; EntryPoint = "mainCount"; Profile = "cs_5_0"; RequiredReflectionTokens = @("dcl_constantbuffer CB0[2]", "dcl_resource_texture2d (float,float,float,float) t0", "dcl_uav_typed_texture2d (uint,uint,uint,uint) u0", "dcl_thread_group 8, 8, 1") },
    [ordered]@{ Name = "ToneCurveHistogramPaintCs"; Symbol = "kToneCurveHistogramPaintCs"; Source = "shaders/fallout4/ToneCurveHistogram.cs.hlsl"; EntryPoint = "mainPaint"; Profile = "cs_5_0"; RequiredReflectionTokens = @("dcl_constantbuffer CB0[3]", "dcl_resource_texture2d (uint,uint,uint,uint) t1", "dcl_uav_typed_texture2d (float,float,float,float) u0", "dcl_uav_typed_texture2d (unorm,unorm,unorm,unorm) u1", "dcl_thread_group 1, 128, 1") },
    [ordered]@{ Name = "SoftGlowDownCs"; Symbol = "kSoftGlowDownCs"; Source = "shaders/fallout4/SoftGlow.cs.hlsl"; EntryPoint = "mainDown"; Profile = "cs_5_0"; RequiredReflectionTokens = @("dcl_sampler s0", "dcl_resource_texture2d (float,float,float,float) t0", "dcl_uav_typed_texture2d (float,float,float,float) u0", "dcl_thread_group 8, 8, 1") },
    [ordered]@{ Name = "SoftGlowUpCs"; Symbol = "kSoftGlowUpCs"; Source = "shaders/fallout4/SoftGlow.cs.hlsl"; EntryPoint = "mainUp"; Profile = "cs_5_0"; RequiredReflectionTokens = @("dcl_constantbuffer CB0[1]", "dcl_sampler s0", "dcl_resource_texture2d (float,float,float,float) t0", "dcl_resource_texture2d (float,float,float,float) t1", "dcl_uav_typed_texture2d (float,float,float,float) u0", "dcl_thread_group 8, 8, 1") },
    [ordered]@{ Name = "SoftGlowCombineCs"; Symbol = "kSoftGlowCombineCs"; Source = "shaders/fallout4/SoftGlow.cs.hlsl"; EntryPoint = "mainCombine"; Profile = "cs_5_0"; RequiredReflectionTokens = @("dcl_constantbuffer CB0[1]", "dcl_sampler s0", "dcl_resource_texture2d (float,float,float,float) t0", "dcl_resource_texture2d (float,float,float,float) t1", "dcl_uav_typed_texture2d (float,float,float,float) u0", "dcl_thread_group 8, 8, 1") },
    [ordered]@{ Name = "BloomBrightPass"; Symbol = "kBloomBrightPass"; Source = "shaders/fallout4/BloomBrightPass.ps.hlsl"; Profile = "ps_5_0"; RequiredReflectionTokens = @("dcl_constantbuffer CB2[17]", "dcl_constantbuffer CB13[227]", "dcl_sampler s0", "dcl_sampler s1", "dcl_resource_texture2d (float,float,float,float) t0", "dcl_resource_texture2d (float,float,float,float) t1", "dcl_output o0.xyzw") },
    [ordered]@{ Name = "SceneDownsample"; Symbol = "kSceneDownsample"; Source = "shaders/fallout4/SceneBlur.ps.hlsl"; Profile = "ps_5_0"; RequiredReflectionTokens = @("dcl_constantbuffer CB2[12]", "dcl_resource_texture2d (float,float,float,float) t0", "dcl_output o0.xyzw") },
    [ordered]@{ Name = "SceneBlur3"; Symbol = "kSceneBlur3"; Source = "shaders/fallout4/SceneBlur.ps.hlsl"; Profile = "ps_5_0"; Defines = @("FO4HDR_BLUR_SAMPLES=3"); RequiredReflectionTokens = @("dcl_constantbuffer CB2[5]", "dcl_sampler s0", "dcl_resource_texture2d (float,float,float,float) t0", "dcl_output o0.xyzw") },
    [ordered]@{ Name = "SceneBlur5"; Symbol = "kSceneBlur5"; Source = "shaders/fallout4/SceneBlur.ps.hlsl"; Profile = "ps_5_0"; Defines = @("FO4HDR_BLUR_SAMPLES=5"); RequiredReflectionTokens = @("dcl_constantbuffer CB2[7]", "dcl_sampler s0", "dcl_resource_texture2d (float,float,float,float) t0", "dcl_output o0.xyzw") },
    [ordered]@{ Name = "SceneBlur7"; Symbol = "kSceneBlur7"; Source = "shaders/fallout4/SceneBlur.ps.hlsl"; Profile = "ps_5_0"; Defines = @("FO4HDR_BLUR_SAMPLES=7"); RequiredReflectionTokens = @("dcl_constantbuffer CB2[9]", "dcl_sampler s0", "dcl_resource_texture2d (float,float,float,float) t0", "dcl_output o0.xyzw") },
    [ordered]@{ Name = "SceneBlur9"; Symbol = "kSceneBlur9"; Source = "shaders/fallout4/SceneBlur.ps.hlsl"; Profile = "ps_5_0"; Defines = @("FO4HDR_BLUR_SAMPLES=9"); RequiredReflectionTokens = @("dcl_constantbuffer CB2[11]", "dcl_sampler s0", "dcl_resource_texture2d (float,float,float,float) t0", "dcl_output o0.xyzw") },
    [ordered]@{ Name = "SceneBlur11"; Symbol = "kSceneBlur11"; Source = "shaders/fallout4/SceneBlur.ps.hlsl"; Profile = "ps_5_0"; Defines = @("FO4HDR_BLUR_SAMPLES=11"); RequiredReflectionTokens = @("dcl_constantbuffer CB2[13]", "dcl_sampler s0", "dcl_resource_texture2d (float,float,float,float) t0", "dcl_output o0.xyzw") },
    [ordered]@{ Name = "SceneBlur13"; Symbol = "kSceneBlur13"; Source = "shaders/fallout4/SceneBlur.ps.hlsl"; Profile = "ps_5_0"; Defines = @("FO4HDR_BLUR_SAMPLES=13"); RequiredReflectionTokens = @("dcl_constantbuffer CB2[15]", "dcl_sampler s0", "dcl_resource_texture2d (float,float,float,float) t0", "dcl_output o0.xyzw") },
    [ordered]@{ Name = "SceneBlur15"; Symbol = "kSceneBlur15"; Source = "shaders/fallout4/SceneBlur.ps.hlsl"; Profile = "ps_5_0"; Defines = @("FO4HDR_BLUR_SAMPLES=15"); RequiredReflectionTokens = @("dcl_constantbuffer CB2[17]", "dcl_sampler s0", "dcl_resource_texture2d (float,float,float,float) t0", "dcl_output o0.xyzw") },
    [ordered]@{ Name = "NeonTubeMask"; Symbol = "kNeonTubeMask"; Source = "shaders/fallout4/NeonTubeMask.ps.hlsl"; Profile = "ps_5_0"; RequiredReflectionTokens = @("dcl_constantbuffer CB13[2]", "dcl_input_ps_siv linear noperspective v0.w, position", "dcl_input_ps_sgv constant v1.x, is_front_face", "dcl_output o0.xy") },
    [ordered]@{ Name = "NeonTubeMaskTextured"; Symbol = "kNeonTubeMaskTextured"; Source = "shaders/fallout4/NeonTubeMask.ps.hlsl"; Profile = "ps_5_0"; Defines = @("FO4HDR_TEXTURED=1"); RequiredReflectionTokens = @("dcl_constantbuffer CB13[1]", "dcl_sampler s0", "dcl_resource_texture2d (float,float,float,float) t0", "dcl_input_ps linear v1.xy", "dcl_input_ps_siv linear noperspective v0.w, position", "dcl_output o0.xy") },
    [ordered]@{ Name = "NeonTubeDepth"; Symbol = "kNeonTubeDepth"; Source = "shaders/fallout4/NeonTubeDepth.ps.hlsl"; Profile = "ps_5_0"; RequiredReflectionTokens = @("dcl_constantbuffer CB1[1]", "dcl_constantbuffer CB12[21]", "dcl_constantbuffer CB13[2]", "dcl_resource_texture2d (float,float,float,float) t9", "dcl_output o0.x") },
    [ordered]@{ Name = "NeonTubeDepthSolid"; Symbol = "kNeonTubeDepthSolid"; Source = "shaders/fallout4/NeonTubeDepth.ps.hlsl"; Profile = "ps_5_0"; Defines = @("FO4HDR_SOLID=1"); RequiredReflectionTokens = @("dcl_constantbuffer CB1[1]", "dcl_constantbuffer CB12[21]", "dcl_constantbuffer CB13[2]", "dcl_resource_texture2d (float,float,float,float) t9", "dcl_output o0.x") },
    [ordered]@{ Name = "NeonTubeDepthVertexColor"; Symbol = "kNeonTubeDepthVertexColor"; Source = "shaders/fallout4/NeonTubeDepth.ps.hlsl"; Profile = "ps_5_0"; Defines = @("FO4HDR_VERTEX_COLOR=1"); RequiredReflectionTokens = @("dcl_constantbuffer CB1[1]", "dcl_constantbuffer CB12[21]", "dcl_constantbuffer CB13[2]", "dcl_resource_texture2d (float,float,float,float) t9", "dcl_input_ps linear v2.xyz", "dcl_output o0.x") },
    [ordered]@{ Name = "NeonTubeDepthTextured"; Symbol = "kNeonTubeDepthTextured"; Source = "shaders/fallout4/NeonTubeDepth.ps.hlsl"; Profile = "ps_5_0"; Defines = @("FO4HDR_TEXTURED=1"); RequiredReflectionTokens = @("dcl_constantbuffer CB12[21]", "dcl_constantbuffer CB13[2]", "dcl_resource_texture2d (float,float,float,float) t9", "dcl_output o0.x") },
    [ordered]@{ Name = "NeonTubeQuarter"; Symbol = "kNeonTubeQuarter"; Source = "shaders/fallout4/NeonTubeDepth.ps.hlsl"; Profile = "ps_5_0"; Defines = @("FO4HDR_QUARTER=1"); RequiredReflectionTokens = @("dcl_constantbuffer CB1[1]", "dcl_constantbuffer CB12[21]", "dcl_constantbuffer CB13[2]", "dcl_resource_texture2d (float,float,float,float) t9", "dcl_input_ps_siv linear noperspective v0.xyw, position", "dcl_output o0.x") },
    [ordered]@{ Name = "NeonTubeQuarterAnyColor"; Symbol = "kNeonTubeQuarterAnyColor"; Source = "shaders/fallout4/NeonTubeDepth.ps.hlsl"; Profile = "ps_5_0"; Defines = @("FO4HDR_QUARTER=1", "FO4HDR_TEXTURED=1"); RequiredReflectionTokens = @("dcl_constantbuffer CB12[21]", "dcl_constantbuffer CB13[2]", "dcl_resource_texture2d (float,float,float,float) t9", "dcl_input_ps_siv linear noperspective v0.xyw, position", "dcl_output o0.x") },
    [ordered]@{ Name = "NeonTubeQuarterSolid"; Symbol = "kNeonTubeQuarterSolid"; Source = "shaders/fallout4/NeonTubeDepth.ps.hlsl"; Profile = "ps_5_0"; Defines = @("FO4HDR_QUARTER=1", "FO4HDR_SOLID=1"); RequiredReflectionTokens = @("dcl_constantbuffer CB1[1]", "dcl_constantbuffer CB12[21]", "dcl_constantbuffer CB13[2]", "dcl_resource_texture2d (float,float,float,float) t9", "dcl_input_ps_siv linear noperspective v0.xyw, position", "dcl_output o0.x") },
    [ordered]@{ Name = "NeonTubeWideDepth"; Symbol = "kNeonTubeWideDepth"; Source = "shaders/fallout4/NeonTubeDepth.ps.hlsl"; Profile = "ps_5_0"; Defines = @("FO4HDR_FROM_QUARTER=1"); RequiredReflectionTokens = @("dcl_constantbuffer CB1[1]", "dcl_constantbuffer CB12[21]", "dcl_constantbuffer CB13[2]", "dcl_resource_texture2d (uint,uint,uint,uint) t8", "dcl_resource_texture2d (float,float,float,float) t9", "dcl_output o0.x") },
    [ordered]@{ Name = "NeonTubeWideDepthSolid"; Symbol = "kNeonTubeWideDepthSolid"; Source = "shaders/fallout4/NeonTubeDepth.ps.hlsl"; Profile = "ps_5_0"; Defines = @("FO4HDR_FROM_QUARTER=1", "FO4HDR_SOLID=1"); RequiredReflectionTokens = @("dcl_constantbuffer CB1[1]", "dcl_constantbuffer CB12[21]", "dcl_constantbuffer CB13[2]", "dcl_resource_texture2d (uint,uint,uint,uint) t8", "dcl_resource_texture2d (float,float,float,float) t9", "dcl_output o0.x") },
    [ordered]@{ Name = "NeonTubeWideDepthVertexColor"; Symbol = "kNeonTubeWideDepthVertexColor"; Source = "shaders/fallout4/NeonTubeDepth.ps.hlsl"; Profile = "ps_5_0"; Defines = @("FO4HDR_FROM_QUARTER=1", "FO4HDR_VERTEX_COLOR=1"); RequiredReflectionTokens = @("dcl_constantbuffer CB1[1]", "dcl_constantbuffer CB12[21]", "dcl_constantbuffer CB13[2]", "dcl_resource_texture2d (uint,uint,uint,uint) t8", "dcl_resource_texture2d (float,float,float,float) t9", "dcl_input_ps linear v2.xyz", "dcl_output o0.x") },
    [ordered]@{ Name = "NeonTubeWideDepthTextured"; Symbol = "kNeonTubeWideDepthTextured"; Source = "shaders/fallout4/NeonTubeDepth.ps.hlsl"; Profile = "ps_5_0"; Defines = @("FO4HDR_FROM_QUARTER=1", "FO4HDR_TEXTURED=1"); RequiredReflectionTokens = @("dcl_constantbuffer CB12[21]", "dcl_constantbuffer CB13[2]", "dcl_resource_texture2d (uint,uint,uint,uint) t8", "dcl_resource_texture2d (float,float,float,float) t9", "dcl_output o0.x") },
    [ordered]@{ Name = "NeonTube"; Symbol = "kNeonTube"; Source = "shaders/fallout4/NeonTube.ps.hlsl"; Profile = "ps_5_0"; RequiredReflectionTokens = @("dcl_constantbuffer CB1[3]", "dcl_constantbuffer CB2[15]", "dcl_constantbuffer CB12[21]", "dcl_constantbuffer CB13[3]", "dcl_sampler s0", "dcl_resource_texture2d (float,float,float,float) t0", "dcl_resource_texture2d (uint,uint,uint,uint) t8", "dcl_resource_texture2d (float,float,float,float) t9", "dcl_input_ps linear v1.xy", "dcl_input_ps linear v2.w", "dcl_output o0.xyzw") },
    [ordered]@{ Name = "NeonTubeVertexColor"; Symbol = "kNeonTubeVertexColor"; Source = "shaders/fallout4/NeonTube.ps.hlsl"; Profile = "ps_5_0"; Defines = @("FO4HDR_VERTEX_COLOR=1"); RequiredReflectionTokens = @("dcl_constantbuffer CB1[3]", "dcl_constantbuffer CB2[15]", "dcl_constantbuffer CB12[21]", "dcl_constantbuffer CB13[3]", "dcl_sampler s0", "dcl_resource_texture2d (float,float,float,float) t0", "dcl_resource_texture2d (uint,uint,uint,uint) t8", "dcl_resource_texture2d (float,float,float,float) t9", "dcl_input_ps linear v1.xy", "dcl_input_ps linear v2.xyzw", "dcl_input_ps linear v3.w", "dcl_output o0.xyzw") },
    [ordered]@{ Name = "NeonTubeTextured"; Symbol = "kNeonTubeTextured"; Source = "shaders/fallout4/NeonTube.ps.hlsl"; Profile = "ps_5_0"; Defines = @("FO4HDR_TEXTURED=1"); RequiredReflectionTokens = @("dcl_constantbuffer CB1[3]", "dcl_constantbuffer CB2[15]", "dcl_constantbuffer CB12[21]", "dcl_constantbuffer CB13[3]", "dcl_sampler s0", "dcl_resource_texture2d (float,float,float,float) t0", "dcl_resource_texture2d (uint,uint,uint,uint) t8", "dcl_resource_texture2d (float,float,float,float) t9", "dcl_input_ps linear v1.xy", "dcl_input_ps linear v2.w", "dcl_output o0.xyzw") },
    [ordered]@{ Name = "NeonTubeTexturedVertexColor"; Symbol = "kNeonTubeTexturedVertexColor"; Source = "shaders/fallout4/NeonTube.ps.hlsl"; Profile = "ps_5_0"; Defines = @("FO4HDR_TEXTURED=1", "FO4HDR_VERTEX_COLOR=1"); RequiredReflectionTokens = @("dcl_constantbuffer CB1[3]", "dcl_constantbuffer CB2[15]", "dcl_constantbuffer CB12[21]", "dcl_constantbuffer CB13[3]", "dcl_sampler s0", "dcl_resource_texture2d (float,float,float,float) t0", "dcl_resource_texture2d (uint,uint,uint,uint) t8", "dcl_resource_texture2d (float,float,float,float) t9", "dcl_input_ps linear v1.xy", "dcl_input_ps linear v2.xyzw", "dcl_input_ps linear v3.w", "dcl_output o0.xyzw") },
    [ordered]@{ Name = "NeonLightGatherCs"; Symbol = "kNeonLightGatherCs"; Source = "shaders/fallout4/NeonLight.cs.hlsl"; EntryPoint = "mainGather"; Profile = "cs_5_0"; Defines = @("FO4HDR_NEON_GATHER=1"); RequiredReflectionTokens = @("dcl_constantbuffer CB0[68]", "dcl_constantbuffer CB12[24]", "dcl_sampler s0", "dcl_resource_texture2d (float,float,float,float) t0", "dcl_resource_texture2d (float,float,float,float) t1", "dcl_resource_texture2d (float,float,float,float) t2", "dcl_uav_typed_texture2d (float,float,float,float) u0", "dcl_uav_typed_texture2d (float,float,float,float) u1", "dcl_thread_group 8, 8, 1") },
    [ordered]@{ Name = "NeonLightHalveCs"; Symbol = "kNeonLightHalveCs"; Source = "shaders/fallout4/NeonLight.cs.hlsl"; EntryPoint = "mainHalve"; Profile = "cs_5_0"; Defines = @("FO4HDR_NEON_HALVE=1"); RequiredReflectionTokens = @("dcl_sampler s0", "dcl_resource_texture2d (float,float,float,float) t0", "dcl_resource_texture2d (float,float,float,float) t1", "dcl_uav_typed_texture2d (float,float,float,float) u0", "dcl_uav_typed_texture2d (float,float,float,float) u1", "dcl_thread_group 8, 8, 1") },
    [ordered]@{ Name = "NeonLightMixCs"; Symbol = "kNeonLightMixCs"; Source = "shaders/fallout4/NeonLight.cs.hlsl"; EntryPoint = "mainMix"; Profile = "cs_5_0"; RequiredReflectionTokens = @("dcl_constantbuffer CB0[4]", "dcl_constantbuffer CB12[21]", "dcl_sampler s0", "dcl_resource_texture2d (float,float,float,float) t0", "dcl_resource_texture2d (float,float,float,float) t1", "dcl_uav_typed_texture2d (float,float,float,float) u0", "dcl_thread_group 8, 8, 1") },
    [ordered]@{ Name = "NeonLight"; Symbol = "kNeonLight"; Source = "shaders/fallout4/NeonLight.ps.hlsl"; Profile = "ps_5_0"; RequiredReflectionTokens = @("dcl_constantbuffer CB0[3]", "dcl_constantbuffer CB12[24]", "dcl_sampler s0", "dcl_resource_texture2d (float,float,float,float) t0", "dcl_resource_texture2d (float,float,float,float) t1", "dcl_resource_texture2d (float,float,float,float) t2", "dcl_resource_texture2d (float,float,float,float) t3", "dcl_output o0.xyzw") },
    [ordered]@{ Name = "LocalToneMappingDownsampleCs"; Symbol = "kLocalToneMappingDownsampleCs"; Source = "shaders/fallout4/LocalToneMappingDownsample.cs.hlsl"; Profile = "cs_5_0"; RequiredReflectionTokens = @("dcl_resource_texture2d (float,float,float,float) t0", "dcl_resource_texture2d (float,float,float,float) t1", "dcl_uav_typed_texture2d (float,float,float,float) u0", "dcl_uav_typed_texture2d (float,float,float,float) u1", "dcl_thread_group 8, 8, 1") },
    [ordered]@{ Name = "LocalToneMappingBlendCs"; Symbol = "kLocalToneMappingBlendCs"; Source = "shaders/fallout4/LocalToneMappingBlend.cs.hlsl"; Profile = "cs_5_0"; RequiredReflectionTokens = @("dcl_resource_texture2d (float,float,float,float) t0", "dcl_resource_texture2d (float,float,float,float) t1", "dcl_uav_typed_texture2d (float,float,float,float) u0", "dcl_thread_group 8, 8, 1") },
    [ordered]@{ Name = "LocalToneMappingLaplacianCs"; Symbol = "kLocalToneMappingLaplacianCs"; Source = "shaders/fallout4/LocalToneMappingLaplacian.cs.hlsl"; Profile = "cs_5_0"; RequiredReflectionTokens = @("dcl_constantbuffer CB0[3]", "dcl_resource_texture2d (float,float,float,float) t0", "dcl_resource_texture2d (float,float,float,float) t1", "dcl_resource_texture2d (float,float,float,float) t2", "dcl_resource_texture2d (float,float,float,float) t3", "dcl_uav_typed_texture2d (float,float,float,float) u0", "dcl_thread_group 8, 8, 1") },
    [ordered]@{ Name = "LocalToneMappingLaplacianShareCs"; Symbol = "kLocalToneMappingLaplacianShareCs"; Source = "shaders/fallout4/LocalToneMappingLaplacian.cs.hlsl"; Profile = "cs_5_0"; Defines = @("FO4HDR_LOCAL_TONE_MAPPING_SHARE=1"); RequiredReflectionTokens = @("dcl_constantbuffer CB0[3]", "dcl_resource_texture2d (float,float,float,float) t0", "dcl_resource_texture2d (float,float,float,float) t1", "dcl_resource_texture2d (float,float,float,float) t2", "dcl_resource_texture2d (float,float,float,float) t3", "dcl_uav_typed_texture2d (float,float,float,float) u0", "dcl_thread_group 8, 8, 1") },
    [ordered]@{ Name = "LocalToneMappingGainCs"; Symbol = "kLocalToneMappingGainCs"; Source = "shaders/fallout4/LocalToneMappingGain.cs.hlsl"; Profile = "cs_5_0"; RequiredReflectionTokens = @("dcl_constantbuffer CB0[9]", "dcl_constantbuffer CB2[2]", "dcl_resource_texture2d (float,float,float,float) t0", "dcl_resource_texture2d (float,float,float,float) t1", "dcl_resource_texture2d (float,float,float,float) t2", "dcl_resource_texture2d (float,float,float,float) t3", "dcl_uav_typed_texture2d (float,float,float,float) u0", "dcl_thread_group 8, 8, 1") },
    [ordered]@{ Name = "LocalToneMappingCoefficientsCs"; Symbol = "kLocalToneMappingCoefficientsCs"; Source = "shaders/fallout4/LocalToneMappingCoefficients.cs.hlsl"; Profile = "cs_5_0"; RequiredReflectionTokens = @("dcl_resource_texture2d (float,float,float,float) t0", "dcl_resource_texture2d (float,float,float,float) t1", "dcl_uav_typed_texture2d (float,float,float,float) u0", "dcl_thread_group 8, 8, 1") },
    [ordered]@{ Name = "LocalToneMappingMeasureCs"; Symbol = "kLocalToneMappingMeasureCs"; Source = "shaders/fallout4/LocalToneMappingMeasure.cs.hlsl"; Profile = "cs_5_0"; RequiredReflectionTokens = @("dcl_constantbuffer CB0[9]", "dcl_constantbuffer CB2[2]", "dcl_resource_texture2d (uint,uint,uint,uint) t0", "dcl_resource_texture2d (uint,uint,uint,uint) t1", "dcl_resource_texture2d (float,float,float,float) t2", "dcl_uav_typed_texture2d (float,float,float,float) u0", "ld_uav_typed", "dcl_thread_group 8, 8, 1") },
    [ordered]@{ Name = "TemporalAa"; Symbol = "kTemporalAa"; Source = "shaders/fallout4/TemporalAa.ps.hlsl"; Profile = "ps_5_0"; RequiredReflectionTokens = @("dcl_constantbuffer CB2[6]", "dcl_constantbuffer CB13[28]", "dcl_sampler s0", "dcl_sampler s1", "dcl_sampler s2", "dcl_sampler s3", "dcl_resource_texture2d (float,float,float,float) t0", "dcl_resource_texture2d (float,float,float,float) t1", "dcl_resource_texture2d (float,float,float,float) t2", "dcl_resource_texture2d (float,float,float,float) t3", "dcl_output o0.xyzw", "dcl_output o1.xyzw") },
    [ordered]@{ Name = "TemporalAa2"; Symbol = "kTemporalAa2"; Source = "shaders/fallout4/TemporalAa2.ps.hlsl"; Profile = "ps_5_0"; RequiredReflectionTokens = @("dcl_constantbuffer CB2[6]", "dcl_constantbuffer CB13[215]", "dcl_sampler s0", "dcl_sampler s1", "dcl_sampler s2", "dcl_sampler s3", "dcl_sampler s4", "dcl_resource_texture2d (float,float,float,float) t0", "dcl_resource_texture2d (float,float,float,float) t1", "dcl_resource_texture2d (float,float,float,float) t2", "dcl_resource_texture2d (float,float,float,float) t3", "dcl_resource_texture2d (float,float,float,float) t4", "dcl_output o0.xyzw", "dcl_output o1.xyzw") },
    [ordered]@{ Name = "TemporalAa2Grain"; Symbol = "kTemporalAa2Grain"; Source = "shaders/fallout4/TemporalAa2.ps.hlsl"; Profile = "ps_5_0"; Defines = @("FO4HDR_FILM_GRAIN=1"); RequiredReflectionTokens = @("dcl_constantbuffer CB2[6]", "dcl_constantbuffer CB13[221]", "dcl_sampler s0", "dcl_sampler s1", "dcl_sampler s2", "dcl_sampler s3", "dcl_sampler s4", "dcl_resource_texture2d (float,float,float,float) t0", "dcl_resource_texture2d (float,float,float,float) t1", "dcl_resource_texture2d (float,float,float,float) t2", "dcl_resource_texture2d (float,float,float,float) t3", "dcl_resource_texture2d (float,float,float,float) t4", "dcl_resource_texture2d (float,float,float,float) t17", "dcl_output o0.xyzw", "dcl_output o1.xyzw") },
    [ordered]@{ Name = "TemporalAaSdr"; Symbol = "kTemporalAaSdr"; Source = "shaders/fallout4/TemporalAa.ps.hlsl"; Profile = "ps_5_0"; Defines = @("FO4HDR_SDR_TEMPORAL=1"); RequiredReflectionTokens = @("dcl_constantbuffer CB2[6]", "dcl_constantbuffer CB13[28]", "dcl_sampler s0", "dcl_sampler s1", "dcl_sampler s2", "dcl_sampler s3", "dcl_resource_texture2d (float,float,float,float) t0", "dcl_resource_texture2d (float,float,float,float) t1", "dcl_resource_texture2d (float,float,float,float) t2", "dcl_resource_texture2d (float,float,float,float) t3", "dcl_output o0.xyzw", "dcl_output o1.xyzw") },
    [ordered]@{ Name = "TemporalAa2Sdr"; Symbol = "kTemporalAa2Sdr"; Source = "shaders/fallout4/TemporalAa2.ps.hlsl"; Profile = "ps_5_0"; Defines = @("FO4HDR_SDR_TEMPORAL=1"); RequiredReflectionTokens = @("dcl_constantbuffer CB2[6]", "dcl_constantbuffer CB13[28]", "dcl_sampler s0", "dcl_sampler s1", "dcl_sampler s2", "dcl_sampler s3", "dcl_sampler s4", "dcl_resource_texture2d (float,float,float,float) t0", "dcl_resource_texture2d (float,float,float,float) t1", "dcl_resource_texture2d (float,float,float,float) t2", "dcl_resource_texture2d (float,float,float,float) t3", "dcl_resource_texture2d (float,float,float,float) t4", "dcl_output o0.xyzw", "dcl_output o1.xyzw") },
    [ordered]@{ Name = "TemporalAa2SdrGrain"; Symbol = "kTemporalAa2SdrGrain"; Source = "shaders/fallout4/TemporalAa2.ps.hlsl"; Profile = "ps_5_0"; Defines = @("FO4HDR_FILM_GRAIN=1", "FO4HDR_SDR_TEMPORAL=1"); RequiredReflectionTokens = @("dcl_constantbuffer CB2[6]", "dcl_constantbuffer CB13[221]", "dcl_sampler s0", "dcl_sampler s1", "dcl_sampler s2", "dcl_sampler s3", "dcl_sampler s4", "dcl_resource_texture2d (float,float,float,float) t0", "dcl_resource_texture2d (float,float,float,float) t1", "dcl_resource_texture2d (float,float,float,float) t2", "dcl_resource_texture2d (float,float,float,float) t3", "dcl_resource_texture2d (float,float,float,float) t4", "dcl_resource_texture2d (float,float,float,float) t17", "dcl_output o0.xyzw", "dcl_output o1.xyzw") },
    [ordered]@{ Name = "Fxaa"; Symbol = "kFxaa"; Source = "shaders/fallout4/Fxaa.ps.hlsl"; Profile = "ps_5_0"; RequiredReflectionTokens = @("dcl_constantbuffer CB2[1]", "dcl_sampler s0", "dcl_resource_texture2d (float,float,float,float) t0", "dcl_output o0.xyzw") },
    [ordered]@{ Name = "GameDepthOfField"; Symbol = "kGameDepthOfField"; Source = "shaders/fallout4/GameDepthOfField.ps.hlsl"; Profile = "ps_5_0"; RequiredReflectionTokens = @("dcl_constantbuffer CB2[4]", "dcl_constantbuffer CB13[215]", "dcl_sampler s0", "dcl_sampler s1", "dcl_sampler s2", "dcl_resource_texture2d (float,float,float,float) t0", "dcl_resource_texture2d (float,float,float,float) t1", "dcl_resource_texture2d (float,float,float,float) t2", "dcl_output o0.xyzw") },
    [ordered]@{ Name = "Video"; Symbol = "kVideo"; Source = "shaders/fallout4/Video.ps.hlsl"; Profile = "ps_5_0"; RequiredReflectionTokens = @("dcl_constantbuffer CB13[2]", "dcl_sampler s0", "dcl_resource_texture2d (float,float,float,float) t0", "dcl_output o0.xyzw") },
    [ordered]@{ Name = "SkyDome"; Symbol = "kSkyDome"; Source = "shaders/fallout4/SkyDome.ps.hlsl"; Profile = "ps_5_0"; RequiredReflectionTokens = @("dcl_constantbuffer CB2[1]", "dcl_constantbuffer CB12[41]", "dcl_constantbuffer CB13[28]", "dcl_input_ps linear v1.xyz", "dcl_input_ps linear v2.xyzw", "dcl_input_ps linear v3.xyzw", "dcl_output o0.xyzw", "dcl_output o1.xyzw") },
    [ordered]@{ Name = "SkyDomeTextured"; Symbol = "kSkyDomeTextured"; Source = "shaders/fallout4/SkyDome.ps.hlsl"; Profile = "ps_5_0"; Defines = @("FO4HDR_SKY_TEXTURE=1"); RequiredReflectionTokens = @("dcl_constantbuffer CB2[1]", "dcl_constantbuffer CB12[41]", "dcl_constantbuffer CB13[28]", "dcl_sampler s0", "dcl_resource_texture2d (float,float,float,float) t0", "dcl_input_ps linear v1.xy", "dcl_input_ps linear v2.xyz", "dcl_input_ps linear v3.xyzw", "dcl_input_ps linear v4.xyzw", "dcl_output o0.xyzw", "dcl_output o1.xyzw") },
    [ordered]@{ Name = "UiBackdrop"; Symbol = "kUiBackdrop"; Source = "shaders/fallout4/UiBackdrop.ps.hlsl"; Profile = "ps_5_0"; RequiredReflectionTokens = @("dcl_constantbuffer CB0[20], dynamicIndexed", "dcl_constantbuffer CB1[1]", "dcl_constantbuffer CB2[15]", "dcl_sampler s0", "dcl_resource_texture2d (float,float,float,float) t0", "dcl_output o0.xyzw") },
    [ordered]@{ Name = "PresentPixelsPs"; Symbol = "kPresentPixelsPs"; Source = "shaders/output/PresentPixels.ps.hlsl"; Profile = "ps_5_0"; RequiredReflectionTokens = @("dcl_constantbuffer CB0[3]", "dcl_resource_texture2d (float,float,float,float) t0", "dcl_output o0.xyzw") },
    [ordered]@{ Name = "SharedUiSeedPs"; Symbol = "kSharedUiSeedPs"; Source = "shaders/output/SharedUiSeed.ps.hlsl"; Profile = "ps_5_0"; RequiredReflectionTokens = @("dcl_constantbuffer CB0[1]", "dcl_resource_texture2d (float,float,float,float) t0", "dcl_output o0.xyzw") },
    [ordered]@{ Name = "SharedUiSeedGrainPs"; Symbol = "kSharedUiSeedGrainPs"; Source = "shaders/output/SharedUiSeed.ps.hlsl"; Profile = "ps_5_0"; Defines = @("FO4HDR_FILM_GRAIN=1"); RequiredReflectionTokens = @("dcl_constantbuffer CB0[2]", "dcl_resource_texture2d (float,float,float,float) t0", "dcl_resource_texture2d (float,float,float,float) t1", "dcl_output o0.xyzw") },
    [ordered]@{ Name = "SharedUiSeedCs"; Symbol = "kSharedUiSeedCs"; Source = "shaders/output/SharedUiSeed.cs.hlsl"; Profile = "cs_5_0"; RequiredReflectionTokens = @("dcl_constantbuffer CB0[1]", "dcl_uav_typed_texture2d (float,float,float,float) u0", "ld_uav_typed", "dcl_thread_group 8, 8, 1") },
    [ordered]@{ Name = "SharedUiSeedGrainCs"; Symbol = "kSharedUiSeedGrainCs"; Source = "shaders/output/SharedUiSeed.cs.hlsl"; Profile = "cs_5_0"; Defines = @("FO4HDR_FILM_GRAIN=1"); RequiredReflectionTokens = @("dcl_constantbuffer CB0[2]", "dcl_uav_typed_texture2d (float,float,float,float) u0", "dcl_resource_texture2d (float,float,float,float) t1", "ld_uav_typed", "dcl_thread_group 8, 8, 1") },
    [ordered]@{ Name = "PresentFullscreenVs"; Symbol = "kPresentFullscreenVs"; Source = "shaders/output/PresentFullscreen.vs.hlsl"; Profile = "vs_5_0"; RequiredReflectionTokens = @("dcl_input_sgv v0.x, vertex_id", "dcl_output_siv o0.xyzw, position") },
    [ordered]@{ Name = "PresentTexcoordVs"; Symbol = "kPresentTexcoordVs"; Source = "shaders/output/PresentFullscreen.vs.hlsl"; EntryPoint = "mainTexcoord"; Profile = "vs_5_0"; RequiredReflectionTokens = @("dcl_input_sgv v0.x, vertex_id", "dcl_output_siv o0.xyzw, position", "dcl_output o1.xy") },
    [ordered]@{ Name = "UpscaledGrainPs"; Symbol = "kUpscaledGrainPs"; Source = "shaders/output/UpscaledGrain.ps.hlsl"; Profile = "ps_5_0"; RequiredReflectionTokens = @("dcl_constantbuffer CB13[221]", "dcl_resource_texture2d (float,float,float,float) t7", "dcl_resource_texture2d (float,float,float,float) t17", "dcl_input_ps_siv linear noperspective v0.xy, position", "dcl_output o0.xyzw") },
    [ordered]@{ Name = "UpscaledGrainLayerPs"; Symbol = "kUpscaledGrainLayerPs"; Source = "shaders/output/UpscaledGrain.ps.hlsl"; EntryPoint = "mainLayer"; Profile = "ps_5_0"; RequiredReflectionTokens = @("dcl_constantbuffer CB13[221]", "dcl_sampler s7", "dcl_resource_texture2d (float,float,float,float) t7", "dcl_resource_texture2d (float,float,float,float) t17", "dcl_input_ps_siv linear noperspective v0.xy, position", "dcl_input_ps linear v1.xy", "dcl_output o0.xyzw") }
)
$testSpecifications = @(
    [ordered]@{ Name = "SharedUiTemporalPs"; Symbol = "kSharedUiTemporalPs"; Source = "tests/shader/shaders/SharedUiSynthetic.ps.hlsl"; EntryPoint = "mainTemporal"; Profile = "ps_5_0"; TestOnly = $true; RequiredReflectionTokens = @("dcl_output o0.xyzw", "dcl_output o1.xyzw") },
    [ordered]@{ Name = "SharedUiSyntheticPs"; Symbol = "kSharedUiSyntheticPs"; Source = "tests/shader/shaders/SharedUiSynthetic.ps.hlsl"; Profile = "ps_5_0"; TestOnly = $true; RequiredReflectionTokens = @("dcl_constantbuffer CB0[4]", "dcl_resource_texture2d (float,float,float,float) t0", "dcl_output o0.xyzw") },
    [ordered]@{ Name = "FullscreenStateVs"; Symbol = "kFullscreenStateVs"; Source = "tests/shader/shaders/FullscreenState.vs.hlsl"; Profile = "vs_5_0"; TestOnly = $true },
    [ordered]@{ Name = "FullscreenStatePs"; Symbol = "kFullscreenStatePs"; Source = "tests/shader/shaders/FullscreenState.ps.hlsl"; Profile = "ps_5_0"; TestOnly = $true },
    [ordered]@{ Name = "FullscreenStateGs"; Symbol = "kFullscreenStateGs"; Source = "tests/shader/shaders/FullscreenState.gs.hlsl"; Profile = "gs_5_0"; TestOnly = $true },
    [ordered]@{ Name = "FullscreenStateHs"; Symbol = "kFullscreenStateHs"; Source = "tests/shader/shaders/FullscreenState.hs.hlsl"; Profile = "hs_5_0"; TestOnly = $true },
    [ordered]@{ Name = "FullscreenStateDs"; Symbol = "kFullscreenStateDs"; Source = "tests/shader/shaders/FullscreenState.ds.hlsl"; Profile = "ds_5_0"; TestOnly = $true },
    [ordered]@{ Name = "LayerEvaluationCs"; Symbol = "kLayerEvaluationCs"; Source = "tests/shader/shaders/LayerEvaluation.cs.hlsl"; Profile = "cs_5_0"; TestOnly = $true },
    [ordered]@{ Name = "TransferEvaluationCs"; Symbol = "kTransferEvaluationCs"; Source = "tests/shader/shaders/TransferEvaluation.cs.hlsl"; Profile = "cs_5_0"; TestOnly = $true },
    [ordered]@{ Name = "DitherStorePs"; Symbol = "kDitherStorePs"; Source = "tests/shader/shaders/DitherStore.ps.hlsl"; Profile = "ps_5_0"; TestOnly = $true; RequiredReflectionTokens = @("dcl_constantbuffer CB0[1]", "dcl_resource_texture2d (float,float,float,float) t0", "dcl_output o0.xyzw") },
    [ordered]@{ Name = "ArmorEncodedSourcePs"; Symbol = "kArmorEncodedSourcePs"; Source = "tests/shader/shaders/ArmorEncodedSource.ps.hlsl"; Profile = "ps_5_0"; TestOnly = $true; RequiredReflectionTokens = @("dcl_constantbuffer CB0[1]", "dcl_output o0.xyzw") },
    [ordered]@{ Name = "HdrGradeTransferCs"; Symbol = "kHdrGradeTransferCs"; Source = "tests/shader/shaders/HdrGradeTransfer.cs.hlsl"; Profile = "cs_5_0"; TestOnly = $true; RequiredReflectionTokens = @("dcl_resource_texture2d (float,float,float,float) t0", "dcl_resource_texture2d (float,float,float,float) t1", "dcl_resource_texture2d (float,float,float,float) t2", "dcl_uav_typed_texture2d (float,float,float,float) u0") },
    [ordered]@{ Name = "NativeGradeSamplingPs"; Symbol = "kNativeGradeSamplingPs"; Source = "tests/shader/shaders/NativeGradeSampling.ps.hlsl"; Profile = "ps_5_0"; TestOnly = $true; RequiredReflectionTokens = @("dcl_constantbuffer CB2[2]", "dcl_resource_texture2d (float,float,float,float) t0", "dcl_resource_texture3d (float,float,float,float) t3", "dcl_resource_texture3d (float,float,float,float) t6", "dcl_sampler s3", "dcl_sampler s6", "dcl_output o0.xyzw", "dcl_output o1.xyzw") },
    [ordered]@{ Name = "OperatorLutCs"; Symbol = "kOperatorLutCs"; Source = "tests/shader/shaders/OperatorLut.cs.hlsl"; Profile = "cs_5_0"; TestOnly = $true; RequiredReflectionTokens = @("dcl_constantbuffer CB0[189]", "dcl_sampler s7", "dcl_resource_texture2d (float,float,float,float) t0", "dcl_resource_texture3d (float,float,float,float) t7", "dcl_uav_typed_texture2d (float,float,float,float) u0") },
    [ordered]@{ Name = "SdrOperatorLutCs"; Symbol = "kSdrOperatorLutCs"; Source = "tests/shader/shaders/SdrOperatorLut.cs.hlsl"; Profile = "cs_5_0"; TestOnly = $true; RequiredReflectionTokens = @("dcl_constantbuffer CB0[189]", "dcl_sampler s7", "dcl_resource_texture2d (float,float,float,float) t0", "dcl_resource_texture3d (float,float,float,float) t7", "dcl_uav_typed_texture2d (float,float,float,float) u0") },
    [ordered]@{ Name = "FullscreenVs"; Symbol = "kFullscreenVs"; Source = "tests/shader/shaders/Fullscreen.vs.hlsl"; Profile = "vs_5_0"; TestOnly = $true; RequiredReflectionTokens = @("dcl_input_sgv v0.x, vertex_id", "dcl_output_siv o0.xyzw, position", "dcl_output o1.xyzw", "dcl_output o2.xyzw") },
    [ordered]@{ Name = "FullscreenUiBackdropVs"; Symbol = "kFullscreenUiBackdropVs"; Source = "tests/shader/shaders/Fullscreen.vs.hlsl"; EntryPoint = "mainUiBackdrop"; Profile = "vs_5_0"; TestOnly = $true; RequiredReflectionTokens = @("dcl_input_sgv v0.x, vertex_id", "dcl_output_siv o0.xyzw, position", "dcl_output o1.xyzw", "dcl_output o2.xyzw") },
    [ordered]@{ Name = "FullscreenSkyDomeVs"; Symbol = "kFullscreenSkyDomeVs"; Source = "tests/shader/shaders/Fullscreen.vs.hlsl"; EntryPoint = "mainSkyDome"; Profile = "vs_5_0"; TestOnly = $true; RequiredReflectionTokens = @("dcl_input_sgv v0.x, vertex_id", "dcl_output_siv o0.xyzw, position", "dcl_output o3.xyzw") },
    [ordered]@{ Name = "FullscreenSkyDomeTexturedVs"; Symbol = "kFullscreenSkyDomeTexturedVs"; Source = "tests/shader/shaders/Fullscreen.vs.hlsl"; EntryPoint = "mainSkyDomeTextured"; Profile = "vs_5_0"; TestOnly = $true; RequiredReflectionTokens = @("dcl_input_sgv v0.x, vertex_id", "dcl_output_siv o0.xyzw, position", "dcl_output o1.xy", "dcl_output o4.xyzw") },
    [ordered]@{ Name = "NeonTubeVs"; Symbol = "kNeonTubeVs"; Source = "tests/shader/shaders/NeonTube.vs.hlsl"; Profile = "vs_5_0"; TestOnly = $true; RequiredReflectionTokens = @("dcl_constantbuffer CB2[34]", "dcl_input_sgv v0.x, vertex_id", "dcl_output_siv o0.xyzw, position", "dcl_output o2.xyzw") },
    [ordered]@{ Name = "NeonTubeVertexColorVs"; Symbol = "kNeonTubeVertexColorVs"; Source = "tests/shader/shaders/NeonTube.vs.hlsl"; EntryPoint = "mainVertexColor"; Profile = "vs_5_0"; TestOnly = $true; RequiredReflectionTokens = @("dcl_constantbuffer CB2[34]", "dcl_input_sgv v0.x, vertex_id", "dcl_output_siv o0.xyzw, position", "dcl_output o3.xyzw") },
    [ordered]@{ Name = "NeonTubeStandInPs"; Symbol = "kNeonTubeStandInPs"; Source = "tests/shader/shaders/NeonTube.vs.hlsl"; EntryPoint = "mainStandIn"; Profile = "ps_5_0"; TestOnly = $true; RequiredReflectionTokens = @("dcl_output o0.xyzw") },
    [ordered]@{ Name = "NeonTubeForeignPs"; Symbol = "kNeonTubeForeignPs"; Source = "tests/shader/shaders/NeonTube.vs.hlsl"; EntryPoint = "mainForeign"; Profile = "ps_5_0"; TestOnly = $true; RequiredReflectionTokens = @("dcl_output o0.xyzw") },
    [ordered]@{ Name = "NeonTubeForeignVertexColorPs"; Symbol = "kNeonTubeForeignVertexColorPs"; Source = "tests/shader/shaders/NeonTube.vs.hlsl"; EntryPoint = "mainForeignVertexColor"; Profile = "ps_5_0"; TestOnly = $true; RequiredReflectionTokens = @("dcl_output o0.xyzw") },
    [ordered]@{ Name = "NeonTubeForeignTwoTargetsPs"; Symbol = "kNeonTubeForeignTwoTargetsPs"; Source = "tests/shader/shaders/NeonTube.vs.hlsl"; EntryPoint = "mainForeignTwoTargets"; Profile = "ps_5_0"; TestOnly = $true; RequiredReflectionTokens = @("dcl_output o1.xyzw") },
    [ordered]@{ Name = "CharacterLightPs"; Symbol = "kCharacterLightPs"; Source = "tests/shader/shaders/CharacterLight.ps.hlsl"; Profile = "ps_5_0"; TestOnly = $true; RequiredReflectionTokens = @("dcl_resource_texture2d (float,float,float,float) t8", "dcl_output o0.xyzw") },
    [ordered]@{ Name = "EyeAdaptationPs"; Symbol = "kEyeAdaptationPs"; Source = "tests/shader/shaders/EyeAdaptation.ps.hlsl"; Profile = "ps_5_0"; TestOnly = $true; RequiredReflectionTokens = @("dcl_constantbuffer CB2[24], dynamicIndexed", "dcl_sampler s0", "dcl_resource_texture2d (float,float,float,float) t0", "dcl_resource_texture2d (float,float,float,float) t1", "dcl_output o0.xyzw") },
    [ordered]@{ Name = "FogCompositePs"; Symbol = "kFogCompositePs"; Source = "tests/shader/shaders/FogComposite.ps.hlsl"; Profile = "ps_5_0"; TestOnly = $true; RequiredReflectionTokens = @("dcl_constantbuffer CB12[44]", "dcl_resource_texture2d (float,float,float,float) t0", "l(0.333333, 0.333333, 0.333333, 0.000000)", "dcl_output o0.xyzw") },
    [ordered]@{ Name = "FogCompositeSecondMeanPs"; Symbol = "kFogCompositeSecondMeanPs"; Source = "tests/shader/shaders/FogComposite.ps.hlsl"; Profile = "ps_5_0"; TestOnly = $true; Defines = @("FO4HDR_SECOND_MEAN=1"); RequiredReflectionTokens = @("dcl_constantbuffer CB12[44]", "dcl_resource_texture2d (float,float,float,float) t0", "l(0.333333, 0.333333, 0.333333, 0.000000)", "dcl_output o0.xyzw") },
    [ordered]@{ Name = "FogCompositeWithoutFogPs"; Symbol = "kFogCompositeWithoutFogPs"; Source = "tests/shader/shaders/FogComposite.ps.hlsl"; Profile = "ps_5_0"; TestOnly = $true; Defines = @("FO4HDR_LAST_ROW=42"); RequiredReflectionTokens = @("dcl_constantbuffer CB12[43]", "dcl_resource_texture2d (float,float,float,float) t0", "l(0.333333, 0.333333, 0.333333, 0.000000)", "dcl_output o0.xyzw") },
    [ordered]@{ Name = "UiBackdropStrippedPs"; Symbol = "kUiBackdropStrippedPs"; Source = "shaders/fallout4/UiBackdrop.ps.hlsl"; Profile = "ps_5_0"; TestOnly = $true; StripReflection = $true; RequiredReflectionTokens = @("dcl_constantbuffer CB0[20], dynamicIndexed", "dcl_output o0.xyzw") },
    [ordered]@{ Name = "ToneMapAWithoutLocalToneMapping"; Symbol = "kToneMapAWithoutLocalToneMapping"; Source = "tests/shader/shaders/ToneMapAWithoutLocalToneMapping.ps.hlsl"; Profile = "ps_5_0"; TestOnly = $true; RequiredReflectionTokens = @("dcl_constantbuffer CB2[5]", "dcl_output o0.xyzw") },
    [ordered]@{ Name = "ToneMapNewBWithoutLocalToneMapping"; Symbol = "kToneMapNewBWithoutLocalToneMapping"; Source = "tests/shader/shaders/ToneMapNewBWithoutLocalToneMapping.ps.hlsl"; Profile = "ps_5_0"; TestOnly = $true; RequiredReflectionTokens = @("dcl_constantbuffer CB2[6]", "dcl_output o0.xyzw") },
    [ordered]@{ Name = "ToneMapASdrWithoutLocalToneMapping"; Symbol = "kToneMapASdrWithoutLocalToneMapping"; Source = "tests/shader/shaders/ToneMapASdrWithoutLocalToneMapping.ps.hlsl"; Profile = "ps_5_0"; TestOnly = $true; RequiredReflectionTokens = @("dcl_constantbuffer CB2[5]", "dcl_output o0.xyzw") },
    [ordered]@{ Name = "ToneMapNewBSdrWithoutLocalToneMapping"; Symbol = "kToneMapNewBSdrWithoutLocalToneMapping"; Source = "tests/shader/shaders/ToneMapNewBSdrWithoutLocalToneMapping.ps.hlsl"; Profile = "ps_5_0"; TestOnly = $true; RequiredReflectionTokens = @("dcl_constantbuffer CB2[6]", "dcl_output o0.xyzw") }
)
$allSpecifications = @($specifications) + @($testSpecifications)

$generatedIncludeRoot = Join-Path $OutputDirectory "FO4Isotope"
$generatedBinaryRoot = Join-Path $generatedIncludeRoot "shaders"
$generatedTestBinaryRoot = Join-Path $generatedIncludeRoot "test-shaders"
$fxcVersion = (Get-Item -LiteralPath $fxc).VersionInfo.FileVersion

function Write-ShaderDependencyInfo {
    $outputs = @(
        (Join-Path $generatedIncludeRoot "ShippingShaders.generated.hpp")
        (Join-Path $generatedIncludeRoot "ShippingShaders.generated.cpp")
        (Join-Path $generatedIncludeRoot "TestShaders.generated.hpp")
        (Join-Path $generatedIncludeRoot "TestShaders.generated.cpp")
        (Join-Path $generatedBinaryRoot "manifest.json")
        (Join-Path $generatedTestBinaryRoot "manifest.json")
    )
    foreach ($specification in $allSpecifications) {
        $binaryRoot = if ((Test-ShaderSpecificationTestOnly $specification)) {
            $generatedTestBinaryRoot
        } else {
            $generatedBinaryRoot
        }
        $outputs += Join-Path $binaryRoot ($specification.Name + ".cso")
        $outputs += Join-Path $binaryRoot (
            $specification.Name + ".reflection.txt")
    }
    [ordered]@{
        compilerPath = $fxc
        compilerVersion = $fxcVersion
        outputs = @($outputs)
    } | ConvertTo-Json -Depth 3 -Compress
}

if ($PrintDependencyInfo) {
    Write-ShaderDependencyInfo
    return
}

$temporaryRoot = Join-Path $buildRoot (
    ".shader-generation-" + [Guid]::NewGuid().ToString("N"))
$utf8 = [Text.UTF8Encoding]::new($false, $true)
$normalizedOutputDirectory = $OutputDirectory.Replace('/', '\').
    TrimEnd([IO.Path]::DirectorySeparatorChar).
    ToUpperInvariant()
$outputDirectoryHash = [Convert]::ToHexString(
    [Security.Cryptography.SHA256]::HashData(
        $utf8.GetBytes($normalizedOutputDirectory)))
$generationMutex = [Threading.Mutex]::new(
    $false, "Local\FO4Isotope.ShaderGeneration.$outputDirectoryHash")
$generationMutexOwned = $false

function Publish-CompiledShader {
    param([System.Collections.IDictionary]$Specification, [string]$SourcePath, [string]$TemporaryCso, [string]$ReflectionText)
    $bytecode = [IO.File]::ReadAllBytes($temporaryCso)
    $sourceHash = (Get-FileHash -LiteralPath $sourcePath `
        -Algorithm SHA256).Hash.ToLowerInvariant()
    $bytecodeHash = [Convert]::ToHexString(
        [Security.Cryptography.SHA256]::HashData($bytecode)
    ).ToLowerInvariant()
    $reflectionBytes = $utf8.GetBytes($reflectionText)
    $reflectionHash = [Convert]::ToHexString(
        [Security.Cryptography.SHA256]::HashData($reflectionBytes)
    ).ToLowerInvariant()

    $binaryRoot = if ((Test-ShaderSpecificationTestOnly $specification)) {
        $generatedTestBinaryRoot
    } else {
        $generatedBinaryRoot
    }
    Write-IfChanged -Path (Join-Path $binaryRoot (
        $specification.Name + ".cso")) -Bytes $bytecode
    Write-IfChanged -Path (Join-Path $binaryRoot (
        $specification.Name + ".reflection.txt")) -Bytes $reflectionBytes

    return [pscustomobject]@{
        Specification = $specification
        Bytes = $bytecode
        SourceSha256 = $sourceHash
        BytecodeSha256 = $bytecodeHash
        ReflectionSha256 = $reflectionHash
    }
}

$byteLiterals = 0..255 | ForEach-Object { "std::byte{0x$($_.ToString('X2'))}" }

function Add-ShaderBytecodeDefinition {
    param([Text.StringBuilder]$Source, [psobject]$Item)
    $bytes = $Item.Bytes
    $lines = for ($offset = 0; $offset -lt $bytes.Length; $offset += 12) {
        $last = [Math]::Min($offset + 11, $bytes.Length - 1)
        "    " + ($byteLiterals[$bytes[$offset..$last]] -join ", ") + ",`n"
    }
    [void]$Source.Append("const std::array<std::byte, $($bytes.Length)> $($Item.Specification.Symbol) = {`n")
    [void]$Source.Append(-join $lines).Append("};`n`n")
}

function Assert-ShaderReflection {
    param([System.Collections.IDictionary]$Specification, [string]$ReflectionText)
    if ($reflectionText -notmatch [regex]::Escape($specification.Profile)) {
        throw (
            "Reflection for $($specification.Source) does not identify " +
            "$($specification.Profile)."
        )
    }
    if ($specification.Contains("RequiredReflectionTokens")) {
        Assert-RequiredShaderTokens $specification $reflectionText
    }
    if ($specification.Source -eq "shaders/fallout4/CreativeGradeLut.ps.hlsl" -and
        $reflectionText -match '(?m)^\s*dcl_resource_\S+.*\bt8\b') {
        throw "Reflection for $($specification.Name) declares forbidden resource t8."
    }
    # One `precise` value can make FXC mark nearly a whole pass precise behind an unrelated
    # later line, which keeps it from fusing or reordering any of it.
    if (-not (Test-ShaderSpecificationTestOnly $specification) -and $reflectionText -match '\[precise') {
        throw (
            "Reflection for $($specification.Name) marks an instruction precise, which no " +
            "shipping shader may. Give FXC nothing to fold instead, such as an integer step " +
            "on a float's exponent."
        )
    }

}

function Get-FxcArguments {
    param([System.Collections.IDictionary]$Specification, [string]$SourcePath, [string]$OutputPath)
    $entryPoint = if ($specification.Contains("EntryPoint")) { $specification.EntryPoint } else { "main" }
    $arguments = @(
        "/nologo", "/T", $specification.Profile, "/E", $entryPoint,
        "/WX", "/Ges", "/O3", "/Zpc", "/Qstrip_debug",
        "/Fo", $outputPath, $sourcePath
    )
    if ($specification.Contains("StripReflection") -and $specification.StripReflection) {
        $arguments = @("/Qstrip_reflect") + $arguments
    }
    if ($specification.Contains("Defines")) {
        foreach ($define in @($specification.Defines)) { $arguments = @("/D", $define) + $arguments }
    }
    return $arguments
}

function New-ShaderCompilation {
    param([System.Collections.IDictionary]$Specification)
    $sourcePath = Join-Path $repoRoot $specification.Source
    if (-not (Test-Path -LiteralPath $sourcePath -PathType Leaf)) {
        throw "Shader source does not exist: $($specification.Source)"
    }

    $temporaryCso = Join-Path $temporaryRoot (
        $specification.Name + ".cso")
    return @{
        Specification = $specification
        SourcePath = $sourcePath
        TemporaryCso = $temporaryCso
        Arguments = Get-FxcArguments $specification $sourcePath $temporaryCso
        Reflection = @()
        ReflectionExitCode = 1
    }
}

# FXC uses one core, so several shaders compile and disassemble at once. A shader that fails stops
# those not started yet and comes first in the result, so its error is the one reported.
function Invoke-ShaderCompilations {
    $compilations = @(foreach ($specification in $allSpecifications) { New-ShaderCompilation $specification })
    $failed = [Collections.Concurrent.ConcurrentQueue[hashtable]]::new()
    $compilations | ForEach-Object -ThrottleLimit (Get-Fo4HdrParallelLimit) -Parallel {
        if (-not ($using:failed).IsEmpty) { return }
        $fxc = $using:fxc
        $arguments = $_.Arguments
        $_.CompilerOutput = @(& $fxc @arguments 2>&1)
        $_.CompilerExitCode = $LASTEXITCODE
        if ($_.CompilerExitCode -ne 0) {
            ($using:failed).Enqueue($_)
            return
        }
        $_.Reflection = @(& $fxc /dumpbin /nologo $_.TemporaryCso 2>&1)
        $_.ReflectionExitCode = $LASTEXITCODE
    }
    return @($failed) + $compilations
}

function Complete-ShaderCompilation {
    param([hashtable]$Compilation)
    $specification = $Compilation.Specification
    if ($Compilation.CompilerExitCode -ne 0) {
        throw (
            "FXC failed for $($specification.Source):`n" +
            ($Compilation.CompilerOutput -join "`n")
        )
    }
    if (-not (Test-Path -LiteralPath $Compilation.TemporaryCso -PathType Leaf)) {
        throw "FXC produced no bytecode for $($specification.Source)."
    }

    if ($Compilation.ReflectionExitCode -ne 0 -or $Compilation.Reflection.Count -eq 0) {
        throw "FXC reflection failed for $($specification.Source)."
    }
    $reflectionText = (($Compilation.Reflection -join "`n").Replace("`r", "")) + "`n"
    Assert-ShaderReflection $specification $reflectionText
    return Publish-CompiledShader $specification $Compilation.SourcePath $Compilation.TemporaryCso $reflectionText
}

function Get-ShaderManifestEntry {
    param([psobject]$Item, [switch]$TestOnly)
    $entryPoint = if ($Item.Specification.Contains("EntryPoint")) { $Item.Specification.EntryPoint } else { "main" }
    $entry = [ordered]@{
        name = $Item.Specification.Name
        symbol = $Item.Specification.Symbol
        source = $Item.Specification.Source
        entryPoint = $entryPoint
        profile = $Item.Specification.Profile
    }
    if (-not $TestOnly) { $entry.defines = @() }
    $entry.sourceSha256 = $Item.SourceSha256
    $entry.bytecodeSha256 = $Item.BytecodeSha256
    $entry.reflectionSha256 = $Item.ReflectionSha256
    $entry.byteCount = $Item.Bytes.Length
    return $entry
}

function Write-ShaderManifest {
    param([object[]]$Compiled, [switch]$TestOnly)
    $entries = foreach ($item in $Compiled) {
        $isTest = (Test-ShaderSpecificationTestOnly $item.Specification)
        if ($isTest -eq [bool]$TestOnly) { Get-ShaderManifestEntry $item -TestOnly:$TestOnly }
    }
    $manifest = [ordered]@{
        schemaVersion = 1
        windowsSdkVersion = $expectedSdk
    }
    if (-not $TestOnly) { $manifest.fxcFileVersion = $fxcVersion }
    $manifest.compilerFlags = @("/WX", "/Ges", "/O3", "/Zpc", "/Qstrip_debug")
    $manifest.shaders = @($entries)
    $text = (($manifest | ConvertTo-Json -Depth 8).Replace("`r", "")) + "`n"
    $root = if ($TestOnly) { $generatedTestBinaryRoot } else { $generatedBinaryRoot }
    Write-IfChanged -Path (Join-Path $root "manifest.json") -Bytes $utf8.GetBytes($text)
}
function Write-IfChanged {
    param(
        [Parameter(Mandatory = $true)][string]$Path,
        [Parameter(Mandatory = $true)][byte[]]$Bytes
    )

    if (Test-Path -LiteralPath $Path -PathType Leaf) {
        $existing = [IO.File]::ReadAllBytes($Path)
        if ([Collections.StructuralComparisons]::StructuralEqualityComparer.Equals(
            $existing,
            $Bytes
        )) {
            return
        }
    }
    $parent = Split-Path -Parent $Path
    New-Item -ItemType Directory -Path $parent -Force | Out-Null
    $staging = $Path + "." + [Guid]::NewGuid().ToString("N") + ".tmp"
    try {
        [IO.File]::WriteAllBytes($staging, $Bytes)
        [IO.File]::Move($staging, $Path, $true)
    } finally {
        if (Test-Path -LiteralPath $staging) {
            Remove-Item -LiteralPath $staging -Force
        }
    }
}

# The header declares the shaders and one source file defines them. Dozens of files include the
# header, and with the bytes in it each took about 1.5 GB of memory to compile.
function Write-ShaderSources {
    param(
        [Parameter(Mandatory = $true)][object[]]$Items,
        [Parameter(Mandatory = $true)][string]$Namespace,
        [Parameter(Mandatory = $true)][string]$Name
    )

    $header = [Text.StringBuilder]::new()
    [void]$header.AppendLine("// Generated by scripts/compile-shaders.ps1. Do not edit.")
    [void]$header.AppendLine("#pragma once")
    [void]$header.AppendLine()
    [void]$header.AppendLine("#include <array>")
    [void]$header.AppendLine("#include <cstddef>")
    [void]$header.AppendLine()
    [void]$header.AppendLine("namespace $Namespace")
    [void]$header.AppendLine("{")
    $source = [Text.StringBuilder]::new()
    [void]$source.AppendLine("// Generated by scripts/compile-shaders.ps1. Do not edit.")
    [void]$source.AppendLine("#include `"$Name.generated.hpp`"")
    [void]$source.AppendLine()
    [void]$source.AppendLine("namespace $Namespace")
    [void]$source.AppendLine("{")
    foreach ($item in $Items) {
        [void]$header.AppendLine(
            "extern const std::array<std::byte, $($item.Bytes.Length)> $($item.Specification.Symbol);")
        Add-ShaderBytecodeDefinition $source $item
    }
    foreach ($output in @(@{ Text = $header; Extension = "hpp" }, @{ Text = $source; Extension = "cpp" })) {
        [void]$output.Text.AppendLine("}  // namespace $Namespace")
        Write-IfChanged -Path (Join-Path $generatedIncludeRoot "$Name.generated.$($output.Extension)") `
            -Bytes $utf8.GetBytes($output.Text.ToString().Replace("`r", ""))
    }
}

try {
    # Separate XMake invocations can share this generated output.
    try {
        $generationMutexOwned = $generationMutex.WaitOne(
            [TimeSpan]::FromMinutes(2))
    } catch [Threading.AbandonedMutexException] {
        $generationMutexOwned = $true
    }
    if (-not $generationMutexOwned) {
        throw (
            "Timed out waiting for shipping shader generation under " +
            "$OutputDirectory."
        )
    }

    New-Item -ItemType Directory -Path $temporaryRoot -Force | Out-Null
    New-Item -ItemType Directory -Path $generatedBinaryRoot -Force | Out-Null
    New-Item -ItemType Directory -Path $generatedTestBinaryRoot -Force |
        Out-Null

    $compiled = [Collections.Generic.List[object]]::new()
    foreach ($compilation in Invoke-ShaderCompilations) {
        $compiled.Add((Complete-ShaderCompilation $compilation))
    }

    $shippingItems = @($compiled | Where-Object {
        -not ((Test-ShaderSpecificationTestOnly $_.Specification))
    })
    Write-ShaderSources -Items $shippingItems -Namespace "fo4hdr::generated" -Name "ShippingShaders"

    $testItems = @($compiled | Where-Object {
        (Test-ShaderSpecificationTestOnly $_.Specification)
    })
    Write-ShaderSources -Items $testItems -Namespace "fo4hdr::generated::test" -Name "TestShaders"

    Write-ShaderManifest $compiled.ToArray()
    Write-ShaderManifest $compiled.ToArray() -TestOnly
    Write-Host (
        "Compiled {0} shipping and {1} test SM5 shaders with Windows SDK {2}." -f
        $specifications.Count,
        $testSpecifications.Count,
        $expectedSdk
    )
} finally {
    try {
        if ($generationMutexOwned -and
            (Test-Path -LiteralPath $temporaryRoot)) {
            Remove-Item -LiteralPath $temporaryRoot -Recurse -Force
        }
    } finally {
        try {
            if ($generationMutexOwned) {
                $generationMutex.ReleaseMutex()
            }
        } finally {
            $generationMutex.Dispose()
        }
    }
}
