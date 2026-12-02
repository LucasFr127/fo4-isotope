# SPDX-License-Identifier: LicenseRef-FO4Isotope-GPL-3.0-or-later-with-CommonLibF4-Exceptions
[CmdletBinding()]
param(
    [Parameter(Mandatory = $true)]
    [ValidatePattern('^\d+\.\d+\.\d+(-[0-9A-Za-z.]+)?$')]
    [string]$Version,

    [string]$OutputDirectory
)

$ErrorActionPreference = "Stop"
. (Join-Path $PSScriptRoot "internal/Project.Common.ps1")

$repoRoot = Get-Fo4HdrRepoRoot
$stageData = Join-Path $repoRoot "dist\universal\Data"
if (-not $OutputDirectory) {
    $OutputDirectory = Join-Path $repoRoot "dist\release"
}
# .NET resolves relative paths against the process directory, not the PowerShell location.
$OutputDirectory = $PSCmdlet.GetUnresolvedProviderPathFromPSPath($OutputDirectory)

# Release binaries are the staged ReleaseDbg build with its licenses and notices.
& (Join-Path $PSScriptRoot "verify-plugin-metadata.ps1") -Mode releasedbg
Assert-Fo4HdrStagedFileSet -RepoRoot $repoRoot -StageData $stageData

New-Item -ItemType Directory -Force $OutputDirectory | Out-Null
$package = Join-Path $OutputDirectory "FO4Isotope-$Version.zip"
$symbols = Join-Path $OutputDirectory "FO4Isotope-$Version-symbols.zip"
foreach ($path in @($package, $symbols)) {
    if (Test-Path -LiteralPath $path) {
        Remove-Item -LiteralPath $path -Force
    }
}

Add-Type -AssemblyName System.IO.Compression.FileSystem
$packageZip = $null
$symbolsZip = $null
$completed = $false
try {
    $packageZip = [IO.Compression.ZipFile]::Open($package, [IO.Compression.ZipArchiveMode]::Create)
    $symbolsZip = [IO.Compression.ZipFile]::Open($symbols, [IO.Compression.ZipArchiveMode]::Create)
    # The PDB ships on its own; every other staged file keeps its Data path.
    foreach ($file in Get-ChildItem -LiteralPath $stageData -Recurse -File) {
        if ($file.Extension -eq ".pdb") {
            [void][IO.Compression.ZipFileExtensions]::CreateEntryFromFile($symbolsZip, $file.FullName, $file.Name)
            continue
        }
        $entry = "Data/" + [IO.Path]::GetRelativePath($stageData, $file.FullName).Replace('\', '/')
        [void][IO.Compression.ZipFileExtensions]::CreateEntryFromFile($packageZip, $file.FullName, $entry)
    }
    $completed = $true
}
finally {
    foreach ($zip in @($packageZip, $symbolsZip)) {
        if ($zip) { $zip.Dispose() }
    }
    # A partial archive must not pass for a release.
    if (-not $completed) {
        foreach ($path in @($package, $symbols)) {
            if (Test-Path -LiteralPath $path) { Remove-Item -LiteralPath $path -Force }
        }
    }
}

Write-Host "Release package: $package"
Write-Host "Symbols:         $symbols"
