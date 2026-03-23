# Lightning Network library
#
# Foundation components for Lightning Network support:
# - Per-commitment key derivation (BOLT #3)
# - HTLC scripts adapted for Dilithium5
# - Commitment transaction building
# - Channel state machine
# - BOLT message types
# - BOLT 11 invoice format
# - Onion routing (BOLT #4) with post-quantum Kyber1024
# - Payment routing with pathfinding algorithm
# - Peer manager for Lightning P2P connections
# - Channel database persistence
# - Watchtower client/server for breach protection
# - LightningNode integration class

add_library(intcoin_lightning STATIC
    keys.cpp
    htlc.cpp
    commitment.cpp
    channel.cpp
    messages.cpp
    invoice.cpp
    onion.cpp
    router.cpp
    peer.cpp
    channeldb.cpp
    watchtower.cpp
    node.cpp
)

target_include_directories(intcoin_lightning
    PUBLIC
        ${CMAKE_SOURCE_DIR}/src
)

target_link_libraries(intcoin_lightning
    PUBLIC
        intcoin_wallet
        intcoin_script
        intcoin_primitives
        intcoin_crypto
        intcoin_consensus
        intcoin_storage
)
