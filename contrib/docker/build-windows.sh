#!/bin/bash
set -e

echo "=========================================="
echo "INTcoin Windows Cross-Compilation Build"
echo "=========================================="

# Get version from CMakeLists.txt or use 'dev'
VERSION=$(grep -A1 'project(INTcoin' /src/CMakeLists.txt 2>/dev/null | grep VERSION | sed -n 's/.*VERSION \([0-9.]*\).*/\1/p' || echo "dev")
echo "Building version: ${VERSION}"
echo

cd /src

# Create toolchain file for MinGW cross-compilation
cat > /tmp/mingw-toolchain.cmake << 'TOOLCHAIN_EOF'
set(CMAKE_SYSTEM_NAME Windows)
set(CMAKE_SYSTEM_PROCESSOR x86_64)

set(CMAKE_C_COMPILER x86_64-w64-mingw32-gcc)
set(CMAKE_CXX_COMPILER x86_64-w64-mingw32-g++)
set(CMAKE_RC_COMPILER x86_64-w64-mingw32-windres)

# Dependencies location
set(DEPS_PREFIX /opt/win-deps)

set(CMAKE_FIND_ROOT_PATH
    ${DEPS_PREFIX}/openssl
    ${DEPS_PREFIX}/zlib
    ${DEPS_PREFIX}/liboqs
    ${DEPS_PREFIX}/randomx
    ${DEPS_PREFIX}/boost
    /usr/x86_64-w64-mingw32
)

# RandomX
set(RandomX_ROOT ${DEPS_PREFIX}/randomx)
set(RandomX_INCLUDE_DIR ${DEPS_PREFIX}/randomx/include)
set(RandomX_LIBRARY ${DEPS_PREFIX}/randomx/lib/librandomx.a)
set(CMAKE_FIND_ROOT_PATH_MODE_PROGRAM NEVER)
set(CMAKE_FIND_ROOT_PATH_MODE_LIBRARY ONLY)
set(CMAKE_FIND_ROOT_PATH_MODE_INCLUDE ONLY)

# Boost (header-only)
set(BOOST_ROOT ${DEPS_PREFIX}/boost)
set(Boost_INCLUDE_DIR ${DEPS_PREFIX}/boost/include)
set(Boost_NO_SYSTEM_PATHS ON)

# OpenSSL
set(OPENSSL_ROOT_DIR ${DEPS_PREFIX}/openssl)
set(OPENSSL_INCLUDE_DIR ${DEPS_PREFIX}/openssl/include)
set(OPENSSL_CRYPTO_LIBRARY ${DEPS_PREFIX}/openssl/lib64/libcrypto.a)
set(OPENSSL_SSL_LIBRARY ${DEPS_PREFIX}/openssl/lib64/libssl.a)

# ZLIB
set(ZLIB_ROOT ${DEPS_PREFIX}/zlib)
set(ZLIB_INCLUDE_DIR ${DEPS_PREFIX}/zlib/include)
set(ZLIB_LIBRARY ${DEPS_PREFIX}/zlib/lib/libz.a)

# liboqs
set(OQS_ROOT ${DEPS_PREFIX}/liboqs)
set(OQS_INCLUDE_DIR ${DEPS_PREFIX}/liboqs/include)
set(OQS_LIBRARY ${DEPS_PREFIX}/liboqs/lib/liboqs.a)

# Static linking
set(CMAKE_CXX_FLAGS "${CMAKE_CXX_FLAGS} -static-libgcc -static-libstdc++")
set(CMAKE_EXE_LINKER_FLAGS "${CMAKE_EXE_LINKER_FLAGS} -static")

# Windows system libraries - must come at END of link line (after OpenSSL)
# Use CACHE FORCE to ensure CMake's platform files don't override this
set(CMAKE_CXX_STANDARD_LIBRARIES "-lws2_32 -liphlpapi -lcrypt32 -lbcrypt -ladvapi32 -lshlwapi -luserenv -lmpr -lkernel32 -luser32 -lgdi32 -lwinspool -lshell32 -lole32 -loleaut32 -luuid -lcomdlg32" CACHE STRING "" FORCE)
set(CMAKE_C_STANDARD_LIBRARIES "${CMAKE_CXX_STANDARD_LIBRARIES}" CACHE STRING "" FORCE)
TOOLCHAIN_EOF

echo "Configuring CMake for Windows cross-compilation..."
echo

rm -rf build-windows
mkdir -p build-windows
cd build-windows

cmake .. \
    -DCMAKE_TOOLCHAIN_FILE=/tmp/mingw-toolchain.cmake \
    -DCMAKE_BUILD_TYPE=Release \
    -DBUILD_GUI=OFF \
    -DBUILD_WALLET_QT=OFF \
    -DBUILD_TESTS=OFF \
    -DBUILD_MINER=ON \
    -DUSE_LEVELDB=OFF \
    -DUSE_MARCH_NATIVE=OFF \
    -DAUTO_INSTALL_DEPS=OFF \
    -G Ninja

echo
echo "Building with $(nproc) parallel jobs..."
echo

ninja -j$(nproc)

echo
echo "Packaging..."
echo

mkdir -p /src/output
# Copy only named executables (exclude CMake test artifacts like a.exe)
for exe in intcoind.exe intcoin-cli.exe intcoin-miner.exe intcoin-wallet.exe; do
    find . -name "$exe" -exec cp {} /src/output/ \;
done
cd /src/output

if [ -f intcoind.exe ] || [ -f intcoin-cli.exe ] || [ -f intcoin-miner.exe ]; then
    zip -r intcoin-${VERSION}-windows-x64.zip intcoind.exe intcoin-cli.exe intcoin-miner.exe intcoin-wallet.exe
    echo
    echo "Build complete! Output:"
    ls -la
else
    echo "ERROR: No executables were built!"
    exit 1
fi
