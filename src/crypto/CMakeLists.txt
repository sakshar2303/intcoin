# INTcoin Crypto Library (Layer 1)
#
# Post-quantum cryptographic primitives:
# - Dilithium5 (signatures)
# - Kyber1024 (key encapsulation)
# - SHA3-256 (hashing)
# - ChaCha20-Poly1305 (AEAD)

# Collect source files
set(CRYPTO_SOURCES
    # Core
    engine.cpp
    random.cpp
    signature_safety.cpp

    # Implementations
    impl/dilithium5/dilithium5.cpp
    impl/kyber1024/kyber1024.cpp
    impl/sha3/sha3.cpp
    impl/chacha20poly1305/chacha20poly1305.cpp
)

set(CRYPTO_HEADERS
    # Main include
    crypto.h

    # Interfaces
    interface/types.h
    interface/signature.h
    interface/kem.h
    interface/hash.h
    interface/aead.h
    interface/random.h

    # Implementation headers
    impl/dilithium5/dilithium5.h
    impl/kyber1024/kyber1024.h
    impl/sha3/sha3.h
    impl/chacha20poly1305/chacha20poly1305.h
)

# Create static library
add_library(intcoin_crypto STATIC ${CRYPTO_SOURCES} ${CRYPTO_HEADERS})

# Include directories
target_include_directories(intcoin_crypto
    PUBLIC
        ${CMAKE_SOURCE_DIR}/src
    PRIVATE
        ${CMAKE_CURRENT_SOURCE_DIR}
)

# Link liboqs
if(TARGET OQS::oqs)
    target_link_libraries(intcoin_crypto PUBLIC OQS::oqs)
elseif(LIBOQS_FOUND)
    target_include_directories(intcoin_crypto PRIVATE ${LIBOQS_INCLUDE_DIRS})
    target_link_libraries(intcoin_crypto PUBLIC ${LIBOQS_LIBRARIES})
else()
    # Fallback: try to find liboqs manually
    find_library(OQS_LIBRARY NAMES oqs liboqs)
    find_path(OQS_INCLUDE_DIR oqs/oqs.h)
    if(OQS_LIBRARY AND OQS_INCLUDE_DIR)
        target_include_directories(intcoin_crypto PRIVATE ${OQS_INCLUDE_DIR})
        target_link_libraries(intcoin_crypto PUBLIC ${OQS_LIBRARY})
    else()
        message(FATAL_ERROR "liboqs not found. Install liboqs or set OQS_ROOT.")
    endif()
endif()

# liboqs depends on OpenSSL - ensure it's linked
if(TARGET OpenSSL::Crypto)
    target_link_libraries(intcoin_crypto PUBLIC OpenSSL::Crypto)
else()
    find_package(OpenSSL REQUIRED)
    target_link_libraries(intcoin_crypto PUBLIC OpenSSL::Crypto)
endif()

# Platform-specific libraries for RNG
if(WIN32)
    target_link_libraries(intcoin_crypto PRIVATE bcrypt)
endif()

# Compiler features
target_compile_features(intcoin_crypto PUBLIC cxx_std_20)

# Install
install(TARGETS intcoin_crypto
    LIBRARY DESTINATION lib
    ARCHIVE DESTINATION lib
)

install(FILES ${CRYPTO_HEADERS}
    DESTINATION include/intcoin/crypto
)

# Export for other targets
set_target_properties(intcoin_crypto PROPERTIES
    POSITION_INDEPENDENT_CODE ON
    EXPORT_NAME crypto
)
