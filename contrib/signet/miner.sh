#!/bin/bash
# INTcoin Signet Block Authority Miner
#
# This script manages the signet block production process.
# Only the signet authority can produce valid blocks.
#
# Usage:
#   ./miner.sh start    - Start the signet miner
#   ./miner.sh stop     - Stop the signet miner
#   ./miner.sh status   - Check miner status
#   ./miner.sh restart  - Restart the signet miner

set -e

# ============================================================================
# Configuration
# ============================================================================

# Signet authority mining address (derived from authority key)
# This should be set to the signet authority's address
SIGNET_ADDRESS="${SIGNET_ADDRESS:-}"

# Path to intcoin binaries
INTCOIN_BIN="${INTCOIN_BIN:-/usr/local/bin}"

# Data directory
SIGNET_DATADIR="${SIGNET_DATADIR:-${HOME}/.intcoin/signet}"

# RPC configuration
RPC_PORT="${RPC_PORT:-22211}"
RPC_USER="${RPC_USER:-intcoinrpc}"
RPC_PASSWORD="${RPC_PASSWORD:-}"

# Mining threads (signet only needs 1 thread since difficulty is controlled)
MINING_THREADS="${MINING_THREADS:-1}"

# PID file
PID_FILE="${SIGNET_DATADIR}/signet-miner.pid"

# Log file
LOG_FILE="${SIGNET_DATADIR}/signet-miner.log"

# ============================================================================
# Functions
# ============================================================================

log() {
    echo "[$(date '+%Y-%m-%d %H:%M:%S')] $*"
}

check_config() {
    if [ -z "${SIGNET_ADDRESS}" ]; then
        echo "ERROR: SIGNET_ADDRESS must be set."
        echo ""
        echo "Set the signet authority mining address:"
        echo "  export SIGNET_ADDRESS=sint1q..."
        echo ""
        echo "Generate one with:"
        echo "  ${INTCOIN_BIN}/intcoin-cli -signet getnewaddress"
        exit 1
    fi

    if [ -z "${RPC_PASSWORD}" ]; then
        echo "ERROR: RPC_PASSWORD must be set."
        echo ""
        echo "Set the RPC password from intcoin.conf:"
        echo "  export RPC_PASSWORD=<your_rpc_password>"
        exit 1
    fi

    if [ ! -x "${INTCOIN_BIN}/intcoin-miner" ]; then
        echo "ERROR: intcoin-miner not found at ${INTCOIN_BIN}/intcoin-miner"
        exit 1
    fi
}

check_node() {
    # Verify intcoind is running in signet mode
    if ! "${INTCOIN_BIN}/intcoin-cli" -signet \
        -rpcport="${RPC_PORT}" \
        -rpcuser="${RPC_USER}" \
        -rpcpassword="${RPC_PASSWORD}" \
        getblockchaininfo > /dev/null 2>&1; then
        echo "ERROR: intcoind is not running in signet mode on port ${RPC_PORT}"
        echo ""
        echo "Start it with:"
        echo "  ${INTCOIN_BIN}/intcoind -signet -daemon"
        exit 1
    fi

    log "Signet node is running on RPC port ${RPC_PORT}"
}

start_miner() {
    check_config

    if [ -f "${PID_FILE}" ] && kill -0 "$(cat "${PID_FILE}")" 2>/dev/null; then
        echo "Signet miner is already running (PID $(cat "${PID_FILE}"))"
        exit 1
    fi

    check_node

    # Create data directory if needed
    mkdir -p "${SIGNET_DATADIR}"

    log "Starting signet authority miner..."
    log "  Address: ${SIGNET_ADDRESS}"
    log "  Threads: ${MINING_THREADS}"
    log "  RPC:     127.0.0.1:${RPC_PORT}"
    log "  Log:     ${LOG_FILE}"

    # Start the miner in background
    nohup "${INTCOIN_BIN}/intcoin-miner" \
        -address="${SIGNET_ADDRESS}" \
        -threads="${MINING_THREADS}" \
        -rpcconnect=127.0.0.1 \
        -rpcport="${RPC_PORT}" \
        -rpcuser="${RPC_USER}" \
        -rpcpassword="${RPC_PASSWORD}" \
        >> "${LOG_FILE}" 2>&1 &

    MINER_PID=$!
    echo "${MINER_PID}" > "${PID_FILE}"

    log "Signet miner started (PID ${MINER_PID})"
}

stop_miner() {
    if [ ! -f "${PID_FILE}" ]; then
        echo "Signet miner is not running (no PID file)"
        exit 0
    fi

    MINER_PID=$(cat "${PID_FILE}")

    if ! kill -0 "${MINER_PID}" 2>/dev/null; then
        echo "Signet miner is not running (stale PID file)"
        rm -f "${PID_FILE}"
        exit 0
    fi

    log "Stopping signet miner (PID ${MINER_PID})..."
    kill "${MINER_PID}"

    # Wait for graceful shutdown
    for i in $(seq 1 10); do
        if ! kill -0 "${MINER_PID}" 2>/dev/null; then
            break
        fi
        sleep 1
    done

    # Force kill if still running
    if kill -0 "${MINER_PID}" 2>/dev/null; then
        log "Force killing miner..."
        kill -9 "${MINER_PID}"
    fi

    rm -f "${PID_FILE}"
    log "Signet miner stopped"
}

status_miner() {
    if [ -f "${PID_FILE}" ] && kill -0 "$(cat "${PID_FILE}")" 2>/dev/null; then
        MINER_PID=$(cat "${PID_FILE}")
        echo "Signet miner is running (PID ${MINER_PID})"

        # Show recent block info
        if [ -n "${RPC_PASSWORD}" ]; then
            HEIGHT=$("${INTCOIN_BIN}/intcoin-cli" -signet \
                -rpcport="${RPC_PORT}" \
                -rpcuser="${RPC_USER}" \
                -rpcpassword="${RPC_PASSWORD}" \
                getblockcount 2>/dev/null || echo "unknown")
            echo "  Chain height: ${HEIGHT}"
        fi

        # Show last few log lines
        if [ -f "${LOG_FILE}" ]; then
            echo "  Recent log:"
            tail -5 "${LOG_FILE}" | sed 's/^/    /'
        fi
    else
        echo "Signet miner is not running"
        [ -f "${PID_FILE}" ] && rm -f "${PID_FILE}"
    fi
}

# ============================================================================
# Main
# ============================================================================

case "${1:-}" in
    start)
        start_miner
        ;;
    stop)
        stop_miner
        ;;
    restart)
        stop_miner
        sleep 2
        start_miner
        ;;
    status)
        status_miner
        ;;
    *)
        echo "Usage: $0 {start|stop|restart|status}"
        echo ""
        echo "Environment variables:"
        echo "  SIGNET_ADDRESS   - Signet authority mining address (required)"
        echo "  RPC_PASSWORD     - RPC password (required)"
        echo "  RPC_USER         - RPC username (default: intcoinrpc)"
        echo "  RPC_PORT         - RPC port (default: 22211)"
        echo "  MINING_THREADS   - Mining threads (default: 1)"
        echo "  INTCOIN_BIN      - Path to binaries (default: /usr/local/bin)"
        echo "  SIGNET_DATADIR   - Data directory (default: ~/.intcoin/signet)"
        exit 1
        ;;
esac
