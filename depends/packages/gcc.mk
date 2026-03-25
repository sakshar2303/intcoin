# GCC package definition
# Provides: C++23/C23 compiler (GCC 15+)
# Note: Only needed if system GCC is < 15.0

gcc_version := 15.1.0
gcc_download_path := https://ftp.gnu.org/gnu/gcc/gcc-$(gcc_version)
gcc_file_name := gcc-$(gcc_version).tar.xz
gcc_sha256_hash := e2b09ec21660f01fecffb715e0120265216943f038d0e48a9868713e54f06cea

# GCC requires GMP, MPFR, MPC
gcc_dependencies := gmp mpfr mpc

# GMP (GNU Multiple Precision Arithmetic Library)
gmp_version := 6.3.0
gmp_download_path := https://ftp.gnu.org/gnu/gmp
gmp_file_name := gmp-$(gmp_version).tar.xz
gmp_sha256_hash := a3c2b80201b89e68616f4ad30bc66aee4927c3ce50e33929ca819d5c43538898

# MPFR (Multiple Precision Floating-Point Reliable Library)
mpfr_version := 4.2.1
mpfr_download_path := https://ftp.gnu.org/gnu/mpfr
mpfr_file_name := mpfr-$(mpfr_version).tar.xz
mpfr_sha256_hash := 277807353a6726978996945af13e52829e3abd7a9a5b7fb2793894e18f1fcbb2

# MPC (Multiple Precision Complex Library)
mpc_version := 1.3.1
mpc_download_path := https://ftp.gnu.org/gnu/mpc
mpc_file_name := mpc-$(mpc_version).tar.gz
mpc_sha256_hash := ab642492f5cf882b74aa0cb730cd410a81edcdbec895183ce930e706c1c759b8

# Build GMP
$(PREFIX)/.stamp_gmp: $(SOURCES_DIR)/$(gmp_file_name)
	@echo "========================================"
	@echo "Building GMP $(gmp_version)"
	@echo "========================================"
	@mkdir -p $(BUILD_DIR)/gmp
	@cd $(BUILD_DIR)/gmp && \
		tar xJf $(SOURCES_DIR)/$(gmp_file_name) --strip-components=1
	@cd $(BUILD_DIR)/gmp && \
		./configure \
			--prefix=$(PREFIX) \
			--enable-static \
			--disable-shared
	@cd $(BUILD_DIR)/gmp && $(MAKE) -j$(JOBS)
	@cd $(BUILD_DIR)/gmp && $(MAKE) install
	@touch $@
	@echo "GMP $(gmp_version) installed to $(PREFIX)"

# Build MPFR (depends on GMP)
$(PREFIX)/.stamp_mpfr: $(PREFIX)/.stamp_gmp $(SOURCES_DIR)/$(mpfr_file_name)
	@echo "========================================"
	@echo "Building MPFR $(mpfr_version)"
	@echo "========================================"
	@mkdir -p $(BUILD_DIR)/mpfr
	@cd $(BUILD_DIR)/mpfr && \
		tar xJf $(SOURCES_DIR)/$(mpfr_file_name) --strip-components=1
	@cd $(BUILD_DIR)/mpfr && \
		./configure \
			--prefix=$(PREFIX) \
			--with-gmp=$(PREFIX) \
			--enable-static \
			--disable-shared
	@cd $(BUILD_DIR)/mpfr && $(MAKE) -j$(JOBS)
	@cd $(BUILD_DIR)/mpfr && $(MAKE) install
	@touch $@
	@echo "MPFR $(mpfr_version) installed to $(PREFIX)"

# Build MPC (depends on GMP and MPFR)
$(PREFIX)/.stamp_mpc: $(PREFIX)/.stamp_gmp $(PREFIX)/.stamp_mpfr $(SOURCES_DIR)/$(mpc_file_name)
	@echo "========================================"
	@echo "Building MPC $(mpc_version)"
	@echo "========================================"
	@mkdir -p $(BUILD_DIR)/mpc
	@cd $(BUILD_DIR)/mpc && \
		tar xzf $(SOURCES_DIR)/$(mpc_file_name) --strip-components=1
	@cd $(BUILD_DIR)/mpc && \
		./configure \
			--prefix=$(PREFIX) \
			--with-gmp=$(PREFIX) \
			--with-mpfr=$(PREFIX) \
			--enable-static \
			--disable-shared
	@cd $(BUILD_DIR)/mpc && $(MAKE) -j$(JOBS)
	@cd $(BUILD_DIR)/mpc && $(MAKE) install
	@touch $@
	@echo "MPC $(mpc_version) installed to $(PREFIX)"

# Build GCC (depends on GMP, MPFR, MPC)
$(PREFIX)/.stamp_gcc: $(PREFIX)/.stamp_gmp $(PREFIX)/.stamp_mpfr $(PREFIX)/.stamp_mpc $(SOURCES_DIR)/$(gcc_file_name)
	@echo "========================================"
	@echo "Building GCC $(gcc_version)"
	@echo "This will take 30-60 minutes..."
	@echo "========================================"
	@mkdir -p $(BUILD_DIR)/gcc
	@cd $(BUILD_DIR)/gcc && \
		tar xJf $(SOURCES_DIR)/$(gcc_file_name) --strip-components=1
	@mkdir -p $(BUILD_DIR)/gcc-build
	@cd $(BUILD_DIR)/gcc-build && \
		../gcc/configure \
			--prefix=$(PREFIX) \
			--with-gmp=$(PREFIX) \
			--with-mpfr=$(PREFIX) \
			--with-mpc=$(PREFIX) \
			--enable-languages=c,c++ \
			--enable-threads=posix \
			--enable-checking=release \
			--enable-default-pie \
			--enable-default-ssp \
			--disable-multilib \
			--disable-bootstrap \
			--disable-libsanitizer \
			--disable-nls
	@cd $(BUILD_DIR)/gcc-build && $(MAKE) -j$(JOBS)
	@cd $(BUILD_DIR)/gcc-build && $(MAKE) install
	@touch $@
	@echo "========================================"
	@echo "GCC $(gcc_version) installed to $(PREFIX)"
	@echo "Add to PATH: export PATH=$(PREFIX)/bin:\$$PATH"
	@echo "========================================"
