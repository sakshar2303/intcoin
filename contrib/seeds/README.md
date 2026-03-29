# Seed Node Generation Pipeline

Tools for discovering reachable INTcoin nodes and generating hardcoded seed
lists for `src/net/params.cpp`.

## Overview

The pipeline has two stages:

1. **makeseeds.py** -- Crawls the network to find reachable nodes.
2. **generate-seeds.py** -- Converts the crawl results into C++ code.

## Usage

### Step 1: Discover reachable nodes

```bash
# Crawl mainnet (default)
python3 makeseeds.py

# Crawl testnet
python3 makeseeds.py --network testnet

# Crawl signet
python3 makeseeds.py --network signet

# Custom timeout and output
python3 makeseeds.py --timeout 10 --output mainnet_nodes.json
```

This resolves DNS seeds, loads the matching `nodes_*.txt` file, and tests
TCP connectivity to every candidate. Results are written to `nodes.json`
(or the path given by `--output`).

### Step 2: Generate C++ code

```bash
# Generate from default nodes.json
python3 generate-seeds.py

# Generate from a specific file
python3 generate-seeds.py mainnet_nodes.json

# Override network label
python3 generate-seeds.py --network testnet testnet_nodes.json
```

The script prints `CService` constructor calls to stdout. Paste the output
into the appropriate section of `src/net/params.cpp`.

## Node list files

Static seed lists are stored in plain text:

- `nodes_main.txt` -- Mainnet seeds
- `nodes_test.txt` -- Testnet seeds
- `nodes_signet.txt` -- Signet seeds

Format: one `ip:port` per line. Lines starting with `#` are comments.
These files are always included in the crawl alongside DNS-resolved
addresses.

## Recommended workflow

Run the pipeline periodically (e.g. monthly) to keep the hardcoded seed
list current:

```bash
cd contrib/seeds
python3 makeseeds.py --network mainnet --output nodes_mainnet.json
python3 generate-seeds.py nodes_mainnet.json > /tmp/seeds_main.cpp

python3 makeseeds.py --network testnet --output nodes_testnet.json
python3 generate-seeds.py nodes_testnet.json > /tmp/seeds_test.cpp
```

Then review and update `src/net/params.cpp` with the generated code.
