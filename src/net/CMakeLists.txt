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
    txreconciliation.cpp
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

# I2P support - uses cross-platform TCP Socket class
list(APPEND NET_SOURCES i2p.cpp)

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
    txreconciliation.h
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

# Find minisketch (required for BIP 330 Erlay)
if(MINISKETCH_ROOT)
    find_library(MINISKETCH_LIBRARY NAMES minisketch PATHS ${MINISKETCH_ROOT}/lib NO_DEFAULT_PATH)
    set(MINISKETCH_INCLUDE_DIR ${MINISKETCH_ROOT}/include)
else()
    find_library(MINISKETCH_LIBRARY NAMES minisketch)
    find_path(MINISKETCH_INCLUDE_DIR NAMES minisketch.h)
endif()

if(MINISKETCH_LIBRARY)
    message(STATUS "Found minisketch: ${MINISKETCH_LIBRARY}")
    add_definitions(-DHAVE_MINISKETCH)
else()
    message(WARNING "minisketch not found - using simplified sketch implementation")
endif()

# Link dependencies
target_link_libraries(intcoin_net
    PUBLIC
        intcoin_primitives
        intcoin_crypto
        intcoin_util
        Boost::headers
)

# Link minisketch if found
if(MINISKETCH_LIBRARY)
    target_link_libraries(intcoin_net PRIVATE ${MINISKETCH_LIBRARY})
    target_include_directories(intcoin_net PRIVATE ${MINISKETCH_INCLUDE_DIR})
endif()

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

# Note: Windows system libraries (ws2_32, crypt32, etc.) are added via
# CMAKE_CXX_STANDARD_LIBRARIES in the toolchain to ensure they appear
# at the END of the link line (after OpenSSL which needs them)
