// Stub for Qt resource zstd feature check.
// Required when statically linking Qt6 with zstd-compressed resources.
// Qt's rcc generates code that calls this function to verify zstd support.

extern "C" bool qResourceFeatureZstd() {
    return true;
}
