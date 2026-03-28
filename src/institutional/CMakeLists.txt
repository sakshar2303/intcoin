# INTcoin Institutional Module
# Enterprise/custody features for institutional adoption

add_library(intcoin_institutional STATIC
    audit.cpp
    audit.h
    rbac.cpp
    rbac.h
    policy.cpp
    policy.h
    whitelist.cpp
    whitelist.h
    externalsigner.cpp
    externalsigner.h
)

target_include_directories(intcoin_institutional PUBLIC
    ${CMAKE_SOURCE_DIR}/src
)

target_link_libraries(intcoin_institutional PUBLIC
    intcoin_crypto
    intcoin_util
    intcoin_wallet
)

# Platform-specific socket libraries for syslog
if(WIN32)
    target_link_libraries(intcoin_institutional PRIVATE ws2_32)
endif()
