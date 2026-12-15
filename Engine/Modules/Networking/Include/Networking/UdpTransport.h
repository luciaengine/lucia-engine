#pragma once

#include "Networking/NetTransport.h"

#include <memory>

namespace GameEngine::Networking
{

// Non-blocking IPv4 UDP transport (`udp://<host>:<port>`) with lightweight
// sequenced/acknowledged reliable ordered channels and unreliable datagrams.
std::unique_ptr<INetTransport> CreateUdpTransport();

} // namespace GameEngine::Networking
