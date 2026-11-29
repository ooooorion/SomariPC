# Prepares a fresh checkout: engine submodules, launcher submodule and zlib.
#
#   powershell -NoProfile -ExecutionPolicy Bypass -File tools/setup.ps1
#
# Run once after cloning. Everything it writes lands in build/.
Set-StrictMode -Version Latest
$ErrorActionPreference = 'Stop'

$root = Split-Path -Parent $PSScriptRoot
Push-Location $root
try {
    Write-Host '== Submodules (nesrecomp engine, recomp-ui launcher)'
    git submodule update --init --recursive
    if ($LASTEXITCODE -ne 0) { throw 'git submodule update failed' }

    $deps = Join-Path $root 'build\deps'
    $install = Join-Path $deps 'install'
    if (Test-Path (Join-Path $install 'include\zlib.h')) {
        Write-Host '== zlib already built'
    } else {
        Write-Host '== Building zlib (the save-state store links it)'
        New-Item -ItemType Directory -Force -Path $deps | Out-Null
        $zip = Join-Path $deps 'zlib.tar.gz'
        if (-not (Test-Path $zip)) {
            Invoke-WebRequest -UseBasicParsing `
                -Uri 'https://github.com/madler/zlib/releases/download/v1.3.1/zlib-1.3.1.tar.gz' `
                -OutFile $zip
        }
        if (-not (Test-Path (Join-Path $deps 'zlib-1.3.1'))) {
            tar -xzf $zip -C $deps
            if ($LASTEXITCODE -ne 0) { throw 'could not extract zlib' }
        }
        cmake -S (Join-Path $deps 'zlib-1.3.1') -B (Join-Path $deps 'build-zlib') `
            -G 'Visual Studio 17 2022' -A x64 -DCMAKE_INSTALL_PREFIX="$install"
        if ($LASTEXITCODE -ne 0) { throw 'zlib configure failed' }
        cmake --build (Join-Path $deps 'build-zlib') --config Release --target install
        if ($LASTEXITCODE -ne 0) { throw 'zlib build failed' }
    }
    Write-Host ''
    Write-Host 'Ready. Build a variant with tools\build.ps1 (see README.md).'
} finally {
    Pop-Location
}
