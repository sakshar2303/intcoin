// Copyright (c) 2024-2026 The INTcoin Core developers
// Distributed under the MIT software license, see the accompanying
// file COPYING or http://opensource.org/licenses/MIT.

#include <test/fuzz/fuzz.h>

#include <crypto/crypto.h>

#include <map>
#include <vector>

namespace fuzz {

// ============================================================================
// Target Registry
// ============================================================================

static std::vector<FuzzTargetEntry>& GetTargetRegistry() {
    static std::vector<FuzzTargetEntry> registry;
    return registry;
}

FuzzTargetRegistrar::FuzzTargetRegistrar(const std::string& name, FuzzTarget target) {
    GetTargetRegistry().push_back({name, target});
}

const std::vector<FuzzTargetEntry>& GetFuzzTargets() {
    return GetTargetRegistry();
}

bool RunFuzzTarget(const std::string& name, std::span<const uint8_t> data) {
    for (const auto& entry : GetTargetRegistry()) {
        if (entry.name == name) {
            FuzzedDataProvider fdp(data);
            entry.target(fdp);
            return true;
        }
    }
    return false;
}

// ============================================================================
// Initialization
// ============================================================================

static bool s_initialized = false;

void InitializeFuzzing() {
    if (s_initialized) return;

    // Initialize crypto subsystem
    crypto::Initialize();

    s_initialized = true;
}

void ShutdownFuzzing() {
    if (!s_initialized) return;

    crypto::Shutdown();

    s_initialized = false;
}

} // namespace fuzz

// ============================================================================
// libFuzzer Entry Point
// ============================================================================

#ifdef ENABLE_LIBFUZZER

extern "C" int LLVMFuzzerInitialize(int* argc, char*** argv) {
    (void)argc;
    (void)argv;
    fuzz::InitializeFuzzing();
    return 0;
}

// The actual target is selected via environment variable or command line
static std::string s_fuzz_target;

extern "C" int LLVMFuzzerTestOneInput(const uint8_t* data, size_t size) {
    if (s_fuzz_target.empty()) {
        // Default to first registered target
        const auto& targets = fuzz::GetFuzzTargets();
        if (!targets.empty()) {
            s_fuzz_target = targets[0].name;
        } else {
            return 0;
        }
    }

    fuzz::RunFuzzTarget(s_fuzz_target, std::span<const uint8_t>(data, size));
    return 0;
}

#endif // ENABLE_LIBFUZZER
