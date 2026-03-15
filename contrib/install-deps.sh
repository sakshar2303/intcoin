#!/bin/bash
# INTcoin dependency installer
# Installs GCC, CMake, liboqs, RandomX, and other required libraries from source

set -e

# Version requirements
GCC_VERSION="15.2.0"
CMAKE_VERSION="4.2.3"
LIBOQS_VERSION="0.15.0"

echo "INTcoin Dependency Installer"
echo "============================"
echo ""
echo "Target versions:"
echo "  GCC:    $GCC_VERSION"
echo "  CMake:  $CMAKE_VERSION"
echo "  liboqs: $LIBOQS_VERSION"
echo ""

# Detect OS
if [[ "$OSTYPE" == "linux-gnu"* ]]; then
    OS="linux"
    if command -v apt-get &> /dev/null; then
        PKG_MANAGER="apt"
    elif command -v dnf &> /dev/null; then
        PKG_MANAGER="dnf"
    elif command -v pacman &> /dev/null; then
        PKG_MANAGER="pacman"
    else
        echo "Unsupported package manager"
        exit 1
    fi
elif [[ "$OSTYPE" == "darwin"* ]]; then
    OS="macos"
    PKG_MANAGER="brew"
else
    echo "Unsupported OS: $OSTYPE"
    exit 1
fi

echo "Detected OS: $OS"
echo "Package manager: $PKG_MANAGER"
echo ""

# Number of parallel jobs
NPROC=$(nproc 2>/dev/null || sysctl -n hw.ncpu 2>/dev/null || echo 4)

# Install bootstrap dependencies (needed to build GCC/CMake)
echo "Installing bootstrap dependencies..."
case $PKG_MANAGER in
    apt)
        sudo apt-get update
        sudo apt-get install -y \
            build-essential \
            wget \
            curl \
            git \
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
            qt6-base-dev \
            qt6-tools-dev \
            astyle \
            libgmp-dev \
            libmpfr-dev \
            libmpc-dev \
            flex \
            bison \
            texinfo
        ;;
    dnf)
        sudo dnf install -y \
            gcc-c++ \
            wget \
            curl \
            git \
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
            libnatpmp-devel \
            qt6-qtbase-devel \
            qt6-qttools-devel \
            gmp-devel \
            mpfr-devel \
            libmpc-devel \
            flex \
            bison \
            texinfo
        ;;
    pacman)
        sudo pacman -Syu --noconfirm \
            base-devel \
            wget \
            curl \
            git \
            ninja \
            pkgconf \
            boost \
            openssl \
            libevent \
            sqlite \
            leveldb \
            snappy \
            zlib \
            miniupnpc \
            libnatpmp \
            qt6-base \
            qt6-tools \
            gmp \
            mpfr \
            libmpc \
            flex \
            bison \
            texinfo
        ;;
    brew)
        brew install \
            wget \
            curl \
            git \
            ninja \
            pkg-config \
            boost \
            openssl@3 \
            libevent \
            sqlite \
            leveldb \
            snappy \
            zlib \
            miniupnpc \
            libnatpmp \
            qt@6 \
            gmp \
            mpfr \
            libmpc \
            flex \
            bison \
            texinfo
        ;;
esac

echo ""

# ============================================================================
# GCC Installation
# ============================================================================

install_gcc() {
    echo "Installing GCC $GCC_VERSION from source..."
    echo "This may take 30-60 minutes..."

    GCC_DIR="/tmp/gcc-build"
    mkdir -p "$GCC_DIR"
    cd "$GCC_DIR"

    # Download GCC source
    GCC_TARBALL="gcc-${GCC_VERSION}.tar.xz"
    if [ ! -f "$GCC_TARBALL" ]; then
        echo "Downloading GCC $GCC_VERSION..."
        wget -q --show-progress "https://ftp.gnu.org/gnu/gcc/gcc-${GCC_VERSION}/${GCC_TARBALL}"
    fi

    # Extract
    if [ ! -d "gcc-${GCC_VERSION}" ]; then
        echo "Extracting GCC..."
        tar -xf "$GCC_TARBALL"
    fi

    cd "gcc-${GCC_VERSION}"

    # Download prerequisites
    if [ ! -f ".prerequisites_done" ]; then
        echo "Downloading GCC prerequisites..."
        ./contrib/download_prerequisites
        touch .prerequisites_done
    fi

    # Build in separate directory
    mkdir -p build && cd build

    echo "Configuring GCC..."
    ../configure \
        --prefix=/usr/local \
        --enable-languages=c,c++ \
        --disable-multilib \
        --disable-bootstrap \
        --with-system-zlib \
        --enable-checking=release \
        --enable-default-pie \
        --enable-default-ssp

    echo "Building GCC (this takes a while)..."
    make -j"$NPROC"

    echo "Installing GCC (requires sudo)..."
    sudo make install

    # Update library cache
    if [[ "$OS" == "linux" ]]; then
        echo "/usr/local/lib64" | sudo tee /etc/ld.so.conf.d/gcc-local.conf
        sudo ldconfig
    fi

    # Update alternatives (Debian/Ubuntu)
    if command -v update-alternatives &> /dev/null; then
        sudo update-alternatives --install /usr/bin/gcc gcc /usr/local/bin/gcc 100
        sudo update-alternatives --install /usr/bin/g++ g++ /usr/local/bin/g++ 100
        sudo update-alternatives --install /usr/bin/cc cc /usr/local/bin/gcc 100
        sudo update-alternatives --install /usr/bin/c++ c++ /usr/local/bin/g++ 100
    fi

    echo "GCC $GCC_VERSION installed successfully"
}

# Check GCC version
check_gcc_version() {
    if command -v gcc &> /dev/null; then
        CURRENT_GCC=$(gcc -dumpversion 2>/dev/null || echo "0")
        if [[ "$CURRENT_GCC" == "$GCC_VERSION" ]] || [[ "$CURRENT_GCC" > "$GCC_VERSION" ]]; then
            return 0
        fi
    fi
    return 1
}

echo "Checking GCC version..."
if check_gcc_version; then
    echo "GCC $(gcc -dumpversion) is already installed and meets requirements"
else
    echo "GCC $GCC_VERSION required, current: $(gcc -dumpversion 2>/dev/null || echo 'not installed')"
    install_gcc
fi

echo ""

# ============================================================================
# CMake Installation
# ============================================================================

install_cmake() {
    echo "Installing CMake $CMAKE_VERSION from source..."

    CMAKE_DIR="/tmp/cmake-build"
    mkdir -p "$CMAKE_DIR"
    cd "$CMAKE_DIR"

    # Download CMake source
    CMAKE_TARBALL="cmake-${CMAKE_VERSION}.tar.gz"
    if [ ! -f "$CMAKE_TARBALL" ]; then
        echo "Downloading CMake $CMAKE_VERSION..."
        wget -q --show-progress "https://github.com/Kitware/CMake/releases/download/v${CMAKE_VERSION}/${CMAKE_TARBALL}"
    fi

    # Extract
    if [ ! -d "cmake-${CMAKE_VERSION}" ]; then
        echo "Extracting CMake..."
        tar -xzf "$CMAKE_TARBALL"
    fi

    cd "cmake-${CMAKE_VERSION}"

    echo "Bootstrapping CMake..."
    ./bootstrap --prefix=/usr/local --parallel="$NPROC" -- -DCMAKE_USE_OPENSSL=ON

    echo "Building CMake..."
    make -j"$NPROC"

    echo "Installing CMake (requires sudo)..."
    sudo make install

    echo "CMake $CMAKE_VERSION installed successfully"
}

# Check CMake version
check_cmake_version() {
    if command -v cmake &> /dev/null; then
        CURRENT_CMAKE=$(cmake --version | head -1 | awk '{print $3}')
        if [[ "$CURRENT_CMAKE" == "$CMAKE_VERSION" ]] || [[ "$CURRENT_CMAKE" > "$CMAKE_VERSION" ]]; then
            return 0
        fi
    fi
    return 1
}

echo "Checking CMake version..."
if check_cmake_version; then
    echo "CMake $(cmake --version | head -1 | awk '{print $3}') is already installed and meets requirements"
else
    echo "CMake $CMAKE_VERSION required, current: $(cmake --version 2>/dev/null | head -1 | awk '{print $3}' || echo 'not installed')"
    install_cmake
fi

echo ""

# ============================================================================
# liboqs Installation
# ============================================================================

install_liboqs() {
    echo "Installing liboqs $LIBOQS_VERSION from source..."

    LIBOQS_DIR="/tmp/liboqs-build"
    rm -rf "$LIBOQS_DIR"
    mkdir -p "$LIBOQS_DIR"
    cd "$LIBOQS_DIR"

    echo "Cloning liboqs..."
    git clone --depth 1 --branch "$LIBOQS_VERSION" https://github.com/open-quantum-safe/liboqs.git

    cd liboqs
    mkdir -p build && cd build

    echo "Building liboqs..."
    cmake -GNinja \
        -DCMAKE_BUILD_TYPE=Release \
        -DCMAKE_INSTALL_PREFIX=/usr/local \
        -DBUILD_SHARED_LIBS=ON \
        -DOQS_BUILD_ONLY_LIB=ON \
        -DOQS_USE_OPENSSL=ON \
        ..

    ninja

    echo "Installing liboqs (requires sudo)..."
    sudo ninja install

    if [[ "$OS" == "linux" ]]; then
        sudo ldconfig
    fi

    echo "liboqs $LIBOQS_VERSION installed successfully"
}

# Check liboqs version
check_liboqs_version() {
    if pkg-config --exists liboqs 2>/dev/null; then
        CURRENT_LIBOQS=$(pkg-config --modversion liboqs)
        # Compare versions (0.15.0 required for ML-DSA-87)
        if [[ "$CURRENT_LIBOQS" == "$LIBOQS_VERSION" ]] || [[ "$CURRENT_LIBOQS" > "$LIBOQS_VERSION" ]]; then
            return 0
        fi
    fi
    return 1
}

echo "Checking liboqs version..."
if check_liboqs_version; then
    echo "liboqs $(pkg-config --modversion liboqs) is already installed and meets requirements"
else
    echo "liboqs $LIBOQS_VERSION required, current: $(pkg-config --modversion liboqs 2>/dev/null || echo 'not installed')"
    install_liboqs
fi

echo ""

# ============================================================================
# RandomX Installation
# ============================================================================

echo "Checking RandomX..."
if [ -f "/usr/local/lib/librandomx.a" ] || [ -f "/usr/local/lib/librandomx.so" ]; then
    echo "RandomX already installed"
else
    echo "Installing RandomX..."

    RANDOMX_DIR="/tmp/randomx-build"
    rm -rf "$RANDOMX_DIR"
    mkdir -p "$RANDOMX_DIR"
    cd "$RANDOMX_DIR"

    echo "Cloning RandomX..."
    git clone --depth 1 https://github.com/tevador/RandomX.git

    cd RandomX
    mkdir -p build && cd build

    echo "Building RandomX..."
    cmake -GNinja \
        -DCMAKE_BUILD_TYPE=Release \
        -DCMAKE_INSTALL_PREFIX=/usr/local \
        ..

    ninja

    echo "Installing RandomX (requires sudo)..."
    sudo ninja install

    if [[ "$OS" == "linux" ]]; then
        sudo ldconfig
    fi

    echo "RandomX installed successfully"
fi

echo ""
echo "============================"
echo "All dependencies installed!"
echo ""
echo "Installed versions:"
echo "  GCC:      $(gcc -dumpversion 2>/dev/null || echo 'N/A')"
echo "  CMake:    $(cmake --version 2>/dev/null | head -1 | awk '{print $3}' || echo 'N/A')"
echo "  liboqs:   $(pkg-config --modversion liboqs 2>/dev/null || echo 'N/A')"
echo "  OpenSSL:  $(openssl version 2>/dev/null | awk '{print $2}' || echo 'N/A')"
echo "  Boost:    $(cat /usr/include/boost/version.hpp 2>/dev/null | grep "define BOOST_LIB_VERSION" | awk '{print $3}' | tr -d '"' || echo 'N/A')"
echo "  LevelDB:  $(pkg-config --modversion leveldb 2>/dev/null || echo 'installed')"
echo "  RandomX:  $([ -f /usr/local/lib/librandomx.a ] && echo 'installed' || echo 'N/A')"
echo ""

# Verify critical dependencies
echo "Verifying dependencies..."
MISSING=""

if ! pkg-config --exists liboqs 2>/dev/null; then
    MISSING="$MISSING liboqs"
fi

if ! command -v cmake &>/dev/null; then
    MISSING="$MISSING cmake"
fi

if ! pkg-config --exists openssl 2>/dev/null && ! command -v openssl &>/dev/null; then
    MISSING="$MISSING openssl"
fi

if [ -n "$MISSING" ]; then
    echo "WARNING: Missing dependencies:$MISSING"
    echo "Some features may not work correctly."
else
    echo "All critical dependencies verified."
fi

echo ""
echo "To build INTcoin:"
echo "  cmake -B build -DCMAKE_BUILD_TYPE=Release"
echo "  cmake --build build -j\$(nproc)"
echo ""
echo "To run tests:"
echo "  ctest --test-dir build"
echo ""
