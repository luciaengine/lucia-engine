#include "Networking/NetworkSession.h"

#include "Logger/Logger.h"
#include "Networking/SteamClient.h"
#include "Networking/SteamTransport.h"

#include <algorithm>
#include <cmath>
#include <cstring>

namespace GameEngine::Networking
{
namespace
{

constexpr uint8 kChannelControl = 0u;
constexpr uint8 kChannelPhysics = 1u;
constexpr uint8 kChannelRpc = 2u;

constexpr uint8 kMsgClientHello = 1u;
constexpr uint8 kMsgWelcome = 2u;
constexpr uint8 kMsgSpawnEntity = 3u;
constexpr uint8 kMsgDespawnEntity = 4u;
constexpr uint8 kMsgRpc = 5u;
constexpr uint8 kMsgPhysicsCorrection = 6u;
constexpr uint8 kMsgTickHash = 7u;
constexpr uint8 kMsgDesyncReport = 8u;
constexpr uint8 kMsgPeerInterest = 9u;

constexpr uint8 kMsgSnapshotPart = 10u;
constexpr uint8 kMsgEntityIdentity = 11u;
constexpr uint8 kDgramSnapshotDelta = 20u;
constexpr uint8 kDgramClientInputAck = 21u;

constexpr uint8 kDirtyPosition = 1u << 0;
constexpr uint8 kDirtyRotation = 1u << 1;
constexpr uint8 kDirtyLinearVel = 1u << 2;
constexpr uint8 kDirtyAngularVel = 1u << 3;
constexpr uint8 kDirtyCustomState = 1u << 4;

constexpr size_t kMaxRedundantInputFrames = 4u;
constexpr float32 kDeltaEps = 1.0e-4f;

void WriteU8(std::vector<uint8>& out, uint8 v) { out.push_back(v); }

void WriteU16(std::vector<uint8>& out, uint16 v)
{
    out.push_back(static_cast<uint8>(v & 0xFFu));
    out.push_back(static_cast<uint8>((v >> 8u) & 0xFFu));
}

void WriteU32(std::vector<uint8>& out, uint32 v)
{
    for (uint32 i = 0u; i < 4u; ++i)
        out.push_back(static_cast<uint8>((v >> (i * 8u)) & 0xFFu));
}

void WriteU64(std::vector<uint8>& out, uint64 v)
{
    for (uint32 i = 0u; i < 8u; ++i)
        out.push_back(static_cast<uint8>((v >> (i * 8u)) & 0xFFu));
}

void WriteF32(std::vector<uint8>& out, float32 v)
{
    uint32 bits = 0u;
    std::memcpy(&bits, &v, sizeof(bits));
    WriteU32(out, bits);
}

void WriteVec3(std::vector<uint8>& out, const Mathematics::Vector3& v)
{
    WriteF32(out, v.x);
    WriteF32(out, v.y);
    WriteF32(out, v.z);
}

void WriteQuat(std::vector<uint8>& out, const Mathematics::Quaternion& q)
{
    const glm::quat& g = q.GetGLM();
    WriteF32(out, g.w);
    WriteF32(out, g.x);
    WriteF32(out, g.y);
    WriteF32(out, g.z);
}

bool ReadU8(std::span<const uint8> in, size_t& cursor, uint8& out)
{
    if (cursor + 1u > in.size())
        return false;
    out = in[cursor++];
    return true;
}

bool ReadU16(std::span<const uint8> in, size_t& cursor, uint16& out)
{
    if (cursor + 2u > in.size())
        return false;
    out = static_cast<uint16>(in[cursor]) | (static_cast<uint16>(in[cursor + 1u]) << 8u);
    cursor += 2u;
    return true;
}

bool ReadU32(std::span<const uint8> in, size_t& cursor, uint32& out)
{
    if (cursor + 4u > in.size())
        return false;
    out = 0u;
    for (uint32 i = 0u; i < 4u; ++i)
        out |= static_cast<uint32>(in[cursor + i]) << (i * 8u);
    cursor += 4u;
    return true;
}

bool ReadU64(std::span<const uint8> in, size_t& cursor, uint64& out)
{
    if (cursor + 8u > in.size())
        return false;
    out = 0ull;
    for (uint32 i = 0u; i < 8u; ++i)
        out |= static_cast<uint64>(in[cursor + i]) << (i * 8u);
    cursor += 8u;
    return true;
}

bool ReadF32(std::span<const uint8> in, size_t& cursor, float32& out)
{
    uint32 bits = 0u;
    if (!ReadU32(in, cursor, bits))
        return false;
    std::memcpy(&out, &bits, sizeof(out));
    return true;
}

bool ReadVec3(std::span<const uint8> in, size_t& cursor, Mathematics::Vector3& out)
{
    return ReadF32(in, cursor, out.x) && ReadF32(in, cursor, out.y) && ReadF32(in, cursor, out.z);
}

bool ReadQuat(std::span<const uint8> in, size_t& cursor, Mathematics::Quaternion& out)
{
    float32 w = 1.0f;
    float32 x = 0.0f;
    float32 y = 0.0f;
    float32 z = 0.0f;
    if (!ReadF32(in, cursor, w) || !ReadF32(in, cursor, x) || !ReadF32(in, cursor, y) ||
        !ReadF32(in, cursor, z))
    {
        return false;
    }
    out = Mathematics::Quaternion(w, x, y, z);
    return true;
}

bool Vec3Differ(const Mathematics::Vector3& a, const Mathematics::Vector3& b)
{
    return std::fabs(a.x - b.x) > kDeltaEps || std::fabs(a.y - b.y) > kDeltaEps ||
           std::fabs(a.z - b.z) > kDeltaEps;
}

bool QuatDiffer(const Mathematics::Quaternion& a, const Mathematics::Quaternion& b)
{
    const glm::quat& ga = a.GetGLM();
    const glm::quat& gb = b.GetGLM();
    return std::fabs(ga.w - gb.w) > kDeltaEps || std::fabs(ga.x - gb.x) > kDeltaEps ||
           std::fabs(ga.y - gb.y) > kDeltaEps || std::fabs(ga.z - gb.z) > kDeltaEps;
}

uint8 ComputeEntityDirtyMask(const ReplicatedEntityRecord& current,
                             const ReplicatedEntityRecord* baseline)
{
    if (!baseline)
    {
        return kDirtyPosition | kDirtyRotation | kDirtyLinearVel | kDirtyAngularVel |
               (current.CustomState.empty() && current.StateVersion == 0u ? 0u : kDirtyCustomState);
    }

    uint8 mask = 0u;
    if (Vec3Differ(current.Position, baseline->Position))
        mask |= kDirtyPosition;
    if (QuatDiffer(current.Rotation, baseline->Rotation))
        mask |= kDirtyRotation;
    if (Vec3Differ(current.LinearVelocity, baseline->LinearVelocity))
        mask |= kDirtyLinearVel;
    if (Vec3Differ(current.AngularVelocity, baseline->AngularVelocity))
        mask |= kDirtyAngularVel;
    if (current.StateVersion != baseline->StateVersion ||
        current.CustomState != baseline->CustomState)
    {
        mask |= kDirtyCustomState;
    }
    return mask;
}

void WriteEntityIdentity(std::vector<uint8>& out, const ReplicatedEntityRecord& e)
{
    WriteU64(out, e.NetId);
    WriteU32(out, e.OwnerPeerId);
    WriteU32(out, e.ArchetypeHash);
    WriteU8(out, e.AlwaysRelevant ? 1u : 0u);
}

void WriteEntityFull(std::vector<uint8>& out, const ReplicatedEntityRecord& e)
{
    WriteEntityIdentity(out, e);
    WriteVec3(out, e.Position);
    WriteQuat(out, e.Rotation);
    WriteVec3(out, e.LinearVelocity);
    WriteVec3(out, e.AngularVelocity);
    WriteU32(out, e.StateVersion);
    const uint16 customLen =
        static_cast<uint16>(std::min<size_t>(e.CustomState.size(), kMaxReplicatedCustomBytes));
    WriteU16(out, customLen);
    if (customLen > 0u)
        out.insert(out.end(), e.CustomState.begin(), e.CustomState.begin() + customLen);
}

bool ReadEntityIdentity(std::span<const uint8> in, size_t& cursor, ReplicatedEntityRecord& out)
{
    uint8 alwaysRelevant = 0u;
    if (!ReadU64(in, cursor, out.NetId) || !ReadU32(in, cursor, out.OwnerPeerId) ||
        !ReadU32(in, cursor, out.ArchetypeHash) || !ReadU8(in, cursor, alwaysRelevant))
        return false;
    out.AlwaysRelevant = (alwaysRelevant != 0u);
    return true;
}

bool ReadEntityFull(std::span<const uint8> in, size_t& cursor, ReplicatedEntityRecord& out)
{
    uint16 customLen = 0u;
    if (!ReadEntityIdentity(in, cursor, out) ||
        !ReadVec3(in, cursor, out.Position) || !ReadQuat(in, cursor, out.Rotation) ||
        !ReadVec3(in, cursor, out.LinearVelocity) || !ReadVec3(in, cursor, out.AngularVelocity) ||
        !ReadU32(in, cursor, out.StateVersion) || !ReadU16(in, cursor, customLen))
    {
        return false;
    }
    if (customLen > kMaxReplicatedCustomBytes || cursor + customLen > in.size())
        return false;
    out.CustomState.assign(in.begin() + static_cast<std::ptrdiff_t>(cursor),
                           in.begin() + static_cast<std::ptrdiff_t>(cursor + customLen));
    cursor += customLen;
    return true;
}

void WriteInputFrame(std::vector<uint8>& out, const SimInputFrame& f)
{
    WriteU32(out, f.Tick);
    WriteU32(out, f.PlayerId);
    WriteU32(out, f.ButtonsMask);
    WriteF32(out, f.MoveX);
    WriteF32(out, f.MoveY);
    WriteF32(out, f.AimYaw);
    WriteF32(out, f.AimPitch);
    const uint16 payloadLen =
        static_cast<uint16>(std::min<size_t>(f.Payload.size(), kMaxReplicatedCustomBytes));
    WriteU16(out, payloadLen);
    if (payloadLen > 0u)
        out.insert(out.end(), f.Payload.begin(), f.Payload.begin() + payloadLen);
}

bool ReadInputFrame(std::span<const uint8> in, size_t& cursor, SimInputFrame& out)
{
    uint16 payloadLen = 0u;
    if (!ReadU32(in, cursor, out.Tick) || !ReadU32(in, cursor, out.PlayerId) ||
        !ReadU32(in, cursor, out.ButtonsMask) || !ReadF32(in, cursor, out.MoveX) ||
        !ReadF32(in, cursor, out.MoveY) || !ReadF32(in, cursor, out.AimYaw) ||
        !ReadF32(in, cursor, out.AimPitch) || !ReadU16(in, cursor, payloadLen))
    {
        return false;
    }
    if (payloadLen > kMaxReplicatedCustomBytes || cursor + payloadLen > in.size())
        return false;
    out.Payload.assign(in.begin() + static_cast<std::ptrdiff_t>(cursor),
                       in.begin() + static_cast<std::ptrdiff_t>(cursor + payloadLen));
    cursor += payloadLen;
    return true;
}

} // namespace

NetConditions ResolveNetConditionerPreset(NetConditionerPreset preset)
{
    NetConditions c{};
    switch (preset)
    {
    case NetConditionerPreset::Lan:
        c.LatencyMs = 2u;
        c.JitterMs = 1u;
        break;
    case NetConditionerPreset::Broadband:
        c.LatencyMs = 35u;
        c.JitterMs = 5u;
        c.LossPercent = 0.2f;
        break;
    case NetConditionerPreset::GoodWifi:
        c.LatencyMs = 55u;
        c.JitterMs = 12u;
        c.LossPercent = 0.8f;
        break;
    case NetConditionerPreset::LossyMobile:
        c.LatencyMs = 90u;
        c.JitterMs = 25u;
        c.LossPercent = 3.0f;
        c.DuplicatePercent = 1.0f;
        break;
    case NetConditionerPreset::HighLatency:
        c.LatencyMs = 180u;
        c.JitterMs = 30u;
        c.LossPercent = 5.0f;
        break;
    case NetConditionerPreset::None:
    default:
        break;
    }
    return c;
}

NetworkSession::~NetworkSession()
{
    Stop("Session destroyed");
}

std::unique_ptr<INetTransport> NetworkSession::BuildTransport(const NetworkSessionConfig& config,
                                                              SteamClient* steamClient) const
{
    std::unique_ptr<INetTransport> base;
    switch (config.Transport)
    {
    case NetworkTransportKind::Loopback:
        base = CreateLoopbackTransport();
        break;
    case NetworkTransportKind::Udp:
        base = CreateUdpTransport(config.ListenOnLoopback);
        break;
    case NetworkTransportKind::SteamP2P:
        if (steamClient != nullptr)
            base = CreateSteamTransport(*steamClient, true);
        break;
    case NetworkTransportKind::SteamIp:
        if (steamClient != nullptr)
            base = CreateSteamTransport(*steamClient, false);
        break;
    default:
        break;
    }
    if (!base)
        return nullptr;
    if (config.Conditioner.IsActive())
        return CreateNetConditioner(std::move(base), config.Conditioner);
    return base;
}

bool NetworkSession::StartHost(const NetworkSessionConfig& config, SteamClient* steamClient)
{
    Stop("Restarting host");

    NetworkSessionConfig hostConfig = config;
    if (hostConfig.Role != NetworkRole::DedicatedServer)
        hostConfig.Role = NetworkRole::Host;
    hostConfig.TickRateHz = std::max(1u, hostConfig.TickRateHz);
    hostConfig.MaxClients = std::max(1u, hostConfig.MaxClients);

    std::unique_ptr<INetTransport> transport = BuildTransport(hostConfig, steamClient);
    if (!transport || !transport->Listen(hostConfig.Port))
        return false;

    m_Config = hostConfig;
    m_Config.Port = transport->BoundPort();
    m_Transport = std::move(transport);
    m_Role = hostConfig.Role;
    m_LocalPeerId = 1u;
    m_NextPeerId = 2u;
    m_NextNetId = 1ull;
    m_Tick = 0u;
    m_Running = true;
    return true;
}

bool NetworkSession::Connect(const NetworkSessionConfig& config, SteamClient* steamClient)
{
    return ConnectInternal(config, steamClient, false);
}

bool NetworkSession::ConnectInternal(const NetworkSessionConfig& config, SteamClient* steamClient,
                                     bool keepSteamLobby)
{
    StopInternal("Reconnecting client", keepSteamLobby);

    NetworkSessionConfig clientConfig = config;
    clientConfig.Role = NetworkRole::Client;
    clientConfig.TickRateHz = std::max(1u, clientConfig.TickRateHz);

    std::unique_ptr<INetTransport> transport = BuildTransport(clientConfig, steamClient);
    if (!transport)
        return false;

    std::string address = clientConfig.ConnectAddress;
    if (address.empty())
    {
        if (clientConfig.Transport == NetworkTransportKind::Loopback)
            address = "127.0.0.1:" + std::to_string(clientConfig.Port);
        else if (clientConfig.Transport == NetworkTransportKind::Udp ||
                 clientConfig.Transport == NetworkTransportKind::SteamIp)
            address = "127.0.0.1:" + std::to_string(clientConfig.Port);
    }

    const ConnectionId conn = transport->Connect(address);
    if (conn == kInvalidConnectionId)
        return false;

    m_Config = clientConfig;
    m_Transport = std::move(transport);
    m_ServerConnection = conn;
    m_Role = NetworkRole::Client;
    m_LocalPeerId = 0u;
    m_Tick = 0u;
    m_Running = true;

    std::vector<uint8> hello;
    WriteU8(hello, kMsgClientHello);
    WriteU32(hello, 1u);
    (void)m_Transport->Send(m_ServerConnection, kChannelControl, hello);
    return true;
}

bool NetworkSession::HostSteamLobby(SteamClient& steamClient, std::string_view lobbyName,
                                    uint32 maxMembers, SteamLobbyVisibility visibility,
                                    uint16 virtualPort, const NetConditions& conditioner)
{
    if (!steamClient.IsInitialized())
        return false;

    NetworkSessionConfig cfg{};
    cfg.Role = NetworkRole::Host;
    cfg.Transport = NetworkTransportKind::SteamP2P;
    cfg.Port = virtualPort;
    cfg.SteamVirtualPort = virtualPort;
    cfg.MaxClients = maxMembers > 1u ? (maxMembers - 1u) : 1u;
    cfg.Conditioner = conditioner;

    if (!StartHost(cfg, &steamClient))
        return false;

    m_SteamLobby = std::make_unique<SteamLobbyManager>(steamClient);
    if (!m_SteamLobby->CreateLobby(lobbyName, maxMembers, visibility, virtualPort))
    {
        Stop("Steam CreateLobby failed");
        return false;
    }

    m_SteamLobby->Update();
    return true;
}

bool NetworkSession::JoinSteamLobby(SteamClient& steamClient, uint64 lobbyId,
                                    const NetConditions& conditioner)
{
    if (!steamClient.IsInitialized() || lobbyId == 0ull)
        return false;

    Stop("Joining Steam lobby");
    m_SteamLobby = std::make_unique<SteamLobbyManager>(steamClient);
    if (!m_SteamLobby->JoinLobby(lobbyId))
    {
        m_SteamLobby.reset();
        return false;
    }

    m_SteamLobby->SetOnLobbyReady(
        [this, &steamClient, conditioner](uint64, bool)
        {
            if (m_Running || !m_SteamLobby)
                return;
            const std::string p2pAddr = m_SteamLobby->ResolveHostSteamP2PAddress();
            if (p2pAddr.empty())
                return;
            NetworkSessionConfig cfg{};
            cfg.Role = NetworkRole::Client;
            cfg.Transport = NetworkTransportKind::SteamP2P;
            cfg.ConnectAddress = p2pAddr;
            cfg.Conditioner = conditioner;
            (void)ConnectInternal(cfg, &steamClient, true);
        });

    m_SteamLobby->Update();
    if (!m_Running && m_SteamLobby->IsInLobby())
    {
        const std::string p2pAddr = m_SteamLobby->ResolveHostSteamP2PAddress();
        if (!p2pAddr.empty())
        {
            NetworkSessionConfig cfg{};
            cfg.Role = NetworkRole::Client;
            cfg.Transport = NetworkTransportKind::SteamP2P;
            cfg.ConnectAddress = p2pAddr;
            cfg.Conditioner = conditioner;
            (void)ConnectInternal(cfg, &steamClient, true);
        }
    }
    return true;
}

void NetworkSession::Stop(const char* reason)
{
    StopInternal(reason, false);
}

void NetworkSession::StopInternal(const char* reason, bool keepSteamLobby)
{
    if (m_Transport)
    {
        if (m_ServerConnection != kInvalidConnectionId)
            m_Transport->Disconnect(m_ServerConnection, reason);
        for (const auto& [peerId, peer] : m_Peers)
        {
            (void)peerId;
            if (peer.Connection != kInvalidConnectionId)
                m_Transport->Disconnect(peer.Connection, reason);
        }
    }

    if (!keepSteamLobby && m_SteamLobby)
    {
        m_SteamLobby->LeaveLobby();
        m_SteamLobby.reset();
    }

    m_Transport.reset();
    m_ServerConnection = kInvalidConnectionId;
    m_Role = NetworkRole::None;
    m_Running = false;
    m_LocalPeerId = 0u;
    m_Tick = 0u;
    m_NewestSnapshotSequence = 0u;
    m_CompletedSnapshotSequence = 0u;
    m_TickAccumulatorSeconds = 0.0;
    m_Peers.Clear();
    m_Entities.Clear();
    m_HostTickHashes.Clear();
    m_PendingRpcs.clear();
    m_PendingCorrections.clear();
    m_PendingDesyncs.clear();
    m_LocalInputSendWindow.clear();
    m_ReceivedInputs.clear();
}

void NetworkSession::Update(float32 deltaSeconds)
{
    if (m_SteamLobby)
        m_SteamLobby->Update();
    if (!m_Running || !m_Transport)
        return;

    PumpTransportEvents();

    const float64 tickDt = 1.0 / static_cast<float64>(std::max(1u, m_Config.TickRateHz));
    m_TickAccumulatorSeconds += static_cast<float64>(std::max(0.0f, deltaSeconds));
    uint32 steps = 0u;
    constexpr uint32 kMaxTicksPerUpdate = 8u;
    while (m_TickAccumulatorSeconds >= tickDt && steps < kMaxTicksPerUpdate)
    {
        m_TickAccumulatorSeconds -= tickDt;
        StepNetworkTick();
        ++steps;
    }
    if (steps == 0u)
    {
        if (IsHost())
            BroadcastHostSnapshots();
        else if (m_ServerConnection != kInvalidConnectionId)
            SendClientInputAndAck();
    }
    m_Transport->Update();
    PumpTransportEvents();
}

void NetworkSession::StepNetworkTick()
{
    if (!m_Running || !m_Transport)
        return;
    PumpTransportEvents();
    ++m_Tick;
    if (IsHost())
        BroadcastHostSnapshots();
    else if (m_ServerConnection != kInvalidConnectionId)
        SendClientInputAndAck();
    m_Transport->Update();
    PumpTransportEvents();
}

namespace
{

bool IsRelevantToPeer(const Mathematics::Vector3& peerOrigin, bool hasInterestOrigin,
                      float32 interestRadius, const GameEngine::Networking::ReplicatedEntityRecord& entity)
{
    if (!hasInterestOrigin || entity.AlwaysRelevant || interestRadius <= 0.0f)
        return true;
    const GameEngine::Mathematics::Vector3 d = entity.Position - peerOrigin;
    const float32 distSq = d.x * d.x + d.y * d.y + d.z * d.z;
    return distSq <= (interestRadius * interestRadius);
}

} // namespace

uint64 NetworkSession::RegisterReplicatedEntity(const ReplicatedEntityRecord& initial)
{
    ReplicatedEntityRecord rec = initial;
    if (rec.CustomState.size() > kMaxReplicatedCustomBytes)
        rec.CustomState.resize(kMaxReplicatedCustomBytes);
    if (rec.NetId == 0ull)
        rec.NetId = m_NextNetId++;
    else
        m_NextNetId = std::max(m_NextNetId, rec.NetId + uint64{1});
    if (rec.OwnerPeerId == 0u)
        rec.OwnerPeerId = m_LocalPeerId != 0u ? m_LocalPeerId : 1u;

    m_Entities.InsertOrAssign(rec.NetId, rec);
    if (IsHost() && m_Transport)
    {
        for (auto& [peerId, peer] : m_Peers)
        {
            (void)peerId;
            if (IsRelevantToPeer(peer.InterestOrigin, peer.HasInterestOrigin, m_Config.InterestRadius, rec))
            {
                SyncEntityIdentity(peer, rec);
            }
        }
    }
    return rec.NetId;
}

bool NetworkSession::UnregisterReplicatedEntity(uint64 netId)
{
    if (!m_Entities.Erase(netId))
        return false;
    for (auto& [peerId, peer] : m_Peers)
    {
        (void)peerId;
        peer.SentEntities.Erase(netId);
        if (IsHost() && m_Transport && peer.KnownIdentities.Erase(netId))
            SendDespawnMessage(peer.Connection, netId);
    }
    return true;
}

void NetworkSession::UpdateEntityState(uint64 netId, const ReplicatedEntityRecord& state)
{
    ReplicatedEntityRecord* existing = m_Entities.Find(netId);
    if (!existing)
        return;
    existing->OwnerPeerId = state.OwnerPeerId != 0u ? state.OwnerPeerId : existing->OwnerPeerId;
    existing->ArchetypeHash = state.ArchetypeHash != 0u ? state.ArchetypeHash : existing->ArchetypeHash;
    existing->AlwaysRelevant = state.AlwaysRelevant;
    existing->Position = state.Position;
    existing->Rotation = state.Rotation;
    existing->LinearVelocity = state.LinearVelocity;
    existing->AngularVelocity = state.AngularVelocity;
    existing->StateVersion = state.StateVersion;
    existing->CustomState = state.CustomState;
    if (existing->CustomState.size() > kMaxReplicatedCustomBytes)
        existing->CustomState.resize(kMaxReplicatedCustomBytes);
}

const ReplicatedEntityRecord* NetworkSession::FindEntity(uint64 netId) const
{
    return m_Entities.Find(netId);
}

void NetworkSession::ForEachEntity(const std::function<void(const ReplicatedEntityRecord&)>& fn) const
{
    if (!fn)
        return;
    for (const auto& [netId, record] : m_Entities)
    {
        (void)netId;
        fn(record);
    }
}

void NetworkSession::SetPeerInterestOrigin(uint32 peerId, const Mathematics::Vector3& origin)
{
    if (IsHost())
    {
        if (PeerState* peer = m_Peers.Find(peerId))
        {
            peer->InterestOrigin = origin;
            peer->HasInterestOrigin = true;
        }
        return;
    }

    if (m_Transport && m_ServerConnection != kInvalidConnectionId)
    {
        std::vector<uint8> msg;
        WriteU8(msg, kMsgPeerInterest);
        WriteVec3(msg, origin);
        (void)m_Transport->Send(m_ServerConnection, kChannelControl, msg);
    }
}

void NetworkSession::SetInterestRadius(float32 radiusMeters)
{
    m_Config.InterestRadius = std::max(0.0f, radiusMeters);
}

bool NetworkSession::SendRpc(uint64 targetNetId, uint32 methodHash,
                             std::span<const uint8> payload, uint32 targetPeerId)
{
    if (!m_Running || !m_Transport)
        return false;

    std::vector<uint8> packet;
    WriteU8(packet, kMsgRpc);
    WriteU32(packet, m_LocalPeerId != 0u ? m_LocalPeerId : 1u);
    WriteU64(packet, targetNetId);
    WriteU32(packet, methodHash);
    WriteU32(packet, static_cast<uint32>(payload.size()));
    packet.insert(packet.end(), payload.begin(), payload.end());

    if (IsHost())
    {
        if (targetPeerId == 0u)
        {
            bool anySent = false;
            for (const auto& [peerId, peer] : m_Peers)
            {
                (void)peerId;
                anySent |= m_Transport->Send(peer.Connection, kChannelRpc, packet);
            }
            return anySent;
        }
        if (const PeerState* target = m_Peers.Find(targetPeerId))
            return m_Transport->Send(target->Connection, kChannelRpc, packet);
        return false;
    }

    if (m_ServerConnection == kInvalidConnectionId)
        return false;
    return m_Transport->Send(m_ServerConnection, kChannelRpc, packet);
}

bool NetworkSession::PollRpc(NetRpcEvent& outRpc)
{
    if (m_PendingRpcs.empty())
        return false;
    outRpc = std::move(m_PendingRpcs.front());
    m_PendingRpcs.pop_front();
    return true;
}

void NetworkSession::SubmitLocalInput(const SimInputFrame& input)
{
    SimInputFrame frame = input;
    if (frame.PlayerId == 0u && m_LocalPeerId != 0u)
        frame.PlayerId = m_LocalPeerId;
    m_ReceivedInputs.push_back(frame);
    if (!IsHost())
    {
        m_LocalInputSendWindow.push_back(std::move(frame));
        while (m_LocalInputSendWindow.size() > kMaxRedundantInputFrames)
            m_LocalInputSendWindow.pop_front();
    }
}

std::vector<SimInputFrame> NetworkSession::ConsumeInputsForTick(uint32 tick)
{
    std::vector<SimInputFrame> matching;
    std::vector<SimInputFrame> remaining;
    remaining.reserve(m_ReceivedInputs.size());
    for (SimInputFrame& f : m_ReceivedInputs)
    {
        if (f.Tick == tick)
            matching.push_back(std::move(f));
        else if (f.Tick > tick)
            remaining.push_back(std::move(f));
    }
    m_ReceivedInputs = std::move(remaining);
    return matching;
}

bool NetworkSession::SendPhysicsCorrection(uint32 targetPeerId,
                                           const PhysicsWorldSnapshot& snapshot)
{
    if (!m_Running || !m_Transport || !IsHost())
        return false;
    const std::vector<uint8> encoded = PhysicsSnapshotBuffer::Encode(snapshot);
    if (encoded.empty())
        return false;

    std::vector<uint8> msg;
    msg.reserve(1u + 4u + encoded.size());
    WriteU8(msg, kMsgPhysicsCorrection);
    WriteU32(msg, static_cast<uint32>(encoded.size()));
    msg.insert(msg.end(), encoded.begin(), encoded.end());

    if (targetPeerId == 0u)
    {
        bool anySent = false;
        for (const auto& [peerId, peer] : m_Peers)
        {
            (void)peerId;
            anySent |= m_Transport->Send(peer.Connection, kChannelPhysics, msg);
        }
        return anySent;
    }
    if (const PeerState* target = m_Peers.Find(targetPeerId))
        return m_Transport->Send(target->Connection, kChannelPhysics, msg);
    return false;
}

bool NetworkSession::PollPhysicsCorrection(PhysicsWorldSnapshot& outSnapshot)
{
    if (m_PendingCorrections.empty())
        return false;
    outSnapshot = std::move(m_PendingCorrections.front());
    m_PendingCorrections.pop_front();
    return true;
}

bool NetworkSession::SendTickHash(const SimTickHash& hash)
{
    if (!m_Running || !m_Transport)
        return false;
    if (IsHost())
    {
        m_HostTickHashes.InsertOrAssign(hash.Tick, hash);
        return true;
    }
    if (m_ServerConnection == kInvalidConnectionId)
        return false;
    std::vector<uint8> msg;
    WriteU8(msg, kMsgTickHash);
    WriteU32(msg, hash.Tick);
    WriteU64(msg, hash.PhysicsHash);
    WriteU64(msg, hash.EntityHash);
    return m_Transport->Send(m_ServerConnection, kChannelPhysics, msg);
}

bool NetworkSession::PollDesyncReport(SimDesyncReport& outReport)
{
    if (m_PendingDesyncs.empty())
        return false;
    outReport = m_PendingDesyncs.front();
    m_PendingDesyncs.pop_front();
    return true;
}

std::vector<uint32> NetworkSession::PeerIds() const
{
    std::vector<uint32> ids;
    ids.reserve(m_Peers.Size());
    for (const auto& [peerId, peer] : m_Peers)
    {
        (void)peer;
        ids.push_back(peerId);
    }
    std::sort(ids.begin(), ids.end());
    return ids;
}

NetworkSessionStats NetworkSession::Stats() const
{
    NetworkSessionStats stats{};
    stats.Tick = m_Tick;
    stats.PeerCount = static_cast<uint32>(m_Peers.Size());
    stats.ReplicatedEntityCount = static_cast<uint32>(m_Entities.Size());
    stats.SnapshotPacketsSent = m_SnapshotPacketsSent;
    stats.SnapshotEntitiesDeltaCulled = m_EntitiesDeltaCulled;
    stats.SnapshotEntitiesInterestCulled = m_EntitiesInterestCulled;

    if (m_Transport)
    {
        if (IsHost())
        {
            float64 rttSum = 0.0;
            uint32 rttCount = 0u;
            for (const auto& [peerId, peer] : m_Peers)
            {
                (void)peerId;
                const NetConnectionStats cs = m_Transport->GetStats(peer.Connection);
                rttSum += cs.RttMs;
                ++rttCount;
                stats.BytesSent += cs.BytesSent;
                stats.BytesReceived += cs.BytesReceived;
            }
            if (rttCount > 0u)
                stats.AverageRttMs = static_cast<float32>(rttSum / static_cast<float64>(rttCount));
        }
        else if (m_ServerConnection != kInvalidConnectionId)
        {
            const NetConnectionStats cs = m_Transport->GetStats(m_ServerConnection);
            stats.AverageRttMs = cs.RttMs;
            stats.BytesSent = cs.BytesSent;
            stats.BytesReceived = cs.BytesReceived;
        }
    }
    return stats;
}

void NetworkSession::PumpTransportEvents()
{
    if (!m_Transport)
        return;

    NetEvent ev{};
    while (m_Transport->Poll(ev))
    {
        switch (ev.Type)
        {
        case NetEventType::Connected:
            if (IsHost())
            {
                if (m_Peers.Size() >= m_Config.MaxClients)
                {
                    m_Transport->Disconnect(ev.Connection, "Server full");
                    break;
                }
                const uint32 peerId = m_NextPeerId++;
                PeerState& peer = m_Peers.GetOrInsert(peerId);
                peer.Connection = ev.Connection;
                peer.PeerId = peerId;
                SendWelcome(peer);
                for (const auto& [netId, rec] : m_Entities)
                {
                    (void)netId;
                    if (IsRelevantToPeer(peer.InterestOrigin, peer.HasInterestOrigin, m_Config.InterestRadius, rec))
                        SyncEntityIdentity(peer, rec);
                }
            }
            else if (ev.Connection == m_ServerConnection)
            {
                std::vector<uint8> hello;
                WriteU8(hello, kMsgClientHello);
                WriteU32(hello, 1u);
                (void)m_Transport->Send(m_ServerConnection, kChannelControl, hello);
            }
            break;

        case NetEventType::Disconnected:
            if (IsHost())
            {
                const uint32 peerId = FindPeerIdByConnection(ev.Connection);
                if (peerId != 0u)
                    m_Peers.Erase(peerId);
            }
            else if (ev.Connection == m_ServerConnection)
            {
                m_ServerConnection = kInvalidConnectionId;
                m_Running = false;
            }
            break;

        case NetEventType::Message:
            HandleReliableMessage(ev.Connection, ev.Channel, ev.Data);
            break;

        case NetEventType::Datagram:
            HandleDatagram(ev.Connection, ev.Data);
            break;
        }
    }
}

void NetworkSession::HandleReliableMessage(ConnectionId conn, uint8 /*channel*/,
                                           std::span<const uint8> data)
{
    size_t cursor = 0u;
    uint8 msgType = 0u;
    if (!ReadU8(data, cursor, msgType))
        return;

    switch (msgType)
    {
    case kMsgSnapshotPart:
    case kDgramSnapshotDelta:
        if (!IsHost() && conn == m_ServerConnection)
            HandleDatagram(conn, data);
        break;

    case kMsgClientHello:
        if (IsHost())
        {
            if (const uint32 peerId = FindPeerIdByConnection(conn); peerId != 0u)
            {
                if (PeerState* peer = m_Peers.Find(peerId))
                    SendWelcome(*peer);
            }
        }
        break;

    case kMsgWelcome:
        if (!IsHost())
        {
            uint32 assignedPeerId = 0u;
            uint32 serverTick = 0u;
            if (ReadU32(data, cursor, assignedPeerId) && ReadU32(data, cursor, serverTick))
            {
                m_LocalPeerId = assignedPeerId;
                m_Tick = serverTick;
            }
        }
        break;

    case kMsgSpawnEntity:
        if (!IsHost())
        {
            ReplicatedEntityRecord rec{};
            if (ReadEntityFull(data, cursor, rec) && rec.NetId != 0ull)
                m_Entities.InsertOrAssign(rec.NetId, std::move(rec));
        }
        break;

    case kMsgEntityIdentity:
        if (!IsHost() && conn == m_ServerConnection)
        {
            ReplicatedEntityRecord identity{};
            if (ReadEntityIdentity(data, cursor, identity))
            {
                if (auto* entity = m_Entities.Find(identity.NetId))
                {
                    entity->OwnerPeerId = identity.OwnerPeerId;
                    entity->ArchetypeHash = identity.ArchetypeHash;
                    entity->AlwaysRelevant = identity.AlwaysRelevant;
                }
            }
        }
        break;

    case kMsgDespawnEntity:
        if (!IsHost())
        {
            uint64 netId = 0ull;
            if (ReadU64(data, cursor, netId))
                m_Entities.Erase(netId);
        }
        break;

    case kMsgRpc:
    {
        NetRpcEvent rpc{};
        uint32 payloadLen = 0u;
        if (!ReadU32(data, cursor, rpc.SenderPeerId) || !ReadU64(data, cursor, rpc.TargetNetId) ||
            !ReadU32(data, cursor, rpc.MethodHash) || !ReadU32(data, cursor, payloadLen))
        {
            break;
        }
        if (cursor + payloadLen > data.size())
            break;
        if (IsHost())
        {
            rpc.SenderPeerId = FindPeerIdByConnection(conn);
            if (rpc.SenderPeerId == 0u)
                break;
        }
        rpc.Payload.assign(data.begin() + static_cast<std::ptrdiff_t>(cursor),
                           data.begin() + static_cast<std::ptrdiff_t>(cursor + payloadLen));
        m_PendingRpcs.push_back(std::move(rpc));
        break;
    }

    case kMsgPhysicsCorrection:
        if (!IsHost())
        {
            uint32 blobLen = 0u;
            if (!ReadU32(data, cursor, blobLen) || cursor + blobLen > data.size())
                break;
            PhysicsWorldSnapshot snap{};
            if (PhysicsSnapshotBuffer::Decode(data.subspan(cursor, blobLen), snap))
                m_PendingCorrections.push_back(std::move(snap));
        }
        break;

    case kMsgTickHash:
        if (IsHost())
        {
            SimTickHash clientHash{};
            if (!ReadU32(data, cursor, clientHash.Tick) ||
                !ReadU64(data, cursor, clientHash.PhysicsHash) ||
                !ReadU64(data, cursor, clientHash.EntityHash))
            {
                break;
            }
            if (const SimTickHash* hostHash = m_HostTickHashes.Find(clientHash.Tick))
            {
                if (hostHash->PhysicsHash != clientHash.PhysicsHash ||
                    hostHash->EntityHash != clientHash.EntityHash)
                {
                    SimDesyncReport report{};
                    report.Desynced = true;
                    report.Tick = clientHash.Tick;
                    report.ExpectedPhysicsHash = hostHash->PhysicsHash;
                    report.ActualPhysicsHash = clientHash.PhysicsHash;
                    report.ExpectedEntityHash = hostHash->EntityHash;
                    report.ActualEntityHash = clientHash.EntityHash;
                    m_PendingDesyncs.push_back(report);

                    std::vector<uint8> outMsg;
                    WriteU8(outMsg, kMsgDesyncReport);
                    WriteU32(outMsg, report.Tick);
                    WriteU64(outMsg, report.ExpectedPhysicsHash);
                    WriteU64(outMsg, report.ActualPhysicsHash);
                    WriteU64(outMsg, report.ExpectedEntityHash);
                    WriteU64(outMsg, report.ActualEntityHash);
                    (void)m_Transport->Send(conn, kChannelPhysics, outMsg);
                }
            }
        }
        break;

    case kMsgDesyncReport:
        if (!IsHost())
        {
            SimDesyncReport report{};
            report.Desynced = true;
            if (ReadU32(data, cursor, report.Tick) &&
                ReadU64(data, cursor, report.ExpectedPhysicsHash) &&
                ReadU64(data, cursor, report.ActualPhysicsHash) &&
                ReadU64(data, cursor, report.ExpectedEntityHash) &&
                ReadU64(data, cursor, report.ActualEntityHash))
            {
                m_PendingDesyncs.push_back(report);
            }
        }
        break;

    case kMsgPeerInterest:
        if (IsHost())
        {
            Mathematics::Vector3 origin{};
            if (ReadVec3(data, cursor, origin))
            {
                if (const uint32 peerId = FindPeerIdByConnection(conn); peerId != 0u)
                    SetPeerInterestOrigin(peerId, origin);
            }
        }
        break;

    default:
        break;
    }
}

void NetworkSession::HandleDatagram(ConnectionId conn, std::span<const uint8> data)
{
    size_t cursor = 0u;
    uint8 dgramType = 0u;
    if (!ReadU8(data, cursor, dgramType))
        return;

    if ((dgramType == kDgramSnapshotDelta || dgramType == kMsgSnapshotPart) && !IsHost() && conn == m_ServerConnection)
    {
        uint32 sequence = 0u;
        uint32 entityCount = 0u;
        if (!ReadU32(data, cursor, sequence) || !ReadU32(data, cursor, entityCount))
            return;
        if (sequence < m_NewestSnapshotSequence || sequence <= m_CompletedSnapshotSequence)
            return;

        for (uint32 i = 0u; i < entityCount; ++i)
        {
            uint64 netId = 0ull;
            uint8 mask = 0u;
            if (!ReadU64(data, cursor, netId) || !ReadU8(data, cursor, mask))
                return;

            ReplicatedEntityRecord* rec = m_Entities.Find(netId);
            ReplicatedEntityRecord scratch{};
            if (!rec)
            {
                scratch.NetId = netId;
                rec = &scratch;
            }
            if ((mask & kDirtyPosition) != 0u && !ReadVec3(data, cursor, rec->Position))
                return;
            if ((mask & kDirtyRotation) != 0u && !ReadQuat(data, cursor, rec->Rotation))
                return;
            if ((mask & kDirtyLinearVel) != 0u && !ReadVec3(data, cursor, rec->LinearVelocity))
                return;
            if ((mask & kDirtyAngularVel) != 0u && !ReadVec3(data, cursor, rec->AngularVelocity))
                return;
            if ((mask & kDirtyCustomState) != 0u)
            {
                uint16 len = 0u;
                if (!ReadU32(data, cursor, rec->StateVersion) || !ReadU16(data, cursor, len) ||
                    len > kMaxReplicatedCustomBytes || cursor + len > data.size())
                {
                    return;
                }
                rec->CustomState.assign(data.begin() + static_cast<std::ptrdiff_t>(cursor),
                                        data.begin() + static_cast<std::ptrdiff_t>(cursor + len));
                cursor += len;
            }
            if (rec == &scratch && netId != 0ull)
                m_Entities.InsertOrAssign(netId, scratch);
        }
        m_NewestSnapshotSequence = sequence;
        if (dgramType == kDgramSnapshotDelta)
            m_CompletedSnapshotSequence = sequence;
    }
    else if (dgramType == kDgramClientInputAck && IsHost())
    {
        uint32 ackSequence = 0u;
        uint8 inputCount = 0u;
        if (!ReadU32(data, cursor, ackSequence) || !ReadU8(data, cursor, inputCount))
            return;
        const uint32 peerId = FindPeerIdByConnection(conn);
        if (peerId == 0u)
            return;

        if (PeerState* peer = m_Peers.Find(peerId))
        {
            if (ackSequence > peer->LastAckedSequence && ackSequence < peer->NextSequence)
            {
                peer->LastAckedSequence = ackSequence;
                if (peer->PendingReliableSequence == ackSequence)
                    peer->PendingReliableSequence = 0;
            }

            for (uint8 i = 0u; i < inputCount; ++i)
            {
                SimInputFrame frame{};
                if (!ReadInputFrame(data, cursor, frame))
                    break;
                if (frame.Tick > peer->LatestReceivedInputTick)
                {
                    peer->LatestReceivedInputTick = frame.Tick;
                    if (frame.PlayerId == 0u)
                        frame.PlayerId = peerId;
                    m_ReceivedInputs.push_back(std::move(frame));
                }
            }
        }
    }
}

void NetworkSession::SendWelcome(PeerState& peer)
{
    if (!m_Transport)
        return;
    std::vector<uint8> msg;
    WriteU8(msg, kMsgWelcome);
    WriteU32(msg, peer.PeerId);
    WriteU32(msg, m_Tick);
    (void)m_Transport->Send(peer.Connection, kChannelControl, msg);
}

bool NetworkSession::SyncEntityIdentity(PeerState& peer, const ReplicatedEntityRecord& entity)
{
    const PeerState::Identity identity{entity.OwnerPeerId, entity.ArchetypeHash, entity.AlwaysRelevant};
    const auto* known = peer.KnownIdentities.Find(entity.NetId);
    if (known && *known == identity)
        return true;

    // Keep identity ordered with spawn/despawn without overwriting newer datagram state.
    std::vector<uint8> msg;
    WriteU8(msg, known ? kMsgEntityIdentity : kMsgSpawnEntity);
    if (known)
        WriteEntityIdentity(msg, entity);
    else
        WriteEntityFull(msg, entity);
    if (!m_Transport->Send(peer.Connection, kChannelControl, msg))
        return false;
    peer.KnownIdentities.InsertOrAssign(entity.NetId, identity);
    return true;
}

void NetworkSession::SendDespawnMessage(ConnectionId conn, uint64 netId)
{
    if (!m_Transport)
        return;
    std::vector<uint8> msg;
    WriteU8(msg, kMsgDespawnEntity);
    WriteU64(msg, netId);
    (void)m_Transport->Send(conn, kChannelControl, msg);
}

void NetworkSession::BroadcastHostSnapshots()
{
    if (!m_Transport || m_Peers.Empty())
        return;

    for (auto& [peerId, peer] : m_Peers)
    {
        (void)peerId;

        // Bound the reliable backlog to one snapshot. Input packets repeat the last completed ACK.
        if (peer.PendingReliableSequence != 0u)
            continue;

        struct PackedDelta
        {
            uint64 NetId = 0ull;
            uint8 DirtyMask = 0u;
            uint8 ChangedMask = 0u;
            const ReplicatedEntityRecord* Entity = nullptr;
        };
        std::vector<PackedDelta> deltas;
        deltas.reserve(m_Entities.Size());

        for (const auto& [netId, entity] : m_Entities)
        {
            if (!IsRelevantToPeer(peer.InterestOrigin, peer.HasInterestOrigin, m_Config.InterestRadius, entity))
            {
                if (peer.KnownIdentities.Erase(netId))
                {
                    peer.SentEntities.Erase(netId);
                    SendDespawnMessage(peer.Connection, netId);
                }
                ++m_EntitiesInterestCulled;
                continue;
            }

            if (!SyncEntityIdentity(peer, entity))
                continue;

            const auto* previous = peer.SentEntities.Find(netId);
            const uint8 changed = ComputeEntityDirtyMask(entity, previous ? &previous->Value : nullptr);
            uint8 mask = changed;
            // Each snapshot must cover changes since the ACK, including a return to the ACKed value.
            if (previous)
            {
                for (size_t field = 0; field < previous->ChangedAt.size(); ++field)
                {
                    if (previous->ChangedAt[field] > peer.LastAckedSequence)
                        mask |= static_cast<uint8>(1u << field);
                }
            }
            if (mask == 0u)
            {
                ++m_EntitiesDeltaCulled;
                continue;
            }
            deltas.push_back(PackedDelta{netId, mask, changed, &entity});
        }

        if (deltas.empty())
            continue;

        const uint32 sequence = peer.NextSequence;
        constexpr size_t kHeaderBytes = 1 + 2 * sizeof(uint32);
        std::vector<uint8> payload;
        payload.reserve(kNetDefaultDatagramBytes);
        uint32 count = 0;
        bool split = false;
        bool sent = true;
        auto sendPart = [&](bool last) {
            std::vector<uint8> packet;
            packet.reserve(kHeaderBytes + payload.size());
            WriteU8(packet, last ? kDgramSnapshotDelta : kMsgSnapshotPart);
            WriteU32(packet, sequence);
            WriteU32(packet, count);
            packet.insert(packet.end(), payload.begin(), payload.end());
            // Ordered control delivery keeps oversized snapshots together with spawn/despawn.
            const bool ok = split ? m_Transport->Send(peer.Connection, kChannelControl, packet)
                                  : m_Transport->SendDatagram(peer.Connection, packet);
            if (ok)
                ++m_SnapshotPacketsSent;
            return ok;
        };

        std::vector<uint8> encoded;
        for (const PackedDelta& item : deltas)
        {
            encoded.clear();
            const ReplicatedEntityRecord& e = *item.Entity;
            WriteU64(encoded, item.NetId);
            WriteU8(encoded, item.DirtyMask);
            if ((item.DirtyMask & kDirtyPosition) != 0u)
                WriteVec3(encoded, e.Position);
            if ((item.DirtyMask & kDirtyRotation) != 0u)
                WriteQuat(encoded, e.Rotation);
            if ((item.DirtyMask & kDirtyLinearVel) != 0u)
                WriteVec3(encoded, e.LinearVelocity);
            if ((item.DirtyMask & kDirtyAngularVel) != 0u)
                WriteVec3(encoded, e.AngularVelocity);
            if ((item.DirtyMask & kDirtyCustomState) != 0u)
            {
                WriteU32(encoded, e.StateVersion);
                const uint16 len = static_cast<uint16>(
                    std::min<size_t>(e.CustomState.size(), kMaxReplicatedCustomBytes));
                WriteU16(encoded, len);
                if (len > 0u)
                    encoded.insert(encoded.end(), e.CustomState.begin(), e.CustomState.begin() + len);
            }
            if (kHeaderBytes + payload.size() + encoded.size() > kNetDefaultDatagramBytes)
            {
                split = true;
                if (!sendPart(false))
                {
                    sent = false;
                    break;
                }
                payload.clear();
                count = 0;
            }
            payload.insert(payload.end(), encoded.begin(), encoded.end());
            ++count;
        }
        if (!sent || !sendPart(true))
            continue;
        if (split)
            peer.PendingReliableSequence = sequence;

        ++peer.NextSequence;
        for (const PackedDelta& item : deltas)
        {
            auto& history = peer.SentEntities.GetOrInsert(item.NetId);
            // Retries keep the original sequence so a delayed ACK can retire them.
            for (size_t field = 0; field < history.ChangedAt.size(); ++field)
            {
                if ((item.ChangedMask & (1u << field)) != 0u)
                    history.ChangedAt[field] = sequence;
            }
            const auto& entity = *item.Entity;
            if (item.DirtyMask & kDirtyPosition)
                history.Value.Position = entity.Position;
            if (item.DirtyMask & kDirtyRotation)
                history.Value.Rotation = entity.Rotation;
            if (item.DirtyMask & kDirtyLinearVel)
                history.Value.LinearVelocity = entity.LinearVelocity;
            if (item.DirtyMask & kDirtyAngularVel)
                history.Value.AngularVelocity = entity.AngularVelocity;
            if (item.DirtyMask & kDirtyCustomState)
            {
                history.Value.StateVersion = entity.StateVersion;
                history.Value.CustomState = entity.CustomState;
            }
        }
    }
}

void NetworkSession::SendClientInputAndAck()
{
    if (!m_Transport || m_ServerConnection == kInvalidConnectionId)
        return;

    std::vector<uint8> dgram;
    WriteU8(dgram, kDgramClientInputAck);
    WriteU32(dgram, m_CompletedSnapshotSequence);
    const uint8 count = static_cast<uint8>(
        std::min<size_t>(m_LocalInputSendWindow.size(), kMaxRedundantInputFrames));
    WriteU8(dgram, count);
    for (uint8 i = 0u; i < count; ++i)
        WriteInputFrame(dgram, m_LocalInputSendWindow[i]);
    (void)m_Transport->SendDatagram(m_ServerConnection, dgram);
}

uint32 NetworkSession::FindPeerIdByConnection(ConnectionId conn) const
{
    for (const auto& [peerId, peer] : m_Peers)
    {
        if (peer.Connection == conn)
            return peerId;
    }
    return 0u;
}

bool LoopbackPieCluster::Start(uint32 clientCount, NetConditionerPreset preset, uint16 basePort)
{
    Stop();
    const uint32 clampedCount = std::min<uint32>(std::max<uint32>(clientCount, 1u), 4u);
    const NetConditions conditions = ResolveNetConditionerPreset(preset);

    NetworkSessionConfig hostCfg{};
    hostCfg.Role = NetworkRole::Host;
    hostCfg.Transport = NetworkTransportKind::Loopback;
    hostCfg.Port = basePort;
    hostCfg.MaxClients = 8u;
    hostCfg.Conditioner = conditions;
    if (!m_Host.StartHost(hostCfg))
        return false;

    const std::string addr = "loopback://127.0.0.1:" + std::to_string(basePort);
    for (uint32 i = 0u; i < clampedCount; ++i)
    {
        auto client = std::make_unique<NetworkSession>();
        NetworkSessionConfig clientCfg{};
        clientCfg.Role = NetworkRole::Client;
        clientCfg.Transport = NetworkTransportKind::Loopback;
        clientCfg.Port = basePort;
        clientCfg.ConnectAddress = addr;
        clientCfg.Conditioner = conditions;
        if (!client->Connect(clientCfg))
        {
            Stop();
            return false;
        }
        m_Clients.push_back(std::move(client));
    }

    // Pump initial handshake ticks so LocalPeerId and PeerIds settle when no latency is active.
    for (uint32 i = 0u; i < 4u; ++i)
        StepAllTicks(1u);
    return true;
}

void LoopbackPieCluster::Stop()
{
    for (auto& client : m_Clients)
    {
        if (client)
            client->Stop("PIE cluster stopped");
    }
    m_Clients.clear();
    m_Host.Stop("PIE cluster stopped");
}

void LoopbackPieCluster::Update(float32 deltaSeconds)
{
    m_Host.Update(deltaSeconds);
    for (auto& client : m_Clients)
    {
        if (client)
            client->Update(deltaSeconds);
    }
    m_Host.Update(0.0f);
}

void LoopbackPieCluster::StepAllTicks(uint32 tickCount)
{
    for (uint32 i = 0u; i < tickCount; ++i)
    {
        m_Host.StepNetworkTick();
        for (auto& client : m_Clients)
        {
            if (client)
                client->StepNetworkTick();
        }
        m_Host.StepNetworkTick();
    }
}

} // namespace GameEngine::Networking
