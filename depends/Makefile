# INTcoin Depends Build System
# Deterministic build system for reproducible static binaries
#
# Usage:
#   make                          # Build all dependencies for current host
#   make HOST=x86_64-linux-gnu    # Cross-compile for Linux
#   make HOST=x86_64-apple-darwin # Cross-compile for macOS
#   make download                 # Download all sources
#   make clean                    # Clean build artifacts
#
# Output: depends/<host>/toolchain.cmake

.PHONY: all download clean

# Detect build platform
BUILD ?= $(shell ./config.guess 2>/dev/null || echo x86_64-linux-gnu)
HOST ?= $(BUILD)

# Directories
BASE_DIR := $(CURDIR)
SOURCES_DIR := $(BASE_DIR)/sources
BUILD_DIR := $(BASE_DIR)/work/build/$(HOST)
STAGING_DIR := $(BASE_DIR)/work/staging/$(HOST)
PREFIX := $(BASE_DIR)/$(HOST)
BASE_CACHE := $(BASE_DIR)/built

# Build configuration
JOBS ?= $(shell nproc 2>/dev/null || sysctl -n hw.ncpu 2>/dev/null || echo 4)

# Package list (in dependency order)
PACKAGES := openssl boost snappy leveldb liboqs minisketch randomx

# Default target - MUST be before includes so it's the first rule
all: $(PREFIX)/toolchain.cmake
	@echo ""
	@echo "=========================================="
	@echo "Dependencies built successfully!"
	@echo "Toolchain: $(PREFIX)/toolchain.cmake"
	@echo ""
	@echo "To build INTcoin:"
	@echo "  cmake -B build --toolchain $(PREFIX)/toolchain.cmake"
	@echo "  cmake --build build"
	@echo "=========================================="

# Include package definitions (after default target)
include packages/*.mk

# Build toolchain file after all packages
$(PREFIX)/toolchain.cmake: $(foreach pkg,$(PACKAGES),$(PREFIX)/.stamp_$(pkg))
	@mkdir -p $(PREFIX)
	@echo "Generating toolchain.cmake..."
	@echo "# Auto-generated toolchain for INTcoin" > $@
	@echo "# Generated: $$(date -u +%Y-%m-%dT%H:%M:%SZ)" >> $@
	@echo "" >> $@
	@echo "set(CMAKE_SYSTEM_NAME $(if $(findstring darwin,$(HOST)),Darwin,$(if $(findstring mingw,$(HOST)),Windows,Linux)))" >> $@
	@echo "set(CMAKE_SYSTEM_PROCESSOR $(firstword $(subst -, ,$(HOST))))" >> $@
	@echo "" >> $@
	@echo "# Dependency paths" >> $@
	@echo "set(CMAKE_PREFIX_PATH \"$(PREFIX)\")" >> $@
	@echo "set(CMAKE_FIND_ROOT_PATH \"$(PREFIX)\")" >> $@
	@echo "" >> $@
	@echo "# Include and library paths" >> $@
	@echo "include_directories(SYSTEM \"$(PREFIX)/include\")" >> $@
	@echo "link_directories(\"$(PREFIX)/lib\")" >> $@
	@echo "" >> $@
	@echo "# Force static linking for dependencies" >> $@
	@echo "set(CMAKE_FIND_LIBRARY_SUFFIXES \".a\")" >> $@
	@echo "set(BUILD_SHARED_LIBS OFF)" >> $@
	@echo "" >> $@
	@echo "# Package-specific hints" >> $@
	@echo "set(OPENSSL_ROOT_DIR \"$(PREFIX)\")" >> $@
	@echo "set(OPENSSL_INCLUDE_DIR \"$(PREFIX)/include\")" >> $@
	@echo "set(OPENSSL_CRYPTO_LIBRARY \"$(PREFIX)/lib/libcrypto.a\")" >> $@
	@echo "set(OPENSSL_SSL_LIBRARY \"$(PREFIX)/lib/libssl.a\")" >> $@
	@echo "set(OPENSSL_USE_STATIC_LIBS ON)" >> $@
	@echo "" >> $@
	@echo "# Pre-define OpenSSL targets to avoid FindOpenSSL adding ZLIB" >> $@
	@echo "if(NOT TARGET OpenSSL::Crypto)" >> $@
	@echo "  add_library(OpenSSL::Crypto STATIC IMPORTED)" >> $@
	@echo "  set_target_properties(OpenSSL::Crypto PROPERTIES" >> $@
	@echo "    IMPORTED_LOCATION \"$(PREFIX)/lib/libcrypto.a\"" >> $@
	@echo "    INTERFACE_INCLUDE_DIRECTORIES \"$(PREFIX)/include\")" >> $@
	@echo "endif()" >> $@
	@echo "if(NOT TARGET OpenSSL::SSL)" >> $@
	@echo "  add_library(OpenSSL::SSL STATIC IMPORTED)" >> $@
	@echo "  set_target_properties(OpenSSL::SSL PROPERTIES" >> $@
	@echo "    IMPORTED_LOCATION \"$(PREFIX)/lib/libssl.a\"" >> $@
	@echo "    INTERFACE_INCLUDE_DIRECTORIES \"$(PREFIX)/include\"" >> $@
	@echo "    INTERFACE_LINK_LIBRARIES OpenSSL::Crypto)" >> $@
	@echo "endif()" >> $@
	@echo "set(OPENSSL_FOUND TRUE)" >> $@
	@echo "set(Boost_USE_STATIC_LIBS ON)" >> $@
	@echo "set(Boost_USE_STATIC_RUNTIME OFF)" >> $@
	@echo "set(LEVELDB_ROOT \"$(PREFIX)\")" >> $@
	@echo "set(LIBOQS_ROOT \"$(PREFIX)\")" >> $@
	@echo "set(MINISKETCH_ROOT \"$(PREFIX)\")" >> $@
	@echo "set(RANDOMX_ROOT \"$(PREFIX)\")" >> $@
	@echo "set(RANDOMX_LIB \"$(PREFIX)/lib/librandomx.a\")" >> $@
	@echo "set(RANDOMX_INCLUDE \"$(PREFIX)/include\")" >> $@
	@echo "set(RANDOMX_FOUND TRUE)" >> $@
	@echo "" >> $@
	@echo "# Search paths" >> $@
	@echo "set(CMAKE_FIND_ROOT_PATH_MODE_PROGRAM NEVER)" >> $@
	@echo "set(CMAKE_FIND_ROOT_PATH_MODE_LIBRARY ONLY)" >> $@
	@echo "set(CMAKE_FIND_ROOT_PATH_MODE_INCLUDE ONLY)" >> $@
	@echo "set(CMAKE_FIND_ROOT_PATH_MODE_PACKAGE ONLY)" >> $@
	@echo "" >> $@
	@echo "# Static C++ runtime for portable binaries (Linux only)" >> $@
	@echo "if(CMAKE_SYSTEM_NAME STREQUAL \"Linux\")" >> $@
	@echo "  set(CMAKE_EXE_LINKER_FLAGS \"\$${CMAKE_EXE_LINKER_FLAGS} -static-libgcc -static-libstdc++\")" >> $@
	@echo "endif()" >> $@
	@echo "" >> $@
	@echo "# Snappy for LevelDB compression" >> $@
	@echo "set(Snappy_DIR \"$(PREFIX)/lib/cmake/Snappy\")" >> $@
	@echo "set(SNAPPY_ROOT \"$(PREFIX)\")" >> $@
	@echo "Toolchain generated: $@"

# Download all sources
download: $(foreach pkg,$(PACKAGES),$(SOURCES_DIR)/$($(pkg)_file_name))

# Clean build artifacts (keep sources and cache)
clean:
	rm -rf $(BUILD_DIR) $(STAGING_DIR)
	rm -f $(PREFIX)/toolchain.cmake
	rm -f $(PREFIX)/.stamp_*

# Deep clean (remove everything including sources)
distclean: clean
	rm -rf $(SOURCES_DIR) $(BASE_CACHE) $(PREFIX)

# Print configuration
info:
	@echo "Build:   $(BUILD)"
	@echo "Host:    $(HOST)"
	@echo "Prefix:  $(PREFIX)"
	@echo "Jobs:    $(JOBS)"
	@echo "Packages: $(PACKAGES)"

# Generic download rule
$(SOURCES_DIR)/%:
	@mkdir -p $(SOURCES_DIR)
	@echo "Downloading $*..."
	@curl -L -o $@ $(call get_download_url,$*)
	@echo "Verifying checksum..."
	@echo "$(call get_sha256,$*)  $@" | sha256sum -c -

# Helper to get download URL from filename (strip whitespace from foreach)
define get_download_url
$(strip $(foreach pkg,$(PACKAGES),$(if $(filter $($(pkg)_file_name),$1),$($(pkg)_download_path)/$($(pkg)_file_name))))
endef

# Helper to get SHA256 from filename (strip whitespace from foreach)
define get_sha256
$(strip $(foreach pkg,$(PACKAGES),$(if $(filter $($(pkg)_file_name),$1),$($(pkg)_sha256_hash))))
endef
