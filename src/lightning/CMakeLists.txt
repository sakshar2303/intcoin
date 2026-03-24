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
# - On-chain transaction handling (BOLT #5)
# - DNS bootstrap for node discovery (BOLT #10)
# - Offers for reusable payment requests (BOLT #12)
# - Gossip synchronization (BOLT #7)

add_library(intcoin_lightning STATIC
    keys.cpp
    htlc.cpp
    commitment.cpp
    channel.cpp
    channel_manager.cpp
    channel_reestablish.cpp
    messages.cpp
    invoice.cpp
    onion.cpp
    router.cpp
    peer.cpp
    channeldb.cpp
    watchtower.cpp
    node.cpp
    chainmonitor.cpp
    dnsbootstrap.cpp
    offers.cpp
    gossipsync.cpp
    route_blinding.cpp
    interactive_tx.cpp
    gossip_validation.cpp
    tlv_validation.cpp
    state_machine.cpp
    breach_detection.cpp
    validation.cpp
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
        $<$<BOOL:${ZLIB_FOUND}>:ZLIB::ZLIB>
)

# Platform-specific DNS libraries
if(APPLE)
    target_link_libraries(intcoin_lightning PUBLIC resolv)
elseif(UNIX AND NOT APPLE)
    target_link_libraries(intcoin_lightning PUBLIC resolv)
endif()
