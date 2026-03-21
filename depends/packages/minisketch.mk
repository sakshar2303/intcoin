# minisketch package definition
# Provides: BCH-based set reconciliation for BIP 330 Erlay

minisketch_version := d1bd01e
minisketch_download_path := https://github.com/sipa/minisketch/archive
minisketch_file_name := d1bd01e189e745cd1828707e0a7004b6a6909650.tar.gz
minisketch_sha256_hash := 9eba5e38b2efe8421077377ae64b84a6ca700365b7544cd2d4ae2e7b54844616

minisketch_dependencies :=

# Build minisketch library
$(PREFIX)/.stamp_minisketch: $(SOURCES_DIR)/$(minisketch_file_name)
	@echo "========================================"
	@echo "Building minisketch $(minisketch_version)"
	@echo "========================================"
	@mkdir -p $(BUILD_DIR)/minisketch
	@cd $(BUILD_DIR)/minisketch && \
		tar xzf $(SOURCES_DIR)/$(minisketch_file_name) --strip-components=1
	@mkdir -p $(BUILD_DIR)/minisketch/build
	@cd $(BUILD_DIR)/minisketch/build && \
		cmake .. \
			-DCMAKE_INSTALL_PREFIX=$(PREFIX) \
			-DCMAKE_BUILD_TYPE=Release \
			-DBUILD_SHARED_LIBS=OFF \
			-DMINISKETCH_BUILD_TESTS=OFF \
			-DMINISKETCH_BUILD_BENCHMARK=OFF
	@cd $(BUILD_DIR)/minisketch/build && \
		$(MAKE) -j$(JOBS) && \
		$(MAKE) install
	@touch $@
	@echo "minisketch $(minisketch_version) installed to $(PREFIX)"
