# INTcoin Network Library - Layers 5 & 6

# Layer 5: P2P Protocol
set(NET_SOURCES
    protocol.cpp
    netaddress.cpp
    netmessage.cpp
    netbase.cpp
    net_types.cpp
    net_permissions.cpp
    params.cpp
    banman.cpp
    peerscore.cpp
    netgroup.cpp
    addrman.cpp
    addrdb.cpp
    selfconn.cpp
    bloom.cpp
    p2p_features.cpp
)

# Layer 6: Connection & Transport
list(APPEND NET_SOURCES
    transport.cpp
    peer.cpp
    connman.cpp
    socket.cpp
    natpmp.cpp
    upnp.cpp
    dnsseeds.cpp
)

# Header files
set(NET_HEADERS
    protocol.h
    netaddress.h
    netmessage.h
    netbase.h
    net_types.h
    net_permissions.h
    params.h
    banman.h
    peerscore.h
    netgroup.h
    addrman.h
    addrdb.h
    selfconn.h
    transport.h
    peer.h
    connman.h
    socket.h
    natpmp.h
    upnp.h
    dnsseeds.h
    bloom.h
    p2p_features.h
)

# Create static library
add_library(intcoin_net STATIC ${NET_SOURCES})

# Link dependencies
target_link_libraries(intcoin_net
    PUBLIC
        intcoin_primitives
        intcoin_crypto
        intcoin_util
)

# Include directories
target_include_directories(intcoin_net
    PUBLIC
        ${CMAKE_SOURCE_DIR}/src
)

# C++20 required
target_compile_features(intcoin_net PUBLIC cxx_std_20)
