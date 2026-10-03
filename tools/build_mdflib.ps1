<#
.SYNOPSIS
    Checks out and builds the mdflib submodule so SavvyCAN can load and save ASAM MDF4 (.mf4) logs.

.DESCRIPTION
    mdflib is built as a static library into third_party\mdflib\build\mdflib\libmdf.a, which is
    exactly where mdf4.pri looks for it. Once it is there every qmake run (including the installer
    build) turns MDF4 support on by itself - no extra CONFIG flag needed. Re-run qmake after this.

    mdflib needs zlib and expat. The MinGW-Builds toolchain SavvyCAN is built with ships static
    copies of both, so they are linked straight into the application and no extra DLLs are needed.

.PARAMETER MinGWDir
    MinGW toolchain root holding bin\g++.exe and the static zlib/expat. Use the same compiler that
    builds SavvyCAN or the C++ runtimes will not match at link time.

.PARAMETER NinjaDir
    Directory containing ninja.exe. Defaults to the copy that comes with Qt.

.PARAMETER Clean
    Delete the existing mdflib build directory first.

.EXAMPLE
    .\tools\build_mdflib.ps1
#>
[CmdletBinding()]
param(
    [string]$MinGWDir = 'C:\Program Files\mingw64',
    [string]$NinjaDir = 'C:\Qt\Tools\Ninja',
    [switch]$Clean
)

$ErrorActionPreference = 'Stop'

$RepoRoot  = Split-Path -Parent $PSScriptRoot
$MdfSource = Join-Path $RepoRoot 'third_party\mdflib'
$MdfBuild  = Join-Path $MdfSource 'build'

$ZlibInc  = Join-Path $MinGWDir 'x86_64-w64-mingw32\include'
$ZlibLib  = Join-Path $MinGWDir 'x86_64-w64-mingw32\lib\libz.a'
$ExpatInc = Join-Path $MinGWDir 'opt\include'
$ExpatLib = Join-Path $MinGWDir 'opt\lib\libexpat.a'

foreach ($need in @((Join-Path $MinGWDir 'bin\g++.exe'), (Join-Path $NinjaDir 'ninja.exe'), $ZlibLib, $ExpatLib)) {
    if (-not (Test-Path -LiteralPath $need)) { throw "Required file not found: '$need'. Pass -MinGWDir/-NinjaDir." }
}
if (-not (Get-Command cmake -ErrorAction SilentlyContinue)) { throw 'cmake is not on PATH.' }

$env:PATH = "$(Join-Path $MinGWDir 'bin');$NinjaDir;$env:PATH"

# an empty submodule directory is what a plain clone leaves behind
if (-not (Test-Path -LiteralPath (Join-Path $MdfSource 'CMakeLists.txt'))) {
    Write-Host '==> Checking out the mdflib submodule' -ForegroundColor Cyan
    git -C $RepoRoot submodule update --init third_party/mdflib
    if ($LASTEXITCODE -ne 0) { throw "git submodule update failed ($LASTEXITCODE)" }
}

if ($Clean -and (Test-Path -LiteralPath $MdfBuild)) { Remove-Item -Recurse -Force -LiteralPath $MdfBuild }

Write-Host '==> Configuring mdflib' -ForegroundColor Cyan
cmake -S $MdfSource -B $MdfBuild -G Ninja `
    -DCMAKE_BUILD_TYPE=Release -DCMAKE_CXX_COMPILER=g++ `
    -DBUILD_SHARED_LIBS=OFF -DMDF_BUILD_SHARED_LIB=OFF `
    -DMDF_BUILD_TOOL=OFF -DMDF_BUILD_TEST=OFF -DMDF_BUILD_DOC=OFF -DMDF_BUILD_PYTHON=OFF `
    "-DZLIB_INCLUDE_DIR=$ZlibInc" "-DZLIB_LIBRARY=$ZlibLib" `
    "-DEXPAT_INCLUDE_DIR=$ExpatInc" "-DEXPAT_LIBRARY=$ExpatLib"
if ($LASTEXITCODE -ne 0) { throw "cmake configure failed ($LASTEXITCODE)" }

Write-Host '==> Building mdflib' -ForegroundColor Cyan
cmake --build $MdfBuild --parallel
if ($LASTEXITCODE -ne 0) { throw "mdflib build failed ($LASTEXITCODE)" }

$Lib = Join-Path $MdfBuild 'mdflib\libmdf.a'
if (-not (Test-Path -LiteralPath $Lib)) { throw "Build finished but $Lib is missing." }

# SavvyCAN has to link the same static zlib and expat, tell mdf4.pri where they are
$PathsPri = Join-Path $MdfBuild 'mdf4_paths.pri'
$ZlibDir  = (Split-Path -Parent $ZlibLib) -replace '\\', '/'
$ExpatDir = (Split-Path -Parent $ExpatLib) -replace '\\', '/'
@(
    '# Written by tools/build_mdflib.ps1 - the zlib and expat mdflib was built against.'
    "isEmpty(MDF4_ZLIB_DIR): MDF4_ZLIB_DIR = `"$ZlibDir`""
    "isEmpty(MDF4_EXPAT_DIR): MDF4_EXPAT_DIR = `"$ExpatDir`""
) | Set-Content -LiteralPath $PathsPri -Encoding ASCII
Write-Host "==> Done: $Lib" -ForegroundColor Green
Write-Host '    Re-run qmake, then rebuild from clean (delete the build directory or run mingw32-make clean)'
Write-Host '    so framefileio.cpp is recompiled with MDF4 support. qmake reports "ASAM MDF4 (.mf4) support: ON".'
