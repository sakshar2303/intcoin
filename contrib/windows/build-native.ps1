# Copyright (c) 2024-2026 The INTcoin Core developers
# Distributed under the MIT software license, see the accompanying
# file COPYING or http://opensource.org/licenses/MIT.

# Native Windows build script using vcpkg
# Run from repository root: .\contrib\windows\build-native.ps1

param(
    [string]$VcpkgRoot = "$env:VCPKG_ROOT",
    [string]$BuildType = "Release",
    [switch]$Clean
)

$ErrorActionPreference = "Stop"

Write-Host "=========================================="
Write-Host "INTcoin Native Windows Build"
Write-Host "=========================================="
Write-Host ""

# Find vcpkg
if (-not $VcpkgRoot -or -not (Test-Path $VcpkgRoot)) {
    $defaultPaths = @(
        "C:\vcpkg",
        "$env:USERPROFILE\vcpkg",
        "$env:LOCALAPPDATA\vcpkg"
    )
    foreach ($path in $defaultPaths) {
        if (Test-Path "$path\vcpkg.exe") {
            $VcpkgRoot = $path
            break
        }
    }
}

if (-not $VcpkgRoot -or -not (Test-Path "$VcpkgRoot\vcpkg.exe")) {
    Write-Host "Error: vcpkg not found. Install vcpkg and set VCPKG_ROOT or pass -VcpkgRoot"
    Write-Host ""
    Write-Host "To install vcpkg:"
    Write-Host "  git clone https://github.com/microsoft/vcpkg C:\vcpkg"
    Write-Host "  C:\vcpkg\bootstrap-vcpkg.bat"
    Write-Host "  set VCPKG_ROOT=C:\vcpkg"
    exit 1
}

Write-Host "Using vcpkg at: $VcpkgRoot"
Write-Host ""

# Install dependencies
Write-Host "Installing dependencies via vcpkg..."
& "$VcpkgRoot\vcpkg.exe" install --triplet x64-windows-static

if ($LASTEXITCODE -ne 0) {
    Write-Host "Error: vcpkg install failed"
    exit 1
}

# Build directory
$BuildDir = "build-windows"

if ($Clean -and (Test-Path $BuildDir)) {
    Write-Host "Cleaning previous build..."
    Remove-Item -Recurse -Force $BuildDir
}

if (-not (Test-Path $BuildDir)) {
    New-Item -ItemType Directory -Path $BuildDir | Out-Null
}

# Configure
Write-Host ""
Write-Host "Configuring CMake..."
Write-Host ""

cmake -B $BuildDir `
    -DCMAKE_TOOLCHAIN_FILE="$VcpkgRoot\scripts\buildsystems\vcpkg.cmake" `
    -DVCPKG_TARGET_TRIPLET=x64-windows-static `
    -DCMAKE_BUILD_TYPE=$BuildType `
    -DBUILD_TESTS=OFF `
    -DBUILD_WALLET_QT=OFF `
    -G "Visual Studio 17 2022" -A x64

if ($LASTEXITCODE -ne 0) {
    Write-Host "Error: CMake configure failed"
    exit 1
}

# Build
Write-Host ""
Write-Host "Building..."
Write-Host ""

cmake --build $BuildDir --config $BuildType --parallel

if ($LASTEXITCODE -ne 0) {
    Write-Host "Error: Build failed"
    exit 1
}

Write-Host ""
Write-Host "=========================================="
Write-Host "Build complete!"
Write-Host "Binaries: $BuildDir\bin\$BuildType\"
Write-Host "=========================================="
