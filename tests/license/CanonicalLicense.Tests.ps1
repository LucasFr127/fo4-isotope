# SPDX-License-Identifier: LicenseRef-FO4Isotope-GPL-3.0-or-later-with-CommonLibF4-Exceptions
[CmdletBinding()]
param()

$ErrorActionPreference = "Stop"
$repoRoot = Split-Path -Parent (Split-Path -Parent $PSScriptRoot)
. (Join-Path $repoRoot "scripts\internal\Project.Common.ps1")
. (Join-Path $repoRoot "scripts\internal\LicenseAuthorities.ps1")

$utf8 = [Text.UTF8Encoding]::new($false, $true)

# The image-control authority must reject the lock and notices as the caller changed them.
function Assert-Fo4HdrImageControlRejects([string]$Change) {
    $rejected = $false
    try { Assert-Fo4HdrImageControlAuthorities } catch { $rejected = $true }
    if (-not $rejected) { throw "The image-control authority accepted a changed $Change." }
}

# The spektrafilm pins accept the lock and notices as they are and reject any change.
function Test-Fo4HdrSpektrafilmToneMapperAuthorities([string]$LockText, [string]$NoticesSource) {
    $script:noticesText = $NoticesSource
    $script:lock = $LockText | ConvertFrom-Json
    Assert-Fo4HdrSpektrafilmToneMapperAuthorities
    foreach ($case in @("module", "data", "dataLicense", "spektraLab", "colour", "attribution")) {
        $script:lock = $LockText | ConvertFrom-Json
        $script:noticesText = $NoticesSource
        switch ($case) {
            "module" { $script:lock.spektrafilm.sourceFiles[0].sha256 = "0" * 64 }
            "data" { $script:lock.spektrafilm.dataFiles[0].sha256 = "0" * 64 }
            "dataLicense" { $script:lock.spektrafilm.dataLicense = "CC-BY-4.0" }
            "spektraLab" { $script:lock.spektraLab.sourceCommit = "0" * 40 }
            "colour" { $script:lock.colourScience.version = "0.4.8" }
            "attribution" {
                $script:noticesText = $NoticesSource.Replace("Derived from spektrafilm by Andrea Volpato", "")
            }
        }
        $rejected = $false
        try { Assert-Fo4HdrSpektrafilmToneMapperAuthorities } catch { $rejected = $true }
        if (-not $rejected) { throw "The spektrafilm authorities accepted a changed $case." }
    }
}

# The OpenDRT pin accepts the lock and notice as they are and rejects any change.
function Test-Fo4HdrOpenDrtAuthority([string]$LockText, [string]$NoticesSource) {
    $script:noticesText = $NoticesSource
    $script:lock = $LockText | ConvertFrom-Json
    Assert-Fo4HdrOpenDrtAuthority
    foreach ($case in @("hash", "commit", "file", "license", "notice")) {
        $script:lock = $LockText | ConvertFrom-Json
        $script:noticesText = $NoticesSource
        switch ($case) {
            "hash" { $script:lock.openDrt.sourceFiles[0].sha256 = "0" * 64 }
            "commit" { $script:lock.openDrt.sourceCommit = "0" * 40 }
            "file" { $script:lock.openDrt.sourceFiles = @() }
            "license" { $script:lock.openDrt.license = "GPL-3.0-or-later" }
            "notice" { $script:noticesText = $NoticesSource.Replace("written by Jed Smith", "") }
        }
        $rejected = $false
        try { Assert-Fo4HdrOpenDrtAuthority } catch { $rejected = $true }
        if (-not $rejected) { throw "The OpenDRT authority accepted a changed $case." }
    }
}

function Test-Fo4HdrDarktableSigmoidAuthority([string]$LockText, [string]$NoticesSource) {
    $script:noticesText = $NoticesSource
    $script:lock = $LockText | ConvertFrom-Json
    Assert-Fo4HdrDarktableSigmoidAuthority
    foreach ($case in @("hash", "commit", "file", "license", "notice")) {
        $script:lock = $LockText | ConvertFrom-Json
        $script:noticesText = $NoticesSource
        switch ($case) {
            "hash" { $script:lock.darktableSigmoid.sourceFiles[0].sha256 = "0" * 64 }
            "commit" { $script:lock.darktableSigmoid.sourceCommit = "0" * 40 }
            "file" { $script:lock.darktableSigmoid.sourceFiles = @() }
            "license" { $script:lock.darktableSigmoid.license = "GPL-3.0-or-later" }
            "notice" { $script:noticesText = $NoticesSource.Replace("src/iop/sigmoid.c", "") }
        }
        $rejected = $false
        try { Assert-Fo4HdrDarktableSigmoidAuthority } catch { $rejected = $true }
        if (-not $rejected) { throw "The darktable sigmoid authority accepted a changed $case." }
    }
}

$tempRoot = Join-Path `
    ([IO.Path]::GetTempPath()) `
    ("FO4Isotope-license-tests-" + [Guid]::NewGuid().ToString("N"))

try {
    New-Item -ItemType Directory -Path $tempRoot |
        Out-Null

    $path = Join-Path $tempRoot "MIT"
    $variants = @(
        ,$utf8.GetBytes("alpha`nbeta`n")
        ,$utf8.GetBytes("alpha`r`nbeta`r`n")
        ,([byte[]](0xEF, 0xBB, 0xBF) + $utf8.GetBytes("alpha`nbeta`n"))
        ,$utf8.GetBytes("alpha`nbeta")
    )

    $expectedHash = [Convert]::ToHexString(
        [Security.Cryptography.SHA256]::HashData($utf8.GetBytes("alpha`nbeta`n"))
    ).ToLowerInvariant()
    foreach ($bytes in $variants) {
        [IO.File]::WriteAllBytes($path, [byte[]]$bytes)
        Assert-Fo4HdrLicenseTextHash $path $expectedHash "Equivalent license text was rejected."
    }

    [IO.File]::WriteAllBytes($path, $utf8.GetBytes("alpha`ngamma`n"))
    $changedRejected = $false
    try { Assert-Fo4HdrLicenseTextHash $path $expectedHash "Changed license text." }
    catch { $changedRejected = $_.Exception.Message -eq "Changed license text." }
    if (-not $changedRejected) { throw "License audit accepted changed license content." }

    [IO.File]::WriteAllBytes($path, [byte[]](0xC3, 0x28))
    $invalidRejected = $false
    try {
        Assert-Fo4HdrLicenseTextHash $path $expectedHash "Invalid license text."
    }
    catch {
        $invalidRejected = $_.Exception.Message -eq
            "Canonical text is not valid UTF-8: $path"
    }
    if (-not $invalidRejected) {
        throw "Invalid UTF-8 was accepted."
    }

    # The pinned image-control sources accept the lock and notices as they are, and
    # reject a changed hash, commit or file list in any pin and a missing notice line.
    $lockText = Get-Content (Join-Path $repoRoot "versions.lock.json") -Raw
    $noticesSource = Get-Content (Join-Path $repoRoot "THIRD_PARTY_NOTICES.md") -Raw
    $noticesText = $noticesSource
    $lock = $lockText | ConvertFrom-Json
    Assert-Fo4HdrImageControlAuthorities
    foreach ($key in @("utilityDctlsImageControls", "sweetFxVibrance", "oklabGamutClipping")) {
        foreach ($case in @("hash", "commit", "file")) {
            $lock = $lockText | ConvertFrom-Json
            $entry = $lock.$key
            switch ($case) {
                "hash" { $entry.sourceFiles[0].sha256 = "0" * 64 }
                "commit" { $entry.sourceCommit = "0" * 40 }
                "file" { $entry.sourceFiles = @() }
            }
            Assert-Fo4HdrImageControlRejects "$key $case"
        }
    }
    $lock = $lockText | ConvertFrom-Json
    foreach ($line in @("LGGO Temperature Tint.dctl", "Copyright (c) 2014 CeeJayDK",
            "Copyright (c) 2021 Bj$([char]0xF6)rn Ottosson")) {
        $noticesText = $noticesSource.Replace($line, "")
        Assert-Fo4HdrImageControlRejects "notice: $line"
    }

    Test-Fo4HdrOpenDrtAuthority $lockText $noticesSource
    Test-Fo4HdrDarktableSigmoidAuthority $lockText $noticesSource
    Test-Fo4HdrSpektrafilmToneMapperAuthorities $lockText $noticesSource
}
finally {
    if (Test-Path -LiteralPath $tempRoot) {
        Remove-Item -LiteralPath $tempRoot -Recurse -Force
    }
}

Write-Host "Canonical license regression tests passed."
