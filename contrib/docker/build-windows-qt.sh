#!/bin/bash
set -e

echo "=========================================="
echo "INTcoin Windows Qt Desktop Wallet Build"
echo "=========================================="

# Get version from CMakeLists.txt or use 'dev'
VERSION=$(grep -A1 'project(INTcoin' /src/CMakeLists.txt 2>/dev/null | grep VERSION | sed -n 's/.*VERSION \([0-9.]*\).*/\1/p' || echo "dev")
echo "Building version: ${VERSION}"
echo

cd /src

# Create toolchain file for MinGW cross-compilation with Qt
cat > /tmp/mingw-qt-toolchain.cmake << 'TOOLCHAIN_EOF'
set(CMAKE_SYSTEM_NAME Windows)
set(CMAKE_SYSTEM_PROCESSOR x86_64)

set(CMAKE_C_COMPILER x86_64-w64-mingw32-gcc)
set(CMAKE_CXX_COMPILER x86_64-w64-mingw32-g++)
set(CMAKE_RC_COMPILER x86_64-w64-mingw32-windres)

# Dependencies location
set(DEPS_PREFIX /opt/win-deps)
set(QT_PREFIX /opt/Qt/6.8.3/mingw_64)
set(QT_HOST_PREFIX /opt/Qt-host/6.8.3/gcc_64)

set(CMAKE_FIND_ROOT_PATH
    ${DEPS_PREFIX}/openssl
    ${DEPS_PREFIX}/zlib
    ${DEPS_PREFIX}/zstd
    ${DEPS_PREFIX}/liboqs
    ${DEPS_PREFIX}/randomx
    ${DEPS_PREFIX}/boost
    ${QT_PREFIX}
    /usr/x86_64-w64-mingw32
)

# ZSTD (for Qt resource compression)
set(ZSTD_ROOT ${DEPS_PREFIX}/zstd)
set(ZSTD_INCLUDE_DIR ${DEPS_PREFIX}/zstd/include)
set(ZSTD_LIBRARY ${DEPS_PREFIX}/zstd/lib/libzstd.a)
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

# RandomX (ASIC-resistant PoW)
set(RANDOMX_ROOT ${DEPS_PREFIX}/randomx)
set(RANDOMX_INCLUDE_DIR ${DEPS_PREFIX}/randomx/include)
set(RANDOMX_LIBRARY ${DEPS_PREFIX}/randomx/lib/librandomx.a)

# zstd (needed by Qt resource compression)
set(ZSTD_LIBRARY ${DEPS_PREFIX}/zstd/lib/libzstd.a)
set(ZSTD_INCLUDE_DIR ${DEPS_PREFIX}/zstd/include)

# Qt6 - target libraries (Windows) and host tools (Linux for moc/uic/rcc)
set(Qt6_DIR ${QT_PREFIX}/lib/cmake/Qt6)
set(CMAKE_PREFIX_PATH ${QT_PREFIX})
set(QT_HOST_PATH ${QT_HOST_PREFIX})

# Static linking for C++ runtime only (Qt uses dynamic linking)
set(CMAKE_CXX_FLAGS "${CMAKE_CXX_FLAGS} -static-libgcc -static-libstdc++")
# Note: Don't use -static globally - Qt is dynamically linked and we ship DLLs

# Windows system libraries - must come at END of link line (after OpenSSL)
# Use CACHE FORCE to ensure CMake's platform files don't override this
set(CMAKE_CXX_STANDARD_LIBRARIES "-lws2_32 -liphlpapi -lcrypt32 -lbcrypt -ladvapi32 -lshlwapi -luserenv -lmpr -lkernel32 -luser32 -lgdi32 -lwinspool -lshell32 -lole32 -loleaut32 -luuid -lcomdlg32" CACHE STRING "" FORCE)
set(CMAKE_C_STANDARD_LIBRARIES "${CMAKE_CXX_STANDARD_LIBRARIES}" CACHE STRING "" FORCE)
TOOLCHAIN_EOF

echo "Configuring CMake for Windows Qt cross-compilation..."
echo

rm -rf build-windows-qt
mkdir -p build-windows-qt
cd build-windows-qt

cmake .. \
    -DCMAKE_TOOLCHAIN_FILE=/tmp/mingw-qt-toolchain.cmake \
    -DCMAKE_BUILD_TYPE=Release \
    -DQT_HOST_PATH=/opt/Qt-host/6.8.3/gcc_64 \
    -DRANDOMX_ROOT=/opt/win-deps/randomx \
    -DBUILD_GUI=ON \
    -DBUILD_WALLET_QT=ON \
    -DBUILD_TESTS=OFF \
    -DBUILD_MINER=OFF \
    -DUSE_RANDOMX=ON \
    -DUSE_LEVELDB=OFF \
    -DUSE_MARCH_NATIVE=OFF \
    -DAUTO_INSTALL_DEPS=OFF \
    -G Ninja

echo
echo "Building Qt wallet with $(nproc) parallel jobs..."
echo

ninja -j$(nproc) intcoin-qt

echo
echo "Packaging..."
echo

mkdir -p /src/output
cp bin/intcoin-qt.exe /src/output/

# Copy Qt DLLs
QT_DIR=/opt/Qt/6.8.3/mingw_64
cp ${QT_DIR}/bin/Qt6Core.dll /src/output/
cp ${QT_DIR}/bin/Qt6Gui.dll /src/output/
cp ${QT_DIR}/bin/Qt6Widgets.dll /src/output/
cp ${QT_DIR}/bin/Qt6Network.dll /src/output/
cp ${QT_DIR}/bin/Qt6Svg.dll /src/output/ 2>/dev/null || true

# Copy Qt plugins
mkdir -p /src/output/platforms
cp ${QT_DIR}/plugins/platforms/qwindows.dll /src/output/platforms/
mkdir -p /src/output/styles
cp ${QT_DIR}/plugins/styles/qmodernwindowsstyle.dll /src/output/styles/ 2>/dev/null || true

# Copy MinGW runtime DLLs
cp /usr/lib/gcc/x86_64-w64-mingw32/*/libgcc_s_seh-1.dll /src/output/ 2>/dev/null || true
cp /usr/lib/gcc/x86_64-w64-mingw32/*/libstdc++-6.dll /src/output/ 2>/dev/null || true
cp /usr/x86_64-w64-mingw32/lib/libwinpthread-1.dll /src/output/ 2>/dev/null || true

cd /src/output
zip -r intcoin-${VERSION}-windows-x64-qt.zip *

echo
echo "Qt Desktop Wallet build complete! Output:"
ls -la
