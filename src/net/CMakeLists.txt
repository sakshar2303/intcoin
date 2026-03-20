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
    asmap.cpp
    selfconn.cpp
    bloom.cpp
    p2p_features.cpp
    txrequest.cpp
)

# Layer 6: Connection & Transport
list(APPEND NET_SOURCES
    transport.cpp
    peer.cpp
    connman.cpp
    socket.cpp
    natpmp.cpp
    pcp.cpp
    upnp.cpp
    dnsseeds.cpp
    cjdns.cpp
    torcontrol.cpp
)

# I2P requires Unix sockets - use stubs on Windows
if(WIN32)
    list(APPEND NET_SOURCES i2p_win.cpp)
else()
    list(APPEND NET_SOURCES i2p.cpp)
endif()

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
    asmap.h
    selfconn.h
    transport.h
    peer.h
    connman.h
    socket.h
    natpmp.h
    pcp.h
    upnp.h
    dnsseeds.h
    bloom.h
    p2p_features.h
    cjdns.h
    i2p.h
    torcontrol.h
    txrequest.h
)

# Create static library
add_library(intcoin_net STATIC ${NET_SOURCES})

# Find OpenSSL (required for torcontrol, i2p)
find_package(OpenSSL QUIET)
if(NOT OpenSSL_FOUND)
    # Try pkg-config
    include(FindPkgConfig)
    pkg_check_modules(OPENSSL openssl)
endif()

# Link dependencies
target_link_libraries(intcoin_net
    PUBLIC
        intcoin_primitives
        intcoin_crypto
        intcoin_util
        Boost::headers
)

# Link OpenSSL if found
if(OpenSSL_FOUND)
    target_link_libraries(intcoin_net PRIVATE OpenSSL::SSL OpenSSL::Crypto)
elseif(OPENSSL_FOUND)
    target_link_libraries(intcoin_net PRIVATE ${OPENSSL_LIBRARIES})
    target_include_directories(intcoin_net PRIVATE ${OPENSSL_INCLUDE_DIRS})
endif()

# Include directories
target_include_directories(intcoin_net
    PUBLIC
        ${CMAKE_SOURCE_DIR}/src
)

# C++20 required
target_compile_features(intcoin_net PUBLIC cxx_std_20)

# Windows system libraries (sockets, crypto, etc)
if(WIN32)
    target_link_libraries(intcoin_net
        PUBLIC
            ws2_32
            iphlpapi
            crypt32
            bcrypt
            advapi32
    )
endif()
