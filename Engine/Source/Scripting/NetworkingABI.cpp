#include "Scripting/NetworkingABI.h"

#include "Networking/NetworkSession.h"
#include "Networking/SteamClient.h"
#include "Networking/SteamLobby.h"
#include "Types/FlatMap.h"

#include <algorithm>
#include <cstring>
#include <memory>
#include <mutex>
#include <string>
#include <string_view>

namespace
{

namespace Net = GameEngine::Networking;

struct ManagedNetSession
{
    Net::NetworkSession Session;
    std::unique_ptr<Net::SteamClient> Steam;
    std::unique_ptr<Net::SteamLobbyManager> Lobby;

    Net::SteamLobbyManager* EnsureLobby()
    {
        if (Lobby)
            return Lobby.get();
        if (Session.SteamLobby())
            return Session.SteamLobby();
        if (!Steam)
        {
            Steam = std::make_unique<Net::SteamClient>();
            if (!Steam->Initialize())
            {
                Steam.reset();
                return nullptr;
            }
        }
        Lobby = std::make_unique<Net::SteamLobbyManager>(*Steam);
        return Lobby.get();
    }
};

std::mutex& SessionsMutex()
{
    static std::mutex s_Mutex;
    return s_Mutex;
}

GameEngine::FlatMap<uint64_t, std::unique_ptr<ManagedNetSession>>& SessionsMap()
{
    static GameEngine::FlatMap<uint64_t, std::unique_ptr<ManagedNetSession>> s_Map;
    return s_Map;
}

uint64_t& NextSessionHandle()
{
    static uint64_t s_Next = 1ull;
    return s_Next;
}

ManagedNetSession* FindSession(uint64_t handle)
{
    auto* found = SessionsMap().Find(handle);
    return found ? found->get() : nullptr;
}

void WriteUtf8(const std::string& value, uint8_t* buffer, int32_t bufferSize, int32_t* outLength)
{
    if (outLength)
        *outLength = static_cast<int32_t>(value.size());
    if (buffer && bufferSize > 0)
    {
        const size_t n = std::min<size_t>(value.size(), static_cast<size_t>(bufferSize));
        if (n > 0)
            std::memcpy(buffer, value.data(), n);
    }
}

void ToTransformState(const Net::ReplicatedEntityRecord& rec, GE_NetTransformState& outTx)
{
    outTx.posX = rec.Position.x;
    outTx.posY = rec.Position.y;
    outTx.posZ = rec.Position.z;
    const glm::quat& q = rec.Rotation.GetGLM();
    outTx.rotX = q.x;
    outTx.rotY = q.y;
    outTx.rotZ = q.z;
    outTx.rotW = q.w;
    outTx.velX = rec.LinearVelocity.x;
    outTx.velY = rec.LinearVelocity.y;
    outTx.velZ = rec.LinearVelocity.z;
    outTx.angVelX = rec.AngularVelocity.x;
    outTx.angVelY = rec.AngularVelocity.y;
    outTx.angVelZ = rec.AngularVelocity.z;
}

void ApplyTransformState(const GE_NetTransformState& tx, Net::ReplicatedEntityRecord& rec)
{
    rec.Position = GameEngine::Mathematics::Vector3(tx.posX, tx.posY, tx.posZ);
    rec.Rotation = GameEngine::Mathematics::Quaternion(tx.rotW, tx.rotX, tx.rotY, tx.rotZ);
    rec.LinearVelocity = GameEngine::Mathematics::Vector3(tx.velX, tx.velY, tx.velZ);
    rec.AngularVelocity = GameEngine::Mathematics::Vector3(tx.angVelX, tx.angVelY, tx.angVelZ);
}

Net::NetworkTransportKind ToTransportKind(uint8_t value)
{
    if (value <= static_cast<uint8_t>(Net::NetworkTransportKind::SteamIp))
        return static_cast<Net::NetworkTransportKind>(value);
    return Net::NetworkTransportKind::Loopback;
}

Net::NetConditionerPreset ToConditionerPreset(uint8_t value)
{
    if (value <= static_cast<uint8_t>(Net::NetConditionerPreset::HighLatency))
        return static_cast<Net::NetConditionerPreset>(value);
    return Net::NetConditionerPreset::None;
}

Net::SteamLobbyVisibility ToLobbyVisibility(uint8_t value)
{
    if (value <= static_cast<uint8_t>(Net::SteamLobbyVisibility::Invisible))
        return static_cast<Net::SteamLobbyVisibility>(value);
    return Net::SteamLobbyVisibility::FriendsOnly;
}

} // namespace

uint64_t GE_CDECL GE_Net_CreateSession(void)
{
    std::lock_guard<std::mutex> lock(SessionsMutex());
    const uint64_t handle = NextSessionHandle()++;
    SessionsMap().InsertOrAssign(handle, std::make_unique<ManagedNetSession>());
    return handle;
}

void GE_CDECL GE_Net_DestroySession(uint64_t sessionHandle)
{
    std::unique_ptr<ManagedNetSession> removed;
    {
        std::lock_guard<std::mutex> lock(SessionsMutex());
        if (auto* found = SessionsMap().Find(sessionHandle))
        {
            removed = std::move(*found);
            SessionsMap().Erase(sessionHandle);
        }
    }
    if (removed)
    {
        removed->Session.Stop("Session destroyed");
        removed->Lobby.reset();
        if (removed->Steam)
            removed->Steam->Shutdown();
    }
}

int32_t GE_CDECL GE_Net_StartHost(uint64_t sessionHandle, uint8_t transportKind, uint16_t port,
                                  uint32_t tickRateHz, uint32_t maxClients, float interestRadius,
                                  uint8_t conditionerPreset, uint16_t steamVirtualPort)
{
    std::lock_guard<std::mutex> lock(SessionsMutex());
    ManagedNetSession* entry = FindSession(sessionHandle);
    if (!entry)
        return 0;

    Net::NetworkSessionConfig cfg{};
    cfg.Role = Net::NetworkRole::Host;
    cfg.Transport = ToTransportKind(transportKind);
    cfg.Port = port;
    cfg.TickRateHz = tickRateHz > 0u ? tickRateHz : 60u;
    cfg.MaxClients = maxClients > 0u ? maxClients : 16u;
    cfg.InterestRadius = interestRadius > 0.0f ? interestRadius : 150.0f;
    cfg.Conditioner = Net::ResolveNetConditionerPreset(ToConditionerPreset(conditionerPreset));
    cfg.SteamVirtualPort = steamVirtualPort;

    return entry->Session.StartHost(cfg, entry->Steam.get()) ? 1 : 0;
}

int32_t GE_CDECL GE_Net_Connect(uint64_t sessionHandle, uint8_t transportKind, const char* addressUtf8,
                                uint16_t port, uint32_t tickRateHz, uint8_t conditionerPreset,
                                uint16_t steamVirtualPort)
{
    std::lock_guard<std::mutex> lock(SessionsMutex());
    ManagedNetSession* entry = FindSession(sessionHandle);
    if (!entry)
        return 0;

    Net::NetworkSessionConfig cfg{};
    cfg.Role = Net::NetworkRole::Client;
    cfg.Transport = ToTransportKind(transportKind);
    cfg.ConnectAddress = addressUtf8 ? std::string(addressUtf8) : std::string();
    cfg.Port = port;
    cfg.TickRateHz = tickRateHz > 0u ? tickRateHz : 60u;
    cfg.Conditioner = Net::ResolveNetConditionerPreset(ToConditionerPreset(conditionerPreset));
    cfg.SteamVirtualPort = steamVirtualPort;

    return entry->Session.Connect(cfg, entry->Steam.get()) ? 1 : 0;
}

void GE_CDECL GE_Net_Stop(uint64_t sessionHandle, const char* reasonUtf8)
{
    std::lock_guard<std::mutex> lock(SessionsMutex());
    ManagedNetSession* entry = FindSession(sessionHandle);
    if (entry)
        entry->Session.Stop(reasonUtf8 ? reasonUtf8 : "Session stopped");
}

void GE_CDECL GE_Net_Update(uint64_t sessionHandle, float deltaSeconds)
{
    std::lock_guard<std::mutex> lock(SessionsMutex());
    ManagedNetSession* entry = FindSession(sessionHandle);
    if (!entry)
        return;
    if (entry->Lobby)
        entry->Lobby->Update();
    entry->Session.Update(deltaSeconds);
}

void GE_CDECL GE_Net_StepTick(uint64_t sessionHandle)
{
    std::lock_guard<std::mutex> lock(SessionsMutex());
    ManagedNetSession* entry = FindSession(sessionHandle);
    if (entry)
        entry->Session.StepNetworkTick();
}

uint8_t GE_CDECL GE_Net_GetRole(uint64_t sessionHandle)
{
    std::lock_guard<std::mutex> lock(SessionsMutex());
    ManagedNetSession* entry = FindSession(sessionHandle);
    return entry ? static_cast<uint8_t>(entry->Session.Role()) : 0u;
}

int32_t GE_CDECL GE_Net_IsRunning(uint64_t sessionHandle)
{
    std::lock_guard<std::mutex> lock(SessionsMutex());
    ManagedNetSession* entry = FindSession(sessionHandle);
    return (entry && entry->Session.IsRunning()) ? 1 : 0;
}

uint32_t GE_CDECL GE_Net_GetLocalPeerId(uint64_t sessionHandle)
{
    std::lock_guard<std::mutex> lock(SessionsMutex());
    ManagedNetSession* entry = FindSession(sessionHandle);
    return entry ? entry->Session.LocalPeerId() : 0u;
}

uint32_t GE_CDECL GE_Net_GetCurrentTick(uint64_t sessionHandle)
{
    std::lock_guard<std::mutex> lock(SessionsMutex());
    ManagedNetSession* entry = FindSession(sessionHandle);
    return entry ? entry->Session.CurrentTick() : 0u;
}

uint32_t GE_CDECL GE_Net_GetPeerCount(uint64_t sessionHandle)
{
    std::lock_guard<std::mutex> lock(SessionsMutex());
    ManagedNetSession* entry = FindSession(sessionHandle);
    return entry ? entry->Session.PeerCount() : 0u;
}

int32_t GE_CDECL GE_Net_GetStats(uint64_t sessionHandle, GE_NetSessionStats* outStats)
{
    if (!outStats)
        return 0;
    std::lock_guard<std::mutex> lock(SessionsMutex());
    ManagedNetSession* entry = FindSession(sessionHandle);
    if (!entry)
        return 0;

    const Net::NetworkSessionStats stats = entry->Session.Stats();
    outStats->tick = stats.Tick;
    outStats->peerCount = stats.PeerCount;
    outStats->replicatedEntityCount = stats.ReplicatedEntityCount;
    outStats->averageRttMs = stats.AverageRttMs;
    outStats->snapshotPacketsSent = stats.SnapshotPacketsSent;
    outStats->entitiesDeltaCulled = stats.SnapshotEntitiesDeltaCulled;
    outStats->entitiesInterestCulled = stats.SnapshotEntitiesInterestCulled;
    outStats->bytesSent = stats.BytesSent;
    outStats->bytesReceived = stats.BytesReceived;
    return 1;
}

uint64_t GE_CDECL GE_Net_RegisterEntity(uint64_t sessionHandle, const GE_NetEntityDesc* desc)
{
    if (!desc)
        return 0ull;
    std::lock_guard<std::mutex> lock(SessionsMutex());
    ManagedNetSession* entry = FindSession(sessionHandle);
    if (!entry)
        return 0ull;

    Net::ReplicatedEntityRecord rec{};
    rec.NetId = desc->netId;
    rec.OwnerPeerId = desc->ownerPeerId;
    rec.ArchetypeHash = desc->archetypeHash;
    rec.AlwaysRelevant = desc->alwaysRelevant != 0u;
    rec.StateVersion = desc->stateVersion;
    ApplyTransformState(desc->transform, rec);
    return entry->Session.RegisterReplicatedEntity(rec);
}

int32_t GE_CDECL GE_Net_UnregisterEntity(uint64_t sessionHandle, uint64_t netId)
{
    std::lock_guard<std::mutex> lock(SessionsMutex());
    ManagedNetSession* entry = FindSession(sessionHandle);
    return (entry && entry->Session.UnregisterReplicatedEntity(netId)) ? 1 : 0;
}

int32_t GE_CDECL GE_Net_UpdateEntityTransform(uint64_t sessionHandle, uint64_t netId,
                                              const GE_NetTransformState* transform)
{
    if (!transform)
        return 0;
    std::lock_guard<std::mutex> lock(SessionsMutex());
    ManagedNetSession* entry = FindSession(sessionHandle);
    if (!entry)
        return 0;

    const Net::ReplicatedEntityRecord* existing = entry->Session.FindEntity(netId);
    if (!existing)
        return 0;

    Net::ReplicatedEntityRecord updated = *existing;
    ApplyTransformState(*transform, updated);
    entry->Session.UpdateEntityState(netId, updated);
    return 1;
}

int32_t GE_CDECL GE_Net_SetEntityCustomState(uint64_t sessionHandle, uint64_t netId,
                                             const uint8_t* stateBytes, int32_t stateLength,
                                             uint32_t stateVersion)
{
    if (stateLength < 0 || static_cast<uint32_t>(stateLength) > Net::kMaxReplicatedCustomBytes)
        return 0;
    std::lock_guard<std::mutex> lock(SessionsMutex());
    ManagedNetSession* entry = FindSession(sessionHandle);
    if (!entry)
        return 0;

    const Net::ReplicatedEntityRecord* existing = entry->Session.FindEntity(netId);
    if (!existing)
        return 0;

    Net::ReplicatedEntityRecord updated = *existing;
    updated.CustomState.clear();
    if (stateBytes && stateLength > 0)
        updated.CustomState.assign(stateBytes, stateBytes + stateLength);
    updated.StateVersion = stateVersion != 0u ? stateVersion : (existing->StateVersion + 1u);
    entry->Session.UpdateEntityState(netId, updated);
    return 1;
}

int32_t GE_CDECL GE_Net_GetEntityTransform(uint64_t sessionHandle, uint64_t netId,
                                           GE_NetTransformState* outTransform, uint32_t* outOwnerPeerId,
                                           uint32_t* outStateVersion)
{
    std::lock_guard<std::mutex> lock(SessionsMutex());
    ManagedNetSession* entry = FindSession(sessionHandle);
    if (!entry)
        return 0;

    const Net::ReplicatedEntityRecord* existing = entry->Session.FindEntity(netId);
    if (!existing)
        return 0;

    if (outTransform)
        ToTransformState(*existing, *outTransform);
    if (outOwnerPeerId)
        *outOwnerPeerId = existing->OwnerPeerId;
    if (outStateVersion)
        *outStateVersion = existing->StateVersion;
    return 1;
}

int32_t GE_CDECL GE_Net_GetEntityCustomState(uint64_t sessionHandle, uint64_t netId,
                                             uint8_t* buffer, int32_t bufferSize, int32_t* outLength,
                                             uint32_t* outVersion)
{
    std::lock_guard<std::mutex> lock(SessionsMutex());
    ManagedNetSession* entry = FindSession(sessionHandle);
    if (!entry)
        return 0;

    const Net::ReplicatedEntityRecord* existing = entry->Session.FindEntity(netId);
    if (!existing)
        return 0;

    if (outVersion)
        *outVersion = existing->StateVersion;
    if (outLength)
        *outLength = static_cast<int32_t>(existing->CustomState.size());
    if (buffer && bufferSize > 0 && !existing->CustomState.empty())
    {
        const size_t n = std::min<size_t>(existing->CustomState.size(), static_cast<size_t>(bufferSize));
        std::memcpy(buffer, existing->CustomState.data(), n);
    }
    return 1;
}

void GE_CDECL GE_Net_SetInterestRadius(uint64_t sessionHandle, float radiusMeters)
{
    std::lock_guard<std::mutex> lock(SessionsMutex());
    if (ManagedNetSession* entry = FindSession(sessionHandle))
        entry->Session.SetInterestRadius(radiusMeters);
}

void GE_CDECL GE_Net_SetPeerInterestOrigin(uint64_t sessionHandle, uint32_t peerId,
                                            float x, float y, float z)
{
    std::lock_guard<std::mutex> lock(SessionsMutex());
    if (ManagedNetSession* entry = FindSession(sessionHandle))
        entry->Session.SetPeerInterestOrigin(peerId, GameEngine::Mathematics::Vector3(x, y, z));
}

int32_t GE_CDECL GE_Net_SendRpc(uint64_t sessionHandle, uint64_t targetNetId, uint32_t methodHash,
                                const uint8_t* payload, int32_t payloadLength, uint32_t targetPeerId)
{
    if (payloadLength < 0)
        return 0;
    std::lock_guard<std::mutex> lock(SessionsMutex());
    ManagedNetSession* entry = FindSession(sessionHandle);
    if (!entry)
        return 0;

    std::span<const GameEngine::uint8> bytes;
    if (payload && payloadLength > 0)
        bytes = std::span<const GameEngine::uint8>(payload, static_cast<size_t>(payloadLength));
    return entry->Session.SendRpc(targetNetId, methodHash, bytes, targetPeerId) ? 1 : 0;
}

int32_t GE_CDECL GE_Net_PollRpc(uint64_t sessionHandle, uint32_t* outSenderPeerId,
                                uint64_t* outTargetNetId, uint32_t* outMethodHash,
                                uint8_t* payloadBuffer, int32_t payloadBufferSize,
                                int32_t* outPayloadLength)
{
    std::lock_guard<std::mutex> lock(SessionsMutex());
    ManagedNetSession* entry = FindSession(sessionHandle);
    if (!entry)
        return 0;

    Net::NetRpcEvent rpc{};
    if (!entry->Session.PollRpc(rpc))
        return 0;

    if (outSenderPeerId)
        *outSenderPeerId = rpc.SenderPeerId;
    if (outTargetNetId)
        *outTargetNetId = rpc.TargetNetId;
    if (outMethodHash)
        *outMethodHash = rpc.MethodHash;
    if (outPayloadLength)
        *outPayloadLength = static_cast<int32_t>(rpc.Payload.size());
    if (payloadBuffer && payloadBufferSize > 0 && !rpc.Payload.empty())
    {
        const size_t n = std::min<size_t>(rpc.Payload.size(), static_cast<size_t>(payloadBufferSize));
        std::memcpy(payloadBuffer, rpc.Payload.data(), n);
    }
    return 1;
}

int32_t GE_CDECL GE_SteamLobby_Create(uint64_t sessionHandle, const char* nameUtf8,
                                      uint32_t maxMembers, uint8_t visibility, uint16_t virtualPort)
{
    std::lock_guard<std::mutex> lock(SessionsMutex());
    ManagedNetSession* entry = FindSession(sessionHandle);
    if (!entry)
        return 0;
    Net::SteamLobbyManager* lobby = entry->EnsureLobby();
    if (!lobby)
        return 0;
    return lobby->CreateLobby(nameUtf8 ? nameUtf8 : "", maxMembers, ToLobbyVisibility(visibility), virtualPort)
               ? 1
               : 0;
}

int32_t GE_CDECL GE_SteamLobby_Join(uint64_t sessionHandle, uint64_t lobbyId)
{
    std::lock_guard<std::mutex> lock(SessionsMutex());
    ManagedNetSession* entry = FindSession(sessionHandle);
    if (!entry)
        return 0;
    Net::SteamLobbyManager* lobby = entry->EnsureLobby();
    return (lobby && lobby->JoinLobby(lobbyId)) ? 1 : 0;
}

void GE_CDECL GE_SteamLobby_Leave(uint64_t sessionHandle)
{
    std::lock_guard<std::mutex> lock(SessionsMutex());
    ManagedNetSession* entry = FindSession(sessionHandle);
    if (!entry)
        return;
    if (entry->Lobby)
        entry->Lobby->LeaveLobby();
    else if (entry->Session.SteamLobby())
        entry->Session.SteamLobby()->LeaveLobby();
}

int32_t GE_CDECL GE_SteamLobby_InviteFriend(uint64_t sessionHandle, uint64_t friendSteamId)
{
    std::lock_guard<std::mutex> lock(SessionsMutex());
    ManagedNetSession* entry = FindSession(sessionHandle);
    if (!entry)
        return 0;
    Net::SteamLobbyManager* lobby = entry->Lobby ? entry->Lobby.get() : entry->Session.SteamLobby();
    return (lobby && lobby->InviteFriend(friendSteamId)) ? 1 : 0;
}

int32_t GE_CDECL GE_SteamLobby_OpenInviteOverlay(uint64_t sessionHandle)
{
    std::lock_guard<std::mutex> lock(SessionsMutex());
    ManagedNetSession* entry = FindSession(sessionHandle);
    if (!entry)
        return 0;
    Net::SteamLobbyManager* lobby = entry->Lobby ? entry->Lobby.get() : entry->Session.SteamLobby();
    return (lobby && lobby->OpenInviteOverlay()) ? 1 : 0;
}

int32_t GE_CDECL GE_SteamLobby_SetData(uint64_t sessionHandle, const char* keyUtf8, const char* valueUtf8)
{
    std::lock_guard<std::mutex> lock(SessionsMutex());
    ManagedNetSession* entry = FindSession(sessionHandle);
    if (!entry)
        return 0;
    Net::SteamLobbyManager* lobby = entry->Lobby ? entry->Lobby.get() : entry->Session.SteamLobby();
    return (lobby && lobby->SetLobbyData(keyUtf8 ? keyUtf8 : "", valueUtf8 ? valueUtf8 : "")) ? 1 : 0;
}

int32_t GE_CDECL GE_SteamLobby_GetData(uint64_t sessionHandle, const char* keyUtf8,
                                       uint8_t* buffer, int32_t bufferSize, int32_t* outLength)
{
    std::lock_guard<std::mutex> lock(SessionsMutex());
    ManagedNetSession* entry = FindSession(sessionHandle);
    if (!entry)
        return 0;
    Net::SteamLobbyManager* lobby = entry->Lobby ? entry->Lobby.get() : entry->Session.SteamLobby();
    if (!lobby)
        return 0;
    const std::string value = lobby->GetLobbyData(keyUtf8 ? keyUtf8 : "");
    WriteUtf8(value, buffer, bufferSize, outLength);
    return value.empty() ? 0 : 1;
}

int32_t GE_CDECL GE_SteamLobby_GetInfo(uint64_t sessionHandle, GE_SteamLobbyInfo* outInfo,
                                       uint8_t* nameBuffer, int32_t nameBufferSize, int32_t* outNameLength)
{
    if (!outInfo)
        return 0;
    std::lock_guard<std::mutex> lock(SessionsMutex());
    ManagedNetSession* entry = FindSession(sessionHandle);
    if (!entry)
        return 0;
    Net::SteamLobbyManager* lobby = entry->Lobby ? entry->Lobby.get() : entry->Session.SteamLobby();
    if (!lobby || !lobby->IsInLobby())
    {
        *outInfo = GE_SteamLobbyInfo{};
        if (outNameLength)
            *outNameLength = 0;
        return 0;
    }

    const Net::SteamLobbyInfo info = lobby->GetInfo();
    outInfo->lobbyId = info.LobbyId;
    outInfo->ownerSteamId = info.OwnerSteamId;
    outInfo->maxMembers = info.MaxMembers;
    outInfo->memberCount = info.MemberCount;
    outInfo->visibility = static_cast<uint8_t>(info.Visibility);
    outInfo->inLobby = 1u;
    outInfo->isOwner = lobby->IsLobbyOwner() ? 1u : 0u;
    WriteUtf8(info.Name, nameBuffer, nameBufferSize, outNameLength);
    return 1;
}

int32_t GE_CDECL GE_SteamLobby_ResolveHostAddress(uint64_t sessionHandle, uint8_t* buffer,
                                                  int32_t bufferSize, int32_t* outLength)
{
    std::lock_guard<std::mutex> lock(SessionsMutex());
    ManagedNetSession* entry = FindSession(sessionHandle);
    if (!entry)
        return 0;
    Net::SteamLobbyManager* lobby = entry->Lobby ? entry->Lobby.get() : entry->Session.SteamLobby();
    if (!lobby)
        return 0;
    const std::string addr = lobby->ResolveHostSteamP2PAddress();
    WriteUtf8(addr, buffer, bufferSize, outLength);
    return addr.empty() ? 0 : 1;
}
