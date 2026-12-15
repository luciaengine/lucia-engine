// Network conditioner adapted from Falcon (MIT, Copyright (c) 2026 Tebarem,
// https://github.com/Tebarem/falcon).

#pragma once

#include "Networking/NetTransport.h"

#include <memory>
#include <string_view>

namespace GameEngine::Networking
{

struct NetConditions
{
    uint32 LatencyMs = 0;
    uint32 JitterMs = 0;
    float32 LossPercent = 0.0f;
    float32 DuplicatePercent = 0.0f;
    uint32 BandwidthKbps = 0;
    uint32 Seed = 1u;

    bool IsActive() const
    {
        return LatencyMs > 0 || JitterMs > 0 || LossPercent > 0.0f ||
               DuplicatePercent > 0.0f || BandwidthKbps > 0;
    }
};

// Parses comma/semicolon-separated `key=value` pairs (e.g. "latency=40,jitter=10,loss=5,dup=2,bw=512,seed=7").
bool ParseNetConditions(std::string_view spec, NetConditions& outConditions);

// Decorator transport that applies artificial latency/jitter/loss/duplication/bandwidth
// limits while preserving FIFO delivery per reliable channel.
std::unique_ptr<INetTransport> CreateNetConditioner(std::unique_ptr<INetTransport> inner,
                                                    const NetConditions& conditions);

} // namespace GameEngine::Networking
