# Reproducible Builds

INTcoin uses GNU Guix for deterministic, reproducible builds. This ensures
that anyone can independently verify that the distributed binaries were
built from the published source code.

## Prerequisites

- GNU Guix (https://guix.gnu.org/manual/en/html_node/Installation.html)
- At least 50 GB free disk space
- Internet connection (first build downloads all dependencies)

## Building

```bash
# From repository root
./contrib/guix/guix-build

# Output in guix-build-<commit>/output/
```

## Verifying

```bash
# Build and create attestation
./contrib/guix/guix-attest

# Compare attestations from different builders
./contrib/guix/guix-verify
```

## Supported Platforms

- Linux x86_64
- Linux aarch64
- Windows x86_64 (cross-compiled)
- macOS x86_64 (cross-compiled)
- macOS aarch64 (cross-compiled)
