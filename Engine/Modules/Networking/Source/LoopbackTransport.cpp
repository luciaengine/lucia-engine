#include "Networking/LoopbackTransport.h"

#include "Types/FlatMap.h"
#include "Types/ParseNumber.h"

#include <atomic>
#include <deque>
#include <memory>
#include <mutex>
#include <string>

namespace GameEngine::Networking
{
namespace
{

class LoopbackTransportImpl;

struct LoopbackHub
{
    std::mutex Mutex;
    FlatMap<uint16, LoopbackTransportImpl*> Listeners;
    uint16 NextEphemeralPort = 40000u;
    std::atomic<uint64> NextEndpointId{1u};
};

LoopbackHub& GetLoopbackHub()
{
    static LoopbackHub s_Hub;
    return s_Hub;
}

class LoopbackTransportImpl final : public INetTransport
{
  public:
    LoopbackTransportImpl() : m_SelfId(GetLoopbackHub().NextEndpointId.fetch_add(1u)) {}

    ~LoopbackTransportImpl() override { CloseAll(); }

    std::string_view Kind() const override { return "loopback"; }

    bool Listen(uint16 port) override
    {
        LoopbackHub& hub = GetLoopbackHub();
        const std::lock_guard<std::mutex> lock(hub.Mutex);
        if (m_ListenPort != 0u)
            hub.Listeners.Erase(m_ListenPort);

        uint16 assigned = port;
        if (assigned == 0u)
        {
            while (assigned == 0u || hub.Listeners.Contains(assigned))
                assigned = hub.NextEphemeralPort++;
        }
        else if (hub.Listeners.Contains(assigned))
        {
            return false;
        }
        m_ListenPort = assigned;
        hub.Listeners.InsertOrAssign(assigned, this);
        return true;
    }

    uint16 BoundPort() const override { return m_ListenPort; }

    ConnectionId Connect(std::string_view address) override
    {
        std::string_view hostPort = address;
        if (const size_t scheme = hostPort.find("://"); scheme != std::string_view::npos)
            hostPort = hostPort.substr(scheme + 3u);
        if (const size_t colon = hostPort.rfind(':'); colon != std::string_view::npos)
            hostPort = hostPort.substr(colon + 1u);

        const auto parsedPort = ParseUnsigned(hostPort);
        if (!parsedPort || *parsedPort == 0u || *parsedPort > 65535u)
            return kInvalidConnectionId;
        const uint16 targetPort = static_cast<uint16>(*parsedPort);

        LoopbackHub& hub = GetLoopbackHub();
        const std::lock_guard<std::mutex> lock(hub.Mutex);
        LoopbackTransportImpl** found = hub.Listeners.Find(targetPort);
        if (found == nullptr || *found == nullptr)
            return kInvalidConnectionId;

        LoopbackTransportImpl* server = *found;
        const ConnectionId localConn = m_NextConnId++;
        const ConnectionId remoteConn = server->m_NextConnId++;

        {
            const std::lock_guard<std::mutex> qLock(m_Mutex);
            m_Peers.InsertOrAssign(localConn, PeerLink{server, remoteConn, {}});
            m_Events.push_back(NetEvent{NetEventType::Connected, localConn, 0u, {}, "loopback"});
        }
        {
            const std::lock_guard<std::mutex> sLock(server->m_Mutex);
            server->m_Peers.InsertOrAssign(remoteConn, PeerLink{this, localConn, {}});
            server->m_Events.push_back(NetEvent{NetEventType::Connected, remoteConn, 0u, {}, "loopback"});
        }
        return localConn;
    }

    bool Send(ConnectionId connection, uint8 channel, std::span<const uint8> data) override
    {
        if (channel >= kNetChannelCount || data.size() > kNetMaxMessageBytes)
            return false;
        return EnqueueToPeer(connection, NetEventType::Message, channel, data);
    }

    bool SendDatagram(ConnectionId connection, std::span<const uint8> data) override
    {
        if (data.size() > kNetDefaultDatagramBytes)
            return false;
        return EnqueueToPeer(connection, NetEventType::Datagram, 0u, data);
    }

    void Disconnect(ConnectionId connection, const char* reason) override
    {
        PeerLink link{};
        {
            const std::lock_guard<std::mutex> lock(m_Mutex);
            PeerLink* found = m_Peers.Find(connection);
            if (found == nullptr)
                return;
            link = *found;
            m_Peers.Erase(connection);
            m_Events.push_back(NetEvent{NetEventType::Disconnected, connection, 0u, {},
                                        reason ? reason : "disconnected"});
        }
        if (link.Remote != nullptr)
        {
            const std::lock_guard<std::mutex> rLock(link.Remote->m_Mutex);
            if (link.Remote->m_Peers.Erase(link.RemoteId))
            {
                link.Remote->m_Events.push_back(
                    NetEvent{NetEventType::Disconnected, link.RemoteId, 0u, {},
                             reason ? reason : "peer disconnected"});
            }
        }
    }

    bool Poll(NetEvent& outEvent) override
    {
        const std::lock_guard<std::mutex> lock(m_Mutex);
        if (m_Events.empty())
            return false;
        outEvent = std::move(m_Events.front());
        m_Events.pop_front();
        return true;
    }

    NetConnectionStats GetStats(ConnectionId connection) const override
    {
        const std::lock_guard<std::mutex> lock(m_Mutex);
        if (const PeerLink* found = m_Peers.Find(connection))
            return found->Stats;
        return {};
    }

    void Update() override {}

  private:
    struct PeerLink
    {
        LoopbackTransportImpl* Remote = nullptr;
        ConnectionId RemoteId = kInvalidConnectionId;
        NetConnectionStats Stats{};
    };

    bool EnqueueToPeer(ConnectionId connection, NetEventType type, uint8 channel,
                       std::span<const uint8> data)
    {
        LoopbackTransportImpl* remote = nullptr;
        ConnectionId remoteId = kInvalidConnectionId;
        {
            const std::lock_guard<std::mutex> lock(m_Mutex);
            PeerLink* found = m_Peers.Find(connection);
            if (found == nullptr || found->Remote == nullptr)
                return false;
            found->Stats.BytesSent += data.size();
            remote = found->Remote;
            remoteId = found->RemoteId;
        }
        {
            const std::lock_guard<std::mutex> rLock(remote->m_Mutex);
            PeerLink* remoteLink = remote->m_Peers.Find(remoteId);
            if (remoteLink == nullptr)
                return false;
            remoteLink->Stats.BytesReceived += data.size();
            NetEvent ev;
            ev.Type = type;
            ev.Connection = remoteId;
            ev.Channel = channel;
            ev.Data.assign(data.begin(), data.end());
            remote->m_Events.push_back(std::move(ev));
        }
        return true;
    }

    void CloseAll()
    {
        if (m_ListenPort != 0u)
        {
            LoopbackHub& hub = GetLoopbackHub();
            const std::lock_guard<std::mutex> lock(hub.Mutex);
            if (LoopbackTransportImpl** current = hub.Listeners.Find(m_ListenPort);
                current != nullptr && *current == this)
            {
                hub.Listeners.Erase(m_ListenPort);
            }
            m_ListenPort = 0u;
        }
        std::vector<ConnectionId> ids;
        {
            const std::lock_guard<std::mutex> lock(m_Mutex);
            ids.reserve(m_Peers.Size());
            for (const auto& [id, _] : m_Peers)
                ids.push_back(id);
        }
        for (ConnectionId id : ids)
            Disconnect(id, "transport closed");
    }

    uint64 m_SelfId = 0;
    uint16 m_ListenPort = 0;
    ConnectionId m_NextConnId = 1u;
    mutable std::mutex m_Mutex;
    FlatMap<ConnectionId, PeerLink> m_Peers;
    std::deque<NetEvent> m_Events;
};

} // namespace

std::unique_ptr<INetTransport> CreateLoopbackTransport()
{
    return std::make_unique<LoopbackTransportImpl>();
}

} // namespace GameEngine::Networking
