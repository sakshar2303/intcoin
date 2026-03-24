# ZLIB package definition
# Provides: Compression library (used by Lightning gossip protocol)

zlib_version := 1.3.1
zlib_download_path := https://github.com/madler/zlib/releases/download/v$(zlib_version)
zlib_file_name := zlib-$(zlib_version).tar.gz
zlib_sha256_hash := 9a93b2b7dfdac77ceba5a558a580e74667dd6fede4585b91eefb60f03b72df23

zlib_dependencies :=

$(PREFIX)/.stamp_zlib: $(SOURCES_DIR)/$(zlib_file_name)
	@echo "========================================"
	@echo "Building ZLIB $(zlib_version)"
	@echo "========================================"
	@mkdir -p $(BUILD_DIR)/zlib
	@cd $(BUILD_DIR)/zlib && \
		tar xzf $(SOURCES_DIR)/$(zlib_file_name) --strip-components=1
	@cd $(BUILD_DIR)/zlib && \
		CFLAGS="$(CFLAGS)" \
		./configure \
			--prefix=$(PREFIX) \
			--static
	@cd $(BUILD_DIR)/zlib && \
		$(MAKE) -j$(JOBS) && \
		$(MAKE) install
	@touch $@
	@echo "ZLIB $(zlib_version) installed to $(PREFIX)"
