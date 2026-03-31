# OpenSSL package definition
# Provides: SHA3, random bytes, TLS

openssl_version := 3.6.1
openssl_download_path := https://www.openssl.org/source
openssl_file_name := openssl-$(openssl_version).tar.gz
openssl_sha256_hash := b1bfedcd5b289ff22aee87c9d600f515767ebf45f77168cb6d64f231f518a82e

openssl_dependencies :=

# Platform detection for OpenSSL Configure
# HOST format: <arch>-<vendor>-<os> or <arch>-<os>-<abi>
define openssl_target
$(if $(findstring mingw,$(HOST)),mingw64,\
$(if $(findstring darwin,$(HOST)),$(if $(findstring aarch64,$(HOST)),darwin64-arm64-cc,darwin64-x86_64-cc),\
$(if $(findstring freebsd,$(HOST)),BSD-x86_64,\
$(if $(findstring aarch64,$(HOST)),linux-aarch64,linux-x86_64))))
endef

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
			$(openssl_target)
	@cd $(BUILD_DIR)/openssl && \
		$(MAKE) -j$(JOBS) && \
		$(MAKE) install_sw install_ssldirs install_dev
	@touch $@
	@echo "OpenSSL $(openssl_version) installed to $(PREFIX)"
