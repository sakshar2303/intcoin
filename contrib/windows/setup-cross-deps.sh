#!/bin/bash
# Copyright (c) 2024-2026 The INTcoin Core developers
# Distributed under the MIT software license, see the accompanying
# file COPYING or http://opensource.org/licenses/MIT.

# Setup script for Windows cross-compilation dependencies
# Uses vcpkg to build dependencies for MinGW64

set -e

DEPS_VOLUME="intcoin-win-deps"
TOOLCHAIN="x86_64-w64-mingw32"

echo "========================================"
echo "INTcoin Windows Cross-Compile Deps Setup"
echo "========================================"
echo ""

# Check for required tools
if ! command -v docker &> /dev/null; then
    echo "Error: docker is required"
    exit 1
fi

# Create or recreate the volume
echo "Creating Docker volume: $DEPS_VOLUME"
docker volume rm "$DEPS_VOLUME" 2>/dev/null || true
docker volume create "$DEPS_VOLUME"

# Build dependencies in a container using vcpkg
echo ""
echo "Building dependencies with vcpkg (this may take 15-30 minutes)..."
echo ""

docker run --rm \
    -v "$DEPS_VOLUME:/opt/win-deps" \
    ubuntu:24.04 bash -c '
set -e

export DEBIAN_FRONTEND=noninteractive
apt-get update
apt-get install -y \
    build-essential \
    cmake \
    ninja-build \
    git \
    curl \
    zip \
    unzip \
    tar \
    pkg-config \
    mingw-w64

PREFIX=/opt/win-deps
VCPKG_ROOT=/opt/vcpkg

echo ""
echo "=== Installing vcpkg ==="
echo ""

git clone https://github.com/microsoft/vcpkg.git $VCPKG_ROOT
cd $VCPKG_ROOT
./bootstrap-vcpkg.sh

# Create custom triplet for MinGW cross-compilation
cat > $VCPKG_ROOT/triplets/community/x64-mingw-static.cmake << EOF
set(VCPKG_TARGET_ARCHITECTURE x64)
set(VCPKG_CRT_LINKAGE static)
set(VCPKG_LIBRARY_LINKAGE static)
set(VCPKG_CMAKE_SYSTEM_NAME MinGW)
set(VCPKG_ENV_PASSTHROUGH PATH)
set(VCPKG_CHAINLOAD_TOOLCHAIN_FILE "\${CMAKE_CURRENT_LIST_DIR}/../scripts/toolchains/mingw.cmake")
EOF

echo ""
echo "=== Building liboqs with vcpkg ==="
echo ""

$VCPKG_ROOT/vcpkg install liboqs:x64-mingw-static

echo ""
echo "=== Building leveldb with vcpkg ==="
echo ""

$VCPKG_ROOT/vcpkg install leveldb:x64-mingw-static

echo ""
echo "=== Building boost-system with vcpkg ==="
echo ""

$VCPKG_ROOT/vcpkg install boost-system:x64-mingw-static

echo ""
echo "=== Copying dependencies to prefix ==="
echo ""

mkdir -p $PREFIX/{lib,include,bin,share}

# Copy vcpkg installed files
cp -r $VCPKG_ROOT/installed/x64-mingw-static/lib/* $PREFIX/lib/ 2>/dev/null || true
cp -r $VCPKG_ROOT/installed/x64-mingw-static/include/* $PREFIX/include/ 2>/dev/null || true
cp -r $VCPKG_ROOT/installed/x64-mingw-static/share/* $PREFIX/share/ 2>/dev/null || true

# Create pkg-config files
mkdir -p $PREFIX/lib/pkgconfig

cat > $PREFIX/lib/pkgconfig/liboqs.pc << PKGEOF
prefix=/opt/win-deps
exec_prefix=\${prefix}
libdir=\${exec_prefix}/lib
includedir=\${prefix}/include

Name: liboqs
Description: Open Quantum Safe liboqs library
Version: 0.15.0
Libs: -L\${libdir} -loqs
Cflags: -I\${includedir}
PKGEOF

echo ""
echo "=== Dependencies installed ==="
ls -la $PREFIX/lib/
ls -la $PREFIX/include/
'

echo ""
echo "========================================"
echo "Setup complete!"
echo ""
echo "Dependencies installed in Docker volume: $DEPS_VOLUME"
echo ""
echo "To build INTcoin for Windows, run:"
echo "  docker run --rm \\"
echo "    -v \$(pwd):/src \\"
echo "    -v $DEPS_VOLUME:/opt/win-deps \\"
echo "    intcoin-windows:x64"
echo "========================================"
