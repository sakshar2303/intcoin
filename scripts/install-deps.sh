#!/bin/bash
# Install INTcoin build dependencies
# This script builds GCC 15+ from source if the system compiler is too old

set -e

SCRIPT_DIR="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
ROOT_DIR="$(dirname "$SCRIPT_DIR")"
DEPENDS_DIR="$ROOT_DIR/depends"

# Colors for output
RED='\033[0;31m'
GREEN='\033[0;32m'
YELLOW='\033[1;33m'
NC='\033[0m' # No Color

info() { echo -e "${GREEN}[INFO]${NC} $1"; }
warn() { echo -e "${YELLOW}[WARN]${NC} $1"; }
error() { echo -e "${RED}[ERROR]${NC} $1"; exit 1; }

# Check current GCC version
check_gcc_version() {
    if command -v gcc &> /dev/null; then
        local version=$(gcc -dumpversion | cut -d. -f1)
        echo "$version"
    else
        echo "0"
    fi
}

# Check current Clang version
check_clang_version() {
    if command -v clang &> /dev/null; then
        local version=$(clang --version | head -1 | grep -oE '[0-9]+\.[0-9]+' | head -1 | cut -d. -f1)
        echo "$version"
    else
        echo "0"
    fi
}

# Install system packages
install_system_deps() {
    info "Installing system build dependencies..."

    if [[ "$OSTYPE" == "linux-gnu"* ]]; then
        if command -v apt-get &> /dev/null; then
            sudo apt-get update
            sudo apt-get install -y \
                build-essential \
                cmake \
                git \
                curl \
                wget \
                pkg-config \
                libssl-dev \
                zlib1g-dev \
                flex \
                bison \
                texinfo
        elif command -v dnf &> /dev/null; then
            sudo dnf install -y \
                gcc gcc-c++ \
                cmake \
                git \
                curl \
                wget \
                pkg-config \
                openssl-devel \
                zlib-devel \
                flex \
                bison \
                texinfo
        elif command -v pacman &> /dev/null; then
            sudo pacman -Sy --noconfirm \
                base-devel \
                cmake \
                git \
                curl \
                wget \
                pkg-config \
                openssl \
                zlib \
                flex \
                bison \
                texinfo
        else
            warn "Unknown package manager. Please install build dependencies manually."
        fi
    elif [[ "$OSTYPE" == "darwin"* ]]; then
        if command -v brew &> /dev/null; then
            brew install cmake git curl wget pkg-config openssl zlib
        else
            error "Homebrew not found. Install from https://brew.sh"
        fi
    fi
}

# Build GCC from source
build_gcc() {
    local install_prefix="${1:-$DEPENDS_DIR/gcc-15}"

    info "Building GCC 15.1.0 from source..."
    info "Install prefix: $install_prefix"
    info "This will take 30-60 minutes..."

    cd "$DEPENDS_DIR"

    # Download sources
    mkdir -p sources
    cd sources

    # GMP
    if [[ ! -f gmp-6.3.0.tar.xz ]]; then
        info "Downloading GMP 6.3.0..."
        curl -LO https://ftp.gnu.org/gnu/gmp/gmp-6.3.0.tar.xz
    fi

    # MPFR
    if [[ ! -f mpfr-4.2.1.tar.xz ]]; then
        info "Downloading MPFR 4.2.1..."
        curl -LO https://ftp.gnu.org/gnu/mpfr/mpfr-4.2.1.tar.xz
    fi

    # MPC
    if [[ ! -f mpc-1.3.1.tar.gz ]]; then
        info "Downloading MPC 1.3.1..."
        curl -LO https://ftp.gnu.org/gnu/mpc/mpc-1.3.1.tar.gz
    fi

    # GCC
    if [[ ! -f gcc-15.1.0.tar.xz ]]; then
        info "Downloading GCC 15.1.0..."
        curl -LO https://ftp.gnu.org/gnu/gcc/gcc-15.1.0/gcc-15.1.0.tar.xz
    fi

    cd "$DEPENDS_DIR"
    mkdir -p work/gcc-build
    cd work/gcc-build

    # Build GMP
    info "Building GMP..."
    rm -rf gmp-build && mkdir gmp-build && cd gmp-build
    tar xJf "$DEPENDS_DIR/sources/gmp-6.3.0.tar.xz" --strip-components=1
    ./configure --prefix="$install_prefix" --enable-static --disable-shared
    make -j"$(nproc)"
    make install
    cd ..

    # Build MPFR
    info "Building MPFR..."
    rm -rf mpfr-build && mkdir mpfr-build && cd mpfr-build
    tar xJf "$DEPENDS_DIR/sources/mpfr-4.2.1.tar.xz" --strip-components=1
    ./configure --prefix="$install_prefix" --with-gmp="$install_prefix" --enable-static --disable-shared
    make -j"$(nproc)"
    make install
    cd ..

    # Build MPC
    info "Building MPC..."
    rm -rf mpc-build && mkdir mpc-build && cd mpc-build
    tar xzf "$DEPENDS_DIR/sources/mpc-1.3.1.tar.gz" --strip-components=1
    ./configure --prefix="$install_prefix" --with-gmp="$install_prefix" --with-mpfr="$install_prefix" --enable-static --disable-shared
    make -j"$(nproc)"
    make install
    cd ..

    # Build GCC
    info "Building GCC (this takes a while)..."
    rm -rf gcc-src && mkdir gcc-src && cd gcc-src
    tar xJf "$DEPENDS_DIR/sources/gcc-15.1.0.tar.xz" --strip-components=1
    cd ..

    rm -rf gcc-compile && mkdir gcc-compile && cd gcc-compile
    ../gcc-src/configure \
        --prefix="$install_prefix" \
        --with-gmp="$install_prefix" \
        --with-mpfr="$install_prefix" \
        --with-mpc="$install_prefix" \
        --enable-languages=c,c++ \
        --enable-threads=posix \
        --enable-checking=release \
        --enable-default-pie \
        --enable-default-ssp \
        --disable-multilib \
        --disable-bootstrap \
        --disable-libsanitizer \
        --disable-nls

    make -j"$(nproc)"
    make install

    info "GCC 15.1.0 installed to $install_prefix"

    # Create activation script
    cat > "$install_prefix/activate.sh" << 'ACTIVATE'
#!/bin/bash
# Source this script to use GCC 15
export PATH="$(dirname "${BASH_SOURCE[0]}")/bin:$PATH"
export LD_LIBRARY_PATH="$(dirname "${BASH_SOURCE[0]}")/lib64:$LD_LIBRARY_PATH"
export CC="$(dirname "${BASH_SOURCE[0]}")/bin/gcc"
export CXX="$(dirname "${BASH_SOURCE[0]}")/bin/g++"
echo "GCC 15 activated. CC=$CC CXX=$CXX"
ACTIVATE
    chmod +x "$install_prefix/activate.sh"

    echo ""
    info "=========================================="
    info "GCC 15.1.0 installation complete!"
    info "=========================================="
    info "To use GCC 15, run:"
    info "  source $install_prefix/activate.sh"
    info ""
    info "Or add to your shell profile:"
    info "  export PATH=$install_prefix/bin:\$PATH"
    info "  export CC=$install_prefix/bin/gcc"
    info "  export CXX=$install_prefix/bin/g++"
    echo ""
}

# Main
main() {
    echo "=========================================="
    echo "INTcoin Dependency Installer"
    echo "=========================================="
    echo ""

    # Check existing compilers
    local gcc_ver=$(check_gcc_version)
    local clang_ver=$(check_clang_version)

    info "System GCC version: $gcc_ver"
    info "System Clang version: $clang_ver"
    echo ""

    # Check if we have a suitable compiler
    local need_gcc=true

    if [[ "$gcc_ver" -ge 15 ]]; then
        info "GCC $gcc_ver meets requirements (15+)"
        need_gcc=false
    elif [[ "$clang_ver" -ge 18 ]]; then
        info "Clang $clang_ver meets requirements (18+)"
        need_gcc=false
    fi

    if [[ "$need_gcc" == "true" ]]; then
        warn "No suitable C++23 compiler found."
        echo ""
        echo "Options:"
        echo "  1) Build GCC 15.1 from source (recommended, ~45 min)"
        echo "  2) Install system dependencies only"
        echo "  3) Exit"
        echo ""
        read -p "Choice [1]: " choice
        choice=${choice:-1}

        case $choice in
            1)
                install_system_deps
                build_gcc "$DEPENDS_DIR/gcc-15"
                ;;
            2)
                install_system_deps
                warn "You still need GCC 15+ or Clang 18+ to build INTcoin."
                ;;
            3)
                exit 0
                ;;
            *)
                error "Invalid choice"
                ;;
        esac
    else
        info "Compiler requirements met."
        read -p "Install system build dependencies? [Y/n]: " install_deps
        install_deps=${install_deps:-Y}

        if [[ "$install_deps" =~ ^[Yy] ]]; then
            install_system_deps
        fi
    fi

    echo ""
    info "Done! Now build INTcoin:"
    info "  cd depends && make -j\$(nproc)"
    info "  cd .. && cmake -B build --toolchain depends/\$(depends/config.guess)/toolchain.cmake"
    info "  cmake --build build -j\$(nproc)"
}

main "$@"
