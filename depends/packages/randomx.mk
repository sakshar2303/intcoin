# RandomX package definition
# Provides: ASIC-resistant proof-of-work algorithm

randomx_version := 1.2.1
randomx_download_path := https://github.com/tevador/RandomX/archive/refs/tags
randomx_file_name := v$(randomx_version).tar.gz
randomx_sha256_hash := 2e6dd3bed96479332c4c8e4cab2505699ade418a07797f64ee0d4fa394555032

randomx_dependencies :=

$(PREFIX)/.stamp_randomx: $(SOURCES_DIR)/randomx-$(randomx_version).tar.gz
	@echo "========================================"
	@echo "Building RandomX $(randomx_version)"
	@echo "========================================"
	@mkdir -p $(BUILD_DIR)/randomx
	@cd $(BUILD_DIR)/randomx && \
		tar xzf $(SOURCES_DIR)/randomx-$(randomx_version).tar.gz --strip-components=1
	@mkdir -p $(BUILD_DIR)/randomx/build
	@cd $(BUILD_DIR)/randomx/build && \
		cmake .. \
			-DCMAKE_INSTALL_PREFIX=$(PREFIX) \
			-DCMAKE_BUILD_TYPE=Release \
			-DARCH=native
	@cd $(BUILD_DIR)/randomx/build && \
		$(MAKE) -j$(JOBS) && \
		$(MAKE) install
	@touch $@
	@echo "RandomX $(randomx_version) installed to $(PREFIX)"

# Download rule
$(SOURCES_DIR)/randomx-$(randomx_version).tar.gz:
	@mkdir -p $(SOURCES_DIR)
	@echo "Downloading RandomX $(randomx_version)..."
	@curl -L -o $@ $(randomx_download_path)/$(randomx_file_name)
	@echo "$(randomx_sha256_hash)  $@" | shasum -a 256 -c -
