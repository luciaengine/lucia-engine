#include "Networking/BrowserRealtimeTransport.h"

#include "Types/LittleEndianReader.h"
#include "Types/LittleEndianWriter.h"
#include "Types/StringUtils.h"

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cstring>
#include <mutex>
#include <string>
#include <vector>

namespace GameEngine::Networking
{
namespace
{

constexpr uint32 kWireMagic = 0x42525431u; // "BRT1"
constexpr uint8 kWireVersion = 1u;
constexpr size_t kCommonHeaderBytes = 6u;
constexpr size_t kReliableHeaderBytes = 24u;
constexpr size_t kAckPacketBytes = 20u;
constexpr size_t kDatagramHeaderBytes = 10u;
constexpr size_t kMinFragmentBytes = 64u;
constexpr size_t kMaxFragmentBytes = 65000u;

std::atomic<uint64> s_NextInstanceId{1u};
std::atomic<uint16> s_NextEphemeralPort{49152u};

enum class PacketKind : uint8
{
    Ready = 1,
    ReadyAck = 2,
    Reliable = 3,
    Ack = 4,
    Datagram = 5,
    Disconnect = 6,
    KeepAlive = 7,
    KeepAliveAck = 8,
};

uint64 DefaultClockNowMs()
{
    const auto now = std::chrono::steady_clock::now().time_since_epoch();
    return static_cast<uint64>(
        std::chrono::duration_cast<std::chrono::milliseconds>(now).count());
}

std::string_view ModeToScheme(BrowserTransportMode mode)
{
    switch (mode)
    {
    case BrowserTransportMode::WebRtc:
        return "webrtc";
    case BrowserTransportMode::WebTransport:
        return "webtransport";
    }
    return "webrtc";
}

bool IsSeqBefore(uint32 a, uint32 b)
{
    return static_cast<int32>(a - b) < 0;
}

bool IsSeqInWindow(uint32 seq, uint32 nextExpected, uint32 receiveWindow)
{
    return static_cast<uint32>(seq - nextExpected) < receiveWindow;
}

uint32 NextXorShift32(uint32& state)
{
    if (state == 0u)
        state = 0x9E3779B9u;
    uint32 x = state;
    x ^= x << 13u;
    x ^= x >> 17u;
    x ^= x << 5u;
    state = x;
    return x;
}

float32 NextPercent(uint32& state)
{
    constexpr float32 kScale = 100.0f / static_cast<float32>(0x1000000u);
    return static_cast<float32>(NextXorShift32(state) & 0xFFFFFFu) * kScale;
}

void WriteCommonHeader(std::vector<uint8>& outPacket, PacketKind kind)
{
    LittleEndianWriter writer(outPacket);
    writer.Write<uint32>(kWireMagic);
    writer.Write<uint8>(kWireVersion);
    writer.Write<uint8>(static_cast<uint8>(kind));
}

void TrackDatagramSequence(bool& hasReceived,
                           uint32& highestSeq,
                           uint64& recentMask,
                           uint64& expectedCount,
                           uint64& lostCount,
                           uint32 incomingSeq)
{
    if (!hasReceived)
    {
        hasReceived = true;
        highestSeq = incomingSeq;
        recentMask = 1ull;
        expectedCount += static_cast<uint64>(incomingSeq) + 1u;
        lostCount += static_cast<uint64>(incomingSeq);
        return;
    }

    if (incomingSeq == highestSeq)
        return;

    if (IsSeqBefore(highestSeq, incomingSeq))
    {
        const uint32 delta = incomingSeq - highestSeq;
        expectedCount += delta;
        if (delta > 1u)
            lostCount += static_cast<uint64>(delta - 1u);
        recentMask = delta >= 64u ? 1ull : ((recentMask << delta) | 1ull);
        highestSeq = incomingSeq;
        return;
    }

    const uint32 back = highestSeq - incomingSeq;
    if (back < 64u)
    {
        const uint64 bit = 1ull << back;
        if ((recentMask & bit) == 0ull)
        {
            recentMask |= bit;
            if (lostCount > 0u)
                --lostCount;
        }
    }
}

class MockSignalPipe
{
  public:
    bool Send(const BrowserSignalMessage& message)
    {
        const std::lock_guard<std::mutex> lock(m_Mutex);
        if (!m_Open)
            return false;
        m_Queue.push_back(message);
        return true;
    }

    bool Poll(BrowserSignalMessage& outMessage)
    {
        const std::lock_guard<std::mutex> lock(m_Mutex);
        if (m_Queue.empty())
            return false;
        outMessage = std::move(m_Queue.front());
        m_Queue.pop_front();
        return true;
    }

    bool IsOpen() const
    {
        const std::lock_guard<std::mutex> lock(m_Mutex);
        return m_Open;
    }

    void Close()
    {
        const std::lock_guard<std::mutex> lock(m_Mutex);
        m_Open = false;
    }

  private:
    mutable std::mutex m_Mutex;
    bool m_Open = true;
    std::deque<BrowserSignalMessage> m_Queue;
};

class MockPacketPipe
{
  public:
    explicit MockPacketPipe(const BrowserLinkImpairment& impairment)
        : m_Impairment(impairment),
          m_RngState(impairment.Seed != 0u ? impairment.Seed : 1u)
    {
    }

    void SetImpairment(const BrowserLinkImpairment& impairment)
    {
        const std::lock_guard<std::mutex> lock(m_Mutex);
        m_Impairment = impairment;
        m_RngState = impairment.Seed != 0u ? impairment.Seed : 1u;
    }

    void DropNextPackets(uint32 count)
    {
        const std::lock_guard<std::mutex> lock(m_Mutex);
        m_DropNextCount += count;
    }

    void FlushReorderBuffer()
    {
        const std::lock_guard<std::mutex> lock(m_Mutex);
        DrainReorderLocked();
    }

    bool Send(std::span<const uint8> packet)
    {
        const std::lock_guard<std::mutex> lock(m_Mutex);
        if (!m_Open)
            return false;

        if (m_Impairment.MaxPacketBytes > 0u && packet.size() > m_Impairment.MaxPacketBytes)
            return true;

        if (m_DropNextCount > 0u)
        {
            --m_DropNextCount;
            return true;
        }

        if (m_Impairment.DropPercent > 0.0f)
        {
            const float32 clampedDrop = std::min(m_Impairment.DropPercent, 100.0f);
            if (clampedDrop >= 100.0f || NextPercent(m_RngState) < clampedDrop)
                return true;
        }

        std::vector<uint8> copy(packet.begin(), packet.end());
        if (m_Impairment.ReorderWindow > 1u)
        {
            m_ReorderBuffer.push_back(std::move(copy));
            if (m_ReorderBuffer.size() >= m_Impairment.ReorderWindow)
                DrainReorderLocked();
            return true;
        }

        m_ReadyQueue.push_back(std::move(copy));
        return true;
    }

    bool Poll(std::vector<uint8>& outPacket)
    {
        const std::lock_guard<std::mutex> lock(m_Mutex);
        if (m_ReadyQueue.empty())
            return false;
        outPacket = std::move(m_ReadyQueue.front());
        m_ReadyQueue.pop_front();
        return true;
    }

    bool IsOpen() const
    {
        const std::lock_guard<std::mutex> lock(m_Mutex);
        return m_Open;
    }

    void Close()
    {
        const std::lock_guard<std::mutex> lock(m_Mutex);
        m_Open = false;
    }

  private:
    void DrainReorderLocked()
    {
        while (!m_ReorderBuffer.empty())
        {
            m_ReadyQueue.push_back(std::move(m_ReorderBuffer.back()));
            m_ReorderBuffer.pop_back();
        }
    }

    mutable std::mutex m_Mutex;
    BrowserLinkImpairment m_Impairment{};
    uint32 m_RngState = 1u;
    uint32 m_DropNextCount = 0u;
    bool m_Open = true;
    std::deque<std::vector<uint8>> m_ReorderBuffer;
    std::deque<std::vector<uint8>> m_ReadyQueue;
};

class MockSignalingEndpoint final : public IBrowserSignalingChannel
{
  public:
    MockSignalingEndpoint(std::shared_ptr<MockSignalPipe> outbound,
                          std::shared_ptr<MockSignalPipe> inbound)
        : m_Outbound(std::move(outbound)),
          m_Inbound(std::move(inbound))
    {
    }

    bool SendSignal(const BrowserSignalMessage& message) override
    {
        return m_Outbound != nullptr && m_Outbound->Send(message);
    }

    bool PollSignal(BrowserSignalMessage& outMessage) override
    {
        return m_Inbound != nullptr && m_Inbound->Poll(outMessage);
    }

    bool IsOpen() const override
    {
        return m_Outbound != nullptr && m_Outbound->IsOpen();
    }

    void Close() override
    {
        if (m_Outbound != nullptr)
            m_Outbound->Close();
    }

  private:
    std::shared_ptr<MockSignalPipe> m_Outbound;
    std::shared_ptr<MockSignalPipe> m_Inbound;
};

class MockPacketEndpoint final : public IBrowserPacketLink
{
  public:
    MockPacketEndpoint(std::shared_ptr<MockPacketPipe> outbound,
                       std::shared_ptr<MockPacketPipe> inbound)
        : m_Outbound(std::move(outbound)),
          m_Inbound(std::move(inbound))
    {
    }

    bool SendPacket(std::span<const uint8> packet) override
    {
        return m_Outbound != nullptr && m_Outbound->Send(packet);
    }

    bool PollPacket(std::vector<uint8>& outPacket) override
    {
        return m_Inbound != nullptr && m_Inbound->Poll(outPacket);
    }

    bool IsOpen() const override
    {
        return m_Outbound != nullptr && m_Outbound->IsOpen();
    }

    void Close() override
    {
        if (m_Outbound != nullptr)
            m_Outbound->Close();
    }

  private:
    std::shared_ptr<MockPacketPipe> m_Outbound;
    std::shared_ptr<MockPacketPipe> m_Inbound;
};

#ifdef __EMSCRIPTEN__
std::mutex g_EmscriptenBridgeMutex;
EmscriptenBrowserBridgeHooks g_EmscriptenBridgeHooks{};

class EmscriptenSignalingChannel final : public IBrowserSignalingChannel
{
  public:
    explicit EmscriptenSignalingChannel(int handle) : m_Handle(handle) {}

    bool SendSignal(const BrowserSignalMessage& message) override
    {
        const std::lock_guard<std::mutex> lock(g_EmscriptenBridgeMutex);
        if (m_Handle < 0 || g_EmscriptenBridgeHooks.SendSignal == nullptr)
            return false;
        return g_EmscriptenBridgeHooks.SendSignal(m_Handle,
                                                  static_cast<int>(message.Type),
                                                  message.PeerId.c_str(),
                                                  message.Payload.c_str()) != 0;
    }

    bool PollSignal(BrowserSignalMessage& outMessage) override
    {
        const std::lock_guard<std::mutex> lock(g_EmscriptenBridgeMutex);
        if (m_Handle < 0 || g_EmscriptenBridgeHooks.PollSignal == nullptr)
            return false;
        int signalType = 0;
        char peerIdBuf[128]{};
        char payloadBuf[8192]{};
        const int result = g_EmscriptenBridgeHooks.PollSignal(m_Handle,
                                                              &signalType,
                                                              peerIdBuf,
                                                              static_cast<int>(sizeof(peerIdBuf)),
                                                              payloadBuf,
                                                              static_cast<int>(sizeof(payloadBuf)));
        if (result <= 0)
            return false;
        outMessage.Type = static_cast<BrowserSignalType>(signalType);
        outMessage.PeerId = peerIdBuf;
        outMessage.Payload = payloadBuf;
        return true;
    }

    bool IsOpen() const override { return m_Handle >= 0; }

    void Close() override
    {
        const std::lock_guard<std::mutex> lock(g_EmscriptenBridgeMutex);
        if (m_Handle >= 0 && g_EmscriptenBridgeHooks.Close != nullptr)
            g_EmscriptenBridgeHooks.Close(m_Handle);
        m_Handle = -1;
    }

  private:
    int m_Handle = -1;
};

class EmscriptenPacketLink final : public IBrowserPacketLink
{
  public:
    explicit EmscriptenPacketLink(int handle) : m_Handle(handle) {}

    bool SendPacket(std::span<const uint8> packet) override
    {
        const std::lock_guard<std::mutex> lock(g_EmscriptenBridgeMutex);
        if (m_Handle < 0 || g_EmscriptenBridgeHooks.SendPacket == nullptr)
            return false;
        return g_EmscriptenBridgeHooks.SendPacket(m_Handle,
                                                  packet.data(),
                                                  static_cast<int>(packet.size())) != 0;
    }

    bool PollPacket(std::vector<uint8>& outPacket) override
    {
        const std::lock_guard<std::mutex> lock(g_EmscriptenBridgeMutex);
        if (m_Handle < 0 || g_EmscriptenBridgeHooks.PollPacket == nullptr)
            return false;
        outPacket.resize(kNetDefaultDatagramBytes + 256u);
        const int bytes = g_EmscriptenBridgeHooks.PollPacket(m_Handle,
                                                             outPacket.data(),
                                                             static_cast<int>(outPacket.size()));
        if (bytes <= 0)
        {
            outPacket.clear();
            return false;
        }
        outPacket.resize(static_cast<size_t>(bytes));
        return true;
    }

    bool IsOpen() const override { return m_Handle >= 0; }

    void Close() override
    {
        const std::lock_guard<std::mutex> lock(g_EmscriptenBridgeMutex);
        if (m_Handle >= 0 && g_EmscriptenBridgeHooks.Close != nullptr)
            g_EmscriptenBridgeHooks.Close(m_Handle);
        m_Handle = -1;
    }

  private:
    int m_Handle = -1;
};
#endif

// Per-peer datagram sequence mask map kept alongside internal peer lookup.
// Avoids exposing internal tracking fields in the public header while preventing
// duplicate datagrams from distorting LossPercent.
FlatMap<const BrowserRealtimeTransport*, FlatMap<ConnectionId, uint64>>& GetDatagramMasks()
{
    static FlatMap<const BrowserRealtimeTransport*, FlatMap<ConnectionId, uint64>> s_Masks;
    return s_Masks;
}

std::mutex& GetDatagramMasksMutex()
{
    static std::mutex s_Mutex;
    return s_Mutex;
}

uint64& DatagramMaskRef(const BrowserRealtimeTransport* transport, ConnectionId connection)
{
    const std::lock_guard<std::mutex> lock(GetDatagramMasksMutex());
    return GetDatagramMasks().GetOrInsert(transport).GetOrInsert(connection);
}

void EraseDatagramMasksFor(const BrowserRealtimeTransport* transport)
{
    const std::lock_guard<std::mutex> lock(GetDatagramMasksMutex());
    GetDatagramMasks().Erase(transport);
}

void EraseDatagramMaskForPeer(const BrowserRealtimeTransport* transport, ConnectionId connection)
{
    const std::lock_guard<std::mutex> lock(GetDatagramMasksMutex());
    if (auto* peerMap = GetDatagramMasks().Find(transport))
        peerMap->Erase(connection);
}

} // namespace

#ifdef __EMSCRIPTEN__
void SetEmscriptenBrowserBridgeHooks(const EmscriptenBrowserBridgeHooks& hooks)
{
    const std::lock_guard<std::mutex> lock(g_EmscriptenBridgeMutex);
    g_EmscriptenBridgeHooks = hooks;
}

MockBrowserLinkEndpoint CreateEmscriptenBrowserLink(std::string_view uri, BrowserTransportMode mode)
{
    const std::string uriCopy(uri);
    int handle = -1;
    {
        const std::lock_guard<std::mutex> lock(g_EmscriptenBridgeMutex);
        if (g_EmscriptenBridgeHooks.Open != nullptr)
            handle = g_EmscriptenBridgeHooks.Open(uriCopy.c_str(), static_cast<int>(mode));
    }
    if (handle < 0)
        return {};
    MockBrowserLinkEndpoint endpoint;
    endpoint.Signaling = std::make_shared<EmscriptenSignalingChannel>(handle);
    endpoint.PacketLink = std::make_shared<EmscriptenPacketLink>(handle);
    return endpoint;
}
#endif

bool BrowserRealtimeTransport::FragmentAssembler::Append(uint32 messageId,
                                                         uint32 fragmentIndex,
                                                         uint32 fragmentCount,
                                                         std::vector<uint8>&& payload,
                                                         size_t maxFragmentBytes)
{
    if (fragmentCount == 0u || fragmentIndex >= fragmentCount || payload.size() > maxFragmentBytes)
        return false;
    const size_t maxFragments = (kNetMaxMessageBytes + maxFragmentBytes - 1u) / maxFragmentBytes;
    if (fragmentCount > maxFragments)
        return false;
    if (fragmentIndex + 1u < fragmentCount && payload.size() != maxFragmentBytes)
        return false;
    if (fragmentIndex + 1u == fragmentCount && fragmentCount > 1u && payload.empty())
        return false;
    if (static_cast<size_t>(fragmentIndex) * maxFragmentBytes + payload.size() > kNetMaxMessageBytes)
        return false;
    if (fragmentIndex != NextFragment)
        return false;
    if (fragmentIndex != 0u && (messageId != MessageId || fragmentCount != FragmentCount))
        return false;

    if (fragmentIndex == 0u)
    {
        MessageId = messageId;
        FragmentCount = fragmentCount;
        Bytes = std::move(payload);
    }
    else
    {
        Bytes.insert(Bytes.end(), payload.begin(), payload.end());
    }
    ++NextFragment;
    return true;
}

std::vector<uint8> BrowserRealtimeTransport::FragmentAssembler::Take()
{
    NextFragment = 0u;
    FragmentCount = 0u;
    MessageId = 0u;
    return std::move(Bytes);
}

BrowserRealtimeTransport::BrowserRealtimeTransport(BrowserRealtimeConfig config)
    : m_Config(std::move(config)),
      m_InstanceId(s_NextInstanceId.fetch_add(1u))
{
    m_Config.FragmentPayloadBytes = static_cast<uint32>(
        std::clamp<size_t>(m_Config.FragmentPayloadBytes, kMinFragmentBytes, kMaxFragmentBytes));
    if (m_Config.ReceiveWindow == 0u)
        m_Config.ReceiveWindow = 1u;
    if (m_Config.MaxDatagramBytes == 0u)
        m_Config.MaxDatagramBytes = kNetDefaultDatagramBytes;
}

BrowserRealtimeTransport::BrowserRealtimeTransport(
    std::shared_ptr<IBrowserSignalingChannel> signaling,
    std::shared_ptr<IBrowserPacketLink> packetLink,
    BrowserRealtimeConfig config)
    : BrowserRealtimeTransport(std::move(config))
{
    m_Signaling = std::move(signaling);
    m_PacketLink = std::move(packetLink);
}

BrowserRealtimeTransport::~BrowserRealtimeTransport()
{
    std::vector<ConnectionId> activeIds;
    activeIds.reserve(m_Peers.Size());
    for (const auto& [id, _] : m_Peers)
        activeIds.push_back(id);
    for (ConnectionId id : activeIds)
        ClosePeerInternal(id, "transport closed", true);
    EraseDatagramMasksFor(this);
}

std::string_view BrowserRealtimeTransport::Kind() const
{
    return ModeToScheme(m_Config.Mode);
}

bool BrowserRealtimeTransport::Listen(uint16 port)
{
    m_BoundPort = port != 0u ? port : s_NextEphemeralPort.fetch_add(1u);
    m_Listening = true;
    return true;
}

uint16 BrowserRealtimeTransport::BoundPort() const
{
    return m_BoundPort;
}

ConnectionId BrowserRealtimeTransport::Connect(std::string_view address)
{
    BrowserTransportMode mode = m_Config.Mode;
    std::string endpoint;
    if (!ParseUri(address, mode, endpoint))
        return kInvalidConnectionId;
    if (m_Signaling == nullptr || !m_Signaling->IsOpen())
        return kInvalidConnectionId;

    m_Config.Mode = mode;
    const ConnectionId connId = m_NextConnectionId++;
    const uint64 nowMs = NowMs();

    PeerState peer;
    peer.Id = connId;
    peer.IsInitiator = true;
    peer.HandshakeNonce = m_NextNonce++;
    peer.State = BrowserSignalingState::Disconnected;
    peer.LastHandshakeSendMs = nowMs;
    peer.LastKeepAliveSendMs = nowMs;
    peer.LastReceivedMs = nowMs;
    peer.Stats.MaxDatagramBytes = m_Config.MaxDatagramBytes;

    TransitionPeerState(peer, BrowserSignalingState::SignalingOffer);
    m_Peers.InsertOrAssign(connId, std::move(peer));

    PeerState* stored = m_Peers.Find(connId);
    BrowserSignalMessage offer;
    offer.Type = BrowserSignalType::Offer;
    offer.PeerId = BuildLocalPeerId();
    offer.Mode = mode;
    offer.Payload = "v=1;mode=" + std::string(ModeToScheme(mode)) + ";endpoint=" + endpoint +
                    ";nonce=" + std::to_string(stored->HandshakeNonce);
    if (!m_Signaling->SendSignal(offer))
    {
        ClosePeerInternal(connId, "failed to send signaling offer", false);
        return kInvalidConnectionId;
    }
    ++m_Metrics.SignalingOffersSent;
    return connId;
}

bool BrowserRealtimeTransport::Send(ConnectionId connection, uint8 channel, std::span<const uint8> data)
{
    if (channel >= kNetChannelCount || data.size() > kNetMaxMessageBytes)
        return false;
    if (m_PacketLink == nullptr || !m_PacketLink->IsOpen())
        return false;

    PeerState* peer = m_Peers.Find(connection);
    if (peer == nullptr || peer->State != BrowserSignalingState::Connected)
        return false;

    ChannelState& ch = peer->Channels[channel];
    const uint32 messageId = ch.NextMsgId++;
    const size_t maxFrag = m_Config.FragmentPayloadBytes;
    const uint32 fragmentCount =
        data.empty() ? 1u : static_cast<uint32>((data.size() + maxFrag - 1u) / maxFrag);
    const uint64 nowMs = NowMs();

    for (uint32 frag = 0u; frag < fragmentCount; ++frag)
    {
        const size_t offset = static_cast<size_t>(frag) * maxFrag;
        const size_t len = std::min(maxFrag, data.size() - offset);
        const uint32 seq = ch.NextSendSeq++;

        std::vector<uint8> packet;
        packet.reserve(kReliableHeaderBytes + len);
        WriteCommonHeader(packet, PacketKind::Reliable);
        LittleEndianWriter writer(packet);
        writer.Write<uint8>(channel);
        writer.Write<uint8>(0u);
        writer.Write<uint32>(seq);
        writer.Write<uint32>(messageId);
        writer.Write<uint32>(frag);
        writer.Write<uint32>(fragmentCount);
        if (len > 0u)
        {
            packet.insert(packet.end(),
                          data.begin() + static_cast<ptrdiff_t>(offset),
                          data.begin() + static_cast<ptrdiff_t>(offset + len));
        }

        PendingChunk chunk;
        chunk.Seq = seq;
        chunk.Channel = channel;
        chunk.FirstSentMs = nowMs;
        chunk.LastSentMs = nowMs;
        chunk.Packet = std::move(packet);

        m_PacketLink->SendPacket(chunk.Packet);
        ++peer->ReliableSendAttempts;
        ++m_Metrics.PacketsSent;
        ch.Outbox.push_back(std::move(chunk));
    }

    peer->Stats.BytesSent += data.size();
    UpdatePeerLossStats(*peer);
    return true;
}

bool BrowserRealtimeTransport::SendDatagram(ConnectionId connection, std::span<const uint8> data)
{
    if (data.size() > m_Config.MaxDatagramBytes)
        return false;
    if (m_PacketLink == nullptr || !m_PacketLink->IsOpen())
        return false;

    PeerState* peer = m_Peers.Find(connection);
    if (peer == nullptr || peer->State != BrowserSignalingState::Connected)
        return false;

    std::vector<uint8> packet;
    packet.reserve(kDatagramHeaderBytes + data.size());
    WriteCommonHeader(packet, PacketKind::Datagram);
    LittleEndianWriter writer(packet);
    writer.Write<uint32>(peer->NextDatagramSendSeq++);
    if (!data.empty())
        packet.insert(packet.end(), data.begin(), data.end());

    if (!m_PacketLink->SendPacket(packet))
        return false;

    peer->Stats.BytesSent += data.size();
    ++m_Metrics.PacketsSent;
    ++m_Metrics.DatagramsSent;
    return true;
}

void BrowserRealtimeTransport::Disconnect(ConnectionId connection, const char* reason)
{
    ClosePeerInternal(connection, reason != nullptr ? reason : "disconnected", true);
}

bool BrowserRealtimeTransport::Poll(NetEvent& outEvent)
{
    if (m_Events.empty())
        return false;
    outEvent = std::move(m_Events.front());
    m_Events.pop_front();
    return true;
}

NetConnectionStats BrowserRealtimeTransport::GetStats(ConnectionId connection) const
{
    if (const PeerState* peer = m_Peers.Find(connection))
        return peer->Stats;
    return {};
}

void BrowserRealtimeTransport::Update()
{
    ProcessSignaling();
    ProcessIncomingPackets();

    const uint64 nowMs = NowMs();
    std::vector<std::pair<ConnectionId, const char*>> toClose;

    for (auto& [id, peer] : m_Peers)
    {
        if (peer.State == BrowserSignalingState::SignalingAnswer && peer.IsInitiator)
        {
            if (nowMs - peer.LastHandshakeSendMs >= m_Config.RetransmitTimeoutMs)
            {
                peer.LastHandshakeSendMs = nowMs;
                SendReadyPacket(peer);
            }
            continue;
        }

        if (peer.State != BrowserSignalingState::Connected)
            continue;

        if (m_Config.PeerTimeoutMs > 0u && nowMs - peer.LastReceivedMs >= m_Config.PeerTimeoutMs)
        {
            toClose.emplace_back(id, "peer timed out");
            continue;
        }

        if (m_Config.KeepAliveIntervalMs > 0u &&
            nowMs - peer.LastKeepAliveSendMs >= m_Config.KeepAliveIntervalMs)
        {
            peer.LastKeepAliveSendMs = nowMs;
            SendKeepAlivePacket(false, nowMs);
        }

        bool exceededRetries = false;
        for (ChannelState& ch : peer.Channels)
        {
            for (PendingChunk& chunk : ch.Outbox)
            {
                if (nowMs - chunk.LastSentMs < m_Config.RetransmitTimeoutMs)
                    continue;
                if (chunk.RetryCount >= m_Config.MaxRetransmitCount)
                {
                    exceededRetries = true;
                    break;
                }
                chunk.LastSentMs = nowMs;
                ++chunk.RetryCount;
                chunk.Retransmitted = true;
                ++peer.ReliableSendAttempts;
                ++peer.ReliableRetransmits;
                ++m_Metrics.PacketsRetransmitted;
                ++m_Metrics.PacketsSent;
                if (m_PacketLink != nullptr && m_PacketLink->IsOpen())
                    m_PacketLink->SendPacket(chunk.Packet);
            }
            if (exceededRetries)
                break;
        }
        UpdatePeerLossStats(peer);

        if (exceededRetries)
            toClose.emplace_back(id, "reliable retransmit limit exceeded");
    }

    for (const auto& [id, reason] : toClose)
        ClosePeerInternal(id, reason, true);
}

BrowserSignalingState BrowserRealtimeTransport::GetSignalingState(ConnectionId connection) const
{
    if (const PeerState* peer = m_Peers.Find(connection))
        return peer->State;
    if (const BrowserSignalingState* historic = m_SignalingHistory.Find(connection))
        return *historic;
    return BrowserSignalingState::Disconnected;
}

bool BrowserRealtimeTransport::SendIceCandidate(ConnectionId connection, std::string_view candidate)
{
    if (candidate.empty() || m_Signaling == nullptr || !m_Signaling->IsOpen())
        return false;
    const PeerState* peer = m_Peers.Find(connection);
    if (peer == nullptr || peer->State == BrowserSignalingState::Closed)
        return false;

    BrowserSignalMessage msg;
    msg.Type = BrowserSignalType::IceCandidate;
    msg.PeerId = BuildLocalPeerId();
    msg.Payload = std::string(candidate);
    msg.Mode = m_Config.Mode;
    if (!m_Signaling->SendSignal(msg))
        return false;
    ++m_Metrics.IceCandidatesSent;
    return true;
}

void BrowserRealtimeTransport::AttachSignalingChannel(
    std::shared_ptr<IBrowserSignalingChannel> signaling)
{
    m_Signaling = std::move(signaling);
}

void BrowserRealtimeTransport::AttachPacketLink(std::shared_ptr<IBrowserPacketLink> packetLink)
{
    m_PacketLink = std::move(packetLink);
}

bool BrowserRealtimeTransport::ParseUri(std::string_view uri,
                                        BrowserTransportMode& outMode,
                                        std::string& outEndpoint)
{
    constexpr std::string_view kWebRtcPrefix = "webrtc://";
    constexpr std::string_view kWebTransportPrefix = "webtransport://";

    if (StartsWithIgnoreCase(uri, kWebRtcPrefix))
    {
        const std::string_view endpoint = uri.substr(kWebRtcPrefix.size());
        if (endpoint.empty())
            return false;
        outMode = BrowserTransportMode::WebRtc;
        outEndpoint = std::string(endpoint);
        return true;
    }

    if (StartsWithIgnoreCase(uri, kWebTransportPrefix))
    {
        const std::string_view endpoint = uri.substr(kWebTransportPrefix.size());
        if (endpoint.empty())
            return false;
        outMode = BrowserTransportMode::WebTransport;
        outEndpoint = std::string(endpoint);
        return true;
    }

    return false;
}

uint64 BrowserRealtimeTransport::NowMs() const
{
    return m_Config.ClockNowMs ? m_Config.ClockNowMs() : DefaultClockNowMs();
}

void BrowserRealtimeTransport::ProcessSignaling()
{
    if (m_Signaling == nullptr)
        return;
    BrowserSignalMessage msg;
    while (m_Signaling->PollSignal(msg))
        HandleSignalMessage(msg);
}

void BrowserRealtimeTransport::ProcessIncomingPackets()
{
    if (m_PacketLink == nullptr)
        return;
    std::vector<uint8> packet;
    while (m_PacketLink->PollPacket(packet))
        HandlePacket(packet);
}

void BrowserRealtimeTransport::HandleSignalMessage(const BrowserSignalMessage& message)
{
    switch (message.Type)
    {
    case BrowserSignalType::Offer:
    {
        if (!m_Listening)
            return;
        ++m_Metrics.SignalingOffersReceived;

        PeerState* existing = FindSingleActivePeer();
        if (existing != nullptr && existing->PeerId == message.PeerId)
            return;

        m_Config.Mode = message.Mode;
        const ConnectionId connId = m_NextConnectionId++;
        const uint64 nowMs = NowMs();

        PeerState peer;
        peer.Id = connId;
        peer.PeerId = message.PeerId;
        peer.IsInitiator = false;
        peer.State = BrowserSignalingState::Disconnected;
        peer.LastKeepAliveSendMs = nowMs;
        peer.LastReceivedMs = nowMs;
        peer.Stats.MaxDatagramBytes = m_Config.MaxDatagramBytes;

        TransitionPeerState(peer, BrowserSignalingState::SignalingOffer);
        TransitionPeerState(peer, BrowserSignalingState::SignalingAnswer);
        m_Peers.InsertOrAssign(connId, std::move(peer));

        if (m_Config.AutoAnswerIncomingOffers && m_Signaling != nullptr && m_Signaling->IsOpen())
        {
            BrowserSignalMessage answer;
            answer.Type = BrowserSignalType::Answer;
            answer.PeerId = BuildLocalPeerId();
            answer.Mode = message.Mode;
            answer.Payload = "v=1;mode=" + std::string(ModeToScheme(message.Mode)) + ";answer=ok";
            if (m_Signaling->SendSignal(answer))
                ++m_Metrics.SignalingAnswersSent;
        }
        return;
    }
    case BrowserSignalType::Answer:
    {
        PeerState* peer = FindSingleActivePeer();
        if (peer == nullptr || !peer->IsInitiator ||
            peer->State != BrowserSignalingState::SignalingOffer)
        {
            return;
        }
        ++m_Metrics.SignalingAnswersReceived;
        peer->PeerId = message.PeerId;
        peer->LastReceivedMs = NowMs();
        peer->LastHandshakeSendMs = peer->LastReceivedMs;
        TransitionPeerState(*peer, BrowserSignalingState::SignalingAnswer);
        SendReadyPacket(*peer);
        return;
    }
    case BrowserSignalType::IceCandidate:
        ++m_Metrics.IceCandidatesReceived;
        return;
    case BrowserSignalType::Close:
    {
        PeerState* peer = FindSingleActivePeer();
        if (peer != nullptr)
        {
            const ConnectionId id = peer->Id;
            const std::string reason =
                message.Payload.empty() ? "peer closed signaling" : message.Payload;
            ClosePeerInternal(id, reason.c_str(), false);
        }
        return;
    }
    }
}

void BrowserRealtimeTransport::HandlePacket(std::span<const uint8> packet)
{
    if (packet.size() < kCommonHeaderBytes)
    {
        ++m_Metrics.DroppedMalformedPackets;
        return;
    }

    LittleEndianReader reader(packet);
    uint32 magic = 0u;
    uint8 version = 0u;
    uint8 kindByte = 0u;
    if (!reader.Read(magic) || !reader.Read(version) || !reader.Read(kindByte) ||
        magic != kWireMagic || version != kWireVersion)
    {
        ++m_Metrics.DroppedMalformedPackets;
        return;
    }

    PeerState* peer = FindSingleActivePeer();
    if (peer == nullptr)
        return;

    ++m_Metrics.PacketsReceived;
    const auto kind = static_cast<PacketKind>(kindByte);

    switch (kind)
    {
    case PacketKind::Ready:
    {
        uint32 nonce = 0u;
        if (!reader.Read(nonce) || !reader.AtEnd())
        {
            ++m_Metrics.DroppedMalformedPackets;
            return;
        }
        if (peer->IsInitiator)
            return;
        peer->LastReceivedMs = NowMs();
        if (peer->State == BrowserSignalingState::SignalingAnswer)
        {
            peer->HandshakeNonce = nonce;
            TransitionPeerState(*peer, BrowserSignalingState::Connected);
            m_Events.push_back(
                NetEvent{NetEventType::Connected, peer->Id, 0u, {}, std::string(Kind())});
            SendReadyAckPacket(nonce);
        }
        else if (peer->State == BrowserSignalingState::Connected && peer->HandshakeNonce == nonce)
        {
            SendReadyAckPacket(nonce);
        }
        return;
    }
    case PacketKind::ReadyAck:
    {
        uint32 nonce = 0u;
        if (!reader.Read(nonce) || !reader.AtEnd())
        {
            ++m_Metrics.DroppedMalformedPackets;
            return;
        }
        if (!peer->IsInitiator || peer->HandshakeNonce != nonce)
            return;
        peer->LastReceivedMs = NowMs();
        if (peer->State == BrowserSignalingState::SignalingAnswer)
        {
            TransitionPeerState(*peer, BrowserSignalingState::Connected);
            m_Events.push_back(
                NetEvent{NetEventType::Connected, peer->Id, 0u, {}, std::string(Kind())});
        }
        return;
    }
    case PacketKind::Reliable:
    {
        if (peer->State != BrowserSignalingState::Connected)
            return;
        uint8 channel = 0u;
        uint8 reserved = 0u;
        uint32 seq = 0u;
        uint32 msgId = 0u;
        uint32 fragIndex = 0u;
        uint32 fragCount = 0u;
        if (!reader.Read(channel) || !reader.Read(reserved) || !reader.Read(seq) ||
            !reader.Read(msgId) || !reader.Read(fragIndex) || !reader.Read(fragCount))
        {
            ++m_Metrics.DroppedMalformedPackets;
            return;
        }
        const size_t payloadLen = packet.size() - reader.Offset();
        const uint8* payload = nullptr;
        if (!reader.Take(payloadLen, payload))
        {
            ++m_Metrics.DroppedMalformedPackets;
            return;
        }
        HandleReliablePacket(*peer, channel, seq, msgId, fragIndex, fragCount, payload, payloadLen);
        return;
    }
    case PacketKind::Ack:
    {
        if (peer->State != BrowserSignalingState::Connected)
            return;
        uint8 channel = 0u;
        uint8 reserved = 0u;
        uint32 explicitSeq = 0u;
        uint32 cumulativeNext = 0u;
        uint32 aheadBits = 0u;
        if (!reader.Read(channel) || !reader.Read(reserved) || !reader.Read(explicitSeq) ||
            !reader.Read(cumulativeNext) || !reader.Read(aheadBits) || !reader.AtEnd())
        {
            ++m_Metrics.DroppedMalformedPackets;
            return;
        }
        HandleAckPacket(*peer, channel, explicitSeq, cumulativeNext, aheadBits);
        return;
    }
    case PacketKind::Datagram:
    {
        if (peer->State != BrowserSignalingState::Connected)
            return;
        uint32 datagramSeq = 0u;
        if (!reader.Read(datagramSeq))
        {
            ++m_Metrics.DroppedMalformedPackets;
            return;
        }
        const size_t payloadLen = packet.size() - reader.Offset();
        const uint8* payload = nullptr;
        if (!reader.Take(payloadLen, payload))
        {
            ++m_Metrics.DroppedMalformedPackets;
            return;
        }
        HandleDatagramPacket(*peer, datagramSeq, payload, payloadLen);
        return;
    }
    case PacketKind::Disconnect:
    {
        const ConnectionId id = peer->Id;
        ClosePeerInternal(id, "peer disconnected", false);
        return;
    }
    case PacketKind::KeepAlive:
    {
        uint64 timestampMs = 0u;
        if (!reader.Read(timestampMs) || !reader.AtEnd())
        {
            ++m_Metrics.DroppedMalformedPackets;
            return;
        }
        peer->LastReceivedMs = NowMs();
        if (peer->State == BrowserSignalingState::Connected)
            SendKeepAlivePacket(true, timestampMs);
        return;
    }
    case PacketKind::KeepAliveAck:
    {
        uint64 timestampMs = 0u;
        if (!reader.Read(timestampMs) || !reader.AtEnd())
        {
            ++m_Metrics.DroppedMalformedPackets;
            return;
        }
        const uint64 nowMs = NowMs();
        peer->LastReceivedMs = nowMs;
        if (nowMs >= timestampMs)
            UpdatePeerRtt(*peer, static_cast<float32>(nowMs - timestampMs));
        return;
    }
    default:
        ++m_Metrics.DroppedMalformedPackets;
        return;
    }
}

void BrowserRealtimeTransport::HandleReliablePacket(PeerState& peer,
                                                    uint8 channel,
                                                    uint32 seq,
                                                    uint32 msgId,
                                                    uint32 fragIndex,
                                                    uint32 fragCount,
                                                    const uint8* payload,
                                                    size_t payloadLen)
{
    if (channel >= kNetChannelCount || fragCount == 0u || fragIndex >= fragCount ||
        payloadLen > m_Config.FragmentPayloadBytes)
    {
        ++m_Metrics.DroppedMalformedPackets;
        return;
    }

    peer.LastReceivedMs = NowMs();
    ChannelState& ch = peer.Channels[channel];

    auto computeAheadBits = [&ch]() -> uint32 {
        uint32 bits = 0u;
        for (uint32 i = 0u; i < 32u; ++i)
        {
            if (ch.Reorder.Contains(ch.NextRecvSeq + 1u + i))
                bits |= (1u << i);
        }
        return bits;
    };

    if (!IsSeqInWindow(seq, ch.NextRecvSeq, m_Config.ReceiveWindow))
    {
        if (IsSeqBefore(seq, ch.NextRecvSeq))
        {
            ++m_Metrics.DuplicatePackets;
            SendAckPacket(channel, seq, ch.NextRecvSeq, computeAheadBits());
        }
        return;
    }

    if (ch.Reorder.Contains(seq))
    {
        ++m_Metrics.DuplicatePackets;
        SendAckPacket(channel, seq, ch.NextRecvSeq, computeAheadBits());
        return;
    }

    if (payloadLen > m_Config.MaxReliableBufferedBytes - peer.BufferedBytes)
    {
        const ConnectionId id = peer.Id;
        ClosePeerInternal(id, "reliable receive budget exceeded", true);
        return;
    }

    if (seq != ch.NextRecvSeq)
        ++m_Metrics.OutOfOrderPackets;

    BufferedChunk chunk;
    chunk.MsgId = msgId;
    chunk.FragIndex = fragIndex;
    chunk.FragCount = fragCount;
    if (payloadLen > 0u)
        chunk.Bytes.assign(payload, payload + payloadLen);

    peer.BufferedBytes += payloadLen;
    ch.Reorder.InsertOrAssign(seq, std::move(chunk));

    while (BufferedChunk* next = ch.Reorder.Find(ch.NextRecvSeq))
    {
        BufferedChunk ordered = std::move(*next);
        ch.Reorder.Erase(ch.NextRecvSeq);
        ++ch.NextRecvSeq;

        if (!ch.Assembler.Append(ordered.MsgId,
                                 ordered.FragIndex,
                                 ordered.FragCount,
                                 std::move(ordered.Bytes),
                                 m_Config.FragmentPayloadBytes))
        {
            const ConnectionId id = peer.Id;
            ClosePeerInternal(id, "invalid reliable fragment sequence", true);
            return;
        }

        if (ordered.FragIndex + 1u == ordered.FragCount)
        {
            std::vector<uint8> messageBytes = ch.Assembler.Take();
            peer.BufferedBytes -= messageBytes.size();
            peer.Stats.BytesReceived += messageBytes.size();

            NetEvent ev;
            ev.Type = NetEventType::Message;
            ev.Connection = peer.Id;
            ev.Channel = channel;
            ev.Data = std::move(messageBytes);
            m_Events.push_back(std::move(ev));
        }
    }

    SendAckPacket(channel, seq, ch.NextRecvSeq, computeAheadBits());
}

void BrowserRealtimeTransport::HandleAckPacket(PeerState& peer,
                                               uint8 channel,
                                               uint32 explicitSeq,
                                               uint32 cumulativeNext,
                                               uint32 aheadBits)
{
    if (channel >= kNetChannelCount)
    {
        ++m_Metrics.DroppedMalformedPackets;
        return;
    }

    const uint64 nowMs = NowMs();
    peer.LastReceivedMs = nowMs;
    ChannelState& ch = peer.Channels[channel];

    auto it = ch.Outbox.begin();
    while (it != ch.Outbox.end())
    {
        const uint32 seq = it->Seq;
        bool acked = (seq == explicitSeq) || IsSeqBefore(seq, cumulativeNext);
        if (!acked)
        {
            const uint32 aheadOffset = seq - (cumulativeNext + 1u);
            if (aheadOffset < 32u && (aheadBits & (1u << aheadOffset)) != 0u)
                acked = true;
        }

        if (acked)
        {
            ++m_Metrics.PacketsAcked;
            if (!it->Retransmitted && nowMs >= it->FirstSentMs)
                UpdatePeerRtt(peer, static_cast<float32>(nowMs - it->FirstSentMs));
            it = ch.Outbox.erase(it);
        }
        else
        {
            ++it;
        }
    }
}

void BrowserRealtimeTransport::HandleDatagramPacket(PeerState& peer,
                                                    uint32 datagramSeq,
                                                    const uint8* payload,
                                                    size_t payloadLen)
{
    if (payloadLen > m_Config.MaxDatagramBytes)
    {
        ++m_Metrics.DroppedMalformedPackets;
        return;
    }

    peer.LastReceivedMs = NowMs();
    uint64& recentMask = DatagramMaskRef(this, peer.Id);
    TrackDatagramSequence(peer.HasReceivedDatagram,
                          peer.HighestDatagramSeq,
                          recentMask,
                          peer.DatagramsExpected,
                          peer.DatagramsLost,
                          datagramSeq);
    peer.Stats.BytesReceived += payloadLen;
    ++m_Metrics.DatagramsReceived;
    UpdatePeerLossStats(peer);

    NetEvent ev;
    ev.Type = NetEventType::Datagram;
    ev.Connection = peer.Id;
    if (payloadLen > 0u)
        ev.Data.assign(payload, payload + payloadLen);
    m_Events.push_back(std::move(ev));
}

void BrowserRealtimeTransport::SendReadyPacket(PeerState& peer)
{
    if (m_PacketLink == nullptr || !m_PacketLink->IsOpen())
        return;
    std::vector<uint8> packet;
    packet.reserve(10u);
    WriteCommonHeader(packet, PacketKind::Ready);
    LittleEndianWriter writer(packet);
    writer.Write<uint32>(peer.HandshakeNonce);
    if (m_PacketLink->SendPacket(packet))
        ++m_Metrics.PacketsSent;
}

void BrowserRealtimeTransport::SendReadyAckPacket(uint32 nonce)
{
    if (m_PacketLink == nullptr || !m_PacketLink->IsOpen())
        return;
    std::vector<uint8> packet;
    packet.reserve(10u);
    WriteCommonHeader(packet, PacketKind::ReadyAck);
    LittleEndianWriter writer(packet);
    writer.Write<uint32>(nonce);
    if (m_PacketLink->SendPacket(packet))
        ++m_Metrics.PacketsSent;
}

void BrowserRealtimeTransport::SendAckPacket(uint8 channel,
                                             uint32 explicitSeq,
                                             uint32 cumulativeNext,
                                             uint32 aheadBits)
{
    if (m_PacketLink == nullptr || !m_PacketLink->IsOpen())
        return;
    std::vector<uint8> packet;
    packet.reserve(kAckPacketBytes);
    WriteCommonHeader(packet, PacketKind::Ack);
    LittleEndianWriter writer(packet);
    writer.Write<uint8>(channel);
    writer.Write<uint8>(0u);
    writer.Write<uint32>(explicitSeq);
    writer.Write<uint32>(cumulativeNext);
    writer.Write<uint32>(aheadBits);
    if (m_PacketLink->SendPacket(packet))
        ++m_Metrics.PacketsSent;
}

void BrowserRealtimeTransport::SendDisconnectPacket()
{
    if (m_PacketLink == nullptr || !m_PacketLink->IsOpen())
        return;
    std::vector<uint8> packet;
    packet.reserve(kCommonHeaderBytes);
    WriteCommonHeader(packet, PacketKind::Disconnect);
    if (m_PacketLink->SendPacket(packet))
        ++m_Metrics.PacketsSent;
}

void BrowserRealtimeTransport::SendKeepAlivePacket(bool isAck, uint64 timestampMs)
{
    if (m_PacketLink == nullptr || !m_PacketLink->IsOpen())
        return;
    std::vector<uint8> packet;
    packet.reserve(kCommonHeaderBytes + 8u);
    WriteCommonHeader(packet, isAck ? PacketKind::KeepAliveAck : PacketKind::KeepAlive);
    LittleEndianWriter writer(packet);
    writer.Write<uint64>(timestampMs);
    if (m_PacketLink->SendPacket(packet))
        ++m_Metrics.PacketsSent;
}

void BrowserRealtimeTransport::UpdatePeerLossStats(PeerState& peer) const
{
    const uint64 totalObserved = peer.ReliableSendAttempts + peer.DatagramsExpected;
    if (totalObserved == 0u)
    {
        peer.Stats.LossPercent = 0.0f;
        return;
    }
    const uint64 totalLost = peer.ReliableRetransmits + peer.DatagramsLost;
    const float32 loss =
        (static_cast<float32>(totalLost) / static_cast<float32>(totalObserved)) * 100.0f;
    peer.Stats.LossPercent = std::clamp(loss, 0.0f, 100.0f);
}

void BrowserRealtimeTransport::UpdatePeerRtt(PeerState& peer, float32 sampleMs) const
{
    if (peer.Stats.RttMs <= 0.0f)
        peer.Stats.RttMs = sampleMs;
    else
        peer.Stats.RttMs = peer.Stats.RttMs * 0.8f + sampleMs * 0.2f;
}

void BrowserRealtimeTransport::TransitionPeerState(PeerState& peer, BrowserSignalingState newState)
{
    peer.State = newState;
    m_TransportState = newState;
    m_SignalingHistory.InsertOrAssign(peer.Id, newState);
}

void BrowserRealtimeTransport::ClosePeerInternal(ConnectionId connection,
                                                 const char* reason,
                                                 bool notifyRemote)
{
    PeerState* peer = m_Peers.Find(connection);
    if (peer == nullptr)
        return;

    TransitionPeerState(*peer, BrowserSignalingState::Closed);

    if (notifyRemote)
    {
        SendDisconnectPacket();
        if (m_Signaling != nullptr && m_Signaling->IsOpen())
        {
            BrowserSignalMessage closeMsg;
            closeMsg.Type = BrowserSignalType::Close;
            closeMsg.PeerId = BuildLocalPeerId();
            closeMsg.Payload = reason != nullptr ? reason : "disconnected";
            closeMsg.Mode = m_Config.Mode;
            m_Signaling->SendSignal(closeMsg);
        }
    }

    EraseDatagramMaskForPeer(this, connection);
    m_Peers.Erase(connection);
    m_Events.push_back(NetEvent{NetEventType::Disconnected,
                                connection,
                                0u,
                                {},
                                reason != nullptr ? reason : "disconnected"});
}

BrowserRealtimeTransport::PeerState* BrowserRealtimeTransport::FindSingleActivePeer()
{
    if (m_Peers.Empty())
        return nullptr;
    return &m_Peers.begin()->second;
}

std::string BrowserRealtimeTransport::BuildLocalPeerId() const
{
    return "peer-" + std::to_string(m_InstanceId);
}

std::unique_ptr<INetTransport> CreateBrowserRealtimeTransport(BrowserRealtimeConfig config)
{
    return std::make_unique<BrowserRealtimeTransport>(std::move(config));
}

std::unique_ptr<INetTransport> CreateBrowserRealtimeTransport(
    std::shared_ptr<IBrowserSignalingChannel> signaling,
    std::shared_ptr<IBrowserPacketLink> packetLink,
    BrowserRealtimeConfig config)
{
    return std::make_unique<BrowserRealtimeTransport>(
        std::move(signaling), std::move(packetLink), std::move(config));
}

void RegisterBrowserRealtimeTransports()
{
    RegisterNetTransport("webrtc", []() {
        BrowserRealtimeConfig config;
        config.Mode = BrowserTransportMode::WebRtc;
        return CreateBrowserRealtimeTransport(std::move(config));
    });
    RegisterNetTransport("webtransport", []() {
        BrowserRealtimeConfig config;
        config.Mode = BrowserTransportMode::WebTransport;
        return CreateBrowserRealtimeTransport(std::move(config));
    });
}

MockBrowserLinkPair CreateMockBrowserLinkPair(const BrowserLinkImpairment& aToB,
                                              const BrowserLinkImpairment& bToA)
{
    auto sigAtoB = std::make_shared<MockSignalPipe>();
    auto sigBtoA = std::make_shared<MockSignalPipe>();
    auto pktAtoB = std::make_shared<MockPacketPipe>(aToB);
    auto pktBtoA = std::make_shared<MockPacketPipe>(bToA);

    MockBrowserLinkPair pair;
    pair.EndpointA.Signaling = std::make_shared<MockSignalingEndpoint>(sigAtoB, sigBtoA);
    pair.EndpointA.PacketLink = std::make_shared<MockPacketEndpoint>(pktAtoB, pktBtoA);
    pair.EndpointB.Signaling = std::make_shared<MockSignalingEndpoint>(sigBtoA, sigAtoB);
    pair.EndpointB.PacketLink = std::make_shared<MockPacketEndpoint>(pktBtoA, pktAtoB);

    pair.Controls.SetAtoBImpairment = [pktAtoB](const BrowserLinkImpairment& impairment) {
        pktAtoB->SetImpairment(impairment);
    };
    pair.Controls.SetBtoAImpairment = [pktBtoA](const BrowserLinkImpairment& impairment) {
        pktBtoA->SetImpairment(impairment);
    };
    pair.Controls.DropNextPacketsAtoB = [pktAtoB](uint32 count) {
        pktAtoB->DropNextPackets(count);
    };
    pair.Controls.DropNextPacketsBtoA = [pktBtoA](uint32 count) {
        pktBtoA->DropNextPackets(count);
    };
    pair.Controls.FlushReorderBuffers = [pktAtoB, pktBtoA]() {
        pktAtoB->FlushReorderBuffer();
        pktBtoA->FlushReorderBuffer();
    };
    return pair;
}

} // namespace GameEngine::Networking
