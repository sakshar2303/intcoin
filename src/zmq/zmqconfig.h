// Copyright (c) 2024-2026 The INTcoin Core developers
// Distributed under the MIT software license, see the accompanying
// file LICENSE or http://opensource.org/licenses/MIT.

#ifndef INTCOIN_ZMQ_ZMQCONFIG_H
#define INTCOIN_ZMQ_ZMQCONFIG_H

#ifdef USE_ZMQ

#include <zmq.h>

// Require ZMQ version 4.0+
#if ZMQ_VERSION_MAJOR < 4
#error "ZeroMQ 4.0+ required"
#endif

// ZMQ notification topics
static constexpr const char* ZMQ_TOPIC_HASHBLOCK = "hashblock";
static constexpr const char* ZMQ_TOPIC_HASHTX = "hashtx";
static constexpr const char* ZMQ_TOPIC_RAWBLOCK = "rawblock";
static constexpr const char* ZMQ_TOPIC_RAWTX = "rawtx";
static constexpr const char* ZMQ_TOPIC_SEQUENCE = "sequence";

// Default high water mark for ZMQ publisher sockets
static constexpr int ZMQ_DEFAULT_HWM = 1000;

#endif // USE_ZMQ

#endif // INTCOIN_ZMQ_ZMQCONFIG_H
