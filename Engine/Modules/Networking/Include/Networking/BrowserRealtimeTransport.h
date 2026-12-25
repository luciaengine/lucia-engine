#pragma once

#include "Networking/NetTransport.h"
#include "Types/FlatMap.h"

#include <cstdint>
#include <deque>
#include <functional>
#include <memory>
#include <span>
#include <string>
#include <string_view>
#include <vector>

namespace GameEngine::Networking
{

/// Selects the underlying browser realtime transport protocol.
enum class BrowserTransportMode : uint8
{
    WebRtc = 0,
    WebTransport = 1,
};

/// Explicit signaling and session lifecycle state for a browser peer connection.
/// Transitions follow: Disconnected -> SignalingOffer -> SignalingAnswer -> Connected -> Closed.
enum class BrowserSignalingState : uint8
{
    Disconnected = 0,
    SignalingOffer = 1,
    SignalingAnswer = 2,
    Connected = 3,
    Closed = 4,
};

/// Signaling message categories exchanged out-of-band before and during a session.
enum class BrowserSignalType : uint8
{
    Offer = 0,
    Answer = 1,
    IceCandidate = 2,
    Close = 3,
};

/// Out-of-band signaling payload (session description offer/answer, ICE candidate, or close).
struct BrowserSignalMessage
{
    BrowserSignalType Type = BrowserSignalType::Offer;
    std::string PeerId;
    std::string Payload;
    BrowserTransportMode Mode = BrowserTransportMode::WebRtc;
};

/// Abstraction for exchanging signaling messages with a remote peer or signaling service.
/// Thread affinity: called from the transport owner thread unless the implementation documents
/// thread-safety (the built-in mock link pair is thread-safe).
class IBrowserSignalingChannel
{
  public:
    virtual ~IBrowserSignalingChannel() = default;

    virtual bool SendSignal(const BrowserSignalMessage& message) = 0;
    virtual bool PollSignal(BrowserSignalMessage& outMessage) = 0;
    virtual bool IsOpen() const = 0;
    virtual void Close() = 0;
};

/// Abstraction for sending and receiving raw binary frames over a browser data channel,
/// WebTransport session, or in-process mock link.
/// Thread affinity: called from the transport owner thread unless the implementation documents
/// thread-safety (the built-in mock link pair is thread-safe).
class IBrowserPacketLink
{
  public:
    virtual ~IBrowserPacketLink() = default;

    virtual bool SendPacket(std::span<const uint8> packet) = 0;
    virtual bool PollPacket(std::vector<uint8>& outPacket) = 0;
    virtual bool IsOpen() const = 0;
    virtual void Close() = 0;
};

/// Configuration for simulated packet loss, reordering, and MTU limits on mock browser links.
struct BrowserLinkImpairment
{
    float32 DropPercent = 0.0f;
    uint32 ReorderWindow = 0u;
    uint32 Seed = 1u;
    uint32 MaxPacketBytes = 0u;
};

/// One endpoint of an in-process mock browser signaling and packet link pair.
struct MockBrowserLinkEndpoint
{
    std::shared_ptr<IBrowserPacketLink> PacketLink;
    std::shared_ptr<IBrowserSignalingChannel> Signaling;
};

/// Deterministic test controls for an in-process mock browser link pair.
struct MockBrowserLinkControls
{
    std::function<void(const BrowserLinkImpairment&)> SetAtoBImpairment;
    std::function<void(const BrowserLinkImpairment&)> SetBtoAImpairment;
    std::function<void(uint32)> DropNextPacketsAtoB;
    std::function<void(uint32)> DropNextPacketsBtoA;
    std::function<void()> FlushReorderBuffers;
};

/// Paired mock endpoints and test controls for native end-to-end testing without a browser runtime.
struct MockBrowserLinkPair
{
    MockBrowserLinkEndpoint EndpointA;
    MockBrowserLinkEndpoint EndpointB;
    MockBrowserLinkControls Controls;
};

/// Runtime tuning parameters for BrowserRealtimeTransport.
struct BrowserRealtimeConfig
{
    BrowserTransportMode Mode = BrowserTransportMode::WebRtc;
    uint32 RetransmitTimeoutMs = 40u;
    uint32 MaxRetransmitCount = 16u;
    uint32 MaxDatagramBytes = kNetDefaultDatagramBytes;
    uint32 FragmentPayloadBytes = 1024u;
    uint32 ReceiveWindow = 256u;
    uint32 MaxReliableBufferedBytes = 16u << 20;
    uint32 KeepAliveIntervalMs = 2000u;
    uint32 PeerTimeoutMs = 15000u;
    bool AutoAnswerIncomingOffers = true;
    /// Optional monotonic millisecond clock override for deterministic unit tests.
    std::function<uint64()> ClockNowMs;
};

/// Diagnostic counters exported by BrowserRealtimeTransport.
struct BrowserTransportMetrics
{
    uint64 PacketsSent = 0u;
    uint64 PacketsReceived = 0u;
    uint64 PacketsRetransmitted = 0u;
    uint64 PacketsAcked = 0u;
    uint64 DatagramsSent = 0u;
    uint64 DatagramsReceived = 0u;
    uint64 OutOfOrderPackets = 0u;
    uint64 DuplicatePackets = 0u;
    uint64 DroppedMalformedPackets = 0u;
    uint64 SignalingOffersSent = 0u;
    uint64 SignalingOffersReceived = 0u;
    uint64 SignalingAnswersSent = 0u;
    uint64 SignalingAnswersReceived = 0u;
    uint64 IceCandidatesSent = 0u;
    uint64 IceCandidatesReceived = 0u;
};

#ifdef __EMSCRIPTEN__
/// C-ABI bridge hooks supplied by the browser JavaScript runtime when compiled with Emscripten.
/// Native builds do not link against or depend on these hooks.
struct EmscriptenBrowserBridgeHooks
{
    int (*Open)(const char* uri, int mode) = nullptr;
    int (*SendSignal)(int handle, int signalType, const char* peerId, const char* payload) = nullptr;
    int (*PollSignal)(int handle,
                      int* outSignalType,
                      char* outPeerId,
                      int peerIdCapacity,
                      char* outPayload,
                      int payloadCapacity) = nullptr;
    int (*SendPacket)(int handle, const uint8* data, int size) = nullptr;
    int (*PollPacket)(int handle, uint8* outData, int dataCapacity) = nullptr;
    void (*Close)(int handle) = nullptr;
};

/// Registers JavaScript runtime hooks used by CreateEmscriptenBrowserLink().
void SetEmscriptenBrowserBridgeHooks(const EmscriptenBrowserBridgeHooks& hooks);

/// Creates a signaling channel and packet link backed by the registered Emscripten JS bridge hooks.
MockBrowserLinkEndpoint CreateEmscriptenBrowserLink(std::string_view uri, BrowserTransportMode mode);
#endif

/// Clean-room browser realtime transport implementing INetTransport over pluggable signaling
/// and packet link abstractions (supporting `webrtc://` and `webtransport://` URI schemes).
/// Provides:
/// - Reliable ordered channels `[0, kNetChannelCount)` with framing, sequencing, fragmentation,
///   out-of-order reassembly, cumulative + selective ACK tracking, and resend queues.
/// - Unreliable low-latency datagrams bounded by `kNetDefaultDatagramBytes`.
/// - Explicit signaling state machine (`Disconnected -> SignalingOffer -> SignalingAnswer -> Connected -> Closed`).
/// - Thread affinity: single-threaded owner (game thread), matching INetTransport.
class BrowserRealtimeTransport final : public INetTransport
{
  public:
    explicit BrowserRealtimeTransport(BrowserRealtimeConfig config = {});
    BrowserRealtimeTransport(std::shared_ptr<IBrowserSignalingChannel> signaling,
                             std::shared_ptr<IBrowserPacketLink> packetLink,
                             BrowserRealtimeConfig config = {});
    ~BrowserRealtimeTransport() override;

    BrowserRealtimeTransport(const BrowserRealtimeTransport&) = delete;
    BrowserRealtimeTransport& operator=(const BrowserRealtimeTransport&) = delete;
    BrowserRealtimeTransport(BrowserRealtimeTransport&&) = delete;
    BrowserRealtimeTransport& operator=(BrowserRealtimeTransport&&) = delete;

    std::string_view Kind() const override;
    bool Listen(uint16 port) override;
    uint16 BoundPort() const override;
    ConnectionId Connect(std::string_view address) override;
    bool Send(ConnectionId connection, uint8 channel, std::span<const uint8> data) override;
    bool SendDatagram(ConnectionId connection, std::span<const uint8> data) override;
    void Disconnect(ConnectionId connection, const char* reason = nullptr) override;
    bool Poll(NetEvent& outEvent) override;
    NetConnectionStats GetStats(ConnectionId connection) const override;
    void Update() override;

    /// Returns the active protocol mode (`WebRtc` or `WebTransport`).
    BrowserTransportMode GetMode() const { return m_Config.Mode; }

    /// Returns the signaling lifecycle state for `connection`, or `Disconnected` if unknown.
    BrowserSignalingState GetSignalingState(ConnectionId connection) const;

    /// Returns the transport-level signaling state (useful before a connection event is emitted).
    BrowserSignalingState GetTransportSignalingState() const { return m_TransportState; }

    /// Sends an ICE candidate signaling message for an active peer connection.
    bool SendIceCandidate(ConnectionId connection, std::string_view candidate);

    /// Replaces the out-of-band signaling channel used for handshake negotiation.
    void AttachSignalingChannel(std::shared_ptr<IBrowserSignalingChannel> signaling);

    /// Replaces the underlying binary packet link used for framed data and datagrams.
    void AttachPacketLink(std::shared_ptr<IBrowserPacketLink> packetLink);

    /// Returns cumulative transport metrics.
    BrowserTransportMetrics GetMetrics() const { return m_Metrics; }

    /// Parses a `webrtc://` or `webtransport://` URI into its mode and non-empty endpoint string.
    static bool ParseUri(std::string_view uri, BrowserTransportMode& outMode, std::string& outEndpoint);

  private:
    struct PendingChunk
    {
        uint32 Seq = 0u;
        uint8 Channel = 0u;
        uint64 FirstSentMs = 0u;
        uint64 LastSentMs = 0u;
        uint32 RetryCount = 0u;
        bool Retransmitted = false;
        std::vector<uint8> Packet;
    };

    struct BufferedChunk
    {
        uint32 MsgId = 0u;
        uint32 FragIndex = 0u;
        uint32 FragCount = 1u;
        std::vector<uint8> Bytes;
    };

    struct FragmentAssembler
    {
        uint32 MessageId = 0u;
        uint32 FragmentCount = 0u;
        uint32 NextFragment = 0u;
        std::vector<uint8> Bytes;

        bool Append(uint32 messageId,
                    uint32 fragmentIndex,
                    uint32 fragmentCount,
                    std::vector<uint8>&& payload,
                    size_t maxFragmentBytes);
        std::vector<uint8> Take();
    };

    struct ChannelState
    {
        uint32 NextSendSeq = 0u;
        uint32 NextMsgId = 0u;
        uint32 NextRecvSeq = 0u;
        std::deque<PendingChunk> Outbox;
        FlatMap<uint32, BufferedChunk> Reorder;
        FragmentAssembler Assembler;
    };

    struct PeerState
    {
        ConnectionId Id = kInvalidConnectionId;
        std::string PeerId;
        bool IsInitiator = false;
        uint32 HandshakeNonce = 0u;
        BrowserSignalingState State = BrowserSignalingState::Disconnected;
        uint64 LastHandshakeSendMs = 0u;
        uint64 LastKeepAliveSendMs = 0u;
        uint64 LastReceivedMs = 0u;
        uint32 NextDatagramSendSeq = 0u;
        bool HasReceivedDatagram = false;
        uint32 HighestDatagramSeq = 0u;
        uint64 ReliableSendAttempts = 0u;
        uint64 ReliableRetransmits = 0u;
        uint64 DatagramsExpected = 0u;
        uint64 DatagramsLost = 0u;
        size_t BufferedBytes = 0u;
        ChannelState Channels[kNetChannelCount]{};
        NetConnectionStats Stats{};
    };

    uint64 NowMs() const;
    void ProcessSignaling();
    void ProcessIncomingPackets();
    void HandleSignalMessage(const BrowserSignalMessage& message);
    void HandlePacket(std::span<const uint8> packet);
    void HandleReliablePacket(PeerState& peer, uint8 channel, uint32 seq, uint32 msgId,
                              uint32 fragIndex, uint32 fragCount, const uint8* payload, size_t payloadLen);
    void HandleAckPacket(PeerState& peer, uint8 channel, uint32 explicitSeq,
                         uint32 cumulativeNext, uint32 aheadBits);
    void HandleDatagramPacket(PeerState& peer, uint32 datagramSeq,
                              const uint8* payload, size_t payloadLen);
    void SendReadyPacket(PeerState& peer);
    void SendReadyAckPacket(uint32 nonce);
    void SendAckPacket(uint8 channel, uint32 explicitSeq, uint32 cumulativeNext, uint32 aheadBits);
    void SendDisconnectPacket();
    void SendKeepAlivePacket(bool isAck, uint64 timestampMs);
    void UpdatePeerLossStats(PeerState& peer) const;
    void UpdatePeerRtt(PeerState& peer, float32 sampleMs) const;
    void TransitionPeerState(PeerState& peer, BrowserSignalingState newState);
    void ClosePeerInternal(ConnectionId connection, const char* reason, bool notifyRemote);
    PeerState* FindSingleActivePeer();
    std::string BuildLocalPeerId() const;

    BrowserRealtimeConfig m_Config;
    std::shared_ptr<IBrowserSignalingChannel> m_Signaling;
    std::shared_ptr<IBrowserPacketLink> m_PacketLink;
    bool m_Listening = false;
    uint16 m_BoundPort = 0u;
    ConnectionId m_NextConnectionId = 1u;
    uint32 m_NextNonce = 1u;
    uint64 m_InstanceId = 0u;
    BrowserSignalingState m_TransportState = BrowserSignalingState::Disconnected;
    FlatMap<ConnectionId, PeerState> m_Peers;
    FlatMap<ConnectionId, BrowserSignalingState> m_SignalingHistory;
    std::deque<NetEvent> m_Events;
    BrowserTransportMetrics m_Metrics{};
};

/// Creates a browser realtime transport using the supplied config (`webrtc://` or `webtransport://`).
std::unique_ptr<INetTransport> CreateBrowserRealtimeTransport(BrowserRealtimeConfig config = {});

/// Creates a browser realtime transport wired to explicit signaling and packet link instances.
std::unique_ptr<INetTransport> CreateBrowserRealtimeTransport(
    std::shared_ptr<IBrowserSignalingChannel> signaling,
    std::shared_ptr<IBrowserPacketLink> packetLink,
    BrowserRealtimeConfig config = {});

/// Registers the `webrtc` and `webtransport` URI schemes with RegisterNetTransport.
void RegisterBrowserRealtimeTransports();

/// Creates a paired in-process mock signaling channel and packet link with optional impairment.
MockBrowserLinkPair CreateMockBrowserLinkPair(const BrowserLinkImpairment& aToB = {},
                                              const BrowserLinkImpairment& bToA = {});

} // namespace GameEngine::Networking
