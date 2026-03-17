# liboqs package definition
# Provides: Post-quantum cryptography (ML-DSA-87, ML-KEM-1024)

liboqs_version := 0.15.0
liboqs_download_path := https://github.com/open-quantum-safe/liboqs/archive/refs/tags
liboqs_file_name := $(liboqs_version).tar.gz
liboqs_sha256_hash := 3983f7cd1247f37fb76a040e6fd684894d44a84cecdcfbdb90559b3216684b5c

liboqs_dependencies := openssl

# Only build required algorithms to reduce binary size
LIBOQS_ALGS := ML-DSA-87,ML-KEM-1024,SHA3

$(PREFIX)/.stamp_liboqs: $(SOURCES_DIR)/$(liboqs_file_name) $(PREFIX)/.stamp_openssl
	@echo "========================================"
	@echo "Building liboqs $(liboqs_version)"
	@echo "========================================"
	@mkdir -p $(BUILD_DIR)/liboqs
	@cd $(BUILD_DIR)/liboqs && \
		tar xzf $(SOURCES_DIR)/$(liboqs_file_name) --strip-components=1
	@mkdir -p $(BUILD_DIR)/liboqs/build
	@cd $(BUILD_DIR)/liboqs/build && \
		cmake .. \
			-DCMAKE_INSTALL_PREFIX=$(PREFIX) \
			-DCMAKE_BUILD_TYPE=Release \
			-DBUILD_SHARED_LIBS=OFF \
			-DOQS_BUILD_ONLY_LIB=ON \
			-DOQS_USE_OPENSSL=ON \
			-DOPENSSL_ROOT_DIR=$(PREFIX) \
			-DOQS_MINIMAL_BUILD="$(LIBOQS_ALGS)" \
			-DOQS_DIST_BUILD=OFF
	@cd $(BUILD_DIR)/liboqs/build && \
		$(MAKE) -j$(JOBS) && \
		$(MAKE) install
	@touch $@
	@echo "liboqs $(liboqs_version) installed to $(PREFIX)"
