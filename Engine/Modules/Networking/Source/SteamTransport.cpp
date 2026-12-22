// SteamNetworkingSockets INetTransport adapted from Falcon (MIT, Copyright (c) 2026 Tebarem,
// https://github.com/Tebarem/falcon).

#include "Networking/SteamTransport.h"

#include "Mathematics/Interpolation.h"
#include "Networking/SteamClient.h"
#include "Types/FlatMap.h"
#include "Types/ParseNumber.h"

#include <algorithm>
#include <array>
#include <cstddef>
#include <cstring>
#include <deque>
#include <string>

namespace GameEngine::Networking
{
namespace
{

constexpr int32 kSteamSendUnreliable = 0;
constexpr int32 kSteamSendReliable = 8;
constexpr int32 kSteamConnStatusCallbackId = 1221;
constexpr int32 kSteamResultOk = 1;

// Matches Valve GameNetworkingSockets SteamNetConnectionStatusChangedCallback_t (callback 1221).
#pragma pack(push, 1)
struct SteamNetworkingIPAddrAbi
{
    uint8 Ipv6[16];
    uint16 Port;
};

struct SteamNetworkingIdentityAbi
{
    int32 Type;
    int32 Size;
    uint32 Reserved[32];
};
#pragma pack(pop)

#ifdef _WIN32
#pragma pack(push, 8)
#else
#pragma pack(push, 4)
#endif
struct SteamNetConnectionInfoAbi
{
    SteamNetworkingIdentityAbi IdentityRemote;
    int64 UserData;
    SteamListenSocket ListenSocket;
    SteamNetworkingIPAddrAbi AddrRemote;
    uint16 Pad1;
    uint32 PopRemote;
    uint32 PopRelay;
    int32 State;
    int32 EndReason;
    char EndDebug[128];
    char ConnectionDescription[128];
    int32 Flags;
    uint32 Reserved[63];
};

struct SteamConnStatusChangedLayout
{
    SteamNetConnection Conn = 0;
    SteamNetConnectionInfoAbi Info{};
    int32 OldState = 0;
};
#pragma pack(pop)

static_assert(sizeof(SteamNetworkingIPAddrAbi) == 18);
static_assert(sizeof(SteamNetworkingIdentityAbi) == 136);
static_assert(offsetof(SteamNetConnectionInfoAbi, UserData) == 136);
static_assert(offsetof(SteamNetConnectionInfoAbi, State) == 176);
static_assert(sizeof(SteamNetConnectionInfoAbi) == 696);
#ifdef _WIN32
static_assert(offsetof(SteamConnStatusChangedLayout, Info) == 8);
static_assert(offsetof(SteamConnStatusChangedLayout, OldState) == 704);
static_assert(sizeof(SteamConnStatusChangedLayout) == 712);
#else
static_assert(offsetof(SteamConnStatusChangedLayout, Info) == 4);
static_assert(offsetof(SteamConnStatusChangedLayout, OldState) == 700);
static_assert(sizeof(SteamConnStatusChangedLayout) == 704);
#endif

class SteamTransportImpl final : public INetTransport
{
  public:
    SteamTransportImpl(SteamClient& client, bool p2p)
        : m_Client(client), m_P2P(p2p)
    {
        m_ConnStatusListenerId = m_Client.RegisterCallbackListener(
            kSteamConnStatusCallbackId,
            [this](const SteamCallbackEvent& ev) { OnConnectionStatusChanged(ev); });
    }

    ~SteamTransportImpl() override
    {
        m_Client.UnregisterCallbackListener(m_ConnStatusListenerId);
        m_ConnStatusListenerId = 0ull;
        CloseAll();
    }

    std::string_view Kind() const override { return m_P2P ? "steam" : "steamip"; }

    bool Listen(uint16 port) override
    {
        void* sockets = Sockets();
        const SteamApiTable& t = m_Client.Table();
        if (sockets == nullptr)
            return false;

        if (m_PollGroup == 0u && t.NetCreatePollGroup != nullptr)
            m_PollGroup = t.NetCreatePollGroup(sockets);

        if (m_P2P)
        {
            if (t.NetCreateListenSocketP2P == nullptr)
                return false;
            m_ListenSocket = t.NetCreateListenSocketP2P(sockets, static_cast<int32>(port), 0, nullptr);
        }
        else
        {
            if (t.NetCreateListenSocketIP == nullptr)
                return false;
            SteamNetworkingIPAddrFlat addr{};
            addr.Port = port;
            m_ListenSocket = t.NetCreateListenSocketIP(sockets, &addr, 0, nullptr);
        }
        if (m_ListenSocket == 0u)
            return false;
        m_BoundPort = port;
        return true;
    }

    uint16 BoundPort() const override { return m_BoundPort; }

    ConnectionId Connect(std::string_view address) override
    {
        void* sockets = Sockets();
        const SteamApiTable& t = m_Client.Table();
        if (sockets == nullptr)
            return kInvalidConnectionId;

        if (m_PollGroup == 0u && t.NetCreatePollGroup != nullptr)
            m_PollGroup = t.NetCreatePollGroup(sockets);

        std::string_view endpoint = address;
        if (const size_t scheme = endpoint.find("://"); scheme != std::string_view::npos)
            endpoint = endpoint.substr(scheme + 3u);

        SteamNetConnection handle = 0u;
        if (m_P2P)
        {
            if (t.NetConnectP2P == nullptr || t.NetIdentitySetSteamID64 == nullptr)
                return kInvalidConnectionId;
            std::string_view idPart = endpoint;
            int32 virtualPort = 0;
            if (const size_t colon = endpoint.find(':'); colon != std::string_view::npos)
            {
                idPart = endpoint.substr(0u, colon);
                if (const auto parsedPort = ParseUnsigned(endpoint.substr(colon + 1u)))
                    virtualPort = static_cast<int32>(*parsedPort);
            }
            const auto steamId = ParseUnsigned(idPart);
            if (!steamId || *steamId == 0ull)
                return kInvalidConnectionId;
            SteamNetworkingIdentityFlat ident{};
            t.NetIdentitySetSteamID64(&ident, *steamId);
            handle = t.NetConnectP2P(sockets, &ident, virtualPort, 0, nullptr);
        }
        else
        {
            if (t.NetConnectByIPAddress == nullptr || t.NetIPAddrParseString == nullptr)
                return kInvalidConnectionId;
            const std::string epStr(endpoint);
            SteamNetworkingIPAddrFlat addr{};
            if (!t.NetIPAddrParseString(&addr, epStr.c_str()))
                return kInvalidConnectionId;
            handle = t.NetConnectByIPAddress(sockets, &addr, 0, nullptr);
        }
        if (handle == 0u)
            return kInvalidConnectionId;

        return RegisterSteamHandle(handle, true);
    }

    bool Send(ConnectionId connection, uint8 channel, std::span<const uint8> data) override
    {
        if (channel >= kNetChannelCount || data.size() > kNetMaxMessageBytes)
            return false;
        void* sockets = Sockets();
        const SteamApiTable& t = m_Client.Table();
        const SteamNetConnection* handlePtr = m_ConnToHandle.Find(connection);
        if (sockets == nullptr || handlePtr == nullptr || t.NetSendMessageToConnection == nullptr)
            return false;

        // Prepend the 1-byte logical channel id so peers recover exact channel index
        // independently of Steamworks lane numbering.
        std::vector<uint8> framed;
        framed.reserve(1u + data.size());
        framed.push_back(channel);
        framed.insert(framed.end(), data.begin(), data.end());

        int64 msgNum = 0;
        const int32 res = t.NetSendMessageToConnection(
            sockets, *handlePtr, framed.data(), static_cast<uint32>(framed.size()),
            kSteamSendReliable, &msgNum);
        if (res != kSteamResultOk)
            return false;
        if (NetConnectionStats* st = m_Stats.Find(connection))
            st->BytesSent += data.size();
        return true;
    }

    bool SendDatagram(ConnectionId connection, std::span<const uint8> data) override
    {
        if (data.size() > kNetDefaultDatagramBytes)
            return false;
        void* sockets = Sockets();
        const SteamApiTable& t = m_Client.Table();
        const SteamNetConnection* handlePtr = m_ConnToHandle.Find(connection);
        if (sockets == nullptr || handlePtr == nullptr || t.NetSendMessageToConnection == nullptr)
            return false;

        std::vector<uint8> framed;
        framed.reserve(1u + data.size());
        framed.push_back(0xFFu); // datagram sentinel
        framed.insert(framed.end(), data.begin(), data.end());

        int64 msgNum = 0;
        const int32 res = t.NetSendMessageToConnection(
            sockets, *handlePtr, framed.data(), static_cast<uint32>(framed.size()),
            kSteamSendUnreliable, &msgNum);
        if (res != kSteamResultOk)
            return false;
        if (NetConnectionStats* st = m_Stats.Find(connection))
            st->BytesSent += data.size();
        return true;
    }

    void Disconnect(ConnectionId connection, const char* reason) override
    {
        const SteamNetConnection* handlePtr = m_ConnToHandle.Find(connection);
        if (handlePtr == nullptr)
            return;
        const SteamNetConnection handle = *handlePtr;
        if (void* sockets = Sockets(); sockets != nullptr && m_Client.Table().NetCloseConnection != nullptr)
            m_Client.Table().NetCloseConnection(sockets, handle, 0, reason, false);
        m_ConnToHandle.Erase(connection);
        m_HandleToConn.Erase(handle);
        m_Stats.Erase(connection);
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
        NetConnectionStats out{};
        if (const NetConnectionStats* cached = m_Stats.Find(connection))
            out = *cached;

        void* sockets = Sockets();
        const SteamApiTable& t = m_Client.Table();
        const SteamNetConnection* handlePtr = m_ConnToHandle.Find(connection);
        if (sockets != nullptr && handlePtr != nullptr &&
            t.NetGetConnectionRealTimeStatus != nullptr)
        {
            SteamConnectionRealTimeStatusFlat rt{};
            if (t.NetGetConnectionRealTimeStatus(sockets, *handlePtr, &rt, 0, nullptr) ==
                kSteamResultOk)
            {
                out.RttMs = static_cast<float32>(rt.PingMs);
                out.LossPercent = (1.0f - Math::Clamp01(rt.ConnectionQualityLocal)) * 100.0f;
            }
        }
        return out;
    }

    void Update() override
    {
        m_Client.PumpCallbacks();
        void* sockets = Sockets();
        const SteamApiTable& t = m_Client.Table();
        if (sockets == nullptr || m_PollGroup == 0u ||
            t.NetReceiveMessagesOnPollGroup == nullptr)
        {
            return;
        }

        std::array<SteamNetworkingMessageFlat*, 64> msgs{};
        const int32 count = t.NetReceiveMessagesOnPollGroup(
            sockets, m_PollGroup, msgs.data(), static_cast<int32>(msgs.size()));
        for (int32 i = 0; i < count; ++i)
        {
            SteamNetworkingMessageFlat* msg = msgs[static_cast<size_t>(i)];
            if (msg == nullptr)
                continue;

            ConnectionId* connPtr = m_HandleToConn.Find(msg->Connection);
            if (connPtr != nullptr && msg->Data != nullptr && msg->Size >= 1)
            {
                const auto* raw = static_cast<const uint8*>(msg->Data);
                const uint8 tag = raw[0];
                const size_t payloadLen = static_cast<size_t>(msg->Size) - 1u;

                NetEvent ev;
                ev.Connection = *connPtr;
                if (tag == 0xFFu)
                {
                    ev.Type = NetEventType::Datagram;
                    ev.Channel = 0u;
                }
                else
                {
                    ev.Type = NetEventType::Message;
                    ev.Channel = tag < kNetChannelCount ? tag : 0u;
                }
                ev.Data.assign(raw + 1, raw + 1 + payloadLen);
                if (NetConnectionStats* st = m_Stats.Find(*connPtr))
                    st->BytesReceived += payloadLen;
                m_Events.push_back(std::move(ev));
            }
            if (msg->ReleaseFn != nullptr)
                msg->ReleaseFn(msg);
        }
    }

  private:
    void* Sockets() const
    {
        if (!m_Client.IsInitialized() || m_Client.Table().NetworkingSocketsAccessor == nullptr)
            return nullptr;
        return m_Client.Table().NetworkingSocketsAccessor();
    }

    ConnectionId RegisterSteamHandle(SteamNetConnection handle, bool emitConnected)
    {
        if (ConnectionId* existing = m_HandleToConn.Find(handle))
            return *existing;

        const ConnectionId id = m_NextConnId++;
        m_HandleToConn.InsertOrAssign(handle, id);
        m_ConnToHandle.InsertOrAssign(id, handle);
        m_Stats.InsertOrAssign(id, NetConnectionStats{});

        void* sockets = Sockets();
        const SteamApiTable& t = m_Client.Table();
        if (sockets != nullptr && m_PollGroup != 0u && t.NetSetConnectionPollGroup != nullptr)
            t.NetSetConnectionPollGroup(sockets, handle, m_PollGroup);
        if (sockets != nullptr && t.NetConfigureConnectionLanes != nullptr)
        {
            const int32 priorities[5] = {1, 1, 1, 1, 0};
            const uint16 weights[5] = {1, 1, 1, 1, 1};
            t.NetConfigureConnectionLanes(sockets, handle, 5, priorities, weights);
        }
        if (emitConnected)
            m_Events.push_back(NetEvent{NetEventType::Connected, id, 0u, {}, std::string(Kind())});
        return id;
    }

    void OnConnectionStatusChanged(const SteamCallbackEvent& ev)
    {
        if (ev.Payload.size() < sizeof(SteamConnStatusChangedLayout))
            return;
        SteamConnStatusChangedLayout info{};
        std::memcpy(&info, ev.Payload.data(), sizeof(info));

        void* sockets = Sockets();
        const SteamApiTable& t = m_Client.Table();
        if (sockets == nullptr)
            return;

        const int32 newState = info.Info.State;
        // Steam ESteamNetworkingConnectionState: 1 = Connecting, 3 = Connected, 4/5 = Closed.
        if (newState == 1 && m_ListenSocket != 0u && !m_HandleToConn.Contains(info.Conn))
        {
            if (t.NetAcceptConnection != nullptr &&
                t.NetAcceptConnection(sockets, info.Conn) == kSteamResultOk)
            {
                RegisterSteamHandle(info.Conn, true);
            }
        }
        else if (newState == 3 && !m_HandleToConn.Contains(info.Conn))
        {
            RegisterSteamHandle(info.Conn, true);
        }
        else if ((newState == 4 || newState == 5))
        {
            if (const ConnectionId* connPtr = m_HandleToConn.Find(info.Conn))
            {
                const ConnectionId id = *connPtr;
                m_HandleToConn.Erase(info.Conn);
                m_ConnToHandle.Erase(id);
                m_Stats.Erase(id);
                m_Events.push_back(
                    NetEvent{NetEventType::Disconnected, id, 0u, {}, "steam connection closed"});
            }
        }
    }

    void CloseAll()
    {
        void* sockets = Sockets();
        const SteamApiTable& t = m_Client.Table();
        if (sockets != nullptr)
        {
            if (t.NetCloseConnection != nullptr)
            {
                for (const auto& [connId, handle] : m_ConnToHandle)
                    t.NetCloseConnection(sockets, handle, 0, "transport closed", false);
            }
            if (m_ListenSocket != 0u && t.NetCloseListenSocket != nullptr)
                t.NetCloseListenSocket(sockets, m_ListenSocket);
            if (m_PollGroup != 0u && t.NetDestroyPollGroup != nullptr)
                t.NetDestroyPollGroup(sockets, m_PollGroup);
        }
        m_ListenSocket = 0u;
        m_PollGroup = 0u;
        m_HandleToConn.Clear();
        m_ConnToHandle.Clear();
        m_Stats.Clear();
    }

    SteamClient& m_Client;
    uint64 m_ConnStatusListenerId = 0ull;
    bool m_P2P = true;
    SteamListenSocket m_ListenSocket = 0u;
    SteamNetPollGroup m_PollGroup = 0u;
    uint16 m_BoundPort = 0u;
    ConnectionId m_NextConnId = 1u;
    FlatMap<SteamNetConnection, ConnectionId> m_HandleToConn;
    FlatMap<ConnectionId, SteamNetConnection> m_ConnToHandle;
    FlatMap<ConnectionId, NetConnectionStats> m_Stats;
    std::deque<NetEvent> m_Events;
};

} // namespace

std::unique_ptr<INetTransport> CreateSteamTransport(SteamClient& client, bool p2p)
{
    return std::make_unique<SteamTransportImpl>(client, p2p);
}

void RegisterSteamTransports(SteamClient& client)
{
    RegisterNetTransport("steam", [&client]() { return CreateSteamTransport(client, true); });
    RegisterNetTransport("steamip", [&client]() { return CreateSteamTransport(client, false); });
}

} // namespace GameEngine::Networking
