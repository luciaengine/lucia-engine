#include "Networking/NetTransport.h"

#include "UdpReassembly.h"
#include "Types/FlatMap.h"
#include "Types/LittleEndianReader.h"
#include "Types/LittleEndianWriter.h"
#include "Types/ParseNumber.h"

#include <algorithm>
#include <chrono>
#include <cstring>
#include <deque>
#include <string>
#include <vector>

#ifdef _WIN32
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <winsock2.h>
#include <ws2tcpip.h>
#else
#include <arpa/inet.h>
#include <cerrno>
#include <fcntl.h>
#include <netinet/in.h>
#include <sys/socket.h>
#include <unistd.h>
#endif

namespace GameEngine::Networking
{
namespace
{

#ifdef _WIN32
using NativeSocket = SOCKET;
constexpr NativeSocket kInvalidNativeSocket = INVALID_SOCKET;
void CloseNativeSocket(NativeSocket s)
{
    if (s != INVALID_SOCKET)
        closesocket(s);
}
bool SetNonBlocking(NativeSocket s)
{
    u_long mode = 1;
    return ioctlsocket(s, FIONBIO, &mode) == 0;
}
struct WinsockInit
{
    WinsockInit()
    {
        WSADATA wsa{};
        WSAStartup(MAKEWORD(2, 2), &wsa);
    }
};
void EnsureSocketsReady() { static WinsockInit s_Init; }
#else
using NativeSocket = int;
constexpr NativeSocket kInvalidNativeSocket = -1;
void CloseNativeSocket(NativeSocket s)
{
    if (s >= 0)
        close(s);
}
bool SetNonBlocking(NativeSocket s)
{
    const int flags = fcntl(s, F_GETFL, 0);
    return flags >= 0 && fcntl(s, F_SETFL, flags | O_NONBLOCK) == 0;
}
void EnsureSocketsReady() {}
#endif

constexpr uint32 kUdpMagic = 0x5044554Cu; // 'LUDP'
constexpr size_t kMaxFragmentPayload = Detail::UdpReassembly::kPayloadBytes;
constexpr auto kHeartbeatInterval = std::chrono::seconds{1};
constexpr auto kPeerTimeout = std::chrono::seconds{10};
using Clock = std::chrono::steady_clock;

enum class PacketKind : uint8
{
    Hello = 1,
    HelloAck = 2,
    Reliable = 3,
    Ack = 4,
    Datagram = 5,
    Disconnect = 6,
    Ping = 7,
    Pong = 8,
};

uint64 EndpointKey(uint32 ipHostOrder, uint16 portHostOrder)
{
    return (static_cast<uint64>(ipHostOrder) << 16) | static_cast<uint64>(portHostOrder);
}

bool ParseIpv4Endpoint(std::string_view address, uint32& outIpHostOrder, uint16& outPortHostOrder)
{
    if (const size_t scheme = address.find("://"); scheme != std::string_view::npos)
        address = address.substr(scheme + 3u);
    const size_t colon = address.rfind(':');
    if (colon == std::string_view::npos)
        return false;

    const std::string host(address.substr(0, colon));
    const auto portVal = ParseUnsigned(address.substr(colon + 1u));
    if (!portVal || *portVal == 0u || *portVal > 65535u)
        return false;

    std::string resolvedHost = host;
    if (resolvedHost == "localhost" || resolvedHost.empty())
        resolvedHost = "127.0.0.1";

    in_addr addr{};
    if (inet_pton(AF_INET, resolvedHost.c_str(), &addr) != 1)
        return false;
    outIpHostOrder = ntohl(addr.s_addr);
    outPortHostOrder = static_cast<uint16>(*portVal);
    return true;
}

class UdpTransportImpl final : public INetTransport
{
  public:
    explicit UdpTransportImpl(bool listenOnLoopback) : m_ListenOnLoopback(listenOnLoopback) { EnsureSocketsReady(); }
    ~UdpTransportImpl() override { CloseSocket(); }

    std::string_view Kind() const override { return "udp"; }

    bool Listen(uint16 port) override
    {
        if (!EnsureSocketBound(port, m_ListenOnLoopback))
            return false;
        m_IsListening = true;
        return true;
    }

    uint16 BoundPort() const override { return m_BoundPort; }

    ConnectionId Connect(std::string_view address) override
    {
        uint32 ip = 0;
        uint16 port = 0;
        if (!ParseIpv4Endpoint(address, ip, port))
            return kInvalidConnectionId;
        if (!EnsureSocketBound(0u))
            return kInvalidConnectionId;

        const uint64 key = EndpointKey(ip, port);
        if (ConnectionId* existing = m_KeyToConn.Find(key))
            return *existing;

        const ConnectionId id = m_NextConnId++;
        PeerState peer;
        peer.Id = id;
        peer.IpHost = ip;
        peer.PortHost = port;
        peer.HandshakeSentAt = Clock::now();
        peer.LastReceivedAt = peer.HandshakeSentAt;
        m_KeyToConn.InsertOrAssign(key, id);
        m_Peers.InsertOrAssign(id, std::move(peer));

        SendControl(ip, port, PacketKind::Hello, 0u, 0u);
        return id;
    }

    bool Send(ConnectionId connection, uint8 channel, std::span<const uint8> data) override
    {
        if (channel >= kNetChannelCount || data.size() > kNetMaxMessageBytes)
            return false;
        PeerState* peer = m_Peers.Find(connection);
        if (peer == nullptr || !peer->Connected)
            return false;

        ChannelState& ch = peer->Channels[channel];
        const uint32 msgId = ch.NextMsgId++;
        const uint32 fragCount = data.empty()
                                     ? 1u
                                     : static_cast<uint32>((data.size() + kMaxFragmentPayload - 1u) /
                                                           kMaxFragmentPayload);
        const auto now = Clock::now();
        for (uint32 frag = 0; frag < fragCount; ++frag)
        {
            const size_t offset = static_cast<size_t>(frag) * kMaxFragmentPayload;
            const size_t len = std::min(kMaxFragmentPayload, data.size() - offset);
            const uint32 seq = ch.NextSendSeq++;

            std::vector<uint8> packet;
            packet.reserve(24u + len);
            LittleEndianWriter w(packet);
            w.Write<uint32>(kUdpMagic);
            packet.push_back(static_cast<uint8>(PacketKind::Reliable));
            packet.push_back(channel);
            w.Write<uint32>(seq);
            w.Write<uint32>(msgId);
            w.Write<uint32>(frag);
            w.Write<uint32>(fragCount);
            if (len > 0u)
                packet.insert(packet.end(), data.begin() + static_cast<ptrdiff_t>(offset),
                              data.begin() + static_cast<ptrdiff_t>(offset + len));

            PendingChunk chunk;
            chunk.Seq = seq;
            chunk.Channel = channel;
            chunk.LastSent = now;
            chunk.Packet = std::move(packet);
            SendRaw(peer->IpHost, peer->PortHost, chunk.Packet);
            peer->Stats.BytesSent += len;
            ch.Outbox.push_back(std::move(chunk));
        }
        return true;
    }

    bool SendDatagram(ConnectionId connection, std::span<const uint8> data) override
    {
        if (data.size() > kNetDefaultDatagramBytes)
            return false;
        PeerState* peer = m_Peers.Find(connection);
        if (peer == nullptr || !peer->Connected)
            return false;

        std::vector<uint8> packet;
        packet.reserve(6u + data.size());
        LittleEndianWriter w(packet);
        w.Write<uint32>(kUdpMagic);
        packet.push_back(static_cast<uint8>(PacketKind::Datagram));
        packet.insert(packet.end(), data.begin(), data.end());
        SendRaw(peer->IpHost, peer->PortHost, packet);
        peer->Stats.BytesSent += data.size();
        return true;
    }

    void Disconnect(ConnectionId connection, const char* reason) override
    {
        PeerState* peer = m_Peers.Find(connection);
        if (peer == nullptr)
            return;
        SendControl(peer->IpHost, peer->PortHost, PacketKind::Disconnect, 0u, 0u);
        const uint64 key = EndpointKey(peer->IpHost, peer->PortHost);
        m_KeyToConn.Erase(key);
        m_Peers.Erase(connection);
        m_Events.push_back(NetEvent{NetEventType::Disconnected, connection, 0u, {},
                                    reason ? reason : "disconnected"});
    }

    bool Poll(NetEvent& outEvent) override
    {
        if (m_Events.empty())
            return false;
        outEvent = std::move(m_Events.front());
        m_Events.pop_front();
        return true;
    }

    NetConnectionStats GetStats(ConnectionId connection) const override
    {
        if (const PeerState* peer = m_Peers.Find(connection))
            return peer->Stats;
        return {};
    }

    void Update() override
    {
        if (m_Socket == kInvalidNativeSocket)
            return;

        uint8 buf[2048]{};
        for (;;)
        {
            sockaddr_in from{};
#ifdef _WIN32
            int fromLen = static_cast<int>(sizeof(from));
            const int received = recvfrom(m_Socket, reinterpret_cast<char*>(buf), sizeof(buf), 0,
                                          reinterpret_cast<sockaddr*>(&from), &fromLen);
#else
            socklen_t fromLen = static_cast<socklen_t>(sizeof(from));
            const ssize_t received = recvfrom(m_Socket, buf, sizeof(buf), 0,
                                              reinterpret_cast<sockaddr*>(&from), &fromLen);
#endif
            if (received <= 0)
                break;

            const uint32 ip = ntohl(from.sin_addr.s_addr);
            const uint16 port = ntohs(from.sin_port);
            HandlePacket(ip, port, std::span<const uint8>(buf, static_cast<size_t>(received)));
        }

        const auto now = Clock::now();
        std::vector<ConnectionId> expired;
        for (auto& [id, peer] : m_Peers)
        {
            if (now - peer.LastReceivedAt >= kPeerTimeout)
            {
                expired.push_back(id);
                continue;
            }
            if (peer.Connected && now - peer.HeartbeatSentAt >= kHeartbeatInterval)
            {
                peer.HeartbeatSentAt = now;
                SendControl(peer.IpHost, peer.PortHost, PacketKind::Ping, 0u, 0u);
            }
            if (!peer.Connected &&
                std::chrono::duration_cast<std::chrono::milliseconds>(now - peer.HandshakeSentAt).count() >= 25)
            {
                peer.HandshakeSentAt = now;
                SendControl(peer.IpHost, peer.PortHost, PacketKind::Hello, 0u, 0u);
            }
            for (ChannelState& ch : peer.Channels)
            {
                if (ch.Incoming.Expired(now))
                {
                    expired.push_back(id);
                    break;
                }
                for (PendingChunk& chunk : ch.Outbox)
                {
                    if (std::chrono::duration_cast<std::chrono::milliseconds>(now - chunk.LastSent).count() >= 25)
                    {
                        chunk.LastSent = now;
                        SendRaw(peer.IpHost, peer.PortHost, chunk.Packet);
                    }
                }
            }
        }
        for (const ConnectionId id : expired)
            Disconnect(id, "peer timed out");
    }

  private:
    struct PendingChunk
    {
        uint32 Seq = 0;
        uint8 Channel = 0;
        Clock::time_point LastSent{};
        std::vector<uint8> Packet;
    };

    struct BufferedChunk
    {
        uint32 MsgId = 0;
        uint32 Frag = 0;
        uint32 FragCount = 1;
        std::vector<uint8> Bytes;
    };

    struct ChannelState
    {
        uint32 NextSendSeq = 0;
        uint32 NextMsgId = 0;
        uint32 NextRecvSeq = 0;
        std::deque<PendingChunk> Outbox;
        FlatMap<uint32, BufferedChunk> Reorder;
        Detail::UdpReassembly Incoming;
    };

    struct PeerState
    {
        ConnectionId Id = kInvalidConnectionId;
        uint32 IpHost = 0;
        uint16 PortHost = 0;
        bool Connected = false;
        Clock::time_point HandshakeSentAt{};
        Clock::time_point LastReceivedAt{};
        Clock::time_point HeartbeatSentAt{};
        ChannelState Channels[kNetChannelCount]{};
        size_t BufferedBytes = 0;
        NetConnectionStats Stats{};
    };

    bool EnsureSocketBound(uint16 port, bool loopback = false)
    {
        if (m_Socket != kInvalidNativeSocket)
            return true;

        NativeSocket s = socket(AF_INET, SOCK_DGRAM, IPPROTO_UDP);
        if (s == kInvalidNativeSocket)
            return false;
        if (!SetNonBlocking(s))
        {
            CloseNativeSocket(s);
            return false;
        }

        sockaddr_in addr{};
        addr.sin_family = AF_INET;
        addr.sin_addr.s_addr = htonl(loopback ? INADDR_LOOPBACK : INADDR_ANY);
        addr.sin_port = htons(port);
        if (bind(s, reinterpret_cast<const sockaddr*>(&addr), sizeof(addr)) != 0)
        {
            CloseNativeSocket(s);
            return false;
        }

        sockaddr_in bound{};
#ifdef _WIN32
        int boundLen = static_cast<int>(sizeof(bound));
#else
        socklen_t boundLen = static_cast<socklen_t>(sizeof(bound));
#endif
        if (getsockname(s, reinterpret_cast<sockaddr*>(&bound), &boundLen) != 0)
        {
            CloseNativeSocket(s);
            return false;
        }
        m_Socket = s;
        m_BoundPort = ntohs(bound.sin_port);
        return true;
    }

    void CloseSocket()
    {
        CloseNativeSocket(m_Socket);
        m_Socket = kInvalidNativeSocket;
        m_BoundPort = 0;
        m_IsListening = false;
    }

    void SendRaw(uint32 ipHost, uint16 portHost, std::span<const uint8> bytes)
    {
        if (m_Socket == kInvalidNativeSocket)
            return;
        sockaddr_in dst{};
        dst.sin_family = AF_INET;
        dst.sin_addr.s_addr = htonl(ipHost);
        dst.sin_port = htons(portHost);
#ifdef _WIN32
        sendto(m_Socket, reinterpret_cast<const char*>(bytes.data()), static_cast<int>(bytes.size()), 0,
               reinterpret_cast<const sockaddr*>(&dst), sizeof(dst));
#else
        sendto(m_Socket, bytes.data(), bytes.size(), 0,
               reinterpret_cast<const sockaddr*>(&dst), sizeof(dst));
#endif
    }

    void SendControl(uint32 ipHost, uint16 portHost, PacketKind kind, uint8 channel, uint32 seq)
    {
        std::vector<uint8> pkt;
        LittleEndianWriter w(pkt);
        w.Write<uint32>(kUdpMagic);
        pkt.push_back(static_cast<uint8>(kind));
        pkt.push_back(channel);
        w.Write<uint32>(seq);
        SendRaw(ipHost, portHost, pkt);
    }

    void HandlePacket(uint32 ipHost, uint16 portHost, std::span<const uint8> bytes)
    {
        LittleEndianReader r(bytes);
        uint32 magic = 0;
        if (!r.Read(magic) || magic != kUdpMagic)
            return;

        const uint8* kindByte = nullptr;
        if (!r.Take(1u, kindByte))
            return;
        const auto kind = static_cast<PacketKind>(*kindByte);

        const uint64 key = EndpointKey(ipHost, portHost);
        ConnectionId* connPtr = m_KeyToConn.Find(key);

        if (kind == PacketKind::Hello)
        {
            if (!m_IsListening)
                return;
            if (connPtr == nullptr)
            {
                const ConnectionId id = m_NextConnId++;
                PeerState peer;
                peer.Id = id;
                peer.IpHost = ipHost;
                peer.PortHost = portHost;
                peer.Connected = true;
                peer.LastReceivedAt = Clock::now();
                m_KeyToConn.InsertOrAssign(key, id);
                m_Peers.InsertOrAssign(id, std::move(peer));
                m_Events.push_back(NetEvent{NetEventType::Connected, id, 0u, {}, "udp"});
            }
            SendControl(ipHost, portHost, PacketKind::HelloAck, 0u, 0u);
            return;
        }

        if (connPtr == nullptr)
            return;
        const ConnectionId connId = *connPtr;
        PeerState* peer = m_Peers.Find(connId);
        if (peer == nullptr)
            return;

        if (kind == PacketKind::HelloAck)
        {
            if (!peer->Connected)
            {
                peer->Connected = true;
                peer->LastReceivedAt = Clock::now();
                m_Events.push_back(NetEvent{NetEventType::Connected, connId, 0u, {}, "udp"});
            }
            return;
        }

        if (!peer->Connected)
            return;

        if (kind == PacketKind::Disconnect)
        {
            m_KeyToConn.Erase(key);
            m_Peers.Erase(connId);
            m_Events.push_back(NetEvent{NetEventType::Disconnected, connId, 0u, {}, "peer disconnected"});
            return;
        }

        if (kind == PacketKind::Datagram)
        {
            const size_t rem = bytes.size() - r.Offset();
            const uint8* payload = nullptr;
            if (!r.Take(rem, payload))
                return;
            peer->LastReceivedAt = Clock::now();
            peer->Stats.BytesReceived += rem;
            NetEvent ev;
            ev.Type = NetEventType::Datagram;
            ev.Connection = connId;
            ev.Data.assign(payload, payload + rem);
            m_Events.push_back(std::move(ev));
            return;
        }

        const uint8* chByte = nullptr;
        uint32 seq = 0;
        if (!r.Take(1u, chByte) || !r.Read(seq))
            return;
        const uint8 channel = *chByte;
        if (channel >= kNetChannelCount)
            return;

        if (kind == PacketKind::Ping || kind == PacketKind::Pong)
        {
            if (channel != 0u || seq != 0u || r.Offset() != bytes.size())
                return;
            peer->LastReceivedAt = Clock::now();
            if (kind == PacketKind::Ping)
                SendControl(ipHost, portHost, PacketKind::Pong, 0u, 0u);
            return;
        }

        ChannelState& ch = peer->Channels[channel];

        if (kind == PacketKind::Ack)
        {
            peer->LastReceivedAt = Clock::now();
            const auto it = std::remove_if(ch.Outbox.begin(), ch.Outbox.end(),
                                           [seq](const PendingChunk& c) { return c.Seq == seq; });
            ch.Outbox.erase(it, ch.Outbox.end());
            return;
        }

        if (kind == PacketKind::Reliable)
        {
            uint32 msgId = 0;
            uint32 frag = 0;
            uint32 fragCount = 0;
            if (!r.Read(msgId) || !r.Read(frag) || !r.Read(fragCount))
            {
                return;
            }
            const size_t payloadLen = bytes.size() - r.Offset();
            const uint8* payload = nullptr;
            if (!Detail::UdpReassembly::ValidFragment(frag, fragCount, payloadLen) ||
                !r.Take(payloadLen, payload))
                return;

            peer->LastReceivedAt = Clock::now();
            // Leave future chunks outside the window unacknowledged for retransmission.
            if (!Detail::UdpReassembly::InWindow(seq, ch.NextRecvSeq))
            {
                if (ch.NextRecvSeq - seq < (1u << 31))
                    SendControl(ipHost, portHost, PacketKind::Ack, channel, seq);
                return;
            }
            if (ch.Reorder.Contains(seq))
            {
                SendControl(ipHost, portHost, PacketKind::Ack, channel, seq);
                return;
            }
            if (payloadLen > kNetMaxMessageBytes - peer->BufferedBytes)
            {
                Disconnect(connId, "Reliable receive budget exceeded");
                return;
            }
            peer->BufferedBytes += payloadLen;
            SendControl(ipHost, portHost, PacketKind::Ack, channel, seq);

            BufferedChunk chunk;
            chunk.MsgId = msgId;
            chunk.Frag = frag;
            chunk.FragCount = fragCount;
            chunk.Bytes.assign(payload, payload + payloadLen);
            ch.Reorder.InsertOrAssign(seq, std::move(chunk));

            while (BufferedChunk* next = ch.Reorder.Find(ch.NextRecvSeq))
            {
                BufferedChunk ordered = std::move(*next);
                ch.Reorder.Erase(ch.NextRecvSeq);
                ++ch.NextRecvSeq;

                peer->Stats.BytesReceived += ordered.Bytes.size();
                if (!ch.Incoming.Append(ordered.MsgId, ordered.Frag, ordered.FragCount,
                                        std::move(ordered.Bytes), Clock::now()))
                {
                    Disconnect(connId, "Invalid reliable fragment sequence");
                    return;
                }
                if (ordered.Frag + 1u == ordered.FragCount)
                {
                    NetEvent ev;
                    ev.Type = NetEventType::Message;
                    ev.Connection = connId;
                    ev.Channel = channel;
                    ev.Data = ch.Incoming.Take();
                    peer->BufferedBytes -= ev.Data.size();
                    m_Events.push_back(std::move(ev));
                }
            }
            if (!ch.Reorder.Empty())
                ch.Incoming.TrackGap(Clock::now());
        }
    }

    bool m_ListenOnLoopback;
    NativeSocket m_Socket = kInvalidNativeSocket;
    uint16 m_BoundPort = 0;
    bool m_IsListening = false;
    ConnectionId m_NextConnId = 1u;
    FlatMap<uint64, ConnectionId> m_KeyToConn;
    FlatMap<ConnectionId, PeerState> m_Peers;
    std::deque<NetEvent> m_Events;
};

} // namespace

std::unique_ptr<INetTransport> CreateUdpTransport(bool listenOnLoopback)
{
    return std::make_unique<UdpTransportImpl>(listenOnLoopback);
}

} // namespace GameEngine::Networking
