# P2P Bad Ports

This document describes ports that INTcoin considers "bad" for peer-to-peer connections.

## Overview

When connecting to peers, INTcoin avoids certain well-known ports that are commonly used by other services. Connecting to nodes on these ports could:

1. Cause confusion with other services
2. Trigger security alerts or firewalls
3. Potentially expose the node to service-specific vulnerabilities
4. Interfere with legitimate services running on those ports

## Bad Port List

The following ports are blocked for automatic P2P connections:

| Port | Service | Description |
|------|---------|-------------|
| 1 | tcpmux | TCP port multiplexer |
| 7 | echo | Echo service |
| 9 | discard | Null/discard service |
| 11 | systat | Active users |
| 13 | daytime | Daytime service |
| 15 | netstat | Network status |
| 17 | qotd | Quote of the day |
| 19 | chargen | Character generator |
| 20 | ftp-data | FTP data transfer |
| 21 | ftp | FTP control |
| 22 | ssh | Secure Shell |
| 23 | telnet | Telnet |
| 25 | smtp | Simple Mail Transfer |
| 37 | time | Time protocol |
| 42 | nameserver | Name server |
| 43 | nicname | WHOIS |
| 53 | domain | DNS |
| 69 | tftp | Trivial FTP |
| 77 | rje | Remote Job Entry |
| 79 | finger | Finger protocol |
| 87 | link | TTY link |
| 95 | supdup | SUPDUP |
| 101 | hostname | NIC hostname |
| 102 | iso-tsap | ISO-TSAP |
| 103 | gppitnp | Genesis Point-to-Point |
| 104 | acr-nema | ACR-NEMA DICOM |
| 109 | pop2 | POP version 2 |
| 110 | pop3 | POP version 3 |
| 111 | sunrpc | SUN RPC |
| 113 | auth | Ident/auth |
| 115 | sftp | Simple FTP |
| 117 | uucp-path | UUCP path |
| 119 | nntp | Network News |
| 123 | ntp | Network Time Protocol |
| 135 | epmap | DCE endpoint mapper |
| 137 | netbios-ns | NetBIOS Name Service |
| 139 | netbios-ssn | NetBIOS Session |
| 143 | imap | IMAP |
| 161 | snmp | SNMP |
| 179 | bgp | Border Gateway Protocol |
| 389 | ldap | LDAP |
| 427 | svrloc | SLP |
| 465 | submissions | SMTP over SSL |
| 512 | exec | Remote exec |
| 513 | login | Remote login |
| 514 | shell | Remote shell |
| 515 | printer | LPD |
| 526 | tempo | newdate |
| 530 | courier | RPC |
| 531 | chat | chat |
| 532 | netnews | readnews |
| 540 | uucp | UUCP |
| 548 | afp | AFP over TCP |
| 554 | rtsp | RTSP |
| 556 | remotefs | RFS server |
| 563 | nntps | NNTP over SSL |
| 587 | submission | Message submission |
| 601 | syslog-conn | Syslog connection |
| 636 | ldaps | LDAP over SSL |
| 989 | ftps-data | FTP data over TLS |
| 990 | ftps | FTP control over TLS |
| 993 | imaps | IMAP over SSL |
| 995 | pop3s | POP3 over SSL |
| 1719 | h323gatestat | H.323 Gatekeeper |
| 1720 | h323hostcall | H.323 Host Call |
| 1723 | pptp | PPTP |
| 2049 | nfs | NFS |
| 3659 | apple-sasl | Apple SASL |
| 4045 | npp | Lockd |
| 5060 | sip | SIP |
| 5061 | sips | SIP over TLS |
| 6000 | x11 | X Window System |
| 6566 | sane-port | SANE |
| 6665-6669 | ircu | IRC |
| 6697 | ircs-u | IRC over TLS |
| 10080 | amanda | Amanda backup |

## Manual Connections

The bad port check is bypassed for manual connections initiated via:
- `addnode` RPC command
- `-connect` command-line option
- `-addnode` command-line option

This allows operators to explicitly connect to peers on any port when needed.

## API

```cpp
#include <net/netbase.h>

// Check if a port is considered bad
bool isBad = net::IsBadPort(22);  // true (SSH)
bool isGood = net::IsBadPort(2210);  // false (INTcoin default)
```

## Related Configuration

- Default P2P port (mainnet): 2210
- Default P2P port (testnet): 12210
- Default P2P port (signet): 22210
- Default P2P port (regtest): 32210
