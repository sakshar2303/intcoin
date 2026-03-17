# INTcoin - Linux Installation Guide

**Version**: 1.6.0
**Platform**: Linux (Debian, Ubuntu, Fedora, Arch, etc.)
**Last Updated**: March 17, 2026

---

## Table of Contents

1. [System Requirements](#system-requirements)
2. [Quick Start](#quick-start)
3. [Building from Source](#building-from-source)
4. [WSL (Windows Subsystem for Linux)](#wsl-windows-subsystem-for-linux)
5. [Post-Installation Setup](#post-installation-setup)
6. [Running INTcoin](#running-intcoin)
7. [Troubleshooting](#troubleshooting)

---

## System Requirements

### Minimum Requirements
- **OS**: Linux kernel 5.4+ (Ubuntu 20.04+, Debian 11+, Fedora 35+)
- **CPU**: 64-bit processor (x86_64 or ARM64)
- **RAM**: 4 GB minimum (8 GB recommended for mining)
- **Disk**: 10GB for pruned node, 500GB for full node
- **Network**: Broadband internet connection

### Recommended Requirements
- **OS**: Linux kernel 6.0+
- **CPU**: 4+ cores
- **RAM**: 8GB+
- **Disk**: 1TB SSD
- **Network**: Unmetered connection

---

## Quick Start

INTcoin uses a Bitcoin-style `depends` system that builds all dependencies from source for reproducible, statically-linked binaries.

```bash
# Install build tools
sudo apt install -y build-essential cmake git curl autoconf automake libtool

# Clone repository
git clone https://github.com/INT-devs/intcoin.git
cd intcoin

# Build dependencies (~20-40 minutes first time)
cd depends
make -j$(nproc)
cd ..

# Build INTcoin
cmake -B build --toolchain depends/$(depends/config.guess)/toolchain.cmake
cmake --build build -j$(nproc)

# Run tests
./build/bin/test_intcoin
```

**First build**: Dependencies are downloaded and compiled (~20-40 minutes).
**Subsequent builds**: Dependencies are cached in `depends/<host>/` (fast).

---

## Building from Source

### 1. Install Build Tools

#### Debian / Ubuntu

```bash
sudo apt update
sudo apt install -y build-essential cmake git curl autoconf automake libtool

# Optional: Qt6 for GUI wallet
sudo apt install -y qt6-base-dev qt6-tools-dev libqt6charts6-dev
```

#### Fedora / RHEL / CentOS

```bash
sudo dnf install -y gcc-c++ cmake make git curl autoconf automake libtool

# Optional: Qt6 for GUI wallet
sudo dnf install -y qt6-qtbase-devel qt6-qttools-devel
```

#### Arch Linux

```bash
sudo pacman -S base-devel cmake git curl

# Optional: Qt6 for GUI wallet
sudo pacman -S qt6-base qt6-tools
```

### 2. Clone Repository

```bash
git clone https://github.com/INT-devs/intcoin.git
cd intcoin
```

### 3. Build Dependencies

The `depends` system builds all dependencies from source with reproducible builds:

```bash
cd depends
make -j$(nproc)
cd ..
```

This builds OpenSSL, Boost, LevelDB, Snappy, and liboqs into `depends/<host>/`.

### 4. Build INTcoin

```bash
# Configure with depends toolchain
cmake -B build --toolchain depends/$(depends/config.guess)/toolchain.cmake

# Build
cmake --build build -j$(nproc)

# Run tests
./build/bin/test_intcoin
```

### Build Options

```bash
# Debug build
cmake -B build --toolchain depends/$(depends/config.guess)/toolchain.cmake \
    -DCMAKE_BUILD_TYPE=Debug

# With Qt6 GUI wallet
cmake -B build --toolchain depends/$(depends/config.guess)/toolchain.cmake \
    -DBUILD_WALLET_QT=ON

# View all build binaries
ls -lh build/bin/
```

### 4. Install

```bash
# Install system-wide
sudo cmake --install .

# Or install to custom location
cmake --install . --prefix=$HOME/.local

# Verify installation
intcoin --version
intcoind --version
intcoin-cli --version
```

### Build Options

```bash
# Minimal build (daemon only)
cmake .. -DBUILD_QT_WALLET=OFF -DBUILD_TESTS=OFF

# With Lightning Network
cmake .. -DBUILD_LIGHTNING=ON

# With Tor support
cmake .. -DBUILD_TOR=ON

# With I2P support
cmake .. -DBUILD_I2P=ON

# Debug build
cmake .. -DCMAKE_BUILD_TYPE=Debug

# View all options
cmake .. -LAH
```

---

## WSL (Windows Subsystem for Linux)

INTcoin can be built and run on Windows using WSL2. This section covers WSL-specific requirements and considerations.

### Requirements

- **WSL2 required** (WSL1 is not supported due to limited syscall support for RandomX)
- **Windows 10 version 2004+** or **Windows 11**
- **Ubuntu 22.04 or 24.04** recommended as WSL distribution

### Check WSL Version

```bash
# In PowerShell (Windows)
wsl --list --verbose

# Should show VERSION 2 for your distribution
# If using WSL1, upgrade with:
wsl --set-version Ubuntu 2
```

### WSL2 Setup

**Option 1: Automated Setup (Recommended)**

Use the provided PowerShell script to set up WSL2 with all required configuration:

```powershell
# In PowerShell (Administrator)
git clone https://github.com/INT-devs/intcoin.git
cd intcoin
.\scripts\setup-wsl.ps1
```

The script automatically:
- Installs/enables WSL2
- Installs Ubuntu 24.04
- Configures memory limits (`.wslconfig`)
- Sets up Windows Firewall rules for P2P (port 2210)
- Configures port forwarding from Windows to WSL
- Creates `update-wsl-portproxy.ps1` helper script

**Option 2: Manual Setup**

```powershell
# In PowerShell (Administrator) - Install WSL2 with Ubuntu
wsl --install -d Ubuntu-24.04

# Or upgrade existing WSL1 to WSL2
wsl --set-version Ubuntu 2
```

### Install Dependencies (WSL2 Ubuntu)

Follow the standard build process using the depends system:

```bash
# Install build tools
sudo apt install -y build-essential cmake git curl autoconf automake libtool

# Clone and build
git clone https://github.com/INT-devs/intcoin.git
cd intcoin

# Build dependencies
cd depends
make -j$(nproc)
cd ..

# Build INTcoin
cmake -B build --toolchain depends/$(depends/config.guess)/toolchain.cmake
cmake --build build -j$(nproc)
```

### GUI Support (Qt Wallet)

#### Windows 11 (WSLg - Built-in)

Windows 11 includes WSLg which provides native GUI support. The Qt wallet works out of the box:

```bash
# Just run the wallet
intcoin-qt
```

#### Windows 10 (X Server Required)

Windows 10 requires an X server for GUI applications:

1. **Install VcXsrv** (free) or **X410** (paid, Microsoft Store)

2. **Configure X Server** (VcXsrv):
   - Launch XLaunch
   - Select "Multiple windows"
   - Select "Start no client"
   - Check "Disable access control"

3. **Set DISPLAY variable** in WSL:
```bash
# Add to ~/.bashrc
export DISPLAY=$(cat /etc/resolv.conf | grep nameserver | awk '{print $2}'):0.0
export LIBGL_ALWAYS_INDIRECT=1

# Reload
source ~/.bashrc
```

4. **Run Qt wallet**:
```bash
intcoin-qt
```

### Networking Considerations

WSL2 uses a virtual network adapter with NAT. For P2P connections:

#### Allow Inbound P2P Connections

```powershell
# In PowerShell (Administrator) - Add Windows Firewall rule
netsh advfirewall firewall add rule name="INTcoin P2P" dir=in action=allow protocol=tcp localport=2210

# Port forwarding from Windows to WSL2
netsh interface portproxy add v4tov4 listenport=2210 listenaddress=0.0.0.0 connectport=2210 connectaddress=$(wsl hostname -I | awk '{print $1}')
```

**Note**: The WSL2 IP address changes on restart. You may need to update the port proxy rule after rebooting.

#### RPC Access

RPC (port 2211) works locally without extra configuration:

```bash
# From WSL
intcoin-cli getblockchaininfo

# From Windows (if needed)
# Add to intcoin.conf: rpcallowip=172.16.0.0/12
```

### Performance Optimization

#### Use Linux Filesystem

**Important**: Store blockchain data on the Linux filesystem, not Windows mounts:

```bash
# Good (fast)
~/.intcoin/

# Bad (slow, permission issues)
/mnt/c/Users/YourName/.intcoin/
```

#### Configure WSL2 Memory

WSL2 may use too much memory. Create `%USERPROFILE%\.wslconfig`:

```ini
[wsl2]
memory=8GB
processors=4
swap=4GB
```

Then restart WSL:
```powershell
wsl --shutdown
```

### WSL-Specific Troubleshooting

#### Issue: "Cannot allocate memory" during RandomX init

**Solution**: Increase WSL2 memory limit in `.wslconfig` (see above)

#### Issue: GUI doesn't appear (Windows 10)

**Solution**:
```bash
# Check DISPLAY is set
echo $DISPLAY

# Should show something like: 172.x.x.x:0.0
# If empty, add the export lines to ~/.bashrc
```

#### Issue: Slow file access

**Solution**: Move data to Linux filesystem:
```bash
# Move from Windows mount to Linux home
mv /mnt/c/Users/YourName/.intcoin ~/.intcoin
```

#### Issue: P2P connections not working

**Solution**: If you used the setup script, run the helper script after restart:
```powershell
.\scripts\update-wsl-portproxy.ps1
```

For manual setup, check Windows Firewall and port forwarding:
```powershell
# Verify firewall rule exists
netsh advfirewall firewall show rule name="INTcoin P2P"

# Update port proxy with current WSL IP
$wslIp = (wsl hostname -I).Trim().Split()[0]
netsh interface portproxy delete v4tov4 listenport=2210 listenaddress=0.0.0.0
netsh interface portproxy add v4tov4 listenport=2210 listenaddress=0.0.0.0 connectport=2210 connectaddress=$wslIp
```

---

## Post-Installation Setup

### 1. Create Configuration File

```bash
# Create data directory
mkdir -p ~/.intcoin

# Create configuration file
cat > ~/.intcoin/intcoin.conf <<EOF
# INTcoin Configuration

# Network
listen=1
maxconnections=125

# RPC (for intcoin-cli)
server=1
rpcuser=intcoinrpc
rpcpassword=$(openssl rand -hex 32)
rpcallowip=127.0.0.1

# Logging
debug=0
logtimestamps=1

# Performance
dbcache=4096
maxmempool=300

# Pruning (optional - saves disk space)
# prune=10000

# AssumeUTXO (fast sync)
assumevalid=1

EOF

# Secure the config file
chmod 600 ~/.intcoin/intcoin.conf
```

### 2. Create Systemd Service (Optional)

```bash
# Create service file
sudo tee /etc/systemd/system/intcoind.service > /dev/null <<EOF
[Unit]
Description=INTcoin daemon
After=network.target

[Service]
Type=forking
User=$USER
Group=$USER
ExecStart=/usr/local/bin/intcoind -daemon -conf=/home/$USER/.intcoin/intcoin.conf -datadir=/home/$USER/.intcoin
ExecStop=/usr/local/bin/intcoin-cli stop
Restart=on-failure
TimeoutStopSec=600
KillMode=process

# Hardening
PrivateTmp=true
ProtectSystem=full
NoNewPrivileges=true
PrivateDevices=true

[Install]
WantedBy=multi-user.target
EOF

# Reload systemd
sudo systemctl daemon-reload

# Enable service
sudo systemctl enable intcoind

# Start service
sudo systemctl start intcoind

# Check status
sudo systemctl status intcoind

# View logs
sudo journalctl -u intcoind -f
```

### 3. Create Desktop Entry (GUI)

```bash
# Create desktop entry
cat > ~/.local/share/applications/intcoin.desktop <<EOF
[Desktop Entry]
Type=Application
Name=INTcoin Wallet
Comment=INTcoin cryptocurrency wallet
Icon=intcoin
Exec=intcoin-qt
Terminal=false
Categories=Finance;Network;
Keywords=cryptocurrency;intcoin;quantum;wallet;
EOF

# Update desktop database
update-desktop-database ~/.local/share/applications/
```

---

## Running INTcoin

### GUI Wallet

```bash
# Start GUI wallet
intcoin-qt

# Start on testnet
intcoin-qt -testnet

# Start with specific data directory
intcoin-qt -datadir=/path/to/custom/dir

# Enable debug logging
intcoin-qt -debug=all
```

### Daemon (Background Service)

```bash
# Start daemon
intcoind -daemon

# Check if running
intcoin-cli getblockchaininfo

# Stop daemon
intcoin-cli stop

# View help
intcoind --help
```

### Command Line Interface

```bash
# Get wallet balance
intcoin-cli getbalance

# Get new receiving address
intcoin-cli getnewaddress

# Send transaction
intcoin-cli sendtoaddress <address> <amount>

# Get network info
intcoin-cli getnetworkinfo

# Get blockchain info
intcoin-cli getblockchaininfo

# List all commands
intcoin-cli help
```

### Lightning Network

```bash
# Open Lightning channel
intcoin-cli lightning openchannel <node_pubkey> <amount>

# List channels
intcoin-cli lightning listchannels

# Pay Lightning invoice
intcoin-cli lightning payinvoice <invoice>

# Create Lightning invoice
intcoin-cli lightning createinvoice <amount> <description>

# Lightning help
intcoin-cli help lightning
```

---

## Troubleshooting

### Issue: "Permission denied" when running

**Solution**:
```bash
# Make binary executable
chmod +x /path/to/intcoin-qt

# Or reinstall with correct permissions
sudo chmod +x /usr/local/bin/intcoin*
```

### Issue: "Library not found" errors

**Solution**:
```bash
# Check missing libraries
ldd /usr/local/bin/intcoin-qt | grep "not found"

# Install missing libraries (Debian/Ubuntu)
sudo apt install libqt6core6 libqt6gui6 libqt6widgets6

# Update library cache
sudo ldconfig
```

### Issue: Build fails with "C++20 required"

**Solution**:
```bash
# Install newer GCC
sudo apt install gcc-11 g++-11

# Or use Clang 14+
sudo apt install clang-14

# Rebuild depends with specific compiler
cd depends
make clean
CC=gcc-11 CXX=g++-11 make -j$(nproc)
cd ..

# Reconfigure
cmake -B build --toolchain depends/$(depends/config.guess)/toolchain.cmake
```

### Issue: Qt6 not found

**Solution**:
```bash
# Debian/Ubuntu
sudo apt install qt6-base-dev qt6-tools-dev

# Set Qt6 path explicitly when building
cmake -B build --toolchain depends/$(depends/config.guess)/toolchain.cmake \
    -DBUILD_WALLET_QT=ON
```

### Issue: Dependency build fails

**Solution**:
```bash
# Check for missing system tools
which curl tar make cmake autoconf

# Clean and retry
cd depends
make clean
make -j$(nproc)
```

### Issue: Blockchain won't sync

**Solution**:
```bash
# Check connections
intcoin-cli getconnectioncount

# Add nodes manually (edit intcoin.conf)
addnode=node1.international-coin.org
addnode=node2.international-coin.org

# Try AssumeUTXO fast sync
intcoin-cli loadutxo snapshot.dat

# Reindex blockchain
intcoind -reindex
```

### Issue: High CPU usage during sync

**Solution**:
```bash
# Reduce validation threads (intcoin.conf)
par=2

# Reduce database cache
dbcache=1024

# Or wait - initial sync is CPU-intensive
```

### Issue: Out of disk space

**Solution**:
```bash
# Enable pruning (intcoin.conf)
prune=10000

# Or use external drive
intcoind -datadir=/mnt/external/intcoin
```

### Getting Help

- **Documentation**: https://docs.international-coin.org
- **GitHub Issues**: https://github.com/intcoin/intcoin/issues
- **Discord**: https://discord.gg/Y7dX4Ps2Ha

---

## Security Recommendations

1. **Firewall Configuration**:
```bash
# Allow INTcoin P2P port
sudo ufw allow 2210/tcp

# Allow RPC only from localhost (default)
sudo ufw deny 2211/tcp
```

2. **Encrypt Wallet**:
```bash
# In GUI: Settings > Encrypt Wallet
# Or via CLI:
intcoin-cli encryptwallet "your-secure-password"
```

3. **Regular Backups**:
```bash
# Backup wallet
intcoin-cli backupwallet /secure/location/wallet-backup.dat

# Backup entire data directory
tar -czf intcoin-backup-$(date +%Y%m%d).tar.gz ~/.intcoin/
```

4. **Use Strong RPC Password**:
```bash
# Generate strong password
openssl rand -hex 32

# Update in intcoin.conf
rpcpassword=<generated-password>
```

---

## Upgrading

### General Upgrade Process

```bash
# 1. Backup wallet
intcoin-cli backupwallet ~/intcoin-wallet-backup.dat

# 2. Stop old version
intcoin-cli stop

# 3. Install new version (see Building from Source above)

# 4. Start new version
intcoind -daemon

# 5. Verify upgrade
intcoin-cli getblockchaininfo | grep version
```

---

## Uninstalling

### Source Installation

```bash
# From build directory
cd build
sudo cmake --build . --target uninstall

# Or manually
sudo rm /usr/local/bin/intcoin*
sudo rm -rf /usr/local/share/intcoin

# Remove data directory (WARNING: deletes wallet!)
rm -rf ~/.intcoin
```

---

**Installation Guide Version**: 1.3
**For INTcoin**: v1.6.0
**Platform**: Linux
**Last Updated**: March 17, 2026
