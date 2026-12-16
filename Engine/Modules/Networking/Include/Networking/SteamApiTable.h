// Flat C ABI Steamworks dispatch table adapted from Falcon (MIT, Copyright (c) 2026 Tebarem,
// https://github.com/Tebarem/falcon).

#pragma once

#include <cstdint>

namespace GameEngine::Networking
{

// Opaque handles and flat C ABI structs matching Valve's steam_api_flat.h so
// the engine can load libsteam_api dynamically without requiring SDK headers at build time.
using SteamPipe = int32_t;
using SteamUserHandle = int32_t;
using SteamApiCall = uint64_t;
using SteamListenSocket = uint32_t;
using SteamNetConnection = uint32_t;
using SteamNetPollGroup = uint32_t;

struct SteamCallbackMsg
{
    SteamUserHandle User = 0;
    int32_t CallbackId = 0;
    uint8_t* ParamData = nullptr;
    int32_t ParamSize = 0;
};

struct SteamNetworkingIdentityFlat
{
    int32_t Type = 0;
    int32_t Size = 0;
    uint8_t Raw[128]{};
};

struct SteamNetworkingIPAddrFlat
{
    uint8_t Ipv6[16]{};
    uint16_t Port = 0;
};

struct SteamNetworkingMessageFlat
{
    void* Data = nullptr;
    int32_t Size = 0;
    SteamNetConnection Connection = 0;
    SteamNetworkingIdentityFlat IdentityPeer{};
    int64_t ConnectionUserData = 0;
    int64_t TimeReceived = 0;
    int64_t MessageNumber = 0;
    void (*FreeDataFn)(SteamNetworkingMessageFlat*) = nullptr;
    void (*ReleaseFn)(SteamNetworkingMessageFlat*) = nullptr;
    int32_t Channel = 0;
    int32_t Flags = 0;
    int64_t UserData = 0;
    uint16_t Lane = 0;
};

struct SteamConnectionRealTimeStatusFlat
{
    int32_t State = 0;
    int32_t PingMs = 0;
    float ConnectionQualityLocal = 1.0f;
    float ConnectionQualityRemote = 1.0f;
    float OutPacketsPerSec = 0.0f;
    float OutBytesPerSec = 0.0f;
    float InPacketsPerSec = 0.0f;
    float InBytesPerSec = 0.0f;
    int32_t SendRateBytesPerSec = 0;
    int32_t PendingUnreliable = 0;
    int32_t PendingReliable = 0;
    int32_t SentUnackedReliable = 0;
    int64_t QueueTimeUsec = 0;
};

struct SteamApiTable
{
    // Lifecycle & Manual Dispatch
    int32_t (*InitFlat)(char* outErrMsg) = nullptr;
    void (*Shutdown)() = nullptr;
    void (*ManualDispatchInit)() = nullptr;
    SteamPipe (*GetHSteamPipe)() = nullptr;
    void (*ManualDispatchRunFrame)(SteamPipe pipe) = nullptr;
    bool (*ManualDispatchGetNextCallback)(SteamPipe pipe, SteamCallbackMsg* outMsg) = nullptr;
    void (*ManualDispatchFreeLastCallback)(SteamPipe pipe) = nullptr;
    bool (*ManualDispatchGetAPICallResult)(SteamPipe pipe, SteamApiCall apiCall, void* callback,
                                           int32_t callbackSize, int32_t callbackExpected,
                                           bool* outFailed) = nullptr;

    // Interface accessors
    void* (*UserAccessor)() = nullptr;
    void* (*FriendsAccessor)() = nullptr;
    void* (*RemoteStorageAccessor)() = nullptr;
    void* (*UserStatsAccessor)() = nullptr;
    void* (*AppsAccessor)() = nullptr;
    void* (*MatchmakingAccessor)() = nullptr;
    void* (*NetworkingSocketsAccessor)() = nullptr;
    void* (*NetworkingUtilsAccessor)() = nullptr;

    // ISteamUser
    uint64_t (*UserGetSteamID)(void* user) = nullptr;
    bool (*UserLoggedOn)(void* user) = nullptr;

    // ISteamFriends
    const char* (*FriendsGetPersonaName)(void* friends) = nullptr;
    void (*FriendsActivateGameOverlay)(void* friends, const char* dialog) = nullptr;
    void (*FriendsActivateGameOverlayToStore)(void* friends, uint32_t appId, int32_t flag) = nullptr;
    void (*FriendsActivateGameOverlayInviteDialog)(void* friends, uint64_t lobbyId) = nullptr;

    // ISteamMatchmaking
    SteamApiCall (*MatchmakingCreateLobby)(void* matchmaking, int32_t lobbyType,
                                           int32_t maxMembers) = nullptr;
    SteamApiCall (*MatchmakingJoinLobby)(void* matchmaking, uint64_t lobbyId) = nullptr;
    void (*MatchmakingLeaveLobby)(void* matchmaking, uint64_t lobbyId) = nullptr;
    bool (*MatchmakingInviteUserToLobby)(void* matchmaking, uint64_t lobbyId,
                                         uint64_t inviteeSteamId) = nullptr;
    bool (*MatchmakingSetLobbyData)(void* matchmaking, uint64_t lobbyId, const char* key,
                                    const char* value) = nullptr;
    const char* (*MatchmakingGetLobbyData)(void* matchmaking, uint64_t lobbyId,
                                           const char* key) = nullptr;
    uint64_t (*MatchmakingGetLobbyOwner)(void* matchmaking, uint64_t lobbyId) = nullptr;
    int32_t (*MatchmakingGetNumLobbyMembers)(void* matchmaking, uint64_t lobbyId) = nullptr;
    uint64_t (*MatchmakingGetLobbyMemberByIndex)(void* matchmaking, uint64_t lobbyId,
                                                 int32_t memberIndex) = nullptr;

    // ISteamRemoteStorage
    int32_t (*RemoteStorageGetFileCount)(void* rs) = nullptr;
    const char* (*RemoteStorageGetFileNameAndSize)(void* rs, int32_t index, int32_t* outSize) = nullptr;
    int64_t (*RemoteStorageGetFileTimestamp)(void* rs, const char* fileName) = nullptr;
    int32_t (*RemoteStorageGetFileSize)(void* rs, const char* fileName) = nullptr;
    bool (*RemoteStorageFileExists)(void* rs, const char* fileName) = nullptr;
    int32_t (*RemoteStorageFileRead)(void* rs, const char* fileName, void* outData, int32_t bytes) = nullptr;
    bool (*RemoteStorageFileWrite)(void* rs, const char* fileName, const void* data, int32_t bytes) = nullptr;
    bool (*RemoteStorageFileDelete)(void* rs, const char* fileName) = nullptr;

    // ISteamUserStats
    bool (*UserStatsRequestCurrentStats)(void* stats) = nullptr;
    bool (*UserStatsGetAchievement)(void* stats, const char* name, bool* outAchieved) = nullptr;
    bool (*UserStatsSetAchievement)(void* stats, const char* name) = nullptr;
    bool (*UserStatsIndicateAchievementProgress)(void* stats, const char* name,
                                                 uint32_t curProgress, uint32_t maxProgress) = nullptr;
    bool (*UserStatsStoreStats)(void* stats) = nullptr;

    // ISteamApps
    bool (*AppsBIsSubscribedApp)(void* apps, uint32_t appId) = nullptr;
    bool (*AppsBIsDlcInstalled)(void* apps, uint32_t appId) = nullptr;
    int32_t (*AppsGetDLCCount)(void* apps) = nullptr;
    bool (*AppsGetDLCDataByIndex)(void* apps, int32_t index, uint32_t* outAppId,
                                  bool* outAvailable, char* outName, int32_t nameBufSize) = nullptr;

    // ISteamNetworkingSockets & Utils
    SteamListenSocket (*NetCreateListenSocketIP)(void* sockets, const SteamNetworkingIPAddrFlat* addr,
                                                  int32_t nOptions, const void* options) = nullptr;
    SteamListenSocket (*NetCreateListenSocketP2P)(void* sockets, int32_t virtualPort,
                                                   int32_t nOptions, const void* options) = nullptr;
    SteamNetConnection (*NetConnectByIPAddress)(void* sockets, const SteamNetworkingIPAddrFlat* addr,
                                                int32_t nOptions, const void* options) = nullptr;
    SteamNetConnection (*NetConnectP2P)(void* sockets, const SteamNetworkingIdentityFlat* identity,
                                        int32_t virtualPort, int32_t nOptions, const void* options) = nullptr;
    int32_t (*NetAcceptConnection)(void* sockets, SteamNetConnection conn) = nullptr;
    bool (*NetCloseConnection)(void* sockets, SteamNetConnection conn, int32_t reason,
                               const char* debug, bool enableLinger) = nullptr;
    bool (*NetCloseListenSocket)(void* sockets, SteamListenSocket socket) = nullptr;
    SteamNetPollGroup (*NetCreatePollGroup)(void* sockets) = nullptr;
    bool (*NetDestroyPollGroup)(void* sockets, SteamNetPollGroup group) = nullptr;
    bool (*NetSetConnectionPollGroup)(void* sockets, SteamNetConnection conn,
                                      SteamNetPollGroup group) = nullptr;
    int32_t (*NetConfigureConnectionLanes)(void* sockets, SteamNetConnection conn, int32_t nLanes,
                                           const int32_t* lanePriorities,
                                           const uint16_t* laneWeights) = nullptr;
    int32_t (*NetSendMessageToConnection)(void* sockets, SteamNetConnection conn, const void* data,
                                          uint32_t size, int32_t sendFlags,
                                          int64_t* outMsgNum) = nullptr;
    int32_t (*NetReceiveMessagesOnPollGroup)(void* sockets, SteamNetPollGroup group,
                                              SteamNetworkingMessageFlat** outMsgs,
                                              int32_t maxMsgs) = nullptr;
    int32_t (*NetGetConnectionRealTimeStatus)(void* sockets, SteamNetConnection conn,
                                              SteamConnectionRealTimeStatusFlat* outStatus,
                                              int32_t nLanes, void* outLanes) = nullptr;
    void (*NetIdentitySetSteamID64)(SteamNetworkingIdentityFlat* identity, uint64_t steamId) = nullptr;
    uint64_t (*NetIdentityGetSteamID64)(const SteamNetworkingIdentityFlat* identity) = nullptr;
    bool (*NetIPAddrParseString)(SteamNetworkingIPAddrFlat* addr, const char* text) = nullptr;
};

} // namespace GameEngine::Networking
