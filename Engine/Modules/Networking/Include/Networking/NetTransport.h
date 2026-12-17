// Transport interface and URI registry adapted from Falcon (MIT, Copyright (c) 2026 Tebarem,
// https://github.com/Tebarem/falcon).

#pragma once

#include "Types/Types.h"

#include <cstdint>
#include <functional>
#include <memory>
#include <span>
#include <string>
#include <string_view>
#include <vector>

namespace GameEngine::Networking
{

using ConnectionId = uint32;

inline constexpr ConnectionId kInvalidConnectionId = 0u;
inline constexpr uint8 kNetChannelCount = 4u;
inline constexpr uint32 kNetMaxMessageBytes = 64u << 20;
inline constexpr uint32 kNetDefaultDatagramBytes = 1200u;

struct NetConnectionStats
{
    float32 RttMs = 0.0f;
    float32 LossPercent = 0.0f;
    uint64 BytesSent = 0;
    uint64 BytesReceived = 0;
    uint32 MaxDatagramBytes = kNetDefaultDatagramBytes;
};

enum class NetEventType : uint8
{
    Connected,
    Disconnected,
    Message,
    Datagram,
};

struct NetEvent
{
    NetEventType Type = NetEventType::Connected;
    ConnectionId Connection = kInvalidConnectionId;
    uint8 Channel = 0;
    std::vector<uint8> Data;
    std::string Text;
};

// Single-threaded game-thread transport abstraction supporting reliable ordered
// channels [0, kNetChannelCount) and unreliable datagrams.
class INetTransport
{
  public:
    virtual ~INetTransport() = default;

    virtual std::string_view Kind() const = 0;
    virtual bool Listen(uint16 port) = 0;
    virtual uint16 BoundPort() const = 0;
    virtual ConnectionId Connect(std::string_view address) = 0;
    virtual bool Send(ConnectionId connection, uint8 channel, std::span<const uint8> data) = 0;
    virtual bool SendDatagram(ConnectionId connection, std::span<const uint8> data) = 0;
    virtual void Disconnect(ConnectionId connection, const char* reason = nullptr) = 0;
    virtual bool Poll(NetEvent& outEvent) = 0;
    virtual NetConnectionStats GetStats(ConnectionId connection) const = 0;
    virtual void Update() = 0;
};

using NetTransportFactory = std::function<std::unique_ptr<INetTransport>()>;

void RegisterNetTransport(std::string_view scheme, NetTransportFactory factory);
std::unique_ptr<INetTransport> CreateNetTransport(std::string_view address,
                                                  std::string_view* outEndpoint = nullptr);

// In-process loopback transport (`loopback://<port>`), thread-safe within a process.
std::unique_ptr<INetTransport> CreateLoopbackTransport();

// Non-blocking IPv4 UDP transport (`udp://<host>:<port>`) with sequenced reliable channels.
std::unique_ptr<INetTransport> CreateUdpTransport(bool listenOnLoopback = false);

} // namespace GameEngine::Networking
