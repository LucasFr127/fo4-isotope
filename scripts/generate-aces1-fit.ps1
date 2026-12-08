# SPDX-License-Identifier: LicenseRef-FO4Isotope-GPL-3.0-or-later-with-CommonLibF4-Exceptions
# Fits Kinematic's and Dynamic's ACES 1.1 tone scale (src/tonemap/Aces1Fit.hpp) to the tone
# scale's outputs in src/tonemap/Aces1Fit.reference.json and writes
# src/tonemap/Aces1Fit.generated.hpp; with -Check it verifies that file instead, allowing the
# CPU's last digits. It needs the locked NumPy and SciPy on Python of the locked minor
# version, found through FO4HDR_PYTHON or PATH.
[CmdletBinding()]
param(
    [switch]$Check
)

$ErrorActionPreference = "Stop"
. (Join-Path $PSScriptRoot "internal/Project.Common.ps1")

$repoRoot = Get-Fo4HdrRepoRoot
$observed = (Get-Content -LiteralPath (Join-Path $repoRoot "versions.lock.json") -Raw | ConvertFrom-Json).toolchain.observed
$command = if ($env:FO4HDR_PYTHON) { $env:FO4HDR_PYTHON } else { "python" }
$python = Get-Command $command -CommandType Application -ErrorAction SilentlyContinue
if (-not $python) {
    throw "Install Python with NumPy and SciPy and expose it through FO4HDR_PYTHON or PATH."
}

# NumPy's and SciPy's builds shape the fit, so they must be the locked versions; any x64
# Python of the locked minor version runs the same wheels.
$family = ($observed.python -split '\.')[0..1] -join '.'
$expected = "$family $($observed.numpy) $($observed.scipy) AMD64"
$identity = & $python.Source -I -c `
    "import platform, sys, numpy, scipy; print('%d.%d' % sys.version_info[:2], numpy.__version__, scipy.__version__, platform.machine())"
$identity = ($identity | Out-String).Trim()
if ($LASTEXITCODE -ne 0 -or $identity -ne $expected) {
    throw ("Python toolchain mismatch. Expected '$expected'; observed '$identity'. " +
        "An empty observation means Python or its imports failed; see the error above.")
}

$arguments = @(
    "-I", "-B", (Join-Path $PSScriptRoot "internal/Aces1Fit.py"),
    "--reference", (Join-Path $repoRoot "src/tonemap/Aces1Fit.reference.json"),
    "--output", (Join-Path $repoRoot "src/tonemap/Aces1Fit.generated.hpp"))
if ($Check) { $arguments += "--check" }
& $python.Source @arguments
if ($LASTEXITCODE -ne 0) {
    throw "The ACES 1.1 fit failed with exit code $LASTEXITCODE."
}
