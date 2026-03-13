# INTcoin source directory

# Layer 1: Crypto library
add_subdirectory(crypto)

# Layer 2: Data Structures (primitives, serialization, script basics)
add_subdirectory(primitives)
add_subdirectory(util)
add_subdirectory(script)

# Layer 4: Consensus Engine
add_subdirectory(consensus)
add_subdirectory(pow)

# Layer 5 & 6: P2P Network & Transport
add_subdirectory(net)

# Layer 7: Storage
add_subdirectory(storage)

# Layer 8: RPC Interface
add_subdirectory(rpc)

# Layer 9: Mining
add_subdirectory(mining)

# Layer 10: GUI (requires Qt6)
add_subdirectory(qt)

# Future layers will be added here:
# add_subdirectory(wallet)        # Wallet functionality
