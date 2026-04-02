# INTcoin Prometheus Metrics

set(METRICS_SOURCES
    metrics.cpp
)

set(METRICS_HEADERS
    metrics.h
)

add_library(intcoin_metrics STATIC ${METRICS_SOURCES})

target_link_libraries(intcoin_metrics
    PUBLIC
        intcoin_primitives
        intcoin_util
)

target_include_directories(intcoin_metrics
    PUBLIC
        ${CMAKE_SOURCE_DIR}/src
)

# C++20 required
target_compile_features(intcoin_metrics PUBLIC cxx_std_20)

# Note: Windows system libraries (ws2_32) are added via CMAKE_CXX_STANDARD_LIBRARIES
# in the toolchain to ensure correct link order
