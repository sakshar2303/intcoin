#!/bin/bash
set -e

echo "=========================================="
echo "INTcoin NetBSD Cross-Compilation Build"
echo "=========================================="

VERSION=$(grep -A1 'project(INTcoin' /src/CMakeLists.txt 2>/dev/null | grep VERSION | sed -n 's/.*VERSION \([0-9.]*\).*/\1/p' || echo "dev")
echo "Building version: ${VERSION}"
echo

cd /src
rm -rf build-netbsd
mkdir -p build-netbsd && cd build-netbsd

cmake .. \
    -DCMAKE_SYSTEM_NAME=NetBSD \
    -DCMAKE_C_COMPILER=clang \
    -DCMAKE_CXX_COMPILER=clang++ \
    -DCMAKE_C_FLAGS="--target=x86_64-unknown-netbsd10 --sysroot=/opt/netbsd/sysroot" \
    -DCMAKE_CXX_FLAGS="--target=x86_64-unknown-netbsd10 --sysroot=/opt/netbsd/sysroot" \
    -DCMAKE_EXE_LINKER_FLAGS="--target=x86_64-unknown-netbsd10 --sysroot=/opt/netbsd/sysroot -fuse-ld=lld -static -lstdc++" \
    -DCMAKE_PREFIX_PATH="/opt/netbsd/deps" \
    -DBoost_INCLUDE_DIR=/opt/netbsd/deps/include \
    -DCMAKE_BUILD_TYPE=Release \
    -DBUILD_TESTS=OFF \
    -DBUILD_WALLET_QT=OFF \
    -DBUILD_MINER=ON \
    -DUSE_LEVELDB=OFF \
    -DUSE_MARCH_NATIVE=OFF \
    -G Ninja

echo
echo "Building with $(nproc) parallel jobs..."
echo

ninja -j$(nproc)

echo
echo "Packaging..."
echo

mkdir -p /src/output
for bin in intcoind intcoin-cli intcoin-miner intcoin-wallet; do
    find . -name "$bin" -type f -exec cp {} /src/output/ \; 2>/dev/null
done
cd /src/output

if [ -f intcoind ] || [ -f intcoin-cli ]; then
    tar -czvf intcoin-${VERSION}-netbsd-x64.tar.gz intcoind intcoin-cli intcoin-miner intcoin-wallet 2>/dev/null || \
    tar -czvf intcoin-${VERSION}-netbsd-x64.tar.gz $(ls intcoind intcoin-cli intcoin-miner intcoin-wallet 2>/dev/null)
    echo
    echo "Build complete! Output:"
    ls -la
else
    echo "ERROR: No executables were built!"
    exit 1
fi
