#!/bin/bash
# INTcoin dependency installer
# Installs liboqs, Boost, and other required libraries

set -e

echo "INTcoin Dependency Installer"
echo "============================"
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

# Install system dependencies
echo "Installing system dependencies..."
case $PKG_MANAGER in
    apt)
        sudo apt-get update
        sudo apt-get install -y \
            build-essential \
            cmake \
            ninja-build \
            pkg-config \
            libboost-all-dev \
            libssl-dev \
            libevent-dev \
            libsqlite3-dev \
            libleveldb-dev \
            qt6-base-dev \
            qt6-tools-dev \
            astyle \
            git
        ;;
    dnf)
        sudo dnf install -y \
            gcc-c++ \
            cmake \
            ninja-build \
            pkgconf \
            boost-devel \
            openssl-devel \
            libevent-devel \
            sqlite-devel \
            leveldb-devel \
            qt6-qtbase-devel \
            qt6-qttools-devel \
            git
        ;;
    pacman)
        sudo pacman -Syu --noconfirm \
            base-devel \
            cmake \
            ninja \
            pkgconf \
            boost \
            openssl \
            libevent \
            sqlite \
            leveldb \
            qt6-base \
            qt6-tools \
            git
        ;;
    brew)
        brew install \
            cmake \
            ninja \
            pkg-config \
            boost \
            openssl@3 \
            libevent \
            sqlite \
            leveldb \
            qt@6
        ;;
esac

echo ""
echo "Installing liboqs (post-quantum crypto)..."

# Check if liboqs is already installed
if pkg-config --exists liboqs 2>/dev/null; then
    echo "liboqs already installed: $(pkg-config --modversion liboqs)"
else
    # Build liboqs from source (0.15.0+ required for ML-DSA-87/Dilithium5)
    LIBOQS_VERSION="0.15.0"
    LIBOQS_DIR="/tmp/liboqs-build"

    mkdir -p "$LIBOQS_DIR"
    cd "$LIBOQS_DIR"

    if [ ! -d "liboqs" ]; then
        echo "Cloning liboqs..."
        git clone --depth 1 --branch "$LIBOQS_VERSION" https://github.com/open-quantum-safe/liboqs.git
    fi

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

    # Update library cache on Linux
    if [[ "$OS" == "linux" ]]; then
        sudo ldconfig
    fi

    echo "liboqs installed successfully"
fi

echo ""
echo "Installing RandomX..."

# Check if RandomX is already installed
if [ -f "/usr/local/lib/librandomx.a" ] || [ -f "/usr/local/lib/librandomx.so" ]; then
    echo "RandomX already installed"
else
    RANDOMX_DIR="/tmp/randomx-build"
    mkdir -p "$RANDOMX_DIR"
    cd "$RANDOMX_DIR"

    if [ ! -d "RandomX" ]; then
        echo "Cloning RandomX..."
        git clone --depth 1 https://github.com/tevador/RandomX.git
    fi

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
echo "To build INTcoin:"
echo "  cmake -B build -DCMAKE_BUILD_TYPE=Release"
echo "  cmake --build build -j\$(nproc)"
echo ""
echo "To run tests:"
echo "  ctest --test-dir build"
echo ""
