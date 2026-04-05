# Layer 2: Utility library (serialization, logging, JSON, utilities)

# Source files
set(UTIL_SOURCES
    config.cpp
    escape.cpp
    feefrac.cpp
    json.cpp
    logging.cpp
)

# Header files
set(UTIL_HEADERS
    checkqueue.h
    config.h
    escape.h
    fastrange.h
    feefrac.h
    json.h
    logging.h
    memory_safety.h
    overflow.h
    result.h
    serialize.h
    strencodings.h
)

# Create static library
add_library(intcoin_util STATIC ${UTIL_SOURCES})

target_include_directories(intcoin_util PUBLIC
    ${CMAKE_SOURCE_DIR}/src
)

# Require C++20
target_compile_features(intcoin_util PUBLIC cxx_std_20)
