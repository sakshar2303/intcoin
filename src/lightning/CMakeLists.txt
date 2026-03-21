# Lightning Network pre-cursor library
#
# Foundation components for Lightning Network support:
# - Per-commitment key derivation (BOLT #3)
# - HTLC scripts adapted for Dilithium5
# - Commitment transaction building
# - Channel state machine
# - BOLT message types
# - BOLT 11 invoice format

add_library(intcoin_lightning STATIC
    keys.cpp
    htlc.cpp
    commitment.cpp
    channel.cpp
    messages.cpp
    invoice.cpp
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
)
