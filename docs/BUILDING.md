# Building INTcoin from Source

**Version**: 1.5.4
**Last Updated**: February 28, 2026
**Status**: Production

Complete guide for building INTcoin on all supported platforms.

## What's New in v1.4.3

- 🪟 **Windows Cross-Compilation**: Docker-based MinGW-w64 builds now in CI pipeline
- 🔧 **Optional Dependencies**: CURL and ZeroMQ can be disabled for minimal builds
- 📦 **Improved Build Scripts**: Better portability across Linux distributions

**New**: CMake automatically installs all dependencies from source when you run `cmake ..`. No manual dependency installation required!

**Detailed Build Guide**: [BUILD_GUIDE.md](BUILD_GUIDE.md)

---

## Table of Contents

1. [System Requirements](#system-requirements)
2. [Dependencies](#dependencies)
3. [macOS Build](#macos-build)
4. [Linux Build](#linux-build)
5. [FreeBSD Build](#freebsd-build)
6. [Windows Build](#windows-build)
7. [Cross-Compilation](#cross-compilation)
8. [Troubleshooting](#troubleshooting)

---

## System Requirements

### Minimum Requirements

| Component | Requirement |
|-----------|-------------|
| **OS** | macOS 12.0+, Linux 5.x+, FreeBSD 13+, Windows 10 22H2+/11 |
| **Architecture** | 64-bit (x86_64 or ARM64) |
| **CMake** | 3.28 or higher (latest stable from Kitware) |
| **Compiler** | GCC 13+, Clang 16+, Apple Clang 15+, MSVC 19.30+ (VS 2022) |
| **RAM** | 4 GB minimum, 8 GB recommended |
| **Disk Space** | 2 GB for build, 50+ GB for full node |
| **C++ Standard** | C++23 (required) |

### Recommended Specifications

- **CPU**: 4+ cores
- **RAM**: 16 GB
- **Storage**: SSD recommended
- **Network**: Broadband connection

---

## Dependencies

### Automatic Dependency Installation

INTcoin now includes an automated dependency installer that builds all dependencies from source. This ensures consistent versions across all platforms.

**Simply run CMake and dependencies are installed automatically:**
```bash
mkdir build && cd build
cmake ..  # Automatically installs missing dependencies
make -j$(nproc)
```

**CMake Options:**
| Option | Default | Description |
|--------|---------|-------------|
| `AUTO_INSTALL_DEPS` | ON | Automatically install missing dependencies |
| `DEPS_PREFIX` | ~/.intcoin-deps | Installation prefix for dependencies |
| `FORCE_REBUILD_DEPS` | OFF | Force rebuild all dependencies |

**Manual dependency installation:**
```bash
# Install all dependencies manually
./scripts/install-deps.sh

# Check dependency status
./scripts/install-deps.sh --check

# Install specific dependency
./scripts/install-deps.sh --only=rocksdb
```

### Dependencies Installed

| Library | Version | Purpose |
|---------|---------|---------|
| **OpenSSL** | 3.4.0 | SHA3-256 hashing, TLS |
| **Boost** | 1.87.0 | Utilities, filesystem, threading |
| **RocksDB** | 9.8.4 | Blockchain database |
| **liboqs** | 0.12.0 | Post-quantum cryptography (Dilithium5, Kyber1024) |
| **RandomX** | 1.2.1 | ASIC-resistant Proof-of-Work |
| **libsodium** | 1.0.20 | ChaCha20-Poly1305 AEAD |
| **libevent** | 2.1.12 | Event-driven networking |
| **ZeroMQ** | 4.3.5 | Async messaging |
| **jsoncpp** | 1.9.6 | JSON parsing |
| **libqrencode** | 4.1.1 | QR code generation |
| **hidapi** | 0.14.0 | Hardware wallet USB support |

### Optional Dependencies (not auto-installed)

| Library | Version | Purpose |
|---------|---------|---------|
| **Qt6** | ≥ 6.4 | Desktop wallet GUI |
| **libtor** | Latest | Tor integration |
| **libi2pd** | Latest | I2P integration |

---

## macOS Build

**Supported Versions**:
- macOS 12 (Monterey) or later
- macOS 13 (Ventura)
- macOS 14 (Sonoma)
- macOS 15 (Sequoia)

**Note**: macOS 11 (Big Sur) and earlier are end-of-life and not supported.

### Quick Start (Recommended)

Dependencies are installed automatically when you run CMake:

```bash
# Install build tools
brew install cmake automake libtool

# Clone repository
git clone https://github.com/INT-devs/intcoin.git
cd intcoin

# Build (dependencies installed automatically)
mkdir build && cd build
cmake -DCMAKE_BUILD_TYPE=Release ..
make -j$(sysctl -n hw.ncpu)
```

**First build**: Dependencies are downloaded and built from source (~20-40 minutes).
**Subsequent builds**: Dependencies are cached in `~/.intcoin-deps` (fast).

### Manual Dependency Installation

If you prefer to install dependencies manually:

```bash
# Install all dependencies from source
./scripts/install-deps.sh

# Check what's installed
./scripts/install-deps.sh --check

# Then build with auto-install disabled
mkdir build && cd build
cmake -DCMAKE_BUILD_TYPE=Release -DAUTO_INSTALL_DEPS=OFF ..
make -j$(sysctl -n hw.ncpu)
```

### Run Tests

```bash
cd build

# Run all tests via CTest
ctest --output-on-failure

# Or run individual test suites
./bin/test_crypto
./bin/test_wallet
./bin/test_lightning
```

---

## Linux Build

### Quick Start (All Distributions)

Dependencies are installed automatically when you run CMake:

```bash
# Install minimal build tools
# Ubuntu/Debian:
sudo apt install -y build-essential cmake git autoconf automake libtool

# Fedora/CentOS:
sudo dnf install -y gcc-c++ cmake make git autoconf automake libtool

# Arch Linux:
sudo pacman -S base-devel cmake git

# Clone repository
git clone https://github.com/INT-devs/intcoin.git
cd intcoin

# Build (dependencies installed automatically)
mkdir build && cd build
cmake -DCMAKE_BUILD_TYPE=Release ..
make -j$(nproc)
```

**First build**: Dependencies are downloaded and built from source (~20-40 minutes).
**Subsequent builds**: Dependencies are cached in `~/.intcoin-deps` (fast).

### Manual Dependency Installation

If you prefer to install dependencies manually:

```bash
# Install all dependencies from source
./scripts/install-deps.sh

# Check what's installed
./scripts/install-deps.sh --check

# Skip specific dependencies (use system versions)
./scripts/install-deps.sh --skip=boost --skip=openssl

# Then build with auto-install disabled
mkdir build && cd build
cmake -DCMAKE_BUILD_TYPE=Release -DAUTO_INSTALL_DEPS=OFF ..
make -j$(nproc)
```

### Run Tests

```bash
cd build

# Run all tests via CTest
ctest --output-on-failure

# Or run individual test suites
./bin/test_crypto
./bin/test_wallet
./bin/test_lightning
```

### Qt6 Desktop Wallet (Optional)

Qt6 is not auto-installed. Install it separately if you want the GUI wallet:

```bash
# Ubuntu/Debian
sudo apt install -y qt6-base-dev qt6-tools-dev libqt6charts6-dev

# Fedora
sudo dnf install -y qt6-qtbase-devel qt6-qttools-devel

# Arch
sudo pacman -S qt6-base qt6-tools

# Then build with Qt enabled
cmake -DCMAKE_BUILD_TYPE=Release -DBUILD_WALLET_QT=ON ..
make -j$(nproc)
```

---

## FreeBSD Build

### Quick Start

Dependencies are installed automatically when you run CMake:

```bash
# Install minimal build tools
sudo pkg install cmake git autoconf automake libtool gmake

# Clone repository
git clone https://github.com/INT-devs/intcoin.git
cd intcoin

# Build (dependencies installed automatically)
mkdir build && cd build
cmake -DCMAKE_BUILD_TYPE=Release ..
gmake -j$(sysctl -n hw.ncpu)
```

**First build**: Dependencies are downloaded and built from source (~20-40 minutes).
**Subsequent builds**: Dependencies are cached in `~/.intcoin-deps` (fast).

### Manual Dependency Installation

```bash
# Install all dependencies from source
./scripts/install-deps.sh

# Then build with auto-install disabled
mkdir build && cd build
cmake -DCMAKE_BUILD_TYPE=Release -DAUTO_INSTALL_DEPS=OFF ..
gmake -j$(sysctl -n hw.ncpu)
```

### Run Tests

```bash
cd build
ctest --output-on-failure
```

---

## Windows Build

**Supported Versions**:
- Windows 10 22H2 (Build 19045) or later
- Windows 11 (all versions)

**Note**: Windows builds require Visual Studio 2022 with C++23 support. For a simpler experience, you can also run INTcoin on Windows using WSL2 (see [WSL2 Setup](#wsl2-setup) below).

### Option 1: Native Windows Build

#### Prerequisites

1. **Visual Studio 2022** with:
   - Desktop development with C++
   - Windows SDK 10.0.22621 or later
   - CMake tools for Windows

2. **vcpkg** for dependency management:
   ```powershell
   # Install vcpkg
   git clone https://github.com/Microsoft/vcpkg.git
   cd vcpkg
   .\bootstrap-vcpkg.bat
   .\vcpkg integrate install
   ```

#### Install Dependencies via vcpkg

```powershell
# Install required dependencies
vcpkg install boost:x64-windows
vcpkg install openssl:x64-windows
vcpkg install rocksdb:x64-windows
vcpkg install curl:x64-windows
vcpkg install zlib:x64-windows
vcpkg install jsoncpp:x64-windows
vcpkg install zeromq:x64-windows
vcpkg install libevent:x64-windows
vcpkg install libsodium:x64-windows

# Optional: Qt6 for GUI wallet
vcpkg install qt6:x64-windows
```

#### Build liboqs 0.15.0

```powershell
# Clone and checkout
git clone https://github.com/open-quantum-safe/liboqs.git
cd liboqs
git checkout 0.15.0

# Build with MSVC
mkdir build
cd build
cmake -G "Visual Studio 17 2022" -A x64 `
    -DCMAKE_INSTALL_PREFIX=C:/liboqs `
    -DCMAKE_BUILD_TYPE=Release ..
cmake --build . --config Release
cmake --install . --config Release
```

#### Build RandomX 1.2.1

```powershell
# Clone and checkout
cd ..\..
git clone https://github.com/tevador/RandomX.git
cd RandomX
git checkout v1.2.1

# Build with MSVC
mkdir build
cd build
cmake -G "Visual Studio 17 2022" -A x64 `
    -DCMAKE_INSTALL_PREFIX=C:/randomx `
    -DCMAKE_BUILD_TYPE=Release ..
cmake --build . --config Release
cmake --install . --config Release
```

#### Build INTcoin

```powershell
# Clone repository
git clone https://github.com/INT-devs/intcoin.git intcoin
cd intcoin

# Create build directory
mkdir build
cd build

# Configure with CMake (using vcpkg toolchain)
cmake -G "Visual Studio 17 2022" -A x64 `
    -DCMAKE_TOOLCHAIN_FILE=C:/vcpkg/scripts/buildsystems/vcpkg.cmake `
    -DCMAKE_PREFIX_PATH="C:/liboqs;C:/randomx" `
    -DCMAKE_BUILD_TYPE=Release ..

# Build
cmake --build . --config Release

# Run (binaries are in build/bin/Release/)
.\bin\Release\intcoind.exe
```

### Option 2: WSL2 Setup (Recommended)

WSL2 provides a Linux environment on Windows with better compatibility for INTcoin.

#### Setup WSL2

1. Run the setup script as Administrator:
   ```powershell
   # From INTcoin repository
   .\scripts\setup-wsl.ps1
   ```

2. This script will:
   - Install WSL2 and Ubuntu 24.04
   - Configure memory and networking
   - Set up port forwarding for P2P (port 2210)
   - Create Windows Firewall rules

#### Build in WSL2

Once WSL2 is set up, open Ubuntu and follow the Linux build instructions:

```bash
# In WSL Ubuntu terminal
git clone https://github.com/INT-devs/intcoin.git
cd intcoin
sudo ./scripts/install-linux.sh
mkdir build && cd build
cmake ..
make -j$(nproc)
```

### Windows Notes

- **Data Directory**: Windows uses `%APPDATA%\INTcoin` for blockchain data
- **Firewall**: Allow port 2210 (P2P) and 2211 (RPC) through Windows Firewall
- **Performance**: WSL2 offers better I/O performance than native Windows for database operations
- **Qt Wallet**: Native Windows build supports Qt6 GUI; WSL2 requires X11 forwarding (Windows 11) or VcXsrv (Windows 10)

---

## Cross-Compilation

### Build ARM Binary on x86_64

```bash
# Install cross-compilation tools
sudo apt install -y gcc-aarch64-linux-gnu g++-aarch64-linux-gnu

# Configure for ARM64
mkdir build-arm64 && cd build-arm64
cmake -DCMAKE_TOOLCHAIN_FILE=../cmake/aarch64-linux.cmake \
      -DCMAKE_BUILD_TYPE=Release ..

# Build
make -j$(nproc)
```

### Docker-Based Release Builds (Recommended for Releases)

Docker provides reproducible builds across all platforms. This is the recommended method for creating release binaries.

#### Prerequisites

```bash
# Install Docker
# Ubuntu/Debian:
curl -fsSL https://get.docker.com | sh
sudo usermod -aG docker $USER

# Fedora:
sudo dnf install docker
sudo systemctl start docker
```

#### Build Docker Images

```bash
cd docker-builds

# Build all platform images
docker build -t intcoin-ubuntu:24.04 ubuntu/
docker build -t intcoin-debian:13 debian/
docker build -t intcoin-fedora:40 fedora/
docker build -t intcoin-windows:x64 windows/
```

#### Build Release Binaries

```bash
# Build for all platforms
./build-all.sh /path/to/intcoin/source /path/to/output

# Or build for specific platforms
docker run --rm \
    -v /path/to/intcoin:/src:ro \
    -v /path/to/output:/output \
    intcoin-ubuntu:24.04

docker run --rm \
    -v /path/to/intcoin:/src:ro \
    -v /path/to/output:/output \
    intcoin-windows:x64
```

#### Output Files

| Platform | Output |
|----------|--------|
| Ubuntu/Debian | `intcoin-1.2.1-linux-x64.tar.gz` |
| Fedora | `intcoin-1.2.1-fedora-x64.tar.gz` |
| Windows | `intcoin-1.2.1-win64.zip` |

### Windows Cross-Compilation (Without Docker)

Build Windows binaries from Linux using MinGW-w64:

```bash
# Install MinGW-w64 toolchain
sudo apt install -y mingw-w64 mingw-w64-tools

# Set toolchain variables
export TOOLCHAIN_PREFIX=x86_64-w64-mingw32
export CC=${TOOLCHAIN_PREFIX}-gcc
export CXX=${TOOLCHAIN_PREFIX}-g++

# Build dependencies for Windows (OpenSSL, Boost, liboqs, RandomX)
# See docker-builds/windows/Dockerfile for detailed steps

# Configure INTcoin for Windows
mkdir build-windows && cd build-windows
cmake -DCMAKE_SYSTEM_NAME=Windows \
      -DCMAKE_C_COMPILER=${CC} \
      -DCMAKE_CXX_COMPILER=${CXX} \
      -DCMAKE_BUILD_TYPE=Release ..

# Build
make -j$(nproc)
```

---

## Troubleshooting

### Common Issues

**1. CMake version too old**
```bash
# Error: CMake 3.x or older found, 4.2.0+ required

# Solution: Install CMake 4.2.0+
# macOS:
brew upgrade cmake

# Linux:
wget https://github.com/Kitware/CMake/releases/download/v4.2.0/cmake-4.2.0.tar.gz
tar xzf cmake-4.2.0.tar.gz
cd cmake-4.2.0
./bootstrap && make && sudo make install
```

**2. liboqs not found**
```bash
# Error: Could not find liboqs

# Solution: Ensure liboqs is installed in standard location
# Check: /opt/homebrew/lib/liboqs.a (macOS)
#        /usr/local/lib/liboqs.a (Linux)

# Re-install if necessary (see platform-specific instructions above)
```

**3. RandomX not found**
```bash
# Error: Could not find RandomX

# Solution: Install to user directory if sudo not available
cmake -DCMAKE_INSTALL_PREFIX=$HOME/.local ..
make install

# Update CMakeLists.txt to include ~/.local
```

**4. Compilation errors**
```bash
# Error: C++20 features not supported

# Solution: Update compiler
# GCC: sudo apt install gcc-15
# Clang: sudo apt install clang-17
# macOS: xcode-select --install
```

**5. Linking errors**
```bash
# Error: undefined reference to `OQS_SIG_alg_ml_dsa_65'

# Solution: Rebuild liboqs with correct flags
cmake -DBUILD_SHARED_LIBS=OFF -DCMAKE_BUILD_TYPE=Release ..
```

### Build Flags

```bash
# Debug build
cmake -DCMAKE_BUILD_TYPE=Debug ..

# Release with debug symbols
cmake -DCMAKE_BUILD_TYPE=RelWithDebInfo ..

# Optimized build
cmake -DCMAKE_BUILD_TYPE=Release ..

# Enable specific features
cmake -DENABLE_LIGHTNING=ON \
      -DENABLE_TOR=ON \
      -DENABLE_I2P=ON \
      -DBUILD_TESTS=ON \
      ..
```

### Performance Optimization

```bash
# Enable native CPU optimizations
cmake -DCMAKE_CXX_FLAGS="-march=native -O3" ..

# Enable LTO (Link Time Optimization)
cmake -DCMAKE_INTERPROCEDURAL_OPTIMIZATION=ON ..

# Profile-guided optimization (advanced)
# 1. Build with profiling
cmake -DCMAKE_CXX_FLAGS="-fprofile-generate" ..
make

# 2. Run tests/benchmarks to generate profile data
./tests/benchmark

# 3. Rebuild with profile data
cmake -DCMAKE_CXX_FLAGS="-fprofile-use" ..
make
```

---

## Verification

### Verify Build

```bash
# Check library size
ls -lh build/libintcoin_core.a
# Expected: ~146 KB

# Check test binaries
ls -lh tests/test_*
# Expected: test_crypto, test_randomx, test_bech32

# Run all tests
for test in tests/test_*; do
    echo "Running $test..."
    ./$test
done
```

### Verify Installation

```bash
# Check installed files
ls -la /usr/local/lib/libintcoin_core.a
ls -la /usr/local/include/intcoin/

# Check executables (when implemented)
which intcoind
which intcoin-cli
which intcoin-qt
```

---

## Automated Dependency Installation

**Status**: ✅ Available for all platforms (macOS, Linux, FreeBSD)

INTcoin includes an automated dependency installer that builds all dependencies from source for consistency across platforms.

### Unified Dependency Installer

**Script**: `scripts/install-deps.sh`

**Supported Platforms**:
- macOS 12+ (Monterey, Ventura, Sonoma, Sequoia)
- Linux (Ubuntu, Debian, Fedora, CentOS, Arch)
- FreeBSD 13+

**Dependencies Installed** (all from source):
| Dependency | Version | Purpose |
|------------|---------|---------|
| OpenSSL | 3.4.0 | TLS, SHA3-256 |
| Boost | 1.87.0 | Core utilities |
| libsodium | 1.0.20 | ChaCha20-Poly1305 |
| libevent | 2.1.12 | Event handling |
| ZeroMQ | 4.3.5 | Async messaging |
| jsoncpp | 1.9.6 | JSON parsing |
| libqrencode | 4.1.1 | QR code generation |
| hidapi | 0.14.0 | Hardware wallet USB |
| RocksDB | 9.8.4 | Blockchain database |
| liboqs | 0.12.0 | Post-quantum crypto |
| RandomX | 1.2.1 | ASIC-resistant PoW |

### CMake Integration (Recommended)

Dependencies are installed automatically when you run CMake:

```bash
mkdir build && cd build
cmake ..  # Automatically installs missing dependencies
make -j$(nproc)
```

**CMake Options**:
```bash
# Disable automatic installation
cmake .. -DAUTO_INSTALL_DEPS=OFF

# Custom installation prefix
cmake .. -DDEPS_PREFIX=/opt/intcoin-deps

# Force rebuild all dependencies
cmake .. -DFORCE_REBUILD_DEPS=ON
```

### Manual Usage

```bash
# Install all dependencies
./scripts/install-deps.sh

# Check dependency status
./scripts/install-deps.sh --check

# List all dependencies and versions
./scripts/install-deps.sh --list

# Install to custom prefix
./scripts/install-deps.sh --prefix=/opt/intcoin-deps

# Install specific dependency only
./scripts/install-deps.sh --only=rocksdb

# Skip specific dependencies (use system versions)
./scripts/install-deps.sh --skip=boost --skip=openssl

# Force rebuild
./scripts/install-deps.sh --force
```

### What Gets Installed

**Dependencies** (`~/.intcoin-deps/` by default):
```
~/.intcoin-deps/
├── bin/           # OpenSSL tools
├── include/       # Header files
├── lib/           # Static libraries (.a files)
│   ├── cmake/     # CMake config files
│   └── pkgconfig/ # pkg-config files
└── .versions/     # Version tracking
```

**Build Cache** (`~/.intcoin-deps/.build/`):
- Downloaded archives are cached for faster rebuilds
- Build directories are kept for incremental builds

---

## Next Steps

After successful build:

1. [Run Tests](TESTING.md) - Verify functionality
2. [Development Setup](DEVELOPMENT_SETUP.md) - Configure development environment
3. [API Reference](API_REFERENCE.md) - Learn the API
4. [Contributing](CONTRIBUTING.md) - Start contributing

---

**Previous**: [Documentation Home](README.md)
**Next**: [Testing Guide](TESTING.md)
