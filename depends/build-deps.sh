#!/bin/bash
# Build INTcoin dependencies with static linking
# Usage: ./build-deps.sh [HOST]

set -e

SCRIPT_DIR="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
cd "$SCRIPT_DIR"

HOST="${1:-$(./config.guess)}"
JOBS="${JOBS:-$(nproc 2>/dev/null || sysctl -n hw.ncpu 2>/dev/null || echo 4)}"

echo "=========================================="
echo "INTcoin Depends Builder"
echo "=========================================="
echo "Host:    $HOST"
echo "Jobs:    $JOBS"
echo ""

# Check prerequisites
check_tool() {
    if ! command -v "$1" &>/dev/null; then
        echo "ERROR: $1 not found. Please install it first."
        exit 1
    fi
}

check_tool curl
check_tool tar
check_tool cmake
check_tool make

# Build dependencies
echo "Building dependencies..."
make HOST="$HOST" JOBS="$JOBS"

echo ""
echo "=========================================="
echo "Dependencies built successfully!"
echo "=========================================="
echo ""
echo "To build INTcoin with static dependencies:"
echo ""
echo "  cd .."
echo "  cmake -B build --toolchain depends/$HOST/toolchain.cmake"
echo "  cmake --build build -j$JOBS"
echo ""
