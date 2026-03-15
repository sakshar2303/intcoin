# Layer 2: Utility library (serialization, logging, JSON)

# Source files
set(UTIL_SOURCES
    logging.cpp
    config.cpp
    json.cpp
)

# Header files
set(UTIL_HEADERS
    serialize.h
    logging.h
    config.h
    json.h
)

# Create static library
add_library(intcoin_util STATIC ${UTIL_SOURCES})

target_include_directories(intcoin_util PUBLIC
    ${CMAKE_SOURCE_DIR}/src
)

# Require C++20
target_compile_features(intcoin_util PUBLIC cxx_std_20)
