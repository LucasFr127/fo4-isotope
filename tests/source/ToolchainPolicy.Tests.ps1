# SPDX-License-Identifier: LicenseRef-FO4Isotope-GPL-3.0-or-later-with-CommonLibF4-Exceptions
[CmdletBinding()]
param()

$ErrorActionPreference = 'Stop'
$repoRoot = Split-Path (Split-Path $PSScriptRoot -Parent) -Parent
. (Join-Path $repoRoot 'scripts/internal/Project.Common.ps1')
$lock = Get-Content (Join-Path $repoRoot 'versions.lock.json') -Raw | ConvertFrom-Json
$pinned = $lock.toolchain.observed
$savedPolicy = $env:FO4HDR_TOOLCHAIN_POLICY
$savedToolset = $env:VCToolsVersion
$savedSdkDir = $env:WindowsSdkDir
$savedSdkVersion = $env:WindowsSDKVersion
$sdkRoot = Join-Path ([IO.Path]::GetTempPath()) "fo4hdr-sdk-$PID"

function Assert-ToolchainResult {
    param([string]$Key, [string]$Expected, [string]$Actual, [bool]$Accepted)
    $message = ''
    $errorId = ''
    try { Assert-Fo4HdrToolchainValue -Key $Key -Expected $Expected -Actual $Actual -Lock $lock }
    catch { $message = $_.Exception.Message; $errorId = $_.FullyQualifiedErrorId }
    if (($message.Length -eq 0) -ne $Accepted) {
        throw "Unexpected $env:FO4HDR_TOOLCHAIN_POLICY result for $Key '$Actual': $message"
    }
    # A rejection must state the lock's rule, not surface a failed version conversion. The
    # error id, unlike the message, stays the same in every display language.
    if ($errorId -like 'InvalidCast*') {
        throw "Unexplained $env:FO4HDR_TOOLCHAIN_POLICY rejection of $Key '$Actual': $message"
    }
}

function Assert-ConfiguredMsvcResult {
    param([string]$Tools, [string]$Sdk, [bool]$Accepted, [int]$ExitCode = 0)
    function xmake {
        $global:LASTEXITCODE = $ExitCode
        [pscustomobject]@{ msvcTools = $Tools; windowsSdk = $Sdk } | ConvertTo-Json
    }
    $message = ''
    try { Assert-Fo4HdrConfiguredMsvc -Lock $lock }
    catch { $message = $_.Exception.Message }
    if (($message.Length -eq 0) -ne $Accepted) {
        throw "Unexpected configured MSVC result under $env:FO4HDR_TOOLCHAIN_POLICY`: $message"
    }
}

function Assert-LockedFxcSelection {
    foreach ($sdk in @($pinned.windowsSdk.version, '10.0.99999.0')) {
        New-Item -ItemType File -Path (Join-Path $sdkRoot "bin\$sdk\x64\fxc.exe") -Force | Out-Null
    }
    $env:WindowsSdkDir = $sdkRoot
    $env:WindowsSDKVersion = '10.0.99999.0\'
    $expectedFxc = Join-Path $sdkRoot "bin\$($pinned.windowsSdk.version)\x64\fxc.exe"
    if ((Get-Fo4HdrLockedFxcPath $pinned.windowsSdk.version) -cne $expectedFxc) {
        throw 'A newer default SDK in the developer prompt replaced the locked fxc.exe.'
    }
    if ($null -ne (Get-Fo4HdrLockedFxcPath '10.0.1.0')) {
        throw 'An SDK that is not installed resolved to an fxc.exe path.'
    }
}

try {
    $env:FO4HDR_TOOLCHAIN_POLICY = ''
    if ((Get-Fo4HdrToolchainPolicy) -cne 'pinned') { throw 'The default policy must be pinned.' }
    foreach ($policy in @('pinned', 'hosted-ci')) {
        $env:FO4HDR_TOOLCHAIN_POLICY = $policy
        foreach ($case in @(
            @{ Key = 'visualStudioInstallation'; Expected = $pinned.visualStudio.installationVersion },
            @{ Key = 'msvcCompiler'; Expected = $pinned.msvc.compilerVersion },
            @{ Key = 'msvcTools'; Expected = $pinned.msvc.toolsVersion },
            @{ Key = 'powerShell'; Expected = $pinned.powerShell }
        )) {
            $version = [version]$case.Expected
            $newer = '{0}.{1}.{2}' -f $version.Major, $version.Minor, ($version.Build + 1)
            if ($version.Revision -ge 0) { $newer += '.' + $version.Revision }
            $older = '{0}.{1}.{2}' -f $version.Major, $version.Minor, ($version.Build - 1)
            Assert-ToolchainResult $case.Key $case.Expected $case.Expected $true
            Assert-ToolchainResult $case.Key $case.Expected $newer ($policy -eq 'hosted-ci' -or
                $case.Key -in @('powerShell', 'visualStudioInstallation'))
            Assert-ToolchainResult $case.Key $case.Expected $older $false
            Assert-ToolchainResult $case.Key $case.Expected '99.0.0' $false
            Assert-ToolchainResult $case.Key $case.Expected '0.0.0' $false
            Assert-ToolchainResult $case.Key $case.Expected ($newer + '-preview') $false
        }
        Assert-ToolchainResult 'powerShell' $pinned.powerShell '7.7.0' $true
        Assert-ToolchainResult 'powerShell' $pinned.powerShell '8.0.0' $false
        Assert-ToolchainResult 'powerShell' $pinned.powerShell '70.0.0' $false
        Assert-ToolchainResult 'msvcCompiler' $pinned.msvc.compilerVersion '19.52.0' ($policy -eq 'hosted-ci')
        Assert-ToolchainResult 'msvcTools' $pinned.msvc.toolsVersion '14.52.0' ($policy -eq 'hosted-ci')
        Assert-ToolchainResult 'msvcCompiler' $pinned.msvc.compilerVersion '20.0.0' $false
        Assert-ToolchainResult 'msvcTools' $pinned.msvc.toolsVersion '15.0.0' $false
        Assert-ToolchainResult 'git' $pinned.git '2.55.0.windows.99' $true
        Assert-ToolchainResult 'git' $pinned.git 'unknown' $false
        Assert-ToolchainResult 'visualStudioInstallation' $pinned.visualStudio.installationVersion 'unknown' $false
        foreach ($case in @(
            @{ Key = 'windowsSdk'; Expected = $pinned.windowsSdk.version },
            @{ Key = 'xmake'; Expected = $pinned.xmake },
            @{ Key = 'visualStudioProductLine'; Expected = $pinned.visualStudio.productLine }
        )) {
            Assert-ToolchainResult $case.Key $case.Expected $case.Expected $true
            Assert-ToolchainResult $case.Key $case.Expected '99.0.0' $false
        }
        Assert-ToolchainResult 'powerShell' 'FILL_LOCAL' $pinned.powerShell $false
        $toolsVersion = [version]$pinned.msvc.toolsVersion
        $env:VCToolsVersion = '{0}.{1}.{2}' -f $toolsVersion.Major, $toolsVersion.Minor, ($toolsVersion.Build + 1)
        $expectedToolset = if ($policy -eq 'pinned') { $pinned.msvc.toolsVersion } else { $env:VCToolsVersion }
        if ((Get-Fo4HdrMsvcToolset -Lock $lock) -cne $expectedToolset) {
            throw "XMake toolset selection did not honor $policy."
        }
        Assert-ConfiguredMsvcResult $pinned.msvc.toolsVersion $pinned.windowsSdk.version $true
        Assert-ConfiguredMsvcResult $env:VCToolsVersion $pinned.windowsSdk.version ($policy -eq 'hosted-ci')
        Assert-ConfiguredMsvcResult '14.52.0' $pinned.windowsSdk.version ($policy -eq 'hosted-ci')
        Assert-ConfiguredMsvcResult '15.0.0' $pinned.windowsSdk.version $false
        Assert-ConfiguredMsvcResult $pinned.msvc.toolsVersion '10.0.99999.0' $false
        Assert-ConfiguredMsvcResult $pinned.msvc.toolsVersion $pinned.windowsSdk.version $false 23
        foreach ($architecture in @('HostArchitecture', 'TargetArchitecture')) {
            $toolchain = [pscustomobject]@{
                HostArchitecture = 'x64'; TargetArchitecture = 'x64'
                WindowsSdkVersion = $pinned.windowsSdk.version
            }
            Assert-X64Toolchain $toolchain
            $toolchain.$architecture = 'x86'
            $rejected = $false
            try { Assert-X64Toolchain $toolchain }
            catch { $rejected = $true }
            if (-not $rejected) { throw "$architecture accepted x86 under $policy." }
        }
    }
    $env:FO4HDR_TOOLCHAIN_POLICY = 'unknown'
    Assert-ToolchainResult 'powerShell' $pinned.powerShell $pinned.powerShell $false
    Assert-LockedFxcSelection
}
finally {
    $env:FO4HDR_TOOLCHAIN_POLICY = $savedPolicy
    $env:VCToolsVersion = $savedToolset
    $env:WindowsSdkDir = $savedSdkDir
    $env:WindowsSDKVersion = $savedSdkVersion
    Remove-Item -LiteralPath $sdkRoot -Recurse -Force -ErrorAction SilentlyContinue
}
Write-Host ('Pinned and hosted-CI toolchain acceptance, script-tool and Visual Studio updates, ' +
    'family rejection, x64 checks, and locked fxc selection passed.')
