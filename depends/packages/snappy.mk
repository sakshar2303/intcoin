# Snappy package definition
# Provides: Fast compression (used by LevelDB)

snappy_version := 1.2.1
snappy_download_path := https://github.com/google/snappy/archive/refs/tags
snappy_file_name := $(snappy_version).tar.gz
snappy_sha256_hash := 736aeb64d86566d2236ddffa2865ee5d7a82d26c9016b36218fcc27ea4f09f86

snappy_dependencies :=

$(PREFIX)/.stamp_snappy: $(SOURCES_DIR)/$(snappy_file_name)
	@echo "========================================"
	@echo "Building Snappy $(snappy_version)"
	@echo "========================================"
	@mkdir -p $(BUILD_DIR)/snappy
	@cd $(BUILD_DIR)/snappy && \
		tar xzf $(SOURCES_DIR)/$(snappy_file_name) --strip-components=1
	@mkdir -p $(BUILD_DIR)/snappy/build
	@cd $(BUILD_DIR)/snappy/build && \
		cmake .. \
			-DCMAKE_INSTALL_PREFIX=$(PREFIX) \
			-DCMAKE_BUILD_TYPE=Release \
			-DCMAKE_POLICY_VERSION_MINIMUM=3.5 \
			-DBUILD_SHARED_LIBS=OFF \
			-DSNAPPY_BUILD_TESTS=OFF \
			-DSNAPPY_BUILD_BENCHMARKS=OFF \
			-DSNAPPY_INSTALL=ON
	@cd $(BUILD_DIR)/snappy/build && \
		$(MAKE) -j$(JOBS) && \
		$(MAKE) install
	@touch $@
	@echo "Snappy $(snappy_version) installed to $(PREFIX)"
