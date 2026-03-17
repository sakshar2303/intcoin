# LevelDB package definition
# Provides: Blockchain storage

leveldb_version := 1.23
leveldb_download_path := https://github.com/google/leveldb/archive/refs/tags
leveldb_file_name := $(leveldb_version).tar.gz
leveldb_sha256_hash := 9a37f8a6174f09bd622bc723b55881dc541cd50747cbd08831c2a82d620f6d76

leveldb_dependencies := snappy

$(PREFIX)/.stamp_leveldb: $(SOURCES_DIR)/$(leveldb_file_name) $(PREFIX)/.stamp_snappy
	@echo "========================================"
	@echo "Building LevelDB $(leveldb_version)"
	@echo "========================================"
	@mkdir -p $(BUILD_DIR)/leveldb
	@cd $(BUILD_DIR)/leveldb && \
		tar xzf $(SOURCES_DIR)/$(leveldb_file_name) --strip-components=1
	@mkdir -p $(BUILD_DIR)/leveldb/build
	@cd $(BUILD_DIR)/leveldb/build && \
		cmake .. \
			-DCMAKE_INSTALL_PREFIX=$(PREFIX) \
			-DCMAKE_PREFIX_PATH=$(PREFIX) \
			-DCMAKE_BUILD_TYPE=Release \
			-DBUILD_SHARED_LIBS=OFF \
			-DLEVELDB_BUILD_TESTS=OFF \
			-DLEVELDB_BUILD_BENCHMARKS=OFF
	@cd $(BUILD_DIR)/leveldb/build && \
		$(MAKE) -j$(JOBS) && \
		$(MAKE) install
	@touch $@
	@echo "LevelDB $(leveldb_version) installed to $(PREFIX)"
