#!/bin/bash
# Copyright (c) 2024-2026 The INTcoin Core developers
# Distributed under the MIT software license, see the accompanying
# file COPYING or http://opensource.org/licenses/MIT.

# Windows cross-compilation build script
# Runs inside intcoin-windows:x64 Docker container
# Expects:
#   - Source mounted at /src
#   - Pre-built dependencies at /opt/win-deps (liboqs, randomx, boost, etc.)

set -e

echo "=========================================="
echo "INTcoin Windows Cross-Compilation Build"
echo "=========================================="

# Configuration
SRC_DIR="/src"
BUILD_DIR="/src/build-windows"
DEPS_DIR="/opt/win-deps"
OUTPUT_DIR="/src"
TOOLCHAIN="x86_64-w64-mingw32"
NPROC=$(nproc)

# Version from git tag or commit
cd "$SRC_DIR"
VERSION=$(git describe --tags --always 2>/dev/null || echo "dev")
echo "Building version: $VERSION"

# Clean previous build
rm -rf "$BUILD_DIR"
mkdir -p "$BUILD_DIR"
cd "$BUILD_DIR"

echo ""
echo "Configuring CMake for Windows cross-compilation..."
echo ""

# Detect available build system
if command -v ninja &> /dev/null; then
    GENERATOR="-GNinja"
    BUILD_CMD="ninja -j$NPROC"
else
    GENERATOR="-G\"Unix Makefiles\""
    BUILD_CMD="make -j$NPROC"
fi

# CMake cross-compilation
cmake "$SRC_DIR" \
    -DCMAKE_TOOLCHAIN_FILE="$SRC_DIR/cmake/toolchains/mingw64.cmake" \
    -DCMAKE_BUILD_TYPE=Release \
    -DCMAKE_PREFIX_PATH="$DEPS_DIR" \
    -DCMAKE_FIND_ROOT_PATH="$DEPS_DIR" \
    -DBUILD_TESTS=OFF \
    -DBUILD_WALLET_QT=OFF \
    -DUSE_MARCH_NATIVE=OFF \
    -G "Unix Makefiles"

echo ""
echo "Building with $NPROC parallel jobs..."
echo ""

make -j"$NPROC"

echo ""
echo "Packaging Windows binaries..."
echo ""

# Create output directory
PACKAGE_DIR="$BUILD_DIR/intcoin-$VERSION-win64"
mkdir -p "$PACKAGE_DIR"

# Copy binaries
for binary in intcoind intcoin-cli intcoin-miner; do
    if [ -f "bin/${binary}.exe" ]; then
        cp "bin/${binary}.exe" "$PACKAGE_DIR/"
        echo "  Copied ${binary}.exe"
    elif [ -f "bin/${binary}" ]; then
        cp "bin/${binary}" "$PACKAGE_DIR/${binary}.exe"
        echo "  Copied ${binary} -> ${binary}.exe"
    else
        echo "  Warning: ${binary} not found"
    fi
done

# Copy required DLLs from deps
if [ -d "$DEPS_DIR/bin" ]; then
    for dll in "$DEPS_DIR/bin/"*.dll; do
        if [ -f "$dll" ]; then
            cp "$dll" "$PACKAGE_DIR/"
            echo "  Copied $(basename "$dll")"
        fi
    done
fi

# Copy MinGW runtime DLLs
MINGW_DLL_DIR="/usr/${TOOLCHAIN}/lib"
for dll in libgcc_s_seh-1.dll libstdc++-6.dll libwinpthread-1.dll; do
    if [ -f "$MINGW_DLL_DIR/$dll" ]; then
        cp "$MINGW_DLL_DIR/$dll" "$PACKAGE_DIR/"
        echo "  Copied $dll"
    elif [ -f "/usr/lib/gcc/${TOOLCHAIN}/*/$(basename $dll)" ]; then
        cp /usr/lib/gcc/${TOOLCHAIN}/*/$(basename $dll) "$PACKAGE_DIR/" 2>/dev/null || true
    fi
done

# Copy documentation
cp "$SRC_DIR/README.md" "$PACKAGE_DIR/" 2>/dev/null || true
cp "$SRC_DIR/COPYING" "$PACKAGE_DIR/" 2>/dev/null || true

# Create zip archive
cd "$BUILD_DIR"
ARCHIVE_NAME="intcoin-$VERSION-win64.zip"
zip -r "$ARCHIVE_NAME" "intcoin-$VERSION-win64"
mv "$ARCHIVE_NAME" "$OUTPUT_DIR/"

echo ""
echo "=========================================="
echo "Build complete!"
echo "Output: $OUTPUT_DIR/$ARCHIVE_NAME"
echo "=========================================="

# List contents
echo ""
echo "Archive contents:"
unzip -l "$OUTPUT_DIR/$ARCHIVE_NAME"
