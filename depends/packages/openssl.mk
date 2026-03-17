# OpenSSL package definition
# Provides: SHA3, random bytes, TLS

openssl_version := 3.3.2
openssl_download_path := https://www.openssl.org/source
openssl_file_name := openssl-$(openssl_version).tar.gz
openssl_sha256_hash := 2e8a40b01979afe8be0bbfb3de5dc1c6709fedb46d6c89c10da114ab5fc3d281

openssl_dependencies :=

# Stamp file indicates package is installed
$(PREFIX)/.stamp_openssl: $(SOURCES_DIR)/$(openssl_file_name)
	@echo "========================================"
	@echo "Building OpenSSL $(openssl_version)"
	@echo "========================================"
	@mkdir -p $(BUILD_DIR)/openssl
	@cd $(BUILD_DIR)/openssl && \
		tar xzf $(SOURCES_DIR)/$(openssl_file_name) --strip-components=1
	@cd $(BUILD_DIR)/openssl && \
		./Configure \
			--prefix=$(PREFIX) \
			--openssldir=$(PREFIX)/ssl \
			--libdir=lib \
			no-shared \
			no-dso \
			no-tests \
			no-legacy \
			no-zlib \
			no-comp \
			$(if $(findstring darwin,$(HOST)),darwin64-x86_64-cc,linux-x86_64)
	@cd $(BUILD_DIR)/openssl && \
		$(MAKE) -j$(JOBS) && \
		$(MAKE) install_sw install_ssldirs install_dev
	@touch $@
	@echo "OpenSSL $(openssl_version) installed to $(PREFIX)"
