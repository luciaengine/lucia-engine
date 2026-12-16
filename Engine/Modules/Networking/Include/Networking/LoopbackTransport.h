#pragma once

#include "Networking/NetTransport.h"

#include <memory>

namespace GameEngine::Networking
{

// In-process loopback transport (`loopback://<port>`). Thread-safe across
// transport instances within the same process for deterministic local testing.
std::unique_ptr<INetTransport> CreateLoopbackTransport();

} // namespace GameEngine::Networking
