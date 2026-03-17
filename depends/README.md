# INTcoin Depends Build System

Deterministic dependency build system for INTcoin, based on Bitcoin Core's approach.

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
| OpenSSL | 3.3.2 | SHA3, random bytes |
| Boost | 1.86.0 | Testing, program options |
| LevelDB | 1.23 | Blockchain storage |
| liboqs | 0.15.0 | Post-quantum crypto (ML-DSA-87, ML-KEM-1024) |

## Directory Structure

```
depends/
├── Makefile           # Build orchestration
├── config.guess       # Platform detection
├── packages/          # Package definitions
│   ├── openssl.mk
│   ├── boost.mk
│   ├── leveldb.mk
│   └── liboqs.mk
├── patches/           # Package patches (if needed)
├── sources/           # Downloaded tarballs
├── work/              # Build directories
│   ├── build/
│   └── staging/
├── built/             # Cached builds
└── <host>/            # Installed dependencies
    ├── include/
    ├── lib/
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
sudo apt install build-essential curl cmake

# macOS
xcode-select --install
brew install cmake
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
