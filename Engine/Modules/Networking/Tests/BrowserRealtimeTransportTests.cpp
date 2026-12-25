#include "Networking/BrowserRealtimeTransport.h"

#include <gtest/gtest.h>

#include <cstdint>
#include <memory>
#include <span>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

using namespace GameEngine;
using namespace GameEngine::Networking;

namespace
{

struct TestClock
{
    uint64 NowMs = 1000u;

    std::function<uint64()> MakeCallback()
    {
        return [this]() { return NowMs; };
    }

    void Advance(uint64 deltaMs)
    {
        NowMs += deltaMs;
    }
};

struct TransportPair
{
    TestClock Clock;
    MockBrowserLinkPair Links;
    std::unique_ptr<BrowserRealtimeTransport> Client;
    std::unique_ptr<BrowserRealtimeTransport> Server;
    ConnectionId ClientConn = kInvalidConnectionId;
    ConnectionId ServerConn = kInvalidConnectionId;
};

TransportPair CreateConnectedPair(std::string_view uri,
                                  const BrowserLinkImpairment& aToB = {},
                                  const BrowserLinkImpairment& bToA = {},
                                  uint32 fragmentPayloadBytes = 256u,
                                  uint32 retransmitTimeoutMs = 40u)
{
    TransportPair pair;
    pair.Links = CreateMockBrowserLinkPair(aToB, bToA);

    BrowserRealtimeConfig clientCfg;
    clientCfg.FragmentPayloadBytes = fragmentPayloadBytes;
    clientCfg.RetransmitTimeoutMs = retransmitTimeoutMs;
    clientCfg.MaxRetransmitCount = 64u;
    clientCfg.PeerTimeoutMs = 60000u;
    clientCfg.KeepAliveIntervalMs = 0u;
    clientCfg.ClockNowMs = pair.Clock.MakeCallback();

    BrowserRealtimeConfig serverCfg = clientCfg;

    pair.Client = std::make_unique<BrowserRealtimeTransport>(
        pair.Links.EndpointA.Signaling, pair.Links.EndpointA.PacketLink, clientCfg);
    pair.Server = std::make_unique<BrowserRealtimeTransport>(
        pair.Links.EndpointB.Signaling, pair.Links.EndpointB.PacketLink, serverCfg);

    EXPECT_TRUE(pair.Server->Listen(0u));
    EXPECT_NE(pair.Server->BoundPort(), 0u);

    pair.ClientConn = pair.Client->Connect(uri);
    EXPECT_NE(pair.ClientConn, kInvalidConnectionId);

    for (int step = 0; step < 6; ++step)
    {
        pair.Server->Update();
        pair.Client->Update();
        pair.Links.Controls.FlushReorderBuffers();
        pair.Server->Update();
        pair.Client->Update();

        NetEvent ev;
        while (pair.Server->Poll(ev))
        {
            if (ev.Type == NetEventType::Connected)
                pair.ServerConn = ev.Connection;
        }
        while (pair.Client->Poll(ev))
        {
            if (ev.Type == NetEventType::Connected)
                pair.ClientConn = ev.Connection;
        }
        if (pair.Client->GetSignalingState(pair.ClientConn) == BrowserSignalingState::Connected &&
            pair.ServerConn != kInvalidConnectionId &&
            pair.Server->GetSignalingState(pair.ServerConn) == BrowserSignalingState::Connected)
        {
            break;
        }
        pair.Clock.Advance(retransmitTimeoutMs + 5u);
    }

    return pair;
}

std::vector<uint8> MakePatternBytes(size_t count, uint8 seed)
{
    std::vector<uint8> bytes(count);
    for (size_t i = 0u; i < count; ++i)
        bytes[i] = static_cast<uint8>((static_cast<size_t>(seed) + i * 31u) & 0xFFu);
    return bytes;
}

std::vector<NetEvent> DrainEvents(INetTransport& transport)
{
    std::vector<NetEvent> events;
    NetEvent ev;
    while (transport.Poll(ev))
        events.push_back(std::move(ev));
    return events;
}

void PumpBoth(TransportPair& pair, int iterations, uint64 advanceMsPerStep = 0u)
{
    for (int i = 0; i < iterations; ++i)
    {
        if (advanceMsPerStep > 0u)
            pair.Clock.Advance(advanceMsPerStep);
        pair.Links.Controls.FlushReorderBuffers();
        pair.Client->Update();
        pair.Server->Update();
        pair.Client->Update();
    }
}

} // namespace

TEST(BrowserRealtimeTransportTests, ParsesValidUrisAndRejectsInvalidSchemes)
{
    BrowserTransportMode mode = BrowserTransportMode::WebRtc;
    std::string endpoint;

    EXPECT_TRUE(BrowserRealtimeTransport::ParseUri("webrtc://room-alpha/peer-1", mode, endpoint));
    EXPECT_EQ(mode, BrowserTransportMode::WebRtc);
    EXPECT_EQ(endpoint, "room-alpha/peer-1");

    EXPECT_TRUE(
        BrowserRealtimeTransport::ParseUri("WEBTRANSPORT://game.example:4433/play", mode, endpoint));
    EXPECT_EQ(mode, BrowserTransportMode::WebTransport);
    EXPECT_EQ(endpoint, "game.example:4433/play");

    EXPECT_FALSE(BrowserRealtimeTransport::ParseUri("webrtc://", mode, endpoint));
    EXPECT_FALSE(BrowserRealtimeTransport::ParseUri("webtransport://", mode, endpoint));
    EXPECT_FALSE(BrowserRealtimeTransport::ParseUri("udp://127.0.0.1:7777", mode, endpoint));
    EXPECT_FALSE(BrowserRealtimeTransport::ParseUri("", mode, endpoint));

    RegisterBrowserRealtimeTransports();
    std::string_view resolvedEndpoint;
    auto webrtc = CreateNetTransport("webrtc://lobby-42", &resolvedEndpoint);
    ASSERT_NE(webrtc, nullptr);
    EXPECT_EQ(webrtc->Kind(), "webrtc");
    EXPECT_EQ(resolvedEndpoint, "lobby-42");

    auto webtransport = CreateNetTransport("webtransport://edge.local:4433", &resolvedEndpoint);
    ASSERT_NE(webtransport, nullptr);
    EXPECT_EQ(webtransport->Kind(), "webtransport");
    EXPECT_EQ(resolvedEndpoint, "edge.local:4433");
}

TEST(BrowserRealtimeTransportTests, SignalingHandshakeTransitionsThroughAllStatesAndDisconnects)
{
    TestClock clock;
    auto links = CreateMockBrowserLinkPair();

    BrowserRealtimeConfig config;
    config.ClockNowMs = clock.MakeCallback();
    config.KeepAliveIntervalMs = 0u;
    config.RetransmitTimeoutMs = 40u;

    BrowserRealtimeTransport client(links.EndpointA.Signaling, links.EndpointA.PacketLink, config);
    BrowserRealtimeTransport server(links.EndpointB.Signaling, links.EndpointB.PacketLink, config);

    EXPECT_EQ(client.GetTransportSignalingState(), BrowserSignalingState::Disconnected);
    EXPECT_EQ(server.GetTransportSignalingState(), BrowserSignalingState::Disconnected);

    ASSERT_TRUE(server.Listen(8443u));
    EXPECT_EQ(server.BoundPort(), 8443u);

    const ConnectionId clientConn = client.Connect("webtransport://session.local:8443/match");
    ASSERT_NE(clientConn, kInvalidConnectionId);
    EXPECT_EQ(client.Kind(), "webtransport");
    EXPECT_EQ(client.GetSignalingState(clientConn), BrowserSignalingState::SignalingOffer);

    // Sending before handshake completes must fail.
    const std::vector<uint8> earlyPayload = MakePatternBytes(8u, 1u);
    EXPECT_FALSE(client.Send(clientConn, 0u, earlyPayload));
    EXPECT_FALSE(client.SendDatagram(clientConn, earlyPayload));

    // Exchange ICE candidate during signaling.
    EXPECT_TRUE(client.SendIceCandidate(clientConn, "candidate:1 1 UDP 2122252543 127.0.0.1 50000 typ host"));

    // Server processes Offer + ICE candidate, emits Answer -> SignalingAnswer.
    server.Update();
    EXPECT_EQ(server.GetTransportSignalingState(), BrowserSignalingState::SignalingAnswer);
    EXPECT_EQ(server.GetMetrics().SignalingOffersReceived, 1u);
    EXPECT_EQ(server.GetMetrics().SignalingAnswersSent, 1u);
    EXPECT_EQ(server.GetMetrics().IceCandidatesReceived, 1u);

    // Client processes Answer -> SignalingAnswer, sends Ready.
    client.Update();
    EXPECT_EQ(client.GetSignalingState(clientConn), BrowserSignalingState::SignalingAnswer);
    EXPECT_EQ(client.GetMetrics().SignalingAnswersReceived, 1u);

    // Server receives Ready -> Connected, emits ReadyAck.
    server.Update();
    EXPECT_EQ(server.GetTransportSignalingState(), BrowserSignalingState::Connected);
    auto serverEvents = DrainEvents(server);
    ASSERT_EQ(serverEvents.size(), 1u);
    EXPECT_EQ(serverEvents[0].Type, NetEventType::Connected);
    EXPECT_EQ(serverEvents[0].Text, "webtransport");
    const ConnectionId serverConn = serverEvents[0].Connection;
    EXPECT_EQ(server.GetSignalingState(serverConn), BrowserSignalingState::Connected);

    // Client receives ReadyAck -> Connected.
    client.Update();
    EXPECT_EQ(client.GetSignalingState(clientConn), BrowserSignalingState::Connected);
    auto clientEvents = DrainEvents(client);
    ASSERT_EQ(clientEvents.size(), 1u);
    EXPECT_EQ(clientEvents[0].Type, NetEventType::Connected);
    EXPECT_EQ(clientEvents[0].Text, "webtransport");

    // Client disconnects -> both sides reach Closed.
    client.Disconnect(clientConn, "test finished");
    EXPECT_EQ(client.GetSignalingState(clientConn), BrowserSignalingState::Closed);
    clientEvents = DrainEvents(client);
    ASSERT_EQ(clientEvents.size(), 1u);
    EXPECT_EQ(clientEvents[0].Type, NetEventType::Disconnected);

    server.Update();
    EXPECT_EQ(server.GetSignalingState(serverConn), BrowserSignalingState::Closed);
    serverEvents = DrainEvents(server);
    ASSERT_EQ(serverEvents.size(), 1u);
    EXPECT_EQ(serverEvents[0].Type, NetEventType::Disconnected);
}

TEST(BrowserRealtimeTransportTests, HandshakeRecoversFromDroppedReadyPacket)
{
    TestClock clock;
    auto links = CreateMockBrowserLinkPair();

    BrowserRealtimeConfig config;
    config.ClockNowMs = clock.MakeCallback();
    config.RetransmitTimeoutMs = 30u;
    config.KeepAliveIntervalMs = 0u;

    BrowserRealtimeTransport client(links.EndpointA.Signaling, links.EndpointA.PacketLink, config);
    BrowserRealtimeTransport server(links.EndpointB.Signaling, links.EndpointB.PacketLink, config);
    ASSERT_TRUE(server.Listen(0u));

    const ConnectionId clientConn = client.Connect("webrtc://room-retry");
    ASSERT_NE(clientConn, kInvalidConnectionId);

    // Drop the client's first Ready packet.
    links.Controls.DropNextPacketsAtoB(1u);
    server.Update();
    client.Update();
    server.Update();
    EXPECT_EQ(client.GetSignalingState(clientConn), BrowserSignalingState::SignalingAnswer);
    EXPECT_EQ(server.GetTransportSignalingState(), BrowserSignalingState::SignalingAnswer);

    // Advance past timeout so client retransmits Ready.
    clock.Advance(35u);
    client.Update();
    server.Update();
    client.Update();

    EXPECT_EQ(client.GetSignalingState(clientConn), BrowserSignalingState::Connected);
    EXPECT_EQ(server.GetTransportSignalingState(), BrowserSignalingState::Connected);
}

TEST(BrowserRealtimeTransportTests, ReliableConnectWithoutSignalingFailsCleanly)
{
    auto transport = CreateBrowserRealtimeTransport();
    ASSERT_NE(transport, nullptr);
    EXPECT_EQ(transport->Connect("webrtc://no-signaling"), kInvalidConnectionId);
}

TEST(BrowserRealtimeTransportTests, ReliableOrderedDeliverySurvivesReordering)
{
    auto pair = CreateConnectedPair("webrtc://reorder-test");
    ASSERT_EQ(pair.Client->GetSignalingState(pair.ClientConn), BrowserSignalingState::Connected);

    BrowserLinkImpairment reorder;
    reorder.ReorderWindow = 4u;
    pair.Links.Controls.SetAtoBImpairment(reorder);

    constexpr int kMessageCount = 12;
    std::vector<std::vector<uint8>> expected;
    for (int i = 0; i < kMessageCount; ++i)
    {
        auto payload = MakePatternBytes(32u + static_cast<size_t>(i), static_cast<uint8>(i + 1));
        ASSERT_TRUE(pair.Client->Send(pair.ClientConn, 0u, payload));
        expected.push_back(std::move(payload));
    }

    PumpBoth(pair, 8, 5u);

    auto events = DrainEvents(*pair.Server);
    ASSERT_EQ(events.size(), static_cast<size_t>(kMessageCount));
    for (int i = 0; i < kMessageCount; ++i)
    {
        EXPECT_EQ(events[static_cast<size_t>(i)].Type, NetEventType::Message);
        EXPECT_EQ(events[static_cast<size_t>(i)].Channel, 0u);
        EXPECT_EQ(events[static_cast<size_t>(i)].Data, expected[static_cast<size_t>(i)]);
    }
    EXPECT_GT(pair.Server->GetMetrics().OutOfOrderPackets, 0u);
}

TEST(BrowserRealtimeTransportTests, ReliableOrderedDeliveryRecoversFromDropsAndFragmentation)
{
    auto pair = CreateConnectedPair("webrtc://loss-and-frag", {}, {}, 128u, 40u);
    ASSERT_EQ(pair.Client->GetSignalingState(pair.ClientConn), BrowserSignalingState::Connected);

    // Drop the first two reliable fragments on the wire.
    pair.Links.Controls.DropNextPacketsAtoB(2u);

    const std::vector<uint8> largeMsg = MakePatternBytes(700u, 0x22u); // 6 fragments of <=128 bytes
    const std::vector<uint8> emptyMsg;
    const std::vector<uint8> tailMsg = MakePatternBytes(48u, 0x77u);

    ASSERT_TRUE(pair.Client->Send(pair.ClientConn, 0u, largeMsg));
    ASSERT_TRUE(pair.Client->Send(pair.ClientConn, 0u, emptyMsg));
    ASSERT_TRUE(pair.Client->Send(pair.ClientConn, 0u, tailMsg));

    // Before timeout, out-of-order fragments are buffered; largeMsg has not been delivered yet.
    pair.Server->Update();
    EXPECT_TRUE(DrainEvents(*pair.Server).empty());

    // Advance past retransmit timeout and pump until all fragments are recovered.
    PumpBoth(pair, 10, 45u);

    auto events = DrainEvents(*pair.Server);
    ASSERT_EQ(events.size(), 3u);
    EXPECT_EQ(events[0].Data, largeMsg);
    EXPECT_EQ(events[1].Data, emptyMsg);
    EXPECT_EQ(events[2].Data, tailMsg);
    EXPECT_GE(pair.Client->GetMetrics().PacketsRetransmitted, 2u);
    EXPECT_GT(pair.Client->GetStats(pair.ClientConn).LossPercent, 0.0f);
}

TEST(BrowserRealtimeTransportTests, ReliableDeliveryHandlesCombinedRandomDropsAndReordering)
{
    auto pair = CreateConnectedPair("webtransport://impaired-stress", {}, {}, 128u, 30u);
    ASSERT_EQ(pair.Client->GetSignalingState(pair.ClientConn), BrowserSignalingState::Connected);

    BrowserLinkImpairment aToB;
    aToB.DropPercent = 25.0f;
    aToB.ReorderWindow = 3u;
    aToB.Seed = 1337u;

    BrowserLinkImpairment bToA;
    bToA.DropPercent = 15.0f;
    bToA.ReorderWindow = 2u;
    bToA.Seed = 4242u;

    pair.Links.Controls.SetAtoBImpairment(aToB);
    pair.Links.Controls.SetBtoAImpairment(bToA);

    constexpr int kCount = 24;
    std::vector<std::vector<uint8>> expected;
    for (int i = 0; i < kCount; ++i)
    {
        const size_t size = (i % 5 == 0) ? 320u : 40u;
        auto payload = MakePatternBytes(size, static_cast<uint8>(i * 9 + 3));
        ASSERT_TRUE(pair.Client->Send(pair.ClientConn, 1u, payload));
        expected.push_back(std::move(payload));
    }

    // Also include a message whose ACK gets dropped so duplicate suppression is exercised.
    std::vector<NetEvent> received;
    for (int step = 0; step < 120 && received.size() < static_cast<size_t>(kCount); ++step)
    {
        pair.Clock.Advance(35u);
        pair.Links.Controls.FlushReorderBuffers();
        pair.Server->Update();
        pair.Client->Update();
        auto batch = DrainEvents(*pair.Server);
        for (auto& ev : batch)
            received.push_back(std::move(ev));
    }

    ASSERT_EQ(received.size(), static_cast<size_t>(kCount));
    for (int i = 0; i < kCount; ++i)
    {
        EXPECT_EQ(received[static_cast<size_t>(i)].Type, NetEventType::Message);
        EXPECT_EQ(received[static_cast<size_t>(i)].Channel, 1u);
        EXPECT_EQ(received[static_cast<size_t>(i)].Data, expected[static_cast<size_t>(i)]);
    }
    EXPECT_GT(pair.Client->GetMetrics().PacketsRetransmitted, 0u);
    EXPECT_GT(pair.Client->GetStats(pair.ClientConn).LossPercent, 0.0f);
}

TEST(BrowserRealtimeTransportTests, DuplicateReliablePacketIsSuppressedAfterLostAck)
{
    auto pair = CreateConnectedPair("webrtc://dup-ack", {}, {}, 256u, 30u);
    ASSERT_EQ(pair.Client->GetSignalingState(pair.ClientConn), BrowserSignalingState::Connected);

    // Drop the ACK coming back from server to client.
    pair.Links.Controls.DropNextPacketsBtoA(1u);

    const auto payload = MakePatternBytes(64u, 0x55u);
    ASSERT_TRUE(pair.Client->Send(pair.ClientConn, 0u, payload));

    pair.Server->Update();
    auto firstBatch = DrainEvents(*pair.Server);
    ASSERT_EQ(firstBatch.size(), 1u);
    EXPECT_EQ(firstBatch[0].Data, payload);

    // Client never saw the ACK, so it retransmits after timeout.
    PumpBoth(pair, 4, 35u);
    EXPECT_TRUE(DrainEvents(*pair.Server).empty());
    EXPECT_GE(pair.Server->GetMetrics().DuplicatePackets, 1u);
}

TEST(BrowserRealtimeTransportTests, UnreliableDatagramsEnforceMaxSizeAndFireAndForget)
{
    auto pair = CreateConnectedPair("webtransport://datagram-test");
    ASSERT_EQ(pair.Client->GetSignalingState(pair.ClientConn), BrowserSignalingState::Connected);

    EXPECT_EQ(pair.Client->GetStats(pair.ClientConn).MaxDatagramBytes, kNetDefaultDatagramBytes);

    const auto maxDatagram = MakePatternBytes(kNetDefaultDatagramBytes, 0x10u);
    const auto oversized = MakePatternBytes(kNetDefaultDatagramBytes + 1u, 0x11u);

    EXPECT_FALSE(pair.Client->SendDatagram(pair.ClientConn, oversized));
    EXPECT_EQ(pair.Client->GetStats(pair.ClientConn).BytesSent, 0u);

    ASSERT_TRUE(pair.Client->SendDatagram(pair.ClientConn, maxDatagram));
    pair.Server->Update();

    auto events = DrainEvents(*pair.Server);
    ASSERT_EQ(events.size(), 1u);
    EXPECT_EQ(events[0].Type, NetEventType::Datagram);
    EXPECT_EQ(events[0].Data, maxDatagram);

    // Drop 2 of 10 subsequent datagrams and confirm they are not retransmitted.
    for (uint32 i = 0u; i < 10u; ++i)
    {
        if (i == 2u || i == 6u)
            pair.Links.Controls.DropNextPacketsAtoB(1u);
        const auto dgram = MakePatternBytes(24u, static_cast<uint8>(i));
        ASSERT_TRUE(pair.Client->SendDatagram(pair.ClientConn, dgram));
    }

    PumpBoth(pair, 6, 50u);
    auto datagramEvents = DrainEvents(*pair.Server);
    EXPECT_EQ(datagramEvents.size(), 8u);
    EXPECT_EQ(pair.Client->GetMetrics().PacketsRetransmitted, 0u);

    // Total received datagrams = 1 + 10 expected, 2 lost -> 18.18% loss on server.
    const NetConnectionStats serverStats = pair.Server->GetStats(pair.ServerConn);
    EXPECT_NEAR(serverStats.LossPercent, (2.0f / 11.0f) * 100.0f, 0.05f);
}

TEST(BrowserRealtimeTransportTests, MultiChannelIsolationPreventsHeadOfLineBlocking)
{
    auto pair = CreateConnectedPair("webrtc://multichannel", {}, {}, 256u, 50u);
    ASSERT_EQ(pair.Client->GetSignalingState(pair.ClientConn), BrowserSignalingState::Connected);

    // Invalid channel index must be rejected.
    const auto invalidChData = MakePatternBytes(16u, 0xAAu);
    EXPECT_FALSE(pair.Client->Send(pair.ClientConn, kNetChannelCount, invalidChData));

    // Drop the first packet on channel 0 to stall channel 0 temporarily.
    pair.Links.Controls.DropNextPacketsAtoB(1u);
    const auto ch0First = MakePatternBytes(32u, 0x01u);
    const auto ch0Second = MakePatternBytes(32u, 0x02u);
    ASSERT_TRUE(pair.Client->Send(pair.ClientConn, 0u, ch0First));
    ASSERT_TRUE(pair.Client->Send(pair.ClientConn, 0u, ch0Second));

    // Immediately send messages on channels 1, 2, 3 and an unreliable datagram.
    const auto ch1Msg = MakePatternBytes(32u, 0x11u);
    const auto ch2Msg = MakePatternBytes(32u, 0x22u);
    const auto ch3Msg = MakePatternBytes(32u, 0x33u);
    const auto dgram = MakePatternBytes(16u, 0x44u);
    ASSERT_TRUE(pair.Client->Send(pair.ClientConn, 1u, ch1Msg));
    ASSERT_TRUE(pair.Client->Send(pair.ClientConn, 2u, ch2Msg));
    ASSERT_TRUE(pair.Client->Send(pair.ClientConn, 3u, ch3Msg));
    ASSERT_TRUE(pair.Client->SendDatagram(pair.ClientConn, dgram));

    // Without waiting for retransmit timeout, channels 1..3 and datagram arrive immediately.
    pair.Server->Update();
    auto immediate = DrainEvents(*pair.Server);
    ASSERT_EQ(immediate.size(), 4u);
    EXPECT_EQ(immediate[0].Channel, 1u);
    EXPECT_EQ(immediate[0].Data, ch1Msg);
    EXPECT_EQ(immediate[1].Channel, 2u);
    EXPECT_EQ(immediate[1].Data, ch2Msg);
    EXPECT_EQ(immediate[2].Channel, 3u);
    EXPECT_EQ(immediate[2].Data, ch3Msg);
    EXPECT_EQ(immediate[3].Type, NetEventType::Datagram);
    EXPECT_EQ(immediate[3].Data, dgram);

    // Advance past timeout so channel 0 recovers in exact order.
    PumpBoth(pair, 6, 55u);
    auto delayed = DrainEvents(*pair.Server);
    ASSERT_EQ(delayed.size(), 2u);
    EXPECT_EQ(delayed[0].Channel, 0u);
    EXPECT_EQ(delayed[0].Data, ch0First);
    EXPECT_EQ(delayed[1].Channel, 0u);
    EXPECT_EQ(delayed[1].Data, ch0Second);
}

TEST(BrowserRealtimeTransportTests, StatsTrackBytesRttAndLossAccurately)
{
    auto pair = CreateConnectedPair("webrtc://stats-test", {}, {}, 256u, 40u);
    ASSERT_EQ(pair.Client->GetSignalingState(pair.ClientConn), BrowserSignalingState::Connected);

    const auto relA = MakePatternBytes(100u, 1u);
    const auto relB = MakePatternBytes(150u, 2u);
    const auto dg = MakePatternBytes(50u, 3u);

    ASSERT_TRUE(pair.Client->Send(pair.ClientConn, 0u, relA));
    ASSERT_TRUE(pair.Client->Send(pair.ClientConn, 2u, relB));
    ASSERT_TRUE(pair.Client->SendDatagram(pair.ClientConn, dg));

    // Simulate 14ms RTT before processing ACK.
    pair.Clock.Advance(14u);
    pair.Server->Update();
    pair.Client->Update();

    const NetConnectionStats clientStats = pair.Client->GetStats(pair.ClientConn);
    const NetConnectionStats serverStats = pair.Server->GetStats(pair.ServerConn);

    EXPECT_EQ(clientStats.BytesSent, 300u);
    EXPECT_EQ(serverStats.BytesReceived, 300u);
    EXPECT_FLOAT_EQ(clientStats.LossPercent, 0.0f);
    EXPECT_FLOAT_EQ(serverStats.LossPercent, 0.0f);
    EXPECT_NEAR(clientStats.RttMs, 14.0f, 0.5f);

    // Inject malformed frame directly on the packet link; verify counter increments safely.
    const uint8 garbage[] = {0xDEu, 0xADu, 0xBEu, 0xEFu, 0x01u, 0x02u, 0x03u};
    ASSERT_TRUE(pair.Links.EndpointA.PacketLink->SendPacket(garbage));
    pair.Server->Update();
    EXPECT_EQ(pair.Server->GetMetrics().DroppedMalformedPackets, 1u);
}
