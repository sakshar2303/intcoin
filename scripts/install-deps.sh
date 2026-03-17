#!/usr/bin/env bash
#
# INTcoin Dependency Installer
# Builds all dependencies from source for consistency across platforms
#
# Usage: ./install-deps.sh [OPTIONS]
#
# Options:
#   --prefix=PATH      Installation prefix (default: ~/.intcoin-deps)
#   --jobs=N           Parallel build jobs (default: auto-detect)
#   --skip=DEP         Skip specific dependency (can be repeated)
#   --only=DEP         Only install specific dependency
#   --force            Force rebuild even if already installed
#   --clean            Clean build directories before building
#   --list             List all dependencies and versions
#   --check            Check which dependencies need installation
#   --verify           Verify checksums of installed dependencies
#   --uninstall=DEP    Uninstall specific dependency
#   --uninstall-all    Uninstall all dependencies
#   --quiet            Suppress progress output
#   --verbose          Show detailed build output
#   --no-verify        Skip checksum verification (not recommended)
#   --resume           Resume interrupted installation
#   --help             Show this help message
#
# Environment Variables:
#   INTCOIN_DEPS_PREFIX   Alternative to --prefix
#   INTCOIN_DEPS_JOBS     Alternative to --jobs

set -euo pipefail

# =============================================================================
# Configuration
# =============================================================================

# Dependency versions - update these to get newer releases
# Last updated: March 2026 - latest stable versions
VERSION_gcc="15.2.0"
VERSION_leveldb="1.23"
VERSION_liboqs="0.15.0"
VERSION_randomx="1.2.1"
VERSION_libsodium="1.0.21"
VERSION_zeromq="4.3.5"
VERSION_libevent="2.1.12"
VERSION_boost="1.90.0"
VERSION_openssl="3.6.1"
VERSION_jsoncpp="1.9.6"
VERSION_qrencode="4.1.1"
VERSION_hidapi="0.15.0"
VERSION_sqlite="3.51.0"
VERSION_minisketch="0.0.1"

# SHA256 checksums for verification (security)
# These are verified checksums from official release sources
# To update: download tarball and run `sha256sum <file>`
# Note: Update checksums when changing versions
CHECKSUM_gcc="SKIP"  # GCC uses GPG signatures; verify manually if needed
CHECKSUM_leveldb="9a37f8a6174f09bd622bc723b55881dc541cd50747cbd08831c2a82d620f6d76"
CHECKSUM_liboqs="3983f7cd1247f37fb76a040e6fd684894d44a84cecdcfbdb90559b3216684b5c"
CHECKSUM_randomx="2e6dd3bed96479332c4c8e4cab2505699ade418a07797f64ee0d4fa394555032"
CHECKSUM_libsodium="9e4285c7a419e82dedb0be63a72eea357d6943bc3e28e6735bf600dd4883feaf"
CHECKSUM_zeromq="6653ef5910f17954861fe72332e68b03ca6e4d9c7160eb3a8de5a5a913bfab43"
CHECKSUM_libevent="92e6de1be9ec176428fd2367677e61ceffc2ee1cb119035037a27d346b0403bb"
CHECKSUM_boost="913ca43d49e93d1b158c9862009add1518a4c665e7853b349a6492d158b036d4"
CHECKSUM_openssl="b1bfedcd5b289ff22aee87c9d600f515767ebf45f77168cb6d64f231f518a82e"
CHECKSUM_jsoncpp="f93b6dd7ce796b13d02c108bc9f79812245a82e577581c4c9aabe57075c90ea2"
CHECKSUM_qrencode="5385bc1b8c2f20f3b91d258bf8ccc8cf62023935df2d2676b5b67049f31a049c"
CHECKSUM_hidapi="5d84dec684c27b97b921d2f3b73218cb773cf4ea915caee317ac8fc73cef8136"
CHECKSUM_sqlite="fbd89f866b1403bb66a143065440089dd76100f2238314d92274a082d4f2b7bb"
CHECKSUM_minisketch="SKIP" # HEAD checkout, no fixed checksum

# Estimated build times (seconds) for progress display
EST_TIME_gcc=2400
EST_TIME_openssl=120
EST_TIME_boost=300
EST_TIME_libsodium=60
EST_TIME_libevent=45
EST_TIME_zeromq=90
EST_TIME_jsoncpp=30
EST_TIME_qrencode=20
EST_TIME_hidapi=20
EST_TIME_sqlite=30
EST_TIME_minisketch=30
EST_TIME_leveldb=60
EST_TIME_liboqs=120
EST_TIME_randomx=60

# Minimum disk space required (MB)
MIN_DISK_SPACE_MB=5000

# Build order (dependencies first)
# GCC is optional - only built if system GCC is too old (< 14.0)
DEP_ORDER="gcc openssl boost libsodium libevent zeromq jsoncpp sqlite minisketch qrencode hidapi leveldb liboqs randomx"

# Default settings
DEFAULT_PREFIX="${HOME}/.intcoin-deps"
DEFAULT_JOBS="$(nproc 2>/dev/null || sysctl -n hw.ncpu 2>/dev/null || echo 4)"

# Colors for output
RED='\033[0;31m'
GREEN='\033[0;32m'
YELLOW='\033[1;33m'
BLUE='\033[0;34m'
CYAN='\033[0;36m'
MAGENTA='\033[0;35m'
BOLD='\033[1m'
DIM='\033[2m'
NC='\033[0m' # No Color

# Global state
QUIET_MODE="false"
VERBOSE_MODE="false"
VERIFY_CHECKSUMS="true"
TOTAL_BUILD_TIME=0
declare -A BUILD_TIMES
declare -A BUILD_STATUS

# =============================================================================
# Enhanced Helper Functions
# =============================================================================

# Get checksum for a dependency
get_checksum() {
    local dep="$1"
    case "$dep" in
        gcc)       echo "$CHECKSUM_gcc" ;;
        leveldb)   echo "$CHECKSUM_leveldb" ;;
        liboqs)    echo "$CHECKSUM_liboqs" ;;
        randomx)   echo "$CHECKSUM_randomx" ;;
        libsodium) echo "$CHECKSUM_libsodium" ;;
        zeromq)    echo "$CHECKSUM_zeromq" ;;
        libevent)  echo "$CHECKSUM_libevent" ;;
        boost)     echo "$CHECKSUM_boost" ;;
        openssl)   echo "$CHECKSUM_openssl" ;;
        jsoncpp)   echo "$CHECKSUM_jsoncpp" ;;
        qrencode)  echo "$CHECKSUM_qrencode" ;;
        hidapi)    echo "$CHECKSUM_hidapi" ;;
        sqlite)    echo "$CHECKSUM_sqlite" ;;
        minisketch) echo "$CHECKSUM_minisketch" ;;
        *)         echo "" ;;
    esac
}

# Get estimated build time
get_est_time() {
    local dep="$1"
    case "$dep" in
        gcc)       echo "$EST_TIME_gcc" ;;
        openssl)   echo "$EST_TIME_openssl" ;;
        boost)     echo "$EST_TIME_boost" ;;
        libsodium) echo "$EST_TIME_libsodium" ;;
        libevent)  echo "$EST_TIME_libevent" ;;
        zeromq)    echo "$EST_TIME_zeromq" ;;
        jsoncpp)   echo "$EST_TIME_jsoncpp" ;;
        qrencode)  echo "$EST_TIME_qrencode" ;;
        hidapi)    echo "$EST_TIME_hidapi" ;;
        sqlite)    echo "$EST_TIME_sqlite" ;;
        minisketch) echo "$EST_TIME_minisketch" ;;
        leveldb)   echo "$EST_TIME_leveldb" ;;
        liboqs)    echo "$EST_TIME_liboqs" ;;
        randomx)   echo "$EST_TIME_randomx" ;;
        *)         echo "60" ;;
    esac
}

# Verify SHA256 checksum
verify_checksum() {
    local file="$1"
    local expected="$2"

    if [[ "$expected" == "SKIP" ]]; then
        return 0
    fi

    local actual
    if command_exists sha256sum; then
        actual=$(sha256sum "$file" | cut -d' ' -f1)
    elif command_exists shasum; then
        actual=$(shasum -a 256 "$file" | cut -d' ' -f1)
    else
        log_warning "No SHA256 tool found, skipping verification"
        return 0
    fi

    if [[ "$actual" == "$expected" ]]; then
        return 0
    else
        log_error "Checksum mismatch for $file"
        log_error "  Expected: $expected"
        log_error "  Actual:   $actual"
        return 1
    fi
}

# Check available disk space
check_disk_space() {
    local path="$1"
    local required_mb="$2"

    local available_mb
    if [[ "$(detect_platform)" == "macos" ]]; then
        available_mb=$(df -m "$path" 2>/dev/null | tail -1 | awk '{print $4}')
    else
        available_mb=$(df -m "$path" 2>/dev/null | tail -1 | awk '{print $4}')
    fi

    if [[ -z "$available_mb" ]]; then
        log_warning "Could not determine available disk space"
        return 0
    fi

    if [[ "$available_mb" -lt "$required_mb" ]]; then
        log_error "Insufficient disk space: ${available_mb}MB available, ${required_mb}MB required"
        return 1
    fi

    log_info "Disk space: ${available_mb}MB available (${required_mb}MB required)"
    return 0
}

# Format seconds as human-readable time
format_time() {
    local seconds="$1"
    if [[ "$seconds" -lt 60 ]]; then
        echo "${seconds}s"
    elif [[ "$seconds" -lt 3600 ]]; then
        echo "$((seconds / 60))m $((seconds % 60))s"
    else
        echo "$((seconds / 3600))h $((seconds % 3600 / 60))m"
    fi
}

# Progress bar
show_progress() {
    local current="$1"
    local total="$2"
    local width=40
    local percent=$((current * 100 / total))
    local filled=$((current * width / total))
    local empty=$((width - filled))

    printf "\r${CYAN}[${NC}"
    printf "%${filled}s" | tr ' ' '='
    printf "%${empty}s" | tr ' ' ' '
    printf "${CYAN}]${NC} %3d%%" "$percent"
}

# Download with progress
download_with_progress() {
    local url="$1"
    local output="$2"

    if [[ "$QUIET_MODE" == "true" ]]; then
        download_file "$url" "$output"
        return
    fi

    if command_exists curl; then
        curl -fSL --retry 3 --retry-delay 5 --progress-bar -o "$output" "$url"
    elif command_exists wget; then
        wget --progress=bar:force -O "$output" "$url" 2>&1 | \
            grep --line-buffered "%" | \
            sed -u -e "s,\.,,g" | awk '{printf("\rDownloading: %s", $0)}'
        echo ""
    else
        die "Neither curl nor wget found. Please install one of them."
    fi
}

# Save build log
save_build_log() {
    local dep="$1"
    local log_dir="$2"
    local status="$3"

    mkdir -p "$log_dir"
    local log_file="$log_dir/${dep}.log"

    {
        echo "=== Build Log for $dep ==="
        echo "Date: $(date)"
        echo "Version: $(get_version "$dep")"
        echo "Status: $status"
        echo "Duration: ${BUILD_TIMES[$dep]:-unknown}s"
        echo ""
    } >> "$log_file"
}

# =============================================================================
# Version and URL Functions
# =============================================================================

get_version() {
    local dep="$1"
    case "$dep" in
        gcc)       echo "$VERSION_gcc" ;;
        leveldb)   echo "$VERSION_leveldb" ;;
        liboqs)    echo "$VERSION_liboqs" ;;
        randomx)   echo "$VERSION_randomx" ;;
        libsodium) echo "$VERSION_libsodium" ;;
        zeromq)    echo "$VERSION_zeromq" ;;
        libevent)  echo "$VERSION_libevent" ;;
        boost)     echo "$VERSION_boost" ;;
        openssl)   echo "$VERSION_openssl" ;;
        jsoncpp)   echo "$VERSION_jsoncpp" ;;
        qrencode)  echo "$VERSION_qrencode" ;;
        hidapi)    echo "$VERSION_hidapi" ;;
        sqlite)    echo "$VERSION_sqlite" ;;
        minisketch) echo "$VERSION_minisketch" ;;
        *)         echo "" ;;
    esac
}

get_url() {
    local dep="$1"
    local ver
    ver=$(get_version "$dep")
    case "$dep" in
        gcc)       echo "https://ftp.gnu.org/gnu/gcc/gcc-${ver}/gcc-${ver}.tar.xz" ;;
        leveldb)   echo "https://github.com/google/leveldb/archive/refs/tags/${ver}.tar.gz" ;;
        liboqs)    echo "https://github.com/open-quantum-safe/liboqs/archive/refs/tags/${ver}.tar.gz" ;;
        randomx)   echo "https://github.com/tevador/RandomX/archive/refs/tags/v${ver}.tar.gz" ;;
        libsodium) echo "https://github.com/jedisct1/libsodium/releases/download/${ver}-RELEASE/libsodium-${ver}.tar.gz" ;;
        zeromq)    echo "https://github.com/zeromq/libzmq/releases/download/v${ver}/zeromq-${ver}.tar.gz" ;;
        libevent)  echo "https://github.com/libevent/libevent/releases/download/release-${ver}-stable/libevent-${ver}-stable.tar.gz" ;;
        boost)     echo "https://github.com/boostorg/boost/releases/download/boost-${ver}/boost-${ver}-cmake.tar.gz" ;;
        openssl)   echo "https://github.com/openssl/openssl/releases/download/openssl-${ver}/openssl-${ver}.tar.gz" ;;
        jsoncpp)   echo "https://github.com/open-source-parsers/jsoncpp/archive/refs/tags/${ver}.tar.gz" ;;
        qrencode)  echo "https://github.com/fukuchi/libqrencode/archive/refs/tags/v${ver}.tar.gz" ;;
        hidapi)    echo "https://github.com/libusb/hidapi/archive/refs/tags/hidapi-${ver}.tar.gz" ;;
        sqlite)    echo "https://sqlite.org/2026/sqlite-autoconf-3510200.tar.gz" ;;
        minisketch) echo "https://github.com/sipa/minisketch/archive/refs/heads/master.tar.gz" ;;
        *)         echo "" ;;
    esac
}

# =============================================================================
# Helper Functions
# =============================================================================

log_info() {
    [[ "$QUIET_MODE" == "true" ]] && return
    echo -e "${BLUE}[INFO]${NC} $*"
}

log_success() {
    echo -e "${GREEN}[SUCCESS]${NC} $*"
}

log_warning() {
    echo -e "${YELLOW}[WARNING]${NC} $*"
}

log_error() {
    echo -e "${RED}[ERROR]${NC} $*" >&2
}

log_step() {
    [[ "$QUIET_MODE" == "true" ]] && return
    echo -e "${CYAN}==>${NC} $*"
}

log_verbose() {
    [[ "$VERBOSE_MODE" != "true" ]] && return
    echo -e "${DIM}[VERBOSE]${NC} $*"
}

log_timer() {
    [[ "$QUIET_MODE" == "true" ]] && return
    echo -e "${MAGENTA}[TIME]${NC} $*"
}

die() {
    log_error "$@"
    echo ""
    echo -e "${YELLOW}Suggestions:${NC}"
    echo "  - Check internet connectivity"
    echo "  - Ensure you have required build tools (cmake, make, gcc/clang)"
    echo "  - Try with --verbose for more details"
    echo "  - Check build logs in \$PREFIX/.logs/"
    exit 1
}

# Detect platform
detect_platform() {
    case "$(uname -s)" in
        Darwin*)  echo "macos" ;;
        Linux*)   echo "linux" ;;
        FreeBSD*) echo "freebsd" ;;
        MINGW*|MSYS*|CYGWIN*) echo "windows" ;;
        *)        echo "unknown" ;;
    esac
}

# Detect architecture
detect_arch() {
    case "$(uname -m)" in
        x86_64|amd64)  echo "x86_64" ;;
        arm64|aarch64) echo "arm64" ;;
        *)             echo "$(uname -m)" ;;
    esac
}

# Check if a command exists
command_exists() {
    command -v "$1" &>/dev/null
}

# Version comparison (returns 0 if $1 >= $2)
version_gte() {
    printf '%s\n%s\n' "$2" "$1" | sort -V -C
}

# Download a file
download_file() {
    local url="$1"
    local output="$2"

    if command_exists curl; then
        curl -fSL --retry 3 --retry-delay 5 -o "$output" "$url"
    elif command_exists wget; then
        wget -q --tries=3 -O "$output" "$url"
    else
        die "Neither curl nor wget found. Please install one of them."
    fi
}

# Extract archive
extract_archive() {
    local archive="$1"
    local dest="$2"

    mkdir -p "$dest"
    case "$archive" in
        *.tar.gz|*.tgz)  tar -xzf "$archive" -C "$dest" --strip-components=1 ;;
        *.tar.xz)        tar -xJf "$archive" -C "$dest" --strip-components=1 ;;
        *.tar.bz2)       tar -xjf "$archive" -C "$dest" --strip-components=1 ;;
        *.zip)           unzip -q "$archive" -d "$dest" ;;
        *)               die "Unknown archive format: $archive" ;;
    esac
}

# Check if dependency is installed with correct version
check_dependency() {
    local dep="$1"
    local prefix="$2"
    local required_version
    required_version=$(get_version "$dep")

    case "$dep" in
        gcc)
            # Check if our GCC is installed, or if system GCC is new enough
            if [[ -f "$prefix/bin/gcc" ]]; then
                return 0  # Our GCC is installed
            fi
            # Check system GCC version - skip if >= 14.0
            local sys_gcc_ver
            sys_gcc_ver=$(gcc --version 2>/dev/null | head -1 | grep -oE '[0-9]+\.[0-9]+\.[0-9]+' | head -1 || echo "0.0.0")
            local major_ver
            major_ver=$(echo "$sys_gcc_ver" | cut -d. -f1)
            if [[ "$major_ver" -ge 14 ]]; then
                return 0  # System GCC is new enough
            fi
            return 1
            ;;
        leveldb)
            [[ -f "$prefix/lib/libleveldb.a" ]] || return 1
            ;;
        liboqs)
            [[ -f "$prefix/lib/liboqs.a" ]] || return 1
            ;;
        randomx)
            [[ -f "$prefix/lib/librandomx.a" ]] || return 1
            ;;
        libsodium)
            [[ -f "$prefix/lib/libsodium.a" ]] || return 1
            ;;
        zeromq)
            [[ -f "$prefix/lib/libzmq.a" ]] || return 1
            ;;
        libevent)
            [[ -f "$prefix/lib/libevent.a" ]] || return 1
            ;;
        boost)
            [[ -d "$prefix/lib/cmake/Boost-${required_version}" ]] || return 1
            ;;
        openssl)
            [[ -f "$prefix/lib/libssl.a" ]] || return 1
            ;;
        jsoncpp)
            [[ -f "$prefix/lib/libjsoncpp.a" ]] || return 1
            ;;
        qrencode)
            [[ -f "$prefix/lib/libqrencode.a" ]] || return 1
            ;;
        hidapi)
            [[ -f "$prefix/lib/libhidapi.a" ]] || return 1
            ;;
        sqlite)
            [[ -f "$prefix/lib/libsqlite3.a" ]] || return 1
            ;;
        minisketch)
            [[ -f "$prefix/lib/libminisketch.a" ]] || return 1
            ;;
        *)
            return 1
            ;;
    esac

    # Check version marker file
    local version_file="$prefix/.versions/$dep"
    if [[ -f "$version_file" ]]; then
        local installed_version
        installed_version=$(cat "$version_file")
        version_gte "$installed_version" "$required_version"
    else
        return 1
    fi
}

# Mark dependency as installed
mark_installed() {
    local dep="$1"
    local prefix="$2"
    local version
    version=$(get_version "$dep")

    mkdir -p "$prefix/.versions"
    echo "$version" > "$prefix/.versions/$dep"
}

# =============================================================================
# Build Functions
# =============================================================================

build_gcc() {
    local prefix="$1"
    local jobs="$2"
    local src_dir="$3"

    log_step "Building GCC $(get_version gcc)"

    cd "$src_dir"

    # Download prerequisites (GMP, MPFR, MPC, ISL)
    log_step "Downloading GCC prerequisites..."
    ./contrib/download_prerequisites

    # Create separate build directory (required for GCC)
    mkdir -p build
    cd build

    # Configure GCC - build C and C++ compilers only
    ../configure \
        --prefix="$prefix" \
        --enable-languages=c,c++ \
        --disable-multilib \
        --disable-bootstrap \
        --disable-nls \
        --enable-default-pie \
        --enable-default-ssp \
        --with-system-zlib \
        --enable-plugin \
        --enable-lto \
        --enable-checking=release

    # Build GCC (this takes a while)
    make -j"$jobs"
    make install

    # Create version marker
    log_step "GCC $(get_version gcc) installed to $prefix"
}

build_openssl() {
    local prefix="$1"
    local jobs="$2"
    local src_dir="$3"

    log_step "Building OpenSSL $(get_version openssl)"

    cd "$src_dir"

    local platform_opts=""
    case "$(detect_platform)" in
        macos)
            if [[ "$(detect_arch)" == "arm64" ]]; then
                platform_opts="darwin64-arm64-cc"
            else
                platform_opts="darwin64-x86_64-cc"
            fi
            ;;
        linux)
            platform_opts="linux-$(detect_arch)"
            ;;
        freebsd)
            platform_opts="BSD-$(detect_arch)"
            ;;
    esac

    ./Configure "$platform_opts" \
        --prefix="$prefix" \
        --libdir=lib \
        no-shared \
        no-tests \
        no-docs

    make -j"$jobs"
    make install_sw
}

build_boost() {
    local prefix="$1"
    local jobs="$2"
    local src_dir="$3"

    log_step "Building Boost $(get_version boost)"

    mkdir -p "$src_dir/build"
    cd "$src_dir/build"

    # Beast requires Asio; both are header-only but we need their dependencies
    # Beast is used for WebSocket server in notifications.cpp
    cmake .. \
        -DCMAKE_BUILD_TYPE=Release \
        -DCMAKE_INSTALL_PREFIX="$prefix" \
        -DBUILD_SHARED_LIBS=OFF \
        -DBOOST_INCLUDE_LIBRARIES="filesystem;system;thread;chrono;program_options;random;regex;serialization;test;asio;beast;json" \
        -DBOOST_ENABLE_CMAKE=ON

    cmake --build . -j"$jobs"
    cmake --install .
}

build_libsodium() {
    local prefix="$1"
    local jobs="$2"
    local src_dir="$3"

    log_step "Building libsodium $(get_version libsodium)"

    cd "$src_dir"

    ./configure \
        --prefix="$prefix" \
        --disable-shared \
        --enable-static \
        --disable-debug

    make -j"$jobs"
    make install
}

build_libevent() {
    local prefix="$1"
    local jobs="$2"
    local src_dir="$3"

    log_step "Building libevent $(get_version libevent)"

    mkdir -p "$src_dir/build"
    cd "$src_dir/build"

    cmake .. \
        -DCMAKE_BUILD_TYPE=Release \
        -DCMAKE_INSTALL_PREFIX="$prefix" \
        -DCMAKE_POLICY_VERSION_MINIMUM=3.5 \
        -DEVENT__DISABLE_OPENSSL=OFF \
        -DOPENSSL_ROOT_DIR="$prefix" \
        -DEVENT__DISABLE_BENCHMARK=ON \
        -DEVENT__DISABLE_TESTS=ON \
        -DEVENT__DISABLE_SAMPLES=ON \
        -DEVENT__LIBRARY_TYPE=STATIC

    cmake --build . -j"$jobs"
    cmake --install .
}

build_zeromq() {
    local prefix="$1"
    local jobs="$2"
    local src_dir="$3"

    log_step "Building ZeroMQ $(get_version zeromq)"

    mkdir -p "$src_dir/build"
    cd "$src_dir/build"

    cmake .. \
        -DCMAKE_BUILD_TYPE=Release \
        -DCMAKE_INSTALL_PREFIX="$prefix" \
        -DCMAKE_POLICY_VERSION_MINIMUM=3.5 \
        -DWITH_LIBSODIUM=ON \
        -DSODIUM_ROOT_DIR="$prefix" \
        -DBUILD_TESTS=OFF \
        -DBUILD_STATIC=ON \
        -DBUILD_SHARED=OFF \
        -DWITH_DOCS=OFF

    cmake --build . -j"$jobs"
    cmake --install .
}

build_jsoncpp() {
    local prefix="$1"
    local jobs="$2"
    local src_dir="$3"

    log_step "Building jsoncpp $(get_version jsoncpp)"

    mkdir -p "$src_dir/build"
    cd "$src_dir/build"

    cmake .. \
        -DCMAKE_BUILD_TYPE=Release \
        -DCMAKE_INSTALL_PREFIX="$prefix" \
        -DJSONCPP_WITH_TESTS=OFF \
        -DJSONCPP_WITH_POST_BUILD_UNITTEST=OFF \
        -DBUILD_SHARED_LIBS=OFF \
        -DBUILD_STATIC_LIBS=ON \
        -DBUILD_OBJECT_LIBS=OFF

    cmake --build . -j"$jobs"
    cmake --install .
}

build_qrencode() {
    local prefix="$1"
    local jobs="$2"
    local src_dir="$3"

    log_step "Building libqrencode $(get_version qrencode)"

    cd "$src_dir"

    # Generate configure if not present
    if [[ ! -f configure ]]; then
        autoreconf -fi
    fi

    ./configure \
        --prefix="$prefix" \
        --disable-shared \
        --enable-static \
        --without-tools

    make -j"$jobs"
    make install
}

build_hidapi() {
    local prefix="$1"
    local jobs="$2"
    local src_dir="$3"

    log_step "Building hidapi $(get_version hidapi)"

    mkdir -p "$src_dir/build"
    cd "$src_dir/build"

    cmake .. \
        -DCMAKE_BUILD_TYPE=Release \
        -DCMAKE_INSTALL_PREFIX="$prefix" \
        -DCMAKE_POLICY_VERSION_MINIMUM=3.5 \
        -DBUILD_SHARED_LIBS=OFF \
        -DHIDAPI_BUILD_HIDTEST=OFF

    cmake --build . -j"$jobs"
    cmake --install .
}

build_sqlite() {
    local prefix="$1"
    local jobs="$2"
    local src_dir="$3"

    log_step "Building SQLite $(get_version sqlite)"

    cd "$src_dir"

    ./configure \
        --prefix="$prefix" \
        --disable-shared \
        --enable-static \
        --disable-readline \
        --disable-tcl \
        CFLAGS="-DSQLITE_ENABLE_FTS5 -DSQLITE_ENABLE_COLUMN_METADATA -DSQLITE_SECURE_DELETE"

    make -j"$jobs"
    make install
}

build_minisketch() {
    local prefix="$1"
    local jobs="$2"
    local src_dir="$3"

    log_step "Building minisketch $(get_version minisketch)"

    cd "$src_dir"

    # Generate configure if needed
    if [[ ! -f configure ]]; then
        ./autogen.sh
    fi

    ./configure \
        --prefix="$prefix" \
        --disable-shared \
        --enable-static \
        --disable-benchmark

    make -j"$jobs"
    make install
}

build_leveldb() {
    local prefix="$1"
    local jobs="$2"
    local src_dir="$3"

    log_step "Building LevelDB $(get_version leveldb)"

    mkdir -p "$src_dir/build"
    cd "$src_dir/build"

    cmake .. \
        -DCMAKE_BUILD_TYPE=Release \
        -DCMAKE_INSTALL_PREFIX="$prefix" \
        -DCMAKE_POLICY_VERSION_MINIMUM=3.5 \
        -DLEVELDB_BUILD_TESTS=OFF \
        -DLEVELDB_BUILD_BENCHMARKS=OFF \
        -DBUILD_SHARED_LIBS=OFF

    cmake --build . -j"$jobs"
    cmake --install .
}

build_liboqs() {
    local prefix="$1"
    local jobs="$2"
    local src_dir="$3"

    log_step "Building liboqs $(get_version liboqs)"

    mkdir -p "$src_dir/build"
    cd "$src_dir/build"

    cmake .. \
        -DCMAKE_BUILD_TYPE=Release \
        -DCMAKE_INSTALL_PREFIX="$prefix" \
        -DCMAKE_POLICY_VERSION_MINIMUM=3.5 \
        -DOQS_BUILD_ONLY_LIB=ON \
        -DOQS_USE_OPENSSL=ON \
        -DOPENSSL_ROOT_DIR="$prefix" \
        -DBUILD_SHARED_LIBS=OFF \
        -DOQS_ALGS_ENABLED="STD"

    cmake --build . -j"$jobs"
    cmake --install .
}

build_randomx() {
    local prefix="$1"
    local jobs="$2"
    local src_dir="$3"

    log_step "Building RandomX $(get_version randomx)"

    mkdir -p "$src_dir/build"
    cd "$src_dir/build"

    cmake .. \
        -DCMAKE_BUILD_TYPE=Release \
        -DCMAKE_INSTALL_PREFIX="$prefix" \
        -DCMAKE_POLICY_VERSION_MINIMUM=3.5 \
        -DARCH=native

    cmake --build . -j"$jobs"

    # RandomX doesn't have install target, manual install
    mkdir -p "$prefix/lib" "$prefix/include"
    cp librandomx.a "$prefix/lib/"
    cp "$src_dir/src/randomx.h" "$prefix/include/"
}

# =============================================================================
# Uninstall Functions
# =============================================================================

uninstall_dependency() {
    local dep="$1"
    local prefix="$2"

    log_info "Uninstalling $dep..."

    # Remove library files
    case "$dep" in
        gcc)
            rm -rf "$prefix/bin/gcc"* "$prefix/bin/g++"* "$prefix/bin/c++"*
            rm -rf "$prefix/bin/cpp" "$prefix/bin/gcov"*
            rm -rf "$prefix/lib/gcc"
            rm -rf "$prefix/libexec/gcc"
            rm -rf "$prefix/include/c++"
            rm -rf "$prefix/share/gcc-"*
            ;;
        leveldb)
            rm -f "$prefix/lib/libleveldb"*
            rm -rf "$prefix/include/leveldb"
            ;;
        liboqs)
            rm -f "$prefix/lib/liboqs"*
            rm -rf "$prefix/include/oqs"
            ;;
        randomx)
            rm -f "$prefix/lib/librandomx"*
            rm -f "$prefix/include/randomx.h"
            ;;
        libsodium)
            rm -f "$prefix/lib/libsodium"*
            rm -rf "$prefix/include/sodium"*
            ;;
        zeromq)
            rm -f "$prefix/lib/libzmq"*
            rm -rf "$prefix/include/zmq"*
            ;;
        libevent)
            rm -f "$prefix/lib/libevent"*
            rm -rf "$prefix/include/event2"
            ;;
        boost)
            rm -rf "$prefix/lib/cmake/Boost"*
            rm -rf "$prefix/lib/cmake/boost"*
            rm -rf "$prefix/include/boost"
            ;;
        openssl)
            rm -f "$prefix/lib/libssl"*
            rm -f "$prefix/lib/libcrypto"*
            rm -rf "$prefix/include/openssl"
            ;;
        jsoncpp)
            rm -f "$prefix/lib/libjsoncpp"*
            rm -rf "$prefix/include/json"
            ;;
        qrencode)
            rm -f "$prefix/lib/libqrencode"*
            rm -f "$prefix/include/qrencode.h"
            ;;
        hidapi)
            rm -f "$prefix/lib/libhidapi"*
            rm -f "$prefix/include/hidapi"*
            ;;
        sqlite)
            rm -f "$prefix/lib/libsqlite3"*
            rm -f "$prefix/include/sqlite3"*
            ;;
        minisketch)
            rm -f "$prefix/lib/libminisketch"*
            rm -f "$prefix/include/minisketch"*
            ;;
        *)
            log_warning "Unknown dependency: $dep"
            return 1
            ;;
    esac

    # Remove version marker
    rm -f "$prefix/.versions/$dep"

    log_success "$dep uninstalled"
}

uninstall_all() {
    local prefix="$1"

    log_warning "This will remove all installed dependencies from $prefix"
    echo -n "Are you sure? [y/N] "
    read -r response
    if [[ ! "$response" =~ ^[Yy]$ ]]; then
        log_info "Aborted"
        return 0
    fi

    for dep in $DEP_ORDER; do
        if [[ -f "$prefix/.versions/$dep" ]]; then
            uninstall_dependency "$dep" "$prefix"
        fi
    done

    # Clean up
    rm -rf "$prefix/.build"
    rm -rf "$prefix/.logs"
    rm -rf "$prefix/.versions"

    log_success "All dependencies uninstalled"
}

# =============================================================================
# Main Build Logic
# =============================================================================

build_dependency() {
    local dep="$1"
    local prefix="$2"
    local jobs="$3"
    local build_base="$4"
    local force="$5"

    local start_time
    start_time=$(date +%s)

    # Check if already installed
    if [[ "$force" != "true" ]] && check_dependency "$dep" "$prefix"; then
        log_info "$dep $(get_version "$dep") already installed"
        BUILD_STATUS[$dep]="skipped"
        return 0
    fi

    local est_time
    est_time=$(get_est_time "$dep")
    log_info "Installing $dep $(get_version "$dep") (est. $(format_time "$est_time"))"

    local url
    url=$(get_url "$dep")
    local archive_dir="$build_base/archives"
    local src_dir="$build_base/$dep"
    local log_dir="$prefix/.logs"
    local version
    version=$(get_version "$dep")
    local archive_file="$archive_dir/$dep-${version}.tar.gz"

    # Create directories
    mkdir -p "$archive_dir" "$src_dir" "$log_dir"

    # Download if not cached
    if [[ ! -f "$archive_file" ]]; then
        log_step "Downloading $dep..."
        if [[ "$QUIET_MODE" == "true" ]]; then
            download_file "$url" "$archive_file"
        else
            download_with_progress "$url" "$archive_file"
        fi

        # Verify checksum
        if [[ "$VERIFY_CHECKSUMS" == "true" ]]; then
            local expected_checksum
            expected_checksum=$(get_checksum "$dep")
            if [[ -n "$expected_checksum" && "$expected_checksum" != "SKIP" ]]; then
                log_step "Verifying checksum..."
                if ! verify_checksum "$archive_file" "$expected_checksum"; then
                    rm -f "$archive_file"
                    die "Checksum verification failed for $dep"
                fi
                log_verbose "Checksum verified: $expected_checksum"
            fi
        fi
    else
        log_verbose "Using cached archive: $archive_file"
        # Also verify checksum for cached archives (security: detect corruption/tampering)
        if [[ "$VERIFY_CHECKSUMS" == "true" ]]; then
            local expected_checksum
            expected_checksum=$(get_checksum "$dep")
            if [[ -n "$expected_checksum" && "$expected_checksum" != "SKIP" ]]; then
                log_step "Verifying cached archive checksum..."
                if ! verify_checksum "$archive_file" "$expected_checksum"; then
                    log_warning "Cached archive checksum mismatch, re-downloading..."
                    rm -f "$archive_file"
                    if [[ "$QUIET_MODE" == "true" ]]; then
                        download_file "$url" "$archive_file"
                    else
                        download_with_progress "$url" "$archive_file"
                    fi
                    if ! verify_checksum "$archive_file" "$expected_checksum"; then
                        rm -f "$archive_file"
                        die "Checksum verification failed for $dep after re-download"
                    fi
                fi
                log_verbose "Checksum verified: $expected_checksum"
            fi
        fi
    fi

    # Extract
    log_step "Extracting $dep..."
    rm -rf "$src_dir"
    mkdir -p "$src_dir"
    extract_archive "$archive_file" "$src_dir"

    # Build with logging
    log_step "Building $dep..."
    local build_log="$log_dir/${dep}-build.log"

    if [[ "$VERBOSE_MODE" == "true" ]]; then
        case "$dep" in
            gcc)       build_gcc "$prefix" "$jobs" "$src_dir" 2>&1 | tee "$build_log" ;;
            openssl)   build_openssl "$prefix" "$jobs" "$src_dir" 2>&1 | tee "$build_log" ;;
            boost)     build_boost "$prefix" "$jobs" "$src_dir" 2>&1 | tee "$build_log" ;;
            libsodium) build_libsodium "$prefix" "$jobs" "$src_dir" 2>&1 | tee "$build_log" ;;
            libevent)  build_libevent "$prefix" "$jobs" "$src_dir" 2>&1 | tee "$build_log" ;;
            zeromq)    build_zeromq "$prefix" "$jobs" "$src_dir" 2>&1 | tee "$build_log" ;;
            jsoncpp)   build_jsoncpp "$prefix" "$jobs" "$src_dir" 2>&1 | tee "$build_log" ;;
            qrencode)  build_qrencode "$prefix" "$jobs" "$src_dir" 2>&1 | tee "$build_log" ;;
            hidapi)    build_hidapi "$prefix" "$jobs" "$src_dir" 2>&1 | tee "$build_log" ;;
            sqlite)    build_sqlite "$prefix" "$jobs" "$src_dir" 2>&1 | tee "$build_log" ;;
            minisketch) build_minisketch "$prefix" "$jobs" "$src_dir" 2>&1 | tee "$build_log" ;;
            leveldb)   build_leveldb "$prefix" "$jobs" "$src_dir" 2>&1 | tee "$build_log" ;;
            liboqs)    build_liboqs "$prefix" "$jobs" "$src_dir" 2>&1 | tee "$build_log" ;;
            randomx)   build_randomx "$prefix" "$jobs" "$src_dir" 2>&1 | tee "$build_log" ;;
            *)         die "Unknown dependency: $dep" ;;
        esac
    else
        case "$dep" in
            gcc)       build_gcc "$prefix" "$jobs" "$src_dir" > "$build_log" 2>&1 ;;
            openssl)   build_openssl "$prefix" "$jobs" "$src_dir" > "$build_log" 2>&1 ;;
            boost)     build_boost "$prefix" "$jobs" "$src_dir" > "$build_log" 2>&1 ;;
            libsodium) build_libsodium "$prefix" "$jobs" "$src_dir" > "$build_log" 2>&1 ;;
            libevent)  build_libevent "$prefix" "$jobs" "$src_dir" > "$build_log" 2>&1 ;;
            zeromq)    build_zeromq "$prefix" "$jobs" "$src_dir" > "$build_log" 2>&1 ;;
            jsoncpp)   build_jsoncpp "$prefix" "$jobs" "$src_dir" > "$build_log" 2>&1 ;;
            qrencode)  build_qrencode "$prefix" "$jobs" "$src_dir" > "$build_log" 2>&1 ;;
            hidapi)    build_hidapi "$prefix" "$jobs" "$src_dir" > "$build_log" 2>&1 ;;
            sqlite)    build_sqlite "$prefix" "$jobs" "$src_dir" > "$build_log" 2>&1 ;;
            minisketch) build_minisketch "$prefix" "$jobs" "$src_dir" > "$build_log" 2>&1 ;;
            leveldb)   build_leveldb "$prefix" "$jobs" "$src_dir" > "$build_log" 2>&1 ;;
            liboqs)    build_liboqs "$prefix" "$jobs" "$src_dir" > "$build_log" 2>&1 ;;
            randomx)   build_randomx "$prefix" "$jobs" "$src_dir" > "$build_log" 2>&1 ;;
            *)         die "Unknown dependency: $dep" ;;
        esac
    fi

    local end_time
    end_time=$(date +%s)
    local duration=$((end_time - start_time))
    BUILD_TIMES[$dep]=$duration
    TOTAL_BUILD_TIME=$((TOTAL_BUILD_TIME + duration))

    mark_installed "$dep" "$prefix"
    BUILD_STATUS[$dep]="success"

    log_success "$dep $(get_version "$dep") installed ($(format_time "$duration"))"
}

# =============================================================================
# Command Line Interface
# =============================================================================

show_help() {
    cat << 'EOF'
INTcoin Dependency Installer

Builds all dependencies from source for consistency across platforms.
Features secure checksum verification, progress tracking, and build logging.

Usage: ./install-deps.sh [OPTIONS]

Options:
  --prefix=PATH      Installation prefix (default: ~/.intcoin-deps)
  --jobs=N           Parallel build jobs (default: auto-detect)
  --skip=DEP         Skip specific dependency (can be repeated)
  --only=DEP         Only install specific dependency
  --force            Force rebuild even if already installed
  --clean            Clean build directories before building
  --list             List all dependencies and versions
  --check            Check which dependencies need installation
  --verify           Verify checksums of downloaded archives
  --uninstall=DEP    Uninstall specific dependency
  --uninstall-all    Uninstall all dependencies
  --quiet            Suppress progress output
  --verbose          Show detailed build output
  --no-verify        Skip checksum verification (not recommended)
  --resume           Resume interrupted installation
  --help             Show this help message

Environment Variables:
  INTCOIN_DEPS_PREFIX   Alternative to --prefix
  INTCOIN_DEPS_JOBS     Alternative to --jobs

Examples:
  # Install all dependencies
  ./install-deps.sh

  # Install to custom prefix with 8 parallel jobs
  ./install-deps.sh --prefix=/opt/intcoin-deps --jobs=8

  # Only install LevelDB
  ./install-deps.sh --only=leveldb

  # Skip Boost and OpenSSL (use system versions)
  ./install-deps.sh --skip=boost --skip=openssl

  # Force rebuild of all dependencies
  ./install-deps.sh --force

  # Check what needs to be installed
  ./install-deps.sh --check

  # Uninstall a specific dependency
  ./install-deps.sh --uninstall=leveldb

  # Verbose mode with build output
  ./install-deps.sh --verbose

Dependencies (in build order):
EOF
    for dep in $DEP_ORDER; do
        local est
        est=$(get_est_time "$dep")
        printf "  %-12s %-10s (est. %s)\n" "$dep" "$(get_version "$dep")" "$(format_time "$est")"
    done
    echo ""
    echo "Build logs are saved to: \$PREFIX/.logs/"
}

list_dependencies() {
    echo ""
    echo -e "${BOLD}INTcoin Dependencies${NC}"
    echo "====================="
    echo ""
    printf "%-15s %-12s %-12s %s\n" "Dependency" "Version" "Est. Time" "Purpose"
    printf "%-15s %-12s %-12s %s\n" "----------" "-------" "---------" "-------"

    # Descriptions
    local -A DESC
    DESC[openssl]="TLS/SHA3-256"
    DESC[boost]="C++ utilities + Beast WebSocket"
    DESC[libsodium]="ChaCha20-Poly1305"
    DESC[libevent]="Event-driven I/O"
    DESC[zeromq]="Async messaging"
    DESC[jsoncpp]="JSON parsing"
    DESC[qrencode]="QR code generation"
    DESC[hidapi]="Hardware wallets"
    DESC[sqlite]="Wallet database"
    DESC[minisketch]="Set reconciliation"
    DESC[leveldb]="Blockchain storage"
    DESC[liboqs]="Post-quantum (Dilithium5)"
    DESC[randomx]="ASIC-resistant PoW"

    for dep in $DEP_ORDER; do
        local est
        est=$(format_time "$(get_est_time "$dep")")
        printf "%-15s %-12s %-12s %s\n" "$dep" "$(get_version "$dep")" "$est" "${DESC[$dep]:-}"
    done

    echo ""
    local total_time=0
    for dep in $DEP_ORDER; do
        total_time=$((total_time + $(get_est_time "$dep")))
    done
    echo -e "Total estimated build time: ${BOLD}$(format_time "$total_time")${NC}"
    echo ""
}

check_dependencies() {
    local prefix="$1"

    echo ""
    echo -e "${BOLD}Dependency Status${NC}"
    echo "=================="
    echo ""
    echo -e "Install prefix: ${CYAN}$prefix${NC}"
    echo ""
    printf "%-15s %-12s %-12s %-10s %s\n" "Dependency" "Required" "Installed" "Size" "Status"
    printf "%-15s %-12s %-12s %-10s %s\n" "----------" "--------" "---------" "----" "------"

    local needs_install=0
    local installed_count=0
    local total_size=0

    for dep in $DEP_ORDER; do
        local required
        required=$(get_version "$dep")
        local installed="none"
        local status="${RED}MISSING${NC}"
        local size="n/a"

        local version_file="$prefix/.versions/$dep"
        if [[ -f "$version_file" ]]; then
            installed=$(cat "$version_file")
            installed_count=$((installed_count + 1))

            # Estimate installed size
            case "$dep" in
                gcc)       size="~800MB" ;;
                leveldb)   size="~20MB" ;;
                boost)     size="~200MB" ;;
                liboqs)    size="~50MB" ;;
                openssl)   size="~30MB" ;;
                *)         size="~10MB" ;;
            esac

            if version_gte "$installed" "$required"; then
                status="${GREEN}OK${NC}"
            else
                status="${YELLOW}OUTDATED${NC}"
                needs_install=1
            fi
        else
            needs_install=1
        fi

        printf "%-15s %-12s %-12s %-10s " "$dep" "$required" "$installed" "$size"
        echo -e "$status"
    done

    local total_deps
    total_deps=$(echo "$DEP_ORDER" | wc -w | tr -d ' ')

    echo ""
    echo -e "Installed: ${BOLD}$installed_count/$total_deps${NC} dependencies"
    echo ""

    if [[ $needs_install -eq 0 ]]; then
        log_success "All dependencies are installed and up to date"
    else
        log_warning "Some dependencies need to be installed or updated"
        echo ""
        echo "Run one of the following:"
        echo -e "  ${CYAN}./install-deps.sh${NC}              # Install missing dependencies"
        echo -e "  ${CYAN}./install-deps.sh --force${NC}      # Rebuild all dependencies"
        echo -e "  ${CYAN}./install-deps.sh --only=NAME${NC}  # Install specific dependency"
    fi
    echo ""
}

show_summary() {
    local prefix="$1"

    echo ""
    echo -e "${BOLD}===============================================================${NC}"
    echo -e "${BOLD}                    Build Summary                              ${NC}"
    echo -e "${BOLD}===============================================================${NC}"
    echo ""

    printf "%-15s %-12s %-10s %s\n" "Dependency" "Version" "Time" "Status"
    printf "%-15s %-12s %-10s %s\n" "----------" "-------" "----" "------"

    for dep in $DEP_ORDER; do
        local status="${BUILD_STATUS[$dep]:-n/a}"
        local time_str="n/a"
        local status_color="$NC"

        if [[ -n "${BUILD_TIMES[$dep]:-}" ]]; then
            time_str=$(format_time "${BUILD_TIMES[$dep]}")
        fi

        case "$status" in
            success)  status_color="$GREEN" ;;
            skipped)  status_color="$BLUE" ;;
            failed)   status_color="$RED" ;;
        esac

        printf "%-15s %-12s %-10s " "$dep" "$(get_version "$dep")" "$time_str"
        echo -e "${status_color}${status}${NC}"
    done

    echo ""
    echo -e "Total build time: ${BOLD}$(format_time "$TOTAL_BUILD_TIME")${NC}"
    echo -e "Install prefix:   ${BOLD}$prefix${NC}"
    echo -e "Build logs:       ${BOLD}$prefix/.logs/${NC}"
    echo ""
}

main() {
    local prefix="${INTCOIN_DEPS_PREFIX:-$DEFAULT_PREFIX}"
    local jobs="${INTCOIN_DEPS_JOBS:-$DEFAULT_JOBS}"
    local force="false"
    local clean="false"
    local only_dep=""
    local skip_deps=""
    local uninstall_dep=""

    # Parse arguments
    while [[ $# -gt 0 ]]; do
        case "$1" in
            --prefix=*)
                prefix="${1#*=}"
                ;;
            --jobs=*)
                jobs="${1#*=}"
                ;;
            --skip=*)
                skip_deps="$skip_deps ${1#*=}"
                ;;
            --only=*)
                only_dep="${1#*=}"
                ;;
            --force)
                force="true"
                ;;
            --clean)
                clean="true"
                ;;
            --quiet)
                QUIET_MODE="true"
                ;;
            --verbose)
                VERBOSE_MODE="true"
                ;;
            --no-verify)
                VERIFY_CHECKSUMS="false"
                log_warning "Checksum verification disabled (not recommended)"
                ;;
            --list)
                list_dependencies
                exit 0
                ;;
            --check)
                check_dependencies "$prefix"
                exit 0
                ;;
            --uninstall=*)
                uninstall_dep="${1#*=}"
                uninstall_dependency "$uninstall_dep" "$prefix"
                exit 0
                ;;
            --uninstall-all)
                uninstall_all "$prefix"
                exit 0
                ;;
            --help|-h)
                show_help
                exit 0
                ;;
            *)
                die "Unknown option: $1"
                ;;
        esac
        shift
    done

    # Validate platform
    local platform
    platform=$(detect_platform)
    if [[ "$platform" == "unknown" ]]; then
        die "Unsupported platform: $(uname -s)"
    fi

    echo ""
    echo -e "${BOLD}INTcoin Dependency Installer${NC}"
    echo -e "${DIM}Building secure, reproducible dependencies from source${NC}"
    echo ""

    log_info "Platform: $platform ($(detect_arch))"
    log_info "Install prefix: $prefix"
    log_info "Parallel jobs: $jobs"
    log_info "Checksum verification: $([ "$VERIFY_CHECKSUMS" == "true" ] && echo "enabled" || echo "disabled")"

    # Check required tools
    local missing_tools=""
    for tool in cmake make; do
        if ! command_exists "$tool"; then
            missing_tools="$missing_tools $tool"
        fi
    done

    if [[ -n "$missing_tools" ]]; then
        log_error "Missing required tools:$missing_tools"
        echo ""
        echo "Install them with:"
        case "$(detect_platform)" in
            macos)  echo "  brew install cmake" ;;
            linux)  echo "  sudo apt install build-essential cmake  # Debian/Ubuntu"
                    echo "  sudo dnf install cmake make gcc-c++     # Fedora/RHEL" ;;
            freebsd) echo "  sudo pkg install cmake" ;;
        esac
        exit 1
    fi

    # Check disk space
    if ! check_disk_space "$HOME" "$MIN_DISK_SPACE_MB"; then
        die "Insufficient disk space"
    fi

    # Create directories
    local build_base="$prefix/.build"
    mkdir -p "$prefix" "$build_base" "$prefix/.logs"

    # Clean if requested
    if [[ "$clean" == "true" ]]; then
        log_warning "Cleaning build directories..."
        rm -rf "$build_base"
        mkdir -p "$build_base"
    fi

    # Determine which deps to build
    local deps_to_build=""
    if [[ -n "$only_dep" ]]; then
        deps_to_build="$only_dep"
    else
        for dep in $DEP_ORDER; do
            local skip="false"
            for skip_dep in $skip_deps; do
                if [[ "$dep" == "$skip_dep" ]]; then
                    skip="true"
                    break
                fi
            done
            if [[ "$skip" == "false" ]]; then
                deps_to_build="$deps_to_build $dep"
            fi
        done
    fi

    # Count deps and estimate total time
    local total=0
    local total_est_time=0
    for dep in $deps_to_build; do
        total=$((total + 1))
        total_est_time=$((total_est_time + $(get_est_time "$dep")))
    done

    log_info "Dependencies to build: $total"
    log_info "Estimated total time: $(format_time "$total_est_time")"
    echo ""

    # Build dependencies
    local current=0
    local start_time
    start_time=$(date +%s)

    for dep in $deps_to_build; do
        current=$((current + 1))
        echo ""
        echo -e "${BOLD}[$current/$total]${NC} Processing ${CYAN}$dep${NC}..."
        if ! build_dependency "$dep" "$prefix" "$jobs" "$build_base" "$force"; then
            BUILD_STATUS[$dep]="failed"
            log_error "Failed to build $dep"
            log_info "Check build log: $prefix/.logs/${dep}-build.log"
            if [[ "$force" != "true" ]]; then
                die "Build failed. Use --force to continue despite errors."
            fi
        fi
    done

    # Show summary
    show_summary "$prefix"

    log_success "All dependencies installed to $prefix"
    echo ""
    echo "To use these dependencies with CMake:"
    echo -e "  ${CYAN}cmake .. -DCMAKE_PREFIX_PATH=\"$prefix\"${NC}"
    echo ""
    echo "Or set environment variables:"
    echo -e "  ${CYAN}export CMAKE_PREFIX_PATH=\"$prefix:\$CMAKE_PREFIX_PATH\"${NC}"
    echo -e "  ${CYAN}export PKG_CONFIG_PATH=\"$prefix/lib/pkgconfig:\$PKG_CONFIG_PATH\"${NC}"
    echo ""
}

# Run main function
main "$@"
