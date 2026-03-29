# Boost package definition
# Provides: Unit testing, program options

boost_version := 1.90.0
boost_version_underscore := $(subst .,_,$(boost_version))
# Primary: archives.boost.io (official Boost archive)
# Backup: https://github.com/boostorg/boost/releases/download/boost-$(boost_version)/boost-$(boost_version)-b2-nodocs.tar.gz
boost_download_path := https://archives.boost.io/release/$(boost_version)/source
boost_file_name := boost_$(boost_version_underscore).tar.gz
boost_sha256_hash := 5e93d582aff26868d581a52ae78c7d8edf3f3064742c6e77901a1f18a437eea9

boost_dependencies :=

# Only build required Boost libraries
BOOST_LIBS := filesystem,system,thread,program_options,test

$(PREFIX)/.stamp_boost: $(SOURCES_DIR)/$(boost_file_name)
	@echo "========================================"
	@echo "Building Boost $(boost_version)"
	@echo "========================================"
	@mkdir -p $(BUILD_DIR)/boost
	@cd $(BUILD_DIR)/boost && \
		tar xzf $(SOURCES_DIR)/$(boost_file_name) --strip-components=1
	@cd $(BUILD_DIR)/boost && \
		./bootstrap.sh \
			--prefix=$(PREFIX) \
			--with-libraries=$(BOOST_LIBS)
	@cd $(BUILD_DIR)/boost && \
		./b2 -j$(JOBS) \
			--prefix=$(PREFIX) \
			link=static \
			runtime-link=shared \
			variant=release \
			threading=multi \
			install
	@touch $@
	@echo "Boost $(boost_version) installed to $(PREFIX)"
