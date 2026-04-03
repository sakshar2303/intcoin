# Building INTcoin from Source

**Version**: 1.6.0
**Last Updated**: March 17, 2026
**Status**: Production

Complete guide for building INTcoin on all supported platforms.

---

## Table of Contents

1. [System Requirements](#system-requirements)
2. [Quick Start](#quick-start)
3. [Dependencies](#dependencies)
4. [Platform-Specific Instructions](#platform-specific-instructions)
5. [Cross-Compilation](#cross-compilation)
6. [Troubleshooting](#troubleshooting)

---

## System Requirements

### Minimum Requirements

| Component | Requirement |
|-----------|-------------|
| **OS** | macOS 12.0+, Linux 5.x+ (including Alpine, Arch), FreeBSD 14+, OpenBSD 7.6+, NetBSD 10+, DragonFlyBSD 6.4+, Windows 10+ |
| **Architecture** | 64-bit (x86_64 or ARM64) |
| **CMake** | 3.20 or higher |
| **Compiler** | GCC 11+, Clang 14+, Apple Clang 14+ |
| **RAM** | 4 GB minimum, 8 GB recommended |
| **Disk Space** | 2 GB for build, 50+ GB for full node |
| **C++ Standard** | C++20 (required) |

### Recommended Specifications

- **CPU**: 4+ cores
- **RAM**: 16 GB
- **Storage**: SSD recommended
- **Network**: Broadband connection

---

## Quick Start

### Linux

```bash
# Install build tools
sudo apt install -y build-essential cmake git curl

# Clone repository
git clone https://github.com/INT-devs/intcoin.git
cd intcoin

# Build dependencies
cd depends
make -j$(nproc)
cd ..

# Build INTcoin
cmake -B build --toolchain depends/$(depends/config.guess)/toolchain.cmake
cmake --build build -j$(nproc)

# Run tests
./build/bin/test_intcoin
```

### macOS

```bash
# Install build tools
xcode-select --install
brew install cmake

# Clone repository
git clone https://github.com/INT-devs/intcoin.git
cd intcoin

# Build dependencies
cd depends
make -j$(sysctl -n hw.ncpu)
cd ..

# Build INTcoin
cmake -B build --toolchain depends/$(depends/config.guess)/toolchain.cmake
cmake --build build -j$(sysctl -n hw.ncpu)

# Run tests
./build/bin/test_intcoin
```

---

## Dependencies

INTcoin uses a `depends` build system that builds all dependencies from source. This ensures:

- **Reproducible builds**: Same source + same recipe = same output
- **Static linking**: All dependencies built as static libraries
- **Cross-compilation**: Build for different targets from any host
- **Portability**: Binaries run without system library dependencies

### Dependency Versions

| Package | Version | Purpose |
|---------|---------|---------|
| **OpenSSL** | 3.4.4 | SHA3, random bytes |
| **Boost** | 1.90.0 | Testing, program options |
| **Snappy** | 1.2.1 | Compression (for LevelDB) |
| **LevelDB** | 1.23 | Blockchain storage |
| **liboqs** | 0.15.0 | Post-quantum crypto (ML-DSA-87, ML-KEM-1024) |
| **RandomX** | 2.0 | ASIC-resistant proof-of-work |

### Building Dependencies

```bash
cd depends

# Build for current platform
make -j$(nproc)

# Build for specific target
make HOST=x86_64-pc-linux-gnu

# Download sources only (for offline builds)
make download

# Clean and rebuild
make clean
make -j$(nproc)
```

The built dependencies are installed to `depends/<host>/` with a generated `toolchain.cmake` for CMake.

### Optional Dependencies (not in depends)

| Library | Purpose | Installation |
|---------|---------|--------------|
| **Qt6** | Desktop GUI wallet | Install via system package manager |

---

## Platform-Specific Instructions

### Linux (Ubuntu/Debian)

```bash
# Install build tools
sudo apt update
sudo apt install -y build-essential cmake git curl autoconf automake libtool

# Clone repository
git clone https://github.com/INT-devs/intcoin.git
cd intcoin

# Build dependencies
cd depends
make -j$(nproc)
cd ..

# Build INTcoin
cmake -B build --toolchain depends/$(depends/config.guess)/toolchain.cmake
cmake --build build -j$(nproc)

# Optional: Install Qt6 for GUI
sudo apt install -y qt6-base-dev qt6-tools-dev
cmake -B build --toolchain depends/$(depends/config.guess)/toolchain.cmake -DBUILD_WALLET_QT=ON
cmake --build build -j$(nproc)
```

### Linux (Fedora/RHEL)

```bash
# Install build tools
sudo dnf install -y gcc-c++ cmake make git curl autoconf automake libtool

# Clone and build (same as Ubuntu)
git clone https://github.com/INT-devs/intcoin.git
cd intcoin
cd depends && make -j$(nproc) && cd ..
cmake -B build --toolchain depends/$(depends/config.guess)/toolchain.cmake
cmake --build build -j$(nproc)
```

### Linux (Arch)

```bash
# Install build tools
sudo pacman -S base-devel cmake git curl

# Clone and build
git clone https://github.com/INT-devs/intcoin.git
cd intcoin
cd depends && make -j$(nproc) && cd ..
cmake -B build --toolchain depends/$(depends/config.guess)/toolchain.cmake
cmake --build build -j$(nproc)
```

### macOS

```bash
# Install Xcode command line tools
xcode-select --install

# Install Homebrew packages
brew install cmake automake libtool

# Clone repository
git clone https://github.com/INT-devs/intcoin.git
cd intcoin

# Build dependencies
cd depends
make -j$(sysctl -n hw.ncpu)
cd ..

# Build INTcoin
cmake -B build --toolchain depends/$(depends/config.guess)/toolchain.cmake
cmake --build build -j$(sysctl -n hw.ncpu)
```

### FreeBSD

```bash
# Install build tools
sudo pkg install cmake git autoconf automake libtool gmake curl

# Clone repository
git clone https://github.com/INT-devs/intcoin.git
cd intcoin

# Build dependencies
cd depends
gmake -j$(sysctl -n hw.ncpu)
cd ..

# Build INTcoin
cmake -B build --toolchain depends/$(depends/config.guess)/toolchain.cmake
cmake --build build -j$(sysctl -n hw.ncpu)
```

### Windows (Cross-Compile from Linux)

```bash
# Install MinGW-w64 toolchain
sudo apt install -y mingw-w64 mingw-w64-tools

# Build dependencies for Windows
cd depends
make HOST=x86_64-w64-mingw32 -j$(nproc)
cd ..

# Build INTcoin for Windows
cmake -B build --toolchain depends/x86_64-w64-mingw32/toolchain.cmake
cmake --build build -j$(nproc)
```

---

## Cross-Compilation

The depends system supports cross-compilation to different architectures:

### Supported Targets

| Target | Triple | Notes |
|--------|--------|-------|
| Linux x86_64 | x86_64-pc-linux-gnu | Primary target |
| Linux ARM64 | aarch64-linux-gnu | Raspberry Pi 4+ |
| Linux RISC-V 64 | riscv64-linux-gnu | Cross-compile from x86_64 |
| macOS x86_64 | x86_64-apple-darwin | Intel Macs |
| macOS ARM64 | aarch64-apple-darwin | Apple Silicon |
| Windows | x86_64-w64-mingw32 | Cross-compile from Linux |

### Example: Build ARM64 Binary on x86_64

```bash
# Install cross-compilation tools
sudo apt install -y gcc-aarch64-linux-gnu g++-aarch64-linux-gnu

# Build dependencies for ARM64
cd depends
make HOST=aarch64-linux-gnu -j$(nproc)
cd ..

# Build INTcoin for ARM64
cmake -B build --toolchain depends/aarch64-linux-gnu/toolchain.cmake
cmake --build build -j$(nproc)
```

---

## Troubleshooting

### Common Issues

**1. CMake version too old**
```bash
# Install newer CMake
# Ubuntu/Debian:
sudo apt remove cmake
pip3 install cmake --user
# Or download from https://cmake.org/download/
```

**2. Dependency build fails**
```bash
# Check for missing system tools
which curl tar make cmake

# Clean and retry
cd depends
make clean
make -j$(nproc)
```

**3. Checksum mismatch when downloading**
```bash
# Source may have been updated. Check depends/packages/*.mk for correct hash
# and update if necessary from official source.
```

**4. OpenSSL architecture mismatch (macOS)**
```bash
# Clean and rebuild OpenSSL
cd depends
rm -rf work/build/*/openssl */.stamp_openssl
make -j$(sysctl -n hw.ncpu)
```

**5. liboqs not finding algorithms**
```bash
# Rebuild liboqs without minimal build
cd depends
rm -rf work/build/*/liboqs */.stamp_liboqs
make -j$(nproc)
```

### Build Flags

```bash
# Debug build
cmake -B build --toolchain depends/$(depends/config.guess)/toolchain.cmake -DCMAKE_BUILD_TYPE=Debug

# Release with debug symbols
cmake -B build --toolchain depends/$(depends/config.guess)/toolchain.cmake -DCMAKE_BUILD_TYPE=RelWithDebInfo

# Enable specific features
cmake -B build --toolchain depends/$(depends/config.guess)/toolchain.cmake \
    -DBUILD_TESTS=ON \
    -DBUILD_WALLET_QT=ON
```

### Verification

```bash
# Check built binaries
ls -lh build/bin/

# Verify binary runs
./build/bin/intcoind --version

# Run tests
./build/bin/test_intcoin --run_test=crypto_tests

# Check dynamic dependencies (Linux)
ldd build/bin/intcoind

# Check dynamic dependencies (macOS)
otool -L build/bin/intcoind
```

---

## Next Steps

After successful build:

1. [Testing Guide](TESTING.md) - Run and write tests
2. [Developer Guide](DEVELOPER_GUIDE.md) - Development workflow
3. [API Reference](RPC.md) - RPC API documentation

---

**Previous**: [Documentation Home](README.md)
**Next**: [Testing Guide](TESTING.md)
