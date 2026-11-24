# SPDX-License-Identifier: LicenseRef-FO4Isotope-GPL-3.0-or-later-with-CommonLibF4-Exceptions
[CmdletBinding()]
param()

$ErrorActionPreference = "Stop"
$repoRoot = Split-Path -Parent (Split-Path -Parent $PSScriptRoot)
. (Join-Path $repoRoot "scripts\internal\Project.Common.ps1")
. (Join-Path $repoRoot "scripts\internal\LicenseAuthorities.ps1")

$utf8 = [Text.UTF8Encoding]::new($false, $true)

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

    # The pinned image-control sources accept the lock and notices as they are and
    # reject a changed hash, a dropped source file and a missing notice line.
    $lockText = Get-Content (Join-Path $repoRoot "versions.lock.json") -Raw
    $noticesSource = Get-Content (Join-Path $repoRoot "THIRD_PARTY_NOTICES.md") -Raw
    $noticesText = $noticesSource
    $lock = $lockText | ConvertFrom-Json
    Assert-Fo4HdrImageControlAuthorities
    foreach ($case in @("hash", "file", "notice")) {
        $lock = $lockText | ConvertFrom-Json
        $noticesText = $noticesSource
        switch ($case) {
            "hash" { $lock.sweetFxVibrance.sourceFiles[0].sha256 = "0" * 64 }
            "file" {
                $lock.utilityDctlsImageControls.sourceFiles =
                    @($lock.utilityDctlsImageControls.sourceFiles[0])
            }
            "notice" { $noticesText = $noticesSource.Replace("LGGO Temperature Tint.dctl", "") }
        }
        $rejected = $false
        try { Assert-Fo4HdrImageControlAuthorities } catch { $rejected = $true }
        if (-not $rejected) { throw "The image-control authority accepted a changed $case." }
    }
}
finally {
    if (Test-Path -LiteralPath $tempRoot) {
        Remove-Item -LiteralPath $tempRoot -Recurse -Force
    }
}

Write-Host "Canonical license regression tests passed."
