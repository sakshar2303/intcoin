# INTcoin Depends Build System

Deterministic dependency build system for INTcoin.

## Compiler Requirements

INTcoin requires C++23 and C23 support:

| Compiler | Minimum Version |
|----------|-----------------|
| GCC | 15+ |
| Clang | 18+ |
| Apple Clang | 16+ (Xcode 16) |
| MSVC | 2022 17.10+ |

If your system compiler is too old, use the install script:

```bash
./scripts/install-deps.sh
```

This will build GCC 15.1 from source (~45 minutes).

## Quick Start

```bash
# Build all dependencies for current platform
cd depends
make -j$(nproc)

# Build INTcoin with static dependencies
cd ..
cmake -B build --toolchain depends/$(depends/config.guess)/toolchain.cmake
cmake --build build
```

## Features

- **Static Linking**: All dependencies built as static libraries
- **Reproducible**: Same source + same recipe = same output
- **Cross-compilation**: Build for different targets from any host
- **Cached**: Only rebuild when sources or recipes change
- **Portable**: Binaries run without system library dependencies

## Supported Targets

| Target | Triple | Notes |
|--------|--------|-------|
| Linux x86_64 | x86_64-pc-linux-gnu | Primary target |
| Linux ARM64 | aarch64-linux-gnu | Raspberry Pi 4+ |
| macOS x86_64 | x86_64-apple-darwin | Intel Macs |
| macOS ARM64 | aarch64-apple-darwin | Apple Silicon |
| Windows | x86_64-w64-mingw32 | Cross-compile from Linux |

## Usage

### Build for current platform
```bash
make
```

### Build for specific target
```bash
make HOST=x86_64-pc-linux-gnu
```

### Build GCC 15 (if needed)
```bash
make gcc
# Then activate:
source $(depends/config.guess)/activate.sh
```

### Download sources only
```bash
make download
```

### Clean build artifacts
```bash
make clean      # Keep sources and cache
make distclean  # Remove everything
```

### Build with more parallelism
```bash
make JOBS=16
```

## Packages

| Package | Version | Purpose |
|---------|---------|---------|
| GCC | 15.1.0 | C++23/C23 compiler (optional, if system GCC < 15) |
| GMP | 6.3.0 | GCC dependency |
| MPFR | 4.2.1 | GCC dependency |
| MPC | 1.3.1 | GCC dependency |
| OpenSSL | 3.3.2 | SHA3, random bytes |
| Boost | 1.86.0 | Testing, program options |
| LevelDB | 1.23 | Blockchain storage |
| Snappy | 1.2.1 | LevelDB compression |
| liboqs | 0.15.0 | Post-quantum crypto (ML-DSA-87, ML-KEM-1024) |
| minisketch | 0.0.1 | Efficient set reconciliation |
| zlib | 1.3.1 | Compression |

## Directory Structure

```
depends/
├── Makefile           # Build orchestration
├── config.guess       # Platform detection
├── packages/          # Package definitions
│   ├── gcc.mk         # GCC 15+ compiler
│   ├── openssl.mk
│   ├── boost.mk
│   ├── leveldb.mk
│   ├── snappy.mk
│   ├── liboqs.mk
│   ├── minisketch.mk
│   └── zlib.mk
├── patches/           # Package patches (if needed)
├── sources/           # Downloaded tarballs
├── work/              # Build directories
│   ├── build/
│   └── staging/
├── built/             # Cached builds
└── <host>/            # Installed dependencies
    ├── include/
    ├── lib/
    ├── bin/           # GCC binaries (if built)
    ├── activate.sh    # GCC activation script
    └── toolchain.cmake
```

## Adding a Package

1. Create `packages/<name>.mk`:
```makefile
<name>_version := X.Y.Z
<name>_download_path := https://...
<name>_file_name := <name>-$(version).tar.gz
<name>_sha256_hash := <hash>
<name>_dependencies := <other packages>

$(PREFIX)/.stamp_<name>: $(SOURCES_DIR)/$(<name>_file_name)
    # Build commands
    @touch $@
```

2. Add to PACKAGES in Makefile

## Troubleshooting

### Missing system tools
```bash
# Debian/Ubuntu
sudo apt install build-essential curl cmake flex bison texinfo

# Fedora
sudo dnf install gcc gcc-c++ cmake curl flex bison texinfo

# macOS
xcode-select --install
brew install cmake
```

### Compiler too old
```bash
# Build GCC 15 from source
./scripts/install-deps.sh

# Or use the depends system
cd depends
make gcc
source $(./config.guess)/activate.sh
```

### Build fails
```bash
# Check logs
cat depends/work/build/<host>/<package>/build.log

# Clean and retry
make clean
make
```

### Checksum mismatch
Source may have been updated. Verify hash from official source and update package definition.
