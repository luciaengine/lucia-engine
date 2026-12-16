#pragma once

// NetworkingABI.h - Flat C ABI for managed (C#) access to Networking::NetworkSession
// and Networking::SteamLobbyManager.

#include "Scripting/ScriptingABI.h"

#ifdef __cplusplus
extern "C" {
#endif

typedef struct GE_NetTransformState
{
    float posX, posY, posZ;
    float rotX, rotY, rotZ, rotW;
    float velX, velY, velZ;
    float angVelX, angVelY, angVelZ;
} GE_NetTransformState;

typedef struct GE_NetEntityDesc
{
    uint64_t netId;
    uint32_t ownerPeerId;
    uint32_t archetypeHash;
    uint8_t alwaysRelevant;
    uint8_t reserved[3];
    uint32_t stateVersion;
    GE_NetTransformState transform;
} GE_NetEntityDesc;

typedef struct GE_NetSessionStats
{
    uint32_t tick;
    uint32_t peerCount;
    uint32_t replicatedEntityCount;
    float averageRttMs;
    uint64_t snapshotPacketsSent;
    uint64_t entitiesDeltaCulled;
    uint64_t entitiesInterestCulled;
    uint64_t bytesSent;
    uint64_t bytesReceived;
} GE_NetSessionStats;

typedef struct GE_SteamLobbyInfo
{
    uint64_t lobbyId;
    uint64_t ownerSteamId;
    uint32_t maxMembers;
    uint32_t memberCount;
    uint8_t visibility;
    uint8_t inLobby;
    uint8_t isOwner;
    uint8_t reserved;
} GE_SteamLobbyInfo;

GE_API uint64_t GE_CDECL GE_Net_CreateSession(void);
GE_API void GE_CDECL GE_Net_DestroySession(uint64_t sessionHandle);

GE_API int32_t GE_CDECL GE_Net_StartHost(uint64_t sessionHandle, uint8_t transportKind, uint16_t port,
                                         uint32_t tickRateHz, uint32_t maxClients, float interestRadius,
                                         uint8_t conditionerPreset, uint16_t steamVirtualPort);
GE_API int32_t GE_CDECL GE_Net_Connect(uint64_t sessionHandle, uint8_t transportKind, const char* addressUtf8,
                                       uint16_t port, uint32_t tickRateHz, uint8_t conditionerPreset,
                                       uint16_t steamVirtualPort);
GE_API void GE_CDECL GE_Net_Stop(uint64_t sessionHandle, const char* reasonUtf8);
GE_API void GE_CDECL GE_Net_Update(uint64_t sessionHandle, float deltaSeconds);
GE_API void GE_CDECL GE_Net_StepTick(uint64_t sessionHandle);

GE_API uint8_t GE_CDECL GE_Net_GetRole(uint64_t sessionHandle);
GE_API int32_t GE_CDECL GE_Net_IsRunning(uint64_t sessionHandle);
GE_API uint32_t GE_CDECL GE_Net_GetLocalPeerId(uint64_t sessionHandle);
GE_API uint32_t GE_CDECL GE_Net_GetCurrentTick(uint64_t sessionHandle);
GE_API uint32_t GE_CDECL GE_Net_GetPeerCount(uint64_t sessionHandle);
GE_API int32_t GE_CDECL GE_Net_GetStats(uint64_t sessionHandle, GE_NetSessionStats* outStats);

GE_API uint64_t GE_CDECL GE_Net_RegisterEntity(uint64_t sessionHandle, const GE_NetEntityDesc* desc);
GE_API int32_t GE_CDECL GE_Net_UnregisterEntity(uint64_t sessionHandle, uint64_t netId);
GE_API int32_t GE_CDECL GE_Net_UpdateEntityTransform(uint64_t sessionHandle, uint64_t netId,
                                                     const GE_NetTransformState* transform);
GE_API int32_t GE_CDECL GE_Net_SetEntityCustomState(uint64_t sessionHandle, uint64_t netId,
                                                    const uint8_t* stateBytes, int32_t stateLength,
                                                    uint32_t stateVersion);
GE_API int32_t GE_CDECL GE_Net_GetEntityTransform(uint64_t sessionHandle, uint64_t netId,
                                                  GE_NetTransformState* outTransform, uint32_t* outOwnerPeerId,
                                                  uint32_t* outStateVersion);
GE_API int32_t GE_CDECL GE_Net_GetEntityCustomState(uint64_t sessionHandle, uint64_t netId,
                                                    uint8_t* buffer, int32_t bufferSize, int32_t* outLength,
                                                    uint32_t* outVersion);

GE_API void GE_CDECL GE_Net_SetInterestRadius(uint64_t sessionHandle, float radiusMeters);
GE_API void GE_CDECL GE_Net_SetPeerInterestOrigin(uint64_t sessionHandle, uint32_t peerId,
                                                   float x, float y, float z);

GE_API int32_t GE_CDECL GE_Net_SendRpc(uint64_t sessionHandle, uint64_t targetNetId, uint32_t methodHash,
                                       const uint8_t* payload, int32_t payloadLength, uint32_t targetPeerId);
GE_API int32_t GE_CDECL GE_Net_PollRpc(uint64_t sessionHandle, uint32_t* outSenderPeerId,
                                       uint64_t* outTargetNetId, uint32_t* outMethodHash,
                                       uint8_t* payloadBuffer, int32_t payloadBufferSize,
                                       int32_t* outPayloadLength);

GE_API int32_t GE_CDECL GE_SteamLobby_Create(uint64_t sessionHandle, const char* nameUtf8,
                                             uint32_t maxMembers, uint8_t visibility, uint16_t virtualPort);
GE_API int32_t GE_CDECL GE_SteamLobby_Join(uint64_t sessionHandle, uint64_t lobbyId);
GE_API void GE_CDECL GE_SteamLobby_Leave(uint64_t sessionHandle);
GE_API int32_t GE_CDECL GE_SteamLobby_InviteFriend(uint64_t sessionHandle, uint64_t friendSteamId);
GE_API int32_t GE_CDECL GE_SteamLobby_OpenInviteOverlay(uint64_t sessionHandle);
GE_API int32_t GE_CDECL GE_SteamLobby_SetData(uint64_t sessionHandle, const char* keyUtf8, const char* valueUtf8);
GE_API int32_t GE_CDECL GE_SteamLobby_GetData(uint64_t sessionHandle, const char* keyUtf8,
                                              uint8_t* buffer, int32_t bufferSize, int32_t* outLength);
GE_API int32_t GE_CDECL GE_SteamLobby_GetInfo(uint64_t sessionHandle, GE_SteamLobbyInfo* outInfo,
                                              uint8_t* nameBuffer, int32_t nameBufferSize, int32_t* outNameLength);
GE_API int32_t GE_CDECL GE_SteamLobby_ResolveHostAddress(uint64_t sessionHandle, uint8_t* buffer,
                                                         int32_t bufferSize, int32_t* outLength);

#ifdef __cplusplus
}
#endif
