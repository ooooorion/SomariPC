# Builds one Somari port variant.
#
#   powershell -NoProfile -ExecutionPolicy Bypass -File tools/build.ps1 -Variant Somari
#   powershell -NoProfile -ExecutionPolicy Bypass -File tools/build.ps1 -Variant Hummer -Headless
#
# Each variant gets its own build directory because the native code is
# generated from that variant's cartridge image (see README.md).
param(
    [ValidateSet('Somari', 'Sonic1', 'SuperSonic5', 'Sonic3DBlast6', 'Hummer')]
    [string]$Variant = 'Somari',
    [string]$Rom = '',
    [switch]$Headless,
    [string]$Configuration = 'Release'
)
Set-StrictMode -Version Latest
$ErrorActionPreference = 'Stop'

$root = Split-Path -Parent $PSScriptRoot
$deps = Join-Path $root 'build\deps\install'
if (-not (Test-Path (Join-Path $deps 'include\zlib.h'))) {
    throw 'Dependencies are missing. Run tools\setup.ps1 first.'
}

$buildDir = Join-Path $root "build\$Variant"
$configure = @(
    '-S', $root, '-B', $buildDir, '-G', 'Visual Studio 17 2022', '-A', 'x64',
    "-DCMAKE_PREFIX_PATH=$deps", "-DSOMARI_VARIANT=$Variant"
)
if ($Rom -ne '') { $configure += "-DNESRECOMP_ROM=$Rom" }
if ($Headless) { $configure += '-DNESRECOMP_HEADLESS=ON' }

Push-Location $root
try {
    cmake @configure
    if ($LASTEXITCODE -ne 0) { throw 'configure failed' }
    cmake --build $buildDir --config $Configuration --parallel
    if ($LASTEXITCODE -ne 0) { throw 'build failed' }
    Write-Host ''
    Write-Host "Built: $buildDir\$Configuration\SomariRecomp.exe"
} finally {
    Pop-Location
}
