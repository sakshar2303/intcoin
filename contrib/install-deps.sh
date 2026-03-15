#!/usr/bin/env bash
#
# INTcoin Dependency Installer & Builder
# Automatically installs all dependencies and builds INTcoin
#
# Usage: ./install-deps.sh [OPTIONS]
#
# Options:
#   --prefix=PATH      Installation prefix for from-source deps (default: /usr/local)
#   --jobs=N           Parallel build jobs (default: auto-detect)
#   --skip-build       Only install dependencies, don't build INTcoin
#   --force            Force rebuild dependencies even if installed
#   --clean            Clean build directories before building
#   --check            Check which dependencies are missing
#   --verbose          Show detailed build output
#   --help             Show this help message
#
# Environment Variables:
#   INTCOIN_PREFIX    Alternative to --prefix
#   INTCOIN_JOBS      Alternative to --jobs

set -euo pipefail

# =============================================================================
# Configuration
# =============================================================================

# Dependency versions (from-source builds)
VERSION_LIBOQS="0.15.0"
VERSION_RANDOMX="1.2.1"
VERSION_GCC="15.2.0"
VERSION_CMAKE="4.2.3"

# Default settings
DEFAULT_PREFIX="/usr/local"
DEFAULT_JOBS="$(nproc 2>/dev/null || sysctl -n hw.ncpu 2>/dev/null || echo 4)"

# Colors
RED='\033[0;31m'
GREEN='\033[0;32m'
YELLOW='\033[1;33m'
BLUE='\033[0;34m'
CYAN='\033[0;36m'
BOLD='\033[1m'
DIM='\033[2m'
NC='\033[0m'

# Script directory
SCRIPT_DIR="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
PROJECT_ROOT="$(cd "${SCRIPT_DIR}/.." && pwd)"

# =============================================================================
# Helper Functions
# =============================================================================

log_info()    { echo -e "${BLUE}[INFO]${NC} $1"; }
log_success() { echo -e "${GREEN}[OK]${NC} $1"; }
log_warning() { echo -e "${YELLOW}[WARN]${NC} $1"; }
log_error()   { echo -e "${RED}[ERROR]${NC} $1"; }
log_step()    { echo -e "${CYAN}[STEP]${NC} $1"; }

die() {
    log_error "$1"
    exit 1
}

command_exists() {
    command -v "$1" &>/dev/null
}

detect_platform() {
    case "$(uname -s)" in
        Linux*)  echo "linux" ;;
        Darwin*) echo "macos" ;;
        FreeBSD*) echo "freebsd" ;;
        *)       echo "unknown" ;;
    esac
}

detect_pkg_manager() {
    if command_exists apt-get; then echo "apt"
    elif command_exists dnf; then echo "dnf"
    elif command_exists yum; then echo "yum"
    elif command_exists pacman; then echo "pacman"
    elif command_exists zypper; then echo "zypper"
    elif command_exists brew; then echo "brew"
    elif command_exists pkg; then echo "pkg"
    else echo "unknown"
    fi
}

# =============================================================================
# Dependency Checking
# =============================================================================

check_gcc_version() {
    if ! command_exists gcc; then return 1; fi
    local ver=$(gcc -dumpversion 2>/dev/null)
    local major=$(echo "$ver" | cut -d. -f1)
    [[ "$major" -ge 13 ]]  # Need GCC 13+ for C++20
}

check_cmake_version() {
    if ! command_exists cmake; then return 1; fi
    local ver=$(cmake --version | head -1 | awk '{print $3}')
    local major=$(echo "$ver" | cut -d. -f1)
    [[ "$major" -ge 3 ]]  # Need CMake 3.20+
}

check_liboqs() {
    pkg-config --exists liboqs 2>/dev/null || \
    [[ -f "/usr/local/lib/liboqs.so" ]] || \
    [[ -f "/usr/local/lib/liboqs.a" ]] || \
    [[ -f "/opt/homebrew/lib/liboqs.dylib" ]]
}

check_randomx() {
    [[ -f "/usr/local/lib/librandomx.a" ]] || \
    [[ -f "/usr/local/lib/librandomx.so" ]] || \
    [[ -f "/opt/homebrew/lib/librandomx.a" ]]
}

check_boost() {
    pkg-config --exists boost 2>/dev/null || \
    [[ -d "/usr/include/boost" ]] || \
    [[ -d "/usr/local/include/boost" ]] || \
    [[ -d "/opt/homebrew/include/boost" ]]
}

check_openssl() {
    pkg-config --exists openssl 2>/dev/null || command_exists openssl
}

check_leveldb() {
    pkg-config --exists leveldb 2>/dev/null || \
    [[ -f "/usr/lib/libleveldb.so" ]] || \
    [[ -f "/usr/local/lib/libleveldb.a" ]]
}

check_all_deps() {
    # Returns missing deps via global variable
    MISSING_DEPS=""

    printf "  %-20s" "GCC (13+):"
    if check_gcc_version; then
        echo -e "${GREEN}$(gcc -dumpversion)${NC}"
    else
        echo -e "${RED}missing/outdated${NC}"
        MISSING_DEPS="$MISSING_DEPS gcc"
    fi

    printf "  %-20s" "CMake (3.20+):"
    if check_cmake_version; then
        echo -e "${GREEN}$(cmake --version | head -1 | awk '{print $3}')${NC}"
    else
        echo -e "${RED}missing/outdated${NC}"
        MISSING_DEPS="$MISSING_DEPS cmake"
    fi

    printf "  %-20s" "liboqs:"
    if check_liboqs; then
        echo -e "${GREEN}installed${NC}"
    else
        echo -e "${RED}missing${NC}"
        MISSING_DEPS="$MISSING_DEPS liboqs"
    fi

    printf "  %-20s" "RandomX:"
    if check_randomx; then
        echo -e "${GREEN}installed${NC}"
    else
        echo -e "${YELLOW}optional${NC}"
    fi

    printf "  %-20s" "Boost:"
    if check_boost; then
        echo -e "${GREEN}installed${NC}"
    else
        echo -e "${RED}missing${NC}"
        MISSING_DEPS="$MISSING_DEPS boost"
    fi

    printf "  %-20s" "OpenSSL:"
    if check_openssl; then
        echo -e "${GREEN}installed${NC}"
    else
        echo -e "${RED}missing${NC}"
        MISSING_DEPS="$MISSING_DEPS openssl"
    fi

    printf "  %-20s" "LevelDB:"
    if check_leveldb; then
        echo -e "${GREEN}installed${NC}"
    else
        echo -e "${RED}missing${NC}"
        MISSING_DEPS="$MISSING_DEPS leveldb"
    fi
}

# =============================================================================
# System Package Installation
# =============================================================================

install_system_packages() {
    local pkg_mgr="$1"

    log_step "Installing system packages via $pkg_mgr..."

    case "$pkg_mgr" in
        apt)
            sudo apt-get update -qq
            sudo DEBIAN_FRONTEND=noninteractive apt-get install -y \
                build-essential \
                wget curl git \
                ninja-build \
                pkg-config \
                libboost-all-dev \
                libssl-dev \
                libevent-dev \
                libsqlite3-dev \
                libleveldb-dev \
                libsnappy-dev \
                zlib1g-dev \
                libminiupnpc-dev \
                libnatpmp-dev \
                qt6-base-dev qt6-tools-dev \
                libgmp-dev libmpfr-dev libmpc-dev \
                flex bison texinfo
            ;;
        dnf|yum)
            sudo $pkg_mgr install -y \
                gcc-c++ make \
                wget curl git \
                ninja-build \
                pkgconf \
                boost-devel \
                openssl-devel \
                libevent-devel \
                sqlite-devel \
                leveldb-devel \
                snappy-devel \
                zlib-devel \
                miniupnpc-devel \
                qt6-qtbase-devel qt6-qttools-devel \
                gmp-devel mpfr-devel libmpc-devel \
                flex bison texinfo
            ;;
        pacman)
            sudo pacman -Syu --noconfirm \
                base-devel \
                wget curl git \
                ninja \
                pkgconf \
                boost \
                openssl \
                libevent \
                sqlite \
                leveldb \
                snappy zlib \
                miniupnpc libnatpmp \
                qt6-base qt6-tools \
                gmp mpfr libmpc \
                flex bison texinfo
            ;;
        brew)
            brew install \
                wget curl git \
                ninja \
                pkg-config \
                boost \
                openssl@3 \
                libevent \
                sqlite \
                leveldb \
                snappy zlib \
                miniupnpc libnatpmp \
                qt@6 \
                gmp mpfr libmpc \
                flex bison texinfo
            ;;
        *)
            log_warning "Unknown package manager: $pkg_mgr"
            log_warning "Please install dependencies manually"
            return 1
            ;;
    esac

    log_success "System packages installed"
}

# =============================================================================
# From-Source Builds
# =============================================================================

build_liboqs() {
    local prefix="$1"
    local jobs="$2"

    if check_liboqs; then
        log_info "liboqs already installed, skipping"
        return 0
    fi

    log_step "Building liboqs $VERSION_LIBOQS from source..."

    local build_dir="/tmp/liboqs-build-$$"
    mkdir -p "$build_dir"
    cd "$build_dir"

    git clone --depth 1 --branch "$VERSION_LIBOQS" \
        https://github.com/open-quantum-safe/liboqs.git

    cd liboqs
    mkdir -p build && cd build

    cmake -GNinja \
        -DCMAKE_BUILD_TYPE=Release \
        -DCMAKE_INSTALL_PREFIX="$prefix" \
        -DBUILD_SHARED_LIBS=ON \
        -DOQS_BUILD_ONLY_LIB=ON \
        -DOQS_USE_OPENSSL=ON \
        ..

    ninja -j"$jobs"
    sudo ninja install

    # Update library cache
    if [[ "$(detect_platform)" == "linux" ]]; then
        sudo ldconfig
    fi

    cd /
    rm -rf "$build_dir"

    log_success "liboqs $VERSION_LIBOQS installed"
}

build_randomx() {
    local prefix="$1"
    local jobs="$2"

    if check_randomx; then
        log_info "RandomX already installed, skipping"
        return 0
    fi

    log_step "Building RandomX from source..."

    local build_dir="/tmp/randomx-build-$$"
    mkdir -p "$build_dir"
    cd "$build_dir"

    git clone --depth 1 https://github.com/tevador/RandomX.git

    cd RandomX
    mkdir -p build && cd build

    cmake -GNinja \
        -DCMAKE_BUILD_TYPE=Release \
        -DCMAKE_INSTALL_PREFIX="$prefix" \
        ..

    ninja -j"$jobs"
    sudo ninja install

    if [[ "$(detect_platform)" == "linux" ]]; then
        sudo ldconfig
    fi

    cd /
    rm -rf "$build_dir"

    log_success "RandomX installed"
}

# =============================================================================
# INTcoin Build
# =============================================================================

build_intcoin() {
    local jobs="$1"
    local prefix="$2"

    log_step "Building INTcoin..."

    cd "$PROJECT_ROOT"

    # Clean build directory if it exists
    rm -rf build
    mkdir -p build
    cd build

    # Configure with cmake
    log_info "Configuring with CMake..."
    cmake .. \
        -DCMAKE_BUILD_TYPE=Release \
        -DCMAKE_PREFIX_PATH="$prefix" \
        -DBUILD_TESTS=ON \
        -DBUILD_GUI=ON \
        -DBUILD_MINER=ON

    # Build
    log_info "Compiling (using $jobs parallel jobs)..."
    cmake --build . -j"$jobs"

    log_success "INTcoin built successfully!"
    echo ""
    echo "Binaries located in: $PROJECT_ROOT/build/bin/"
    echo ""
    echo "To run tests:"
    echo "  cd $PROJECT_ROOT/build && ctest"
    echo ""
    echo "To install system-wide:"
    echo "  cd $PROJECT_ROOT/build && sudo cmake --install ."
}

# =============================================================================
# Main
# =============================================================================

show_help() {
    sed -n '/^# Usage:/,/^# Environment/p' "$0" | sed 's/^# //'
    exit 0
}

main() {
    local prefix="${INTCOIN_PREFIX:-$DEFAULT_PREFIX}"
    local jobs="${INTCOIN_JOBS:-$DEFAULT_JOBS}"
    local skip_build="false"
    local force="false"
    local clean="false"
    local check_only="false"
    local verbose="false"

    # Parse arguments
    while [[ $# -gt 0 ]]; do
        case "$1" in
            --prefix=*)    prefix="${1#*=}" ;;
            --jobs=*)      jobs="${1#*=}" ;;
            --skip-build)  skip_build="true" ;;
            --force)       force="true" ;;
            --clean)       clean="true" ;;
            --check)       check_only="true" ;;
            --verbose)     verbose="true" ;;
            --help|-h)     show_help ;;
            *)             die "Unknown option: $1" ;;
        esac
        shift
    done

    echo ""
    echo -e "${BOLD}INTcoin Dependency Installer & Builder${NC}"
    echo -e "${DIM}Post-quantum cryptocurrency build system${NC}"
    echo ""

    local platform=$(detect_platform)
    local pkg_mgr=$(detect_pkg_manager)

    log_info "Platform: $platform"
    log_info "Package manager: $pkg_mgr"
    log_info "Install prefix: $prefix"
    log_info "Parallel jobs: $jobs"
    echo ""

    # Check dependencies
    log_info "Checking dependencies..."
    MISSING_DEPS=""
    check_all_deps
    echo ""

    if [[ "$check_only" == "true" ]]; then
        if [[ -z "$MISSING_DEPS" ]]; then
            log_success "All dependencies are installed"
        else
            log_warning "Missing dependencies:$MISSING_DEPS"
        fi
        exit 0
    fi

    # Install missing dependencies
    if [[ -n "$MISSING_DEPS" ]] || [[ "$force" == "true" ]]; then
        log_step "Installing missing dependencies..."

        # System packages first
        install_system_packages "$pkg_mgr"

        # From-source builds
        if [[ "$MISSING_DEPS" == *"liboqs"* ]] || [[ "$force" == "true" ]]; then
            build_liboqs "$prefix" "$jobs"
        fi

        # RandomX is optional but recommended
        build_randomx "$prefix" "$jobs"

        echo ""
        log_success "All dependencies installed!"
        echo ""
    else
        log_success "All dependencies already installed"
        echo ""
    fi

    # Build INTcoin
    if [[ "$skip_build" == "false" ]]; then
        build_intcoin "$jobs" "$prefix"
    else
        log_info "Skipping INTcoin build (--skip-build)"
        echo ""
        echo "To build INTcoin manually:"
        echo "  cd $PROJECT_ROOT"
        echo "  cmake -B build -DCMAKE_BUILD_TYPE=Release"
        echo "  cmake --build build -j$jobs"
    fi
}

main "$@"
