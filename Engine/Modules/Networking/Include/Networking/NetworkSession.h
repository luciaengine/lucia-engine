// Authoritative multiplayer session, snapshot delta compression, interest management,
// input/rollback transport, Steam lobby hosting, and in-process loopback PIE cluster.

#pragma once

#include "Mathematics/Quaternion.h"
#include "Mathematics/Vector3.h"
#include "Mathematics/WorldPosition.h"
#include "Networking/NetConditioner.h"
#include "Networking/NetTransport.h"
#include "Networking/PhysicsRollback.h"
#include "Networking/ReplicationGraph.h"
#include "Networking/ReplicationSchema.h"
#include "Networking/SimRecorder.h"
#include "Networking/SteamLobby.h"
#include "Types/FlatMap.h"
#include "Types/Types.h"

#include <array>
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

inline constexpr uint32 kMaxReplicatedCustomBytes = 256u;

enum class NetworkRole : uint8
{
    None = 0,
    Host = 1,
    Client = 2,
    DedicatedServer = 3,
};

enum class NetworkTransportKind : uint8
{
    Loopback = 0,
    Udp = 1,
    SteamP2P = 2,
    SteamIp = 3,
};

enum class NetConditionerPreset : uint8
{
    None = 0,
    Lan = 1,
    Broadband = 2,
    GoodWifi = 3,
    LossyMobile = 4,
    HighLatency = 5,
};

NetConditions ResolveNetConditionerPreset(NetConditionerPreset preset);

struct ReplicatedEntityRecord
{
    uint64 NetId = 0;
    uint32 OwnerPeerId = 0;
    uint32 ArchetypeHash = 0;
    bool AlwaysRelevant = false;
    Mathematics::Vector3 Position{};
    Mathematics::Quaternion Rotation = Mathematics::Quaternion::Identity();
    Mathematics::Vector3 LinearVelocity{};
    Mathematics::Vector3 AngularVelocity{};
    uint32 StateVersion = 0;
    std::vector<uint8> CustomState;
    /// Optional exact 64-bit world position eliminating float32 truncation at large coordinates.
    Mathematics::WorldPosition WorldPos{};
    bool HasWorldPosition = false;
    /// Replication bandwidth priority hint (0..255). Higher values accumulate priority faster.
    uint8 Priority = 128u;
    /// Optional schema ID and bit-packed schema delta payload complementing CustomState.
    uint32 SchemaId = 0u;
    std::vector<uint8> SchemaPayload;
};

struct NetRpcEvent
{
    uint32 SenderPeerId = 0;
    uint64 TargetNetId = 0;
    uint32 MethodHash = 0;
    std::vector<uint8> Payload;
};

struct NetworkSessionConfig
{
    NetworkRole Role = NetworkRole::None;
    NetworkTransportKind Transport = NetworkTransportKind::Loopback;
    uint16 Port = 27015u;
    std::string ConnectAddress;
    uint32 TickRateHz = 60u;
    uint32 MaxClients = 16u;
    float32 InterestRadius = 150.0f;
    NetConditions Conditioner{};
    uint16 SteamVirtualPort = 0u;
    bool ListenOnLoopback = false; ///< Bind a UDP host to the local IPv4 loopback interface.
    /// Spatial hash grid cell size (meters) for the replication graph.
    float32 ReplicationCellSize = 50.0f;
    /// Optional per-peer snapshot byte budget per tick (0 = unlimited).
    uint32 SnapshotByteBudgetPerPeer = 0u;
    /// Enables distance-tiered update frequency inside InterestRadius (default off for uniform cadence).
    bool EnableReplicationTiers = false;
    /// Optional custom distance tiers when EnableReplicationTiers is true.
    std::vector<ReplicationFrequencyTier> ReplicationTiers;
};

struct NetworkSessionStats
{
    uint32 Tick = 0;
    uint32 PeerCount = 0;
    uint32 ReplicatedEntityCount = 0;
    float32 AverageRttMs = 0.0f;
    uint64 SnapshotPacketsSent = 0;
    uint64 SnapshotEntitiesDeltaCulled = 0;
    uint64 SnapshotEntitiesInterestCulled = 0;
    uint64 BytesSent = 0;
    uint64 BytesReceived = 0;
};

class NetworkSession
{
  public:
    NetworkSession() = default;
    ~NetworkSession();

    NetworkSession(const NetworkSession&) = delete;
    NetworkSession& operator=(const NetworkSession&) = delete;

    bool StartHost(const NetworkSessionConfig& config, SteamClient* steamClient = nullptr);
    bool Connect(const NetworkSessionConfig& config, SteamClient* steamClient = nullptr);

    bool HostSteamLobby(SteamClient& steamClient, std::string_view lobbyName, uint32 maxMembers,
                        SteamLobbyVisibility visibility = SteamLobbyVisibility::FriendsOnly,
                        uint16 virtualPort = 0u, const NetConditions& conditioner = {});
    bool JoinSteamLobby(SteamClient& steamClient, uint64 lobbyId,
                        const NetConditions& conditioner = {});

    void Stop(const char* reason = "Session stopped");
    void Update(float32 deltaSeconds);
    void StepNetworkTick();

    uint64 RegisterReplicatedEntity(const ReplicatedEntityRecord& initial);
    bool UnregisterReplicatedEntity(uint64 netId);
    void UpdateEntityState(uint64 netId, const ReplicatedEntityRecord& state);
    const ReplicatedEntityRecord* FindEntity(uint64 netId) const;
    void ForEachEntity(const std::function<void(const ReplicatedEntityRecord&)>& fn) const;

    void SetPeerInterestOrigin(uint32 peerId, const Mathematics::Vector3& origin);
    void SetPeerInterestOriginWorld(uint32 peerId, const Mathematics::WorldPosition& origin);
    void SetInterestRadius(float32 radiusMeters);
    float32 InterestRadius() const { return m_Config.InterestRadius; }

    NetSchemaRegistry& SchemaRegistry() { return m_SchemaRegistry; }
    const NetSchemaRegistry& SchemaRegistry() const { return m_SchemaRegistry; }
    ReplicationGraph& GetReplicationGraph() { return m_ReplicationGraph; }
    const ReplicationGraph& GetReplicationGraph() const { return m_ReplicationGraph; }

    bool SendRpc(uint64 targetNetId, uint32 methodHash, std::span<const uint8> payload,
                 uint32 targetPeerId = 0u);
    bool PollRpc(NetRpcEvent& outRpc);

    void SubmitLocalInput(const SimInputFrame& input);
    std::vector<SimInputFrame> ConsumeInputsForTick(uint32 tick);

    bool SendPhysicsCorrection(uint32 targetPeerId, const PhysicsWorldSnapshot& snapshot);
    bool PollPhysicsCorrection(PhysicsWorldSnapshot& outSnapshot);

    bool SendTickHash(const SimTickHash& hash);
    bool PollDesyncReport(SimDesyncReport& outReport);

    NetworkRole Role() const { return m_Role; }
    bool IsRunning() const { return m_Running; }
    bool IsHost() const
    {
        return m_Role == NetworkRole::Host || m_Role == NetworkRole::DedicatedServer;
    }
    uint32 LocalPeerId() const { return m_LocalPeerId; }
    uint32 CurrentTick() const { return m_Tick; }
    std::vector<uint32> PeerIds() const;
    uint32 PeerCount() const { return static_cast<uint32>(m_Peers.Size()); }
    NetworkSessionStats Stats() const;
    SteamLobbyManager* SteamLobby() { return m_SteamLobby.get(); }
    const SteamLobbyManager* SteamLobby() const { return m_SteamLobby.get(); }

  private:
    bool ConnectInternal(const NetworkSessionConfig& config, SteamClient* steamClient,
                         bool keepSteamLobby);
    void StopInternal(const char* reason, bool keepSteamLobby);

    struct PeerState
    {
        ConnectionId Connection = kInvalidConnectionId;
        uint32 PeerId = 0;
        Mathematics::Vector3 InterestOrigin{};
        Mathematics::WorldPosition InterestOriginWorld{};
        bool HasInterestOrigin = false;
        uint32 LastAckedSequence = 0;
        uint32 NextSequence = 1;
        uint32 PendingReliableSequence = 0;
        uint32 LatestReceivedInputTick = 0;
        struct Identity
        {
            uint32 OwnerPeerId;
            uint32 ArchetypeHash;
            bool AlwaysRelevant;
            bool operator==(const Identity&) const = default;
        };
        FlatMap<uint64, Identity> KnownIdentities;

        struct SentEntity
        {
            ReplicatedEntityRecord Value;
            std::array<uint32, 7> ChangedAt{};
        };
        FlatMap<uint64, SentEntity> SentEntities;
    };

    std::unique_ptr<INetTransport> BuildTransport(const NetworkSessionConfig& config,
                                                  SteamClient* steamClient) const;
    void PumpTransportEvents();
    void HandleReliableMessage(ConnectionId conn, uint8 channel, std::span<const uint8> data);
    void HandleDatagram(ConnectionId conn, std::span<const uint8> data);
    void SyncReplicationGraphConfig();
    void SendWelcome(PeerState& peer);
    bool SyncEntityIdentity(PeerState& peer, const ReplicatedEntityRecord& entity);
    void SendDespawnMessage(ConnectionId conn, uint64 netId);
    void BroadcastHostSnapshots();
    void SendClientInputAndAck();
    uint32 FindPeerIdByConnection(ConnectionId conn) const;

    NetworkRole m_Role = NetworkRole::None;
    bool m_Running = false;
    NetworkSessionConfig m_Config{};
    std::unique_ptr<INetTransport> m_Transport;
    std::unique_ptr<SteamLobbyManager> m_SteamLobby;
    ConnectionId m_ServerConnection = kInvalidConnectionId;
    uint32 m_LocalPeerId = 0u;
    uint32 m_NextPeerId = 2u;
    uint64 m_NextNetId = 1ull;
    uint32 m_Tick = 0u;
    uint32 m_NewestSnapshotSequence = 0u;
    uint32 m_CompletedSnapshotSequence = 0u;
    float64 m_TickAccumulatorSeconds = 0.0;
    uint64 m_SnapshotPacketsSent = 0ull;
    uint64 m_EntitiesDeltaCulled = 0ull;
    uint64 m_EntitiesInterestCulled = 0ull;

    FlatMap<uint32, PeerState> m_Peers;
    FlatMap<uint64, ReplicatedEntityRecord> m_Entities;
    FlatMap<uint32, SimTickHash> m_HostTickHashes;
    ReplicationGraph m_ReplicationGraph;
    NetSchemaRegistry m_SchemaRegistry;
    ReplicationQueryResult m_QueryScratch;
    std::deque<NetRpcEvent> m_PendingRpcs;
    std::deque<PhysicsWorldSnapshot> m_PendingCorrections;
    std::deque<SimDesyncReport> m_PendingDesyncs;
    std::deque<SimInputFrame> m_LocalInputSendWindow;
    std::vector<SimInputFrame> m_ReceivedInputs;
};

// Runs 1 local Host NetworkSession + N (1..4) loopback Client NetworkSessions in-process for
// Editor Play-In-Editor multiplayer testing with optional latency/loss conditioning.
class LoopbackPieCluster
{
  public:
    bool Start(uint32 clientCount, NetConditionerPreset preset = NetConditionerPreset::None,
               uint16 basePort = 27900u);
    void Stop();
    void Update(float32 deltaSeconds);
    void StepAllTicks(uint32 tickCount = 1u);

    bool IsRunning() const { return m_Host.IsRunning(); }
    uint32 ClientCount() const { return static_cast<uint32>(m_Clients.size()); }
    NetworkSession& Host() { return m_Host; }
    const NetworkSession& Host() const { return m_Host; }
    NetworkSession& Client(uint32 index) { return *m_Clients.at(index); }
    const NetworkSession& Client(uint32 index) const { return *m_Clients.at(index); }

  private:
    NetworkSession m_Host;
    std::vector<std::unique_ptr<NetworkSession>> m_Clients;
};

} // namespace GameEngine::Networking
