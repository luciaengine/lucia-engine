// Network conditioner adapted from Falcon (MIT, Copyright (c) 2026 Tebarem,
// https://github.com/Tebarem/falcon).

#include "Networking/NetConditioner.h"

#include "Networking/DeterministicMath.h"
#include "Types/ParseNumber.h"

#include <algorithm>
#include <chrono>
#include <deque>
#include <string_view>
#include <vector>

namespace GameEngine::Networking
{
namespace
{

std::string_view TrimAscii(std::string_view text)
{
    while (!text.empty() && (text.front() == ' ' || text.front() == '\t'))
        text.remove_prefix(1u);
    while (!text.empty() && (text.back() == ' ' || text.back() == '\t'))
        text.remove_suffix(1u);
    return text;
}

class NetConditionerTransport final : public INetTransport
{
  public:
    NetConditionerTransport(std::unique_ptr<INetTransport> inner, const NetConditions& conditions)
        : m_Inner(std::move(inner)), m_Conditions(conditions),
          m_Rng(conditions.Seed != 0u ? conditions.Seed : 1u)
    {
    }

    std::string_view Kind() const override { return m_Inner ? m_Inner->Kind() : "conditioned"; }
    bool Listen(uint16 port) override { return m_Inner && m_Inner->Listen(port); }
    uint16 BoundPort() const override { return m_Inner ? m_Inner->BoundPort() : 0u; }
    ConnectionId Connect(std::string_view address) override
    {
        return m_Inner ? m_Inner->Connect(address) : kInvalidConnectionId;
    }

    bool Send(ConnectionId connection, uint8 channel, std::span<const uint8> data) override
    {
        if (!m_Inner || channel >= kNetChannelCount)
            return false;
        if (!m_Conditions.IsActive())
            return m_Inner->Send(connection, channel, data);

        const Clock::time_point now = Clock::now();
        Clock::time_point deliverAt = ComputeDeliveryTime(now, data.size());
        // Preserve per-channel FIFO ordering for reliable messages even under jitter.
        if (deliverAt < m_LastReliableAt[channel])
            deliverAt = m_LastReliableAt[channel];
        m_LastReliableAt[channel] = deliverAt;

        ScheduledSend item;
        item.DeliverAt = deliverAt;
        item.Reliable = true;
        item.Connection = connection;
        item.Channel = channel;
        item.Data.assign(data.begin(), data.end());
        m_Scheduled.push_back(std::move(item));
        return true;
    }

    bool SendDatagram(ConnectionId connection, std::span<const uint8> data) override
    {
        if (!m_Inner)
            return false;
        if (!m_Conditions.IsActive())
            return m_Inner->SendDatagram(connection, data);

        if (RollPercent(m_Conditions.LossPercent))
            return true; // dropped intentionally

        const Clock::time_point now = Clock::now();
        const int copies = RollPercent(m_Conditions.DuplicatePercent) ? 2 : 1;
        for (int i = 0; i < copies; ++i)
        {
            ScheduledSend item;
            item.DeliverAt = ComputeDeliveryTime(now, data.size());
            item.Reliable = false;
            item.Connection = connection;
            item.Data.assign(data.begin(), data.end());
            m_Scheduled.push_back(std::move(item));
        }
        return true;
    }

    void Disconnect(ConnectionId connection, const char* reason) override
    {
        if (m_Inner)
            m_Inner->Disconnect(connection, reason);
    }

    bool Poll(NetEvent& outEvent) override { return m_Inner && m_Inner->Poll(outEvent); }

    NetConnectionStats GetStats(ConnectionId connection) const override
    {
        return m_Inner ? m_Inner->GetStats(connection) : NetConnectionStats{};
    }

    void Update() override
    {
        if (!m_Inner)
            return;
        const Clock::time_point now = Clock::now();
        std::deque<ScheduledSend> remaining;
        for (ScheduledSend& item : m_Scheduled)
        {
            if (item.DeliverAt <= now)
            {
                if (item.Reliable)
                    m_Inner->Send(item.Connection, item.Channel, item.Data);
                else
                    m_Inner->SendDatagram(item.Connection, item.Data);
            }
            else
            {
                remaining.push_back(std::move(item));
            }
        }
        m_Scheduled = std::move(remaining);
        m_Inner->Update();
    }

  private:
    using Clock = std::chrono::steady_clock;

    struct ScheduledSend
    {
        Clock::time_point DeliverAt{};
        bool Reliable = false;
        ConnectionId Connection = kInvalidConnectionId;
        uint8 Channel = 0;
        std::vector<uint8> Data;
    };

    bool RollPercent(float32 percent)
    {
        if (percent <= 0.0f)
            return false;
        if (percent >= 100.0f)
            return true;
        return m_Rng.NextUnitFloat64() * 100.0 < static_cast<float64>(percent);
    }

    Clock::time_point ComputeDeliveryTime(Clock::time_point now, size_t bytes)
    {
        uint64 delayMs = m_Conditions.LatencyMs;
        if (m_Conditions.JitterMs > 0u)
        {
            const uint32 jitter = static_cast<uint32>(
                m_Rng.NextU32() % (m_Conditions.JitterMs + 1u));
            delayMs += jitter;
        }
        Clock::time_point target = now + std::chrono::milliseconds(delayMs);
        if (m_Conditions.BandwidthKbps > 0u && bytes > 0u)
        {
            const uint64 bytesPerSec = static_cast<uint64>(m_Conditions.BandwidthKbps) * 125ull;
            const uint64 txUs = (static_cast<uint64>(bytes) * 1000000ull) /
                                std::max<uint64>(1ull, bytesPerSec);
            const Clock::time_point start = std::max(target, m_BandwidthNextFree);
            m_BandwidthNextFree = start + std::chrono::microseconds(txUs);
            target = m_BandwidthNextFree;
        }
        return target;
    }

    std::unique_ptr<INetTransport> m_Inner;
    NetConditions m_Conditions{};
    DeterministicRng m_Rng;
    Clock::time_point m_LastReliableAt[kNetChannelCount]{};
    Clock::time_point m_BandwidthNextFree{};
    std::deque<ScheduledSend> m_Scheduled;
};

} // namespace

bool ParseNetConditions(std::string_view spec, NetConditions& outConditions)
{
    outConditions = NetConditions{};
    size_t pos = 0u;
    while (pos < spec.size())
    {
        size_t sep = spec.find_first_of(",;", pos);
        if (sep == std::string_view::npos)
            sep = spec.size();
        const std::string_view token = TrimAscii(spec.substr(pos, sep - pos));
        pos = sep + 1u;
        if (token.empty())
            continue;

        const size_t eq = token.find('=');
        if (eq == std::string_view::npos)
            return false;
        const std::string_view key = TrimAscii(token.substr(0u, eq));
        const std::string_view val = TrimAscii(token.substr(eq + 1u));

        if (key == "latency" || key == "latencyMs")
        {
            const auto parsed = ParseUnsigned(val);
            if (!parsed)
                return false;
            outConditions.LatencyMs = static_cast<uint32>(*parsed);
        }
        else if (key == "jitter" || key == "jitterMs")
        {
            const auto parsed = ParseUnsigned(val);
            if (!parsed)
                return false;
            outConditions.JitterMs = static_cast<uint32>(*parsed);
        }
        else if (key == "loss" || key == "lossPercent")
        {
            const auto parsed = ParseDouble(val);
            if (!parsed || *parsed < 0.0 || *parsed > 100.0)
                return false;
            outConditions.LossPercent = static_cast<float32>(*parsed);
        }
        else if (key == "dup" || key == "duplicate" || key == "duplicatePercent")
        {
            const auto parsed = ParseDouble(val);
            if (!parsed || *parsed < 0.0 || *parsed > 100.0)
                return false;
            outConditions.DuplicatePercent = static_cast<float32>(*parsed);
        }
        else if (key == "bw" || key == "bandwidth" || key == "bandwidthKbps")
        {
            const auto parsed = ParseUnsigned(val);
            if (!parsed)
                return false;
            outConditions.BandwidthKbps = static_cast<uint32>(*parsed);
        }
        else if (key == "seed")
        {
            const auto parsed = ParseUnsigned(val);
            if (!parsed)
                return false;
            outConditions.Seed = static_cast<uint32>(*parsed);
        }
        else
        {
            return false;
        }
    }
    return true;
}

std::unique_ptr<INetTransport> CreateNetConditioner(std::unique_ptr<INetTransport> inner,
                                                    const NetConditions& conditions)
{
    return std::make_unique<NetConditionerTransport>(std::move(inner), conditions);
}

} // namespace GameEngine::Networking
