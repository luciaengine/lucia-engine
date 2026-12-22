#include "../Source/UdpReassembly.h"
#include "Networking/DeterministicMath.h"
#include "Networking/NetConditioner.h"
#include "Networking/NetTransport.h"
#include "Networking/NetworkSession.h"
#include "Networking/PhysicsRollback.h"
#include "Networking/SimRecorder.h"
#include "Networking/SteamClient.h"
#include "Networking/SteamLobby.h"
#include "Networking/SteamTransport.h"
#include "PlatformProviders/SteamProvider.h"
#include "PlatformServices/PlatformServicesTypes.h"
#include "Types/FlatMap.h"
#include "Types/LittleEndianWriter.h"

#include <gtest/gtest.h>

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <deque>
#include <memory>
#include <string>
#include <thread>
#include <vector>

using namespace GameEngine;
using namespace GameEngine::Networking;

namespace
{

std::vector<uint8> BytesFromString(std::string_view text)
{
    return std::vector<uint8>(text.begin(), text.end());
}

std::string StringFromBytes(const std::vector<uint8>& bytes)
{
    return std::string(bytes.begin(), bytes.end());
}

// ── Mock Steamworks runtime for SDK-free deterministic verification ──────────

struct MockSteamState
{
    bool FailInit = false;
    bool LoggedOn = true;
    uint64_t SteamId = 76561198000000123ull;
    std::string PersonaName = "LuciaTester";
    std::string LastOverlay;
    uint32_t LastStoreAppId = 0;

    FlatMap<std::string, std::vector<uint8_t>> CloudFiles;
    FlatMap<std::string, bool> Achievements;
    FlatMap<std::string, std::pair<uint32_t, uint32_t>> AchievementProgress;
    FlatMap<uint32_t, bool> OwnedDlcs;
    std::vector<std::pair<uint32_t, std::string>> DlcCatalog;

    std::deque<std::pair<int32_t, std::vector<uint8_t>>> PendingCallbacks;
    std::vector<uint8_t> ActiveCallbackStorage;

    uint64_t NextLobbyId = 9001ull;
    uint64_t ActiveLobbyId = 0ull;
    uint64_t LobbyOwnerSteamId = 0ull;
    uint64_t InvitedLobbyId = 0ull;
    uint64_t InvitedFriendSteamId = 0ull;
    uint64_t OverlayInviteLobbyId = 0ull;
    FlatMap<std::string, std::string> LobbyMetadata;
    std::vector<uint64_t> LobbyMembers;
    FlatMap<SteamApiCall, std::pair<int32_t, std::vector<uint8_t>>> ApiCallResults;
    SteamApiCall NextApiCall = 5000ull;

    SteamNetPollGroup NextPollGroup = 10u;
    SteamListenSocket NextListenSocket = 20u;
    SteamNetConnection NextConn = 100u;
    std::vector<SteamNetConnection> ActiveConnections;
    std::vector<std::tuple<SteamNetConnection, std::vector<uint8_t>, int32_t>> SentPackets;
    std::vector<std::pair<SteamNetConnection, std::vector<uint8_t>>> InboxPackets;
    int32_t ConfiguredLaneCount = 0;
};

MockSteamState* g_MockSteam = nullptr;

int32_t Mock_InitFlat(char* outErrMsg)
{
    if (g_MockSteam && g_MockSteam->FailInit)
    {
        if (outErrMsg)
            std::strcpy(outErrMsg, "mock init failure");
        return 1;
    }
    return 0;
}

void Mock_Shutdown() {}
void Mock_ManualDispatchInit() {}
SteamPipe Mock_GetHSteamPipe() { return 1; }
void Mock_ManualDispatchRunFrame(SteamPipe) {}

bool Mock_ManualDispatchGetNextCallback(SteamPipe, SteamCallbackMsg* outMsg)
{
    if (!g_MockSteam || g_MockSteam->PendingCallbacks.empty())
        return false;
    auto& front = g_MockSteam->PendingCallbacks.front();
    g_MockSteam->ActiveCallbackStorage = std::move(front.second);
    outMsg->User = 1;
    outMsg->CallbackId = front.first;
    outMsg->ParamData = g_MockSteam->ActiveCallbackStorage.data();
    outMsg->ParamSize = static_cast<int32_t>(g_MockSteam->ActiveCallbackStorage.size());
    g_MockSteam->PendingCallbacks.pop_front();
    return true;
}

void Mock_ManualDispatchFreeLastCallback(SteamPipe) {}
bool Mock_ManualDispatchGetAPICallResult(SteamPipe, SteamApiCall apiCall, void* callback,
                                         int32_t callbackSize, int32_t callbackExpected,
                                         bool* outFailed)
{
    if (outFailed)
        *outFailed = false;
    if (!g_MockSteam || !callback)
        return false;
    const auto* entry = g_MockSteam->ApiCallResults.Find(apiCall);
    if (!entry || entry->first != callbackExpected)
        return false;
    const size_t n = std::min<size_t>(static_cast<size_t>(callbackSize), entry->second.size());
    if (n > 0)
        std::memcpy(callback, entry->second.data(), n);
    return true;
}

void* Mock_UserAccessor() { return g_MockSteam; }
void* Mock_FriendsAccessor() { return g_MockSteam; }
void* Mock_RemoteStorageAccessor() { return g_MockSteam; }
void* Mock_UserStatsAccessor() { return g_MockSteam; }
void* Mock_AppsAccessor() { return g_MockSteam; }
void* Mock_MatchmakingAccessor() { return g_MockSteam; }
void* Mock_SocketsAccessor() { return g_MockSteam; }

uint64_t Mock_UserGetSteamID(void*) { return g_MockSteam ? g_MockSteam->SteamId : 0ull; }
bool Mock_UserLoggedOn(void*) { return g_MockSteam && g_MockSteam->LoggedOn; }
const char* Mock_FriendsGetPersonaName(void*)
{
    return g_MockSteam ? g_MockSteam->PersonaName.c_str() : "";
}
void Mock_FriendsActivateGameOverlay(void*, const char* dialog)
{
    if (g_MockSteam && dialog)
        g_MockSteam->LastOverlay = dialog;
}
void Mock_FriendsActivateGameOverlayToStore(void*, uint32_t appId, int32_t)
{
    if (g_MockSteam)
        g_MockSteam->LastStoreAppId = appId;
}
void Mock_FriendsActivateGameOverlayInviteDialog(void*, uint64_t lobbyId)
{
    if (g_MockSteam)
        g_MockSteam->OverlayInviteLobbyId = lobbyId;
}

SteamApiCall Mock_MmCreateLobby(void*, int32_t, int32_t)
{
    if (!g_MockSteam)
        return 0ull;
    const SteamApiCall call = g_MockSteam->NextApiCall++;
    const uint64_t lobbyId = g_MockSteam->NextLobbyId++;
    g_MockSteam->ActiveLobbyId = lobbyId;
    g_MockSteam->LobbyOwnerSteamId = g_MockSteam->SteamId;
    g_MockSteam->LobbyMembers = {g_MockSteam->SteamId};

    SteamLobbyCreatedPayload payload{1, lobbyId};
    std::vector<uint8_t> bytes(sizeof(payload));
    std::memcpy(bytes.data(), &payload, sizeof(payload));
    g_MockSteam->ApiCallResults.InsertOrAssign(call, std::make_pair(kSteamCallbackLobbyCreated, bytes));

    SteamApiCallCompletedPayload done{call, kSteamCallbackLobbyCreated, sizeof(payload)};
    std::vector<uint8_t> doneBytes(sizeof(done));
    std::memcpy(doneBytes.data(), &done, sizeof(done));
    g_MockSteam->PendingCallbacks.emplace_back(kSteamCallbackApiCallCompleted, std::move(doneBytes));
    return call;
}

SteamApiCall Mock_MmJoinLobby(void*, uint64_t lobbyId)
{
    if (!g_MockSteam)
        return 0ull;
    const SteamApiCall call = g_MockSteam->NextApiCall++;
    g_MockSteam->ActiveLobbyId = lobbyId;
    if (g_MockSteam->LobbyOwnerSteamId == 0ull)
        g_MockSteam->LobbyOwnerSteamId = g_MockSteam->SteamId;
    g_MockSteam->LobbyMembers.push_back(g_MockSteam->SteamId);

    SteamLobbyEnterPayload payload{lobbyId, 0u, false, 1u};
    std::vector<uint8_t> bytes(sizeof(payload));
    std::memcpy(bytes.data(), &payload, sizeof(payload));
    g_MockSteam->ApiCallResults.InsertOrAssign(call, std::make_pair(kSteamCallbackLobbyEnter, bytes));

    SteamApiCallCompletedPayload done{call, kSteamCallbackLobbyEnter, sizeof(payload)};
    std::vector<uint8_t> doneBytes(sizeof(done));
    std::memcpy(doneBytes.data(), &done, sizeof(done));
    g_MockSteam->PendingCallbacks.emplace_back(kSteamCallbackApiCallCompleted, std::move(doneBytes));
    return call;
}

void Mock_MmLeaveLobby(void*, uint64_t)
{
    if (g_MockSteam)
    {
        g_MockSteam->ActiveLobbyId = 0ull;
        g_MockSteam->LobbyMembers.clear();
    }
}

bool Mock_MmInviteUserToLobby(void*, uint64_t lobbyId, uint64_t invitee)
{
    if (!g_MockSteam)
        return false;
    g_MockSteam->InvitedLobbyId = lobbyId;
    g_MockSteam->InvitedFriendSteamId = invitee;
    return true;
}

bool Mock_MmSetLobbyData(void*, uint64_t lobbyId, const char* key, const char* value)
{
    if (!g_MockSteam || lobbyId != g_MockSteam->ActiveLobbyId || !key || !value)
        return false;
    g_MockSteam->LobbyMetadata.InsertOrAssign(key, value);
    return true;
}

const char* Mock_MmGetLobbyData(void*, uint64_t lobbyId, const char* key)
{
    if (!g_MockSteam || lobbyId != g_MockSteam->ActiveLobbyId || !key)
        return "";
    if (const auto* found = g_MockSteam->LobbyMetadata.Find(key))
        return found->c_str();
    return "";
}

uint64_t Mock_MmGetLobbyOwner(void*, uint64_t lobbyId)
{
    return (g_MockSteam && lobbyId == g_MockSteam->ActiveLobbyId) ? g_MockSteam->LobbyOwnerSteamId : 0ull;
}

int32_t Mock_MmGetNumLobbyMembers(void*, uint64_t lobbyId)
{
    return (g_MockSteam && lobbyId == g_MockSteam->ActiveLobbyId)
               ? static_cast<int32_t>(g_MockSteam->LobbyMembers.size())
               : 0;
}

uint64_t Mock_MmGetLobbyMemberByIndex(void*, uint64_t lobbyId, int32_t index)
{
    if (!g_MockSteam || lobbyId != g_MockSteam->ActiveLobbyId || index < 0 ||
        static_cast<size_t>(index) >= g_MockSteam->LobbyMembers.size())
        return 0ull;
    return g_MockSteam->LobbyMembers[static_cast<size_t>(index)];
}

int32_t Mock_RsGetFileCount(void*)
{
    return g_MockSteam ? static_cast<int32_t>(g_MockSteam->CloudFiles.Size()) : 0;
}
const char* Mock_RsGetFileNameAndSize(void*, int32_t index, int32_t* outSize)
{
    if (!g_MockSteam || index < 0 || static_cast<size_t>(index) >= g_MockSteam->CloudFiles.Size())
        return nullptr;
    auto it = g_MockSteam->CloudFiles.begin();
    std::advance(it, index);
    if (outSize)
        *outSize = static_cast<int32_t>(it->second.size());
    return it->first.c_str();
}
int64_t Mock_RsGetFileTimestamp(void*, const char*) { return 1700000000LL; }
int32_t Mock_RsGetFileSize(void*, const char* name)
{
    if (!g_MockSteam || !name)
        return 0;
    if (const auto* f = g_MockSteam->CloudFiles.Find(name))
        return static_cast<int32_t>(f->size());
    return 0;
}
bool Mock_RsFileExists(void*, const char* name)
{
    return g_MockSteam && name && g_MockSteam->CloudFiles.Contains(name);
}
int32_t Mock_RsFileRead(void*, const char* name, void* outData, int32_t bytes)
{
    if (!g_MockSteam || !name)
        return 0;
    const auto* f = g_MockSteam->CloudFiles.Find(name);
    if (!f)
        return 0;
    const int32_t n = std::min<int32_t>(bytes, static_cast<int32_t>(f->size()));
    std::memcpy(outData, f->data(), static_cast<size_t>(n));
    return n;
}
bool Mock_RsFileWrite(void*, const char* name, const void* data, int32_t bytes)
{
    if (!g_MockSteam || !name || bytes < 0)
        return false;
    const auto* ptr = static_cast<const uint8_t*>(data);
    g_MockSteam->CloudFiles.InsertOrAssign(name, std::vector<uint8_t>(ptr, ptr + bytes));
    return true;
}
bool Mock_RsFileDelete(void*, const char* name)
{
    return g_MockSteam && name && g_MockSteam->CloudFiles.Erase(name);
}

bool Mock_UsRequestCurrentStats(void*) { return true; }
bool Mock_UsGetAchievement(void*, const char* name, bool* outAchieved)
{
    if (!g_MockSteam || !name || !outAchieved)
        return false;
    const bool* v = g_MockSteam->Achievements.Find(name);
    *outAchieved = (v != nullptr && *v);
    return true;
}
bool Mock_UsSetAchievement(void*, const char* name)
{
    if (!g_MockSteam || !name)
        return false;
    g_MockSteam->Achievements.InsertOrAssign(name, true);
    return true;
}
bool Mock_UsIndicateProgress(void*, const char* name, uint32_t cur, uint32_t maxP)
{
    if (!g_MockSteam || !name)
        return false;
    g_MockSteam->AchievementProgress.InsertOrAssign(name, std::make_pair(cur, maxP));
    return true;
}
bool Mock_UsStoreStats(void*) { return true; }

bool Mock_AppsBIsSubscribedApp(void*, uint32_t) { return true; }
bool Mock_AppsBIsDlcInstalled(void*, uint32_t appId)
{
    if (!g_MockSteam)
        return false;
    const bool* owned = g_MockSteam->OwnedDlcs.Find(appId);
    return owned != nullptr && *owned;
}
int32_t Mock_AppsGetDLCCount(void*)
{
    return g_MockSteam ? static_cast<int32_t>(g_MockSteam->DlcCatalog.size()) : 0;
}
bool Mock_AppsGetDLCDataByIndex(void*, int32_t idx, uint32_t* outAppId, bool* outAvail,
                                char* outName, int32_t bufSize)
{
    if (!g_MockSteam || idx < 0 || static_cast<size_t>(idx) >= g_MockSteam->DlcCatalog.size())
        return false;
    const auto& entry = g_MockSteam->DlcCatalog[static_cast<size_t>(idx)];
    if (outAppId)
        *outAppId = entry.first;
    if (outAvail)
        *outAvail = true;
    if (outName && bufSize > 0)
        std::snprintf(outName, static_cast<size_t>(bufSize), "%s", entry.second.c_str());
    return true;
}

SteamListenSocket Mock_NetCreateListenSocketIP(void*, const SteamNetworkingIPAddrFlat*, int32_t,
                                               const void*)
{
    return g_MockSteam ? g_MockSteam->NextListenSocket++ : 0u;
}
SteamListenSocket Mock_NetCreateListenSocketP2P(void*, int32_t, int32_t, const void*)
{
    return g_MockSteam ? g_MockSteam->NextListenSocket++ : 0u;
}
SteamNetConnection Mock_NetConnectByIPAddress(void*, const SteamNetworkingIPAddrFlat*, int32_t,
                                              const void*)
{
    if (!g_MockSteam)
        return 0u;
    const SteamNetConnection c = g_MockSteam->NextConn++;
    g_MockSteam->ActiveConnections.push_back(c);
    return c;
}
SteamNetConnection Mock_NetConnectP2P(void*, const SteamNetworkingIdentityFlat*, int32_t, int32_t,
                                      const void*)
{
    if (!g_MockSteam)
        return 0u;
    const SteamNetConnection c = g_MockSteam->NextConn++;
    g_MockSteam->ActiveConnections.push_back(c);
    return c;
}
int32_t Mock_NetAcceptConnection(void*, SteamNetConnection c)
{
    if (g_MockSteam)
        g_MockSteam->ActiveConnections.push_back(c);
    return 1;
}
bool Mock_NetCloseConnection(void*, SteamNetConnection, int32_t, const char*, bool) { return true; }
bool Mock_NetCloseListenSocket(void*, SteamListenSocket) { return true; }
SteamNetPollGroup Mock_NetCreatePollGroup(void*)
{
    return g_MockSteam ? g_MockSteam->NextPollGroup++ : 0u;
}
bool Mock_NetDestroyPollGroup(void*, SteamNetPollGroup) { return true; }
bool Mock_NetSetConnectionPollGroup(void*, SteamNetConnection, SteamNetPollGroup) { return true; }
int32_t Mock_NetConfigureLanes(void*, SteamNetConnection, int32_t nLanes, const int32_t*,
                               const uint16_t*)
{
    if (g_MockSteam)
        g_MockSteam->ConfiguredLaneCount = nLanes;
    return 1;
}
int32_t Mock_NetSendMessage(void*, SteamNetConnection conn, const void* data, uint32_t size,
                            int32_t flags, int64_t* outNum)
{
    if (!g_MockSteam)
        return 0;
    const auto* ptr = static_cast<const uint8_t*>(data);
    g_MockSteam->SentPackets.emplace_back(conn, std::vector<uint8_t>(ptr, ptr + size), flags);
    if (outNum)
        *outNum = 1;
    return 1;
}

void Mock_ReleaseMessage(SteamNetworkingMessageFlat* msg)
{
    delete[] static_cast<uint8_t*>(msg->Data);
    delete msg;
}

int32_t Mock_NetReceiveOnPollGroup(void*, SteamNetPollGroup, SteamNetworkingMessageFlat** outMsgs,
                                   int32_t maxMsgs)
{
    if (!g_MockSteam || maxMsgs <= 0)
        return 0;
    int32_t count = 0;
    while (count < maxMsgs && !g_MockSteam->InboxPackets.empty())
    {
        auto item = std::move(g_MockSteam->InboxPackets.front());
        g_MockSteam->InboxPackets.erase(g_MockSteam->InboxPackets.begin());
        auto* msg = new SteamNetworkingMessageFlat{};
        auto* buf = new uint8_t[item.second.size()];
        std::memcpy(buf, item.second.data(), item.second.size());
        msg->Data = buf;
        msg->Size = static_cast<int32_t>(item.second.size());
        msg->Connection = item.first;
        msg->ReleaseFn = &Mock_ReleaseMessage;
        outMsgs[count++] = msg;
    }
    return count;
}

int32_t Mock_NetGetRealTimeStatus(void*, SteamNetConnection,
                                  SteamConnectionRealTimeStatusFlat* outStatus, int32_t, void*)
{
    if (outStatus)
    {
        outStatus->PingMs = 24;
        outStatus->ConnectionQualityLocal = 0.98f;
    }
    return 1;
}

void Mock_SetSteamId64(SteamNetworkingIdentityFlat* id, uint64_t steamId)
{
    if (!id)
        return;
    id->Type = 16;
    id->Size = sizeof(uint64_t);
    std::memcpy(id->Raw, &steamId, sizeof(uint64_t));
}
uint64_t Mock_GetSteamId64(const SteamNetworkingIdentityFlat* id)
{
    uint64_t out = 0;
    if (id)
        std::memcpy(&out, id->Raw, sizeof(uint64_t));
    return out;
}
bool Mock_ParseIpAddr(SteamNetworkingIPAddrFlat* addr, const char* text)
{
    if (!addr || !text)
        return false;
    addr->Port = 27015;
    return true;
}

SteamApiTable MakeMockSteamTable()
{
    SteamApiTable t{};
    t.InitFlat = &Mock_InitFlat;
    t.Shutdown = &Mock_Shutdown;
    t.ManualDispatchInit = &Mock_ManualDispatchInit;
    t.GetHSteamPipe = &Mock_GetHSteamPipe;
    t.ManualDispatchRunFrame = &Mock_ManualDispatchRunFrame;
    t.ManualDispatchGetNextCallback = &Mock_ManualDispatchGetNextCallback;
    t.ManualDispatchFreeLastCallback = &Mock_ManualDispatchFreeLastCallback;
    t.ManualDispatchGetAPICallResult = &Mock_ManualDispatchGetAPICallResult;
    t.UserAccessor = &Mock_UserAccessor;
    t.FriendsAccessor = &Mock_FriendsAccessor;
    t.RemoteStorageAccessor = &Mock_RemoteStorageAccessor;
    t.UserStatsAccessor = &Mock_UserStatsAccessor;
    t.AppsAccessor = &Mock_AppsAccessor;
    t.MatchmakingAccessor = &Mock_MatchmakingAccessor;
    t.NetworkingSocketsAccessor = &Mock_SocketsAccessor;
    t.UserGetSteamID = &Mock_UserGetSteamID;
    t.UserLoggedOn = &Mock_UserLoggedOn;
    t.FriendsGetPersonaName = &Mock_FriendsGetPersonaName;
    t.FriendsActivateGameOverlay = &Mock_FriendsActivateGameOverlay;
    t.FriendsActivateGameOverlayToStore = &Mock_FriendsActivateGameOverlayToStore;
    t.FriendsActivateGameOverlayInviteDialog = &Mock_FriendsActivateGameOverlayInviteDialog;
    t.MatchmakingCreateLobby = &Mock_MmCreateLobby;
    t.MatchmakingJoinLobby = &Mock_MmJoinLobby;
    t.MatchmakingLeaveLobby = &Mock_MmLeaveLobby;
    t.MatchmakingInviteUserToLobby = &Mock_MmInviteUserToLobby;
    t.MatchmakingSetLobbyData = &Mock_MmSetLobbyData;
    t.MatchmakingGetLobbyData = &Mock_MmGetLobbyData;
    t.MatchmakingGetLobbyOwner = &Mock_MmGetLobbyOwner;
    t.MatchmakingGetNumLobbyMembers = &Mock_MmGetNumLobbyMembers;
    t.MatchmakingGetLobbyMemberByIndex = &Mock_MmGetLobbyMemberByIndex;
    t.RemoteStorageGetFileCount = &Mock_RsGetFileCount;
    t.RemoteStorageGetFileNameAndSize = &Mock_RsGetFileNameAndSize;
    t.RemoteStorageGetFileTimestamp = &Mock_RsGetFileTimestamp;
    t.RemoteStorageGetFileSize = &Mock_RsGetFileSize;
    t.RemoteStorageFileExists = &Mock_RsFileExists;
    t.RemoteStorageFileRead = &Mock_RsFileRead;
    t.RemoteStorageFileWrite = &Mock_RsFileWrite;
    t.RemoteStorageFileDelete = &Mock_RsFileDelete;
    t.UserStatsRequestCurrentStats = &Mock_UsRequestCurrentStats;
    t.UserStatsGetAchievement = &Mock_UsGetAchievement;
    t.UserStatsSetAchievement = &Mock_UsSetAchievement;
    t.UserStatsIndicateAchievementProgress = &Mock_UsIndicateProgress;
    t.UserStatsStoreStats = &Mock_UsStoreStats;
    t.AppsBIsSubscribedApp = &Mock_AppsBIsSubscribedApp;
    t.AppsBIsDlcInstalled = &Mock_AppsBIsDlcInstalled;
    t.AppsGetDLCCount = &Mock_AppsGetDLCCount;
    t.AppsGetDLCDataByIndex = &Mock_AppsGetDLCDataByIndex;
    t.NetCreateListenSocketIP = &Mock_NetCreateListenSocketIP;
    t.NetCreateListenSocketP2P = &Mock_NetCreateListenSocketP2P;
    t.NetConnectByIPAddress = &Mock_NetConnectByIPAddress;
    t.NetConnectP2P = &Mock_NetConnectP2P;
    t.NetAcceptConnection = &Mock_NetAcceptConnection;
    t.NetCloseConnection = &Mock_NetCloseConnection;
    t.NetCloseListenSocket = &Mock_NetCloseListenSocket;
    t.NetCreatePollGroup = &Mock_NetCreatePollGroup;
    t.NetDestroyPollGroup = &Mock_NetDestroyPollGroup;
    t.NetSetConnectionPollGroup = &Mock_NetSetConnectionPollGroup;
    t.NetConfigureConnectionLanes = &Mock_NetConfigureLanes;
    t.NetSendMessageToConnection = &Mock_NetSendMessage;
    t.NetReceiveMessagesOnPollGroup = &Mock_NetReceiveOnPollGroup;
    t.NetGetConnectionRealTimeStatus = &Mock_NetGetRealTimeStatus;
    t.NetIdentitySetSteamID64 = &Mock_SetSteamId64;
    t.NetIdentityGetSteamID64 = &Mock_GetSteamId64;
    t.NetIPAddrParseString = &Mock_ParseIpAddr;
    return t;
}

} // namespace

// ── Transport tests ──────────────────────────────────────────────────────────

TEST(NetTransportTest, LoopbackChannelsDatagramsAndDisconnect)
{
    auto server = CreateNetTransport("loopback://");
    auto client = CreateNetTransport("loopback://");
    ASSERT_NE(server, nullptr);
    ASSERT_NE(client, nullptr);

    ASSERT_TRUE(server->Listen(0u));
    const uint16 port = server->BoundPort();
    ASSERT_NE(port, 0u);

    const ConnectionId clientConn = client->Connect("loopback://127.0.0.1:" + std::to_string(port));
    ASSERT_NE(clientConn, kInvalidConnectionId);

    NetEvent serverEv;
    ASSERT_TRUE(server->Poll(serverEv));
    EXPECT_EQ(NetEventType::Connected, serverEv.Type);
    const ConnectionId serverConn = serverEv.Connection;

    NetEvent clientEv;
    ASSERT_TRUE(client->Poll(clientEv));
    EXPECT_EQ(NetEventType::Connected, clientEv.Type);

    for (uint8 ch = 0; ch < kNetChannelCount; ++ch)
    {
        const std::string payload = "channel-" + std::to_string(ch);
        ASSERT_TRUE(client->Send(clientConn, ch, BytesFromString(payload)));
        ASSERT_TRUE(server->Poll(serverEv));
        EXPECT_EQ(NetEventType::Message, serverEv.Type);
        EXPECT_EQ(ch, serverEv.Channel);
        EXPECT_EQ(payload, StringFromBytes(serverEv.Data));
    }

    ASSERT_TRUE(server->SendDatagram(serverConn, BytesFromString("ping-dgram")));
    ASSERT_TRUE(client->Poll(clientEv));
    EXPECT_EQ(NetEventType::Datagram, clientEv.Type);
    EXPECT_EQ("ping-dgram", StringFromBytes(clientEv.Data));

    EXPECT_GT(client->GetStats(clientConn).BytesSent, 0u);
    EXPECT_GT(server->GetStats(serverConn).BytesReceived, 0u);

    client->Disconnect(clientConn, "bye");
    ASSERT_TRUE(server->Poll(serverEv));
    EXPECT_EQ(NetEventType::Disconnected, serverEv.Type);
}

TEST(NetTransportTest, UdpLocalhostReliableFragmentedAndDatagrams)
{
    auto server = CreateUdpTransport();
    auto client = CreateUdpTransport();
    ASSERT_TRUE(server->Listen(0u));
    const uint16 port = server->BoundPort();
    ASSERT_NE(port, 0u);

    const ConnectionId clientConn = client->Connect("127.0.0.1:" + std::to_string(port));
    ASSERT_NE(clientConn, kInvalidConnectionId);

    ConnectionId serverConn = kInvalidConnectionId;
    bool clientConnected = false;
    for (int i = 0; i < 60 && (!clientConnected || serverConn == kInvalidConnectionId); ++i)
    {
        server->Update();
        client->Update();
        NetEvent ev;
        while (server->Poll(ev))
        {
            if (ev.Type == NetEventType::Connected)
                serverConn = ev.Connection;
        }
        while (client->Poll(ev))
        {
            if (ev.Type == NetEventType::Connected)
                clientConnected = true;
        }
        std::this_thread::sleep_for(std::chrono::milliseconds(2));
    }
    ASSERT_TRUE(clientConnected);
    ASSERT_NE(serverConn, kInvalidConnectionId);

    // Send a 4 KiB reliable message (spans 4 UDP fragments) + a datagram.
    std::vector<uint8> largePayload(4096u);
    for (size_t i = 0; i < largePayload.size(); ++i)
        largePayload[i] = static_cast<uint8>((i * 37u) & 0xFFu);

    ASSERT_TRUE(client->Send(clientConn, 2u, largePayload));
    ASSERT_TRUE(client->SendDatagram(clientConn, BytesFromString("fast-dgram")));

    std::vector<uint8> gotReliable;
    std::string gotDatagram;
    for (int i = 0; i < 80 && (gotReliable.empty() || gotDatagram.empty()); ++i)
    {
        server->Update();
        client->Update();
        NetEvent ev;
        while (server->Poll(ev))
        {
            if (ev.Type == NetEventType::Message && ev.Channel == 2u)
                gotReliable = std::move(ev.Data);
            else if (ev.Type == NetEventType::Datagram)
                gotDatagram = StringFromBytes(ev.Data);
        }
        std::this_thread::sleep_for(std::chrono::milliseconds(2));
    }
    EXPECT_EQ(largePayload, gotReliable);
    EXPECT_EQ("fast-dgram", gotDatagram);
}

TEST(NetTransportTest, UdpIdleConnectionExpiresAfterTransportDisappears)
{
    using namespace std::chrono_literals;
    auto server = CreateUdpTransport(true);
    auto client = CreateUdpTransport();
    ASSERT_TRUE(server->Listen(0u));
    const auto connection = client->Connect("127.0.0.1:" + std::to_string(server->BoundPort()));
    ASSERT_NE(connection, kInvalidConnectionId);

    NetEvent event;
    const auto connectDeadline = std::chrono::steady_clock::now() + 2s;
    while (!client->Poll(event) && std::chrono::steady_clock::now() < connectDeadline)
    {
        server->Update();
        client->Update();
        std::this_thread::sleep_for(2ms);
    }
    ASSERT_EQ(event.Type, NetEventType::Connected);
    ASSERT_EQ(event.Connection, connection);
    server.reset();

    bool disconnected = false;
    const auto disconnectDeadline = std::chrono::steady_clock::now() + 12s;
    while (!disconnected && std::chrono::steady_clock::now() < disconnectDeadline)
    {
        client->Update();
        disconnected = client->Poll(event) && event.Type == NetEventType::Disconnected;
        std::this_thread::sleep_for(20ms);
    }
    ASSERT_TRUE(disconnected);
    EXPECT_EQ(event.Connection, connection);
    EXPECT_EQ(event.Text, "peer timed out");
    EXPECT_FALSE(client->SendDatagram(connection, BytesFromString("expired")));
}

TEST(NetConditionerTest, ParseAndPreserveReliableOrderUnderJitterAndLoss)
{
    NetConditions cond{};
    ASSERT_TRUE(ParseNetConditions("latency=10,jitter=15,loss=100,dup=0,bw=1024,seed=42", cond));
    EXPECT_EQ(10u, cond.LatencyMs);
    EXPECT_EQ(15u, cond.JitterMs);
    EXPECT_FLOAT_EQ(100.0f, cond.LossPercent);
    EXPECT_EQ(1024u, cond.BandwidthKbps);
    EXPECT_EQ(42u, cond.Seed);

    auto server = CreateLoopbackTransport();
    ASSERT_TRUE(server->Listen(0u));
    auto rawClient = CreateLoopbackTransport();
    auto client = CreateNetConditioner(std::move(rawClient), cond);

    const ConnectionId conn =
        client->Connect("127.0.0.1:" + std::to_string(server->BoundPort()));
    ASSERT_NE(conn, kInvalidConnectionId);

    // 100% loss drops datagrams while reliable messages stay strictly ordered in FIFO.
    ASSERT_TRUE(client->SendDatagram(conn, BytesFromString("dropped")));
    for (int i = 0; i < 5; ++i)
        ASSERT_TRUE(client->Send(conn, 1u, BytesFromString("msg-" + std::to_string(i))));

    std::vector<std::string> received;
    bool gotAnyDatagram = false;
    for (int step = 0; step < 50 && received.size() < 5u; ++step)
    {
        client->Update();
        NetEvent ev;
        while (server->Poll(ev))
        {
            if (ev.Type == NetEventType::Message)
                received.push_back(StringFromBytes(ev.Data));
            else if (ev.Type == NetEventType::Datagram)
                gotAnyDatagram = true;
        }
        std::this_thread::sleep_for(std::chrono::milliseconds(3));
    }
    EXPECT_FALSE(gotAnyDatagram);
    ASSERT_EQ(5u, received.size());
    for (int i = 0; i < 5; ++i)
        EXPECT_EQ("msg-" + std::to_string(i), received[static_cast<size_t>(i)]);
}

// ── Deterministic math, recorder & rollback tests ────────────────────────────

TEST(DeterministicMathTest, AccuracyAndBitExactReproducibility)
{
    for (int i = -12; i <= 12; ++i)
    {
        const float64 x = static_cast<float64>(i) * 0.23;
        EXPECT_NEAR(std::sin(x), DMath::Sin(x), 1.0e-14);
        EXPECT_NEAR(std::cos(x), DMath::Cos(x), 1.0e-14);
        EXPECT_NEAR(std::tan(x), DMath::Tan(x), 1.0e-13);
        EXPECT_NEAR(std::atan(x), DMath::Atan(x), 1.0e-14);
        EXPECT_NEAR(std::exp(x), DMath::Exp(x), std::fabs(std::exp(x)) * 1.0e-13 + 1.0e-15);
    }
    for (int i = 1; i <= 20; ++i)
    {
        const float64 x = static_cast<float64>(i) * 0.37;
        EXPECT_NEAR(std::log(x), DMath::Log(x), 1.0e-14);
        EXPECT_NEAR(std::pow(x, 2.35), DMath::Pow(x, 2.35), 1.0e-12);
    }
    EXPECT_NEAR(std::asin(0.6), DMath::Asin(0.6), 1.0e-14);
    EXPECT_NEAR(std::acos(-0.4), DMath::Acos(-0.4), 1.0e-14);
    EXPECT_NEAR(std::atan2(-0.7, 0.9), DMath::Atan2(-0.7, 0.9), 1.0e-14);

    DeterministicRng rngA(999ull);
    DeterministicRng rngB(999ull);
    for (int i = 0; i < 64; ++i)
        EXPECT_EQ(rngA.NextU64(), rngB.NextU64());
}

TEST(SimRecorderTest, RoundtripSerializationAndExactDesyncTick)
{
    SimRecorder recorder;
    recorder.SetTickRateHz(60u);
    recorder.RecordInput(SimInputFrame{0u, 1u, 0x5u, 0.5f, -0.25f, 1.2f, -0.1f, {1, 2, 3}});
    recorder.RecordInput(SimInputFrame{1u, 2u, 0xAu, -1.0f, 0.0f, 0.0f, 0.0f, {}});
    recorder.RecordTickHash(SimTickHash{0u, 1111ull, 2222ull});
    recorder.RecordTickHash(SimTickHash{1u, 3333ull, 4444ull});

    const std::vector<uint8> blob = recorder.Serialize();
    SimRecorder decoded;
    ASSERT_TRUE(decoded.Deserialize(blob));
    EXPECT_EQ(60u, decoded.GetTickRateHz());
    EXPECT_EQ(recorder.GetInputs().size(), decoded.GetInputs().size());
    EXPECT_EQ(recorder.GetTickHashes().size(), decoded.GetTickHashes().size());
    EXPECT_EQ(1u, decoded.InputsForTick(1u).size());

    const std::vector<SimTickHash> good{
        SimTickHash{0u, 1111ull, 2222ull},
        SimTickHash{1u, 3333ull, 4444ull},
    };
    EXPECT_FALSE(decoded.CompareTickHashes(good).Desynced);

    const std::vector<SimTickHash> bad{
        SimTickHash{0u, 1111ull, 2222ull},
        SimTickHash{1u, 3333ull, 9999ull},
    };
    const SimDesyncReport desync = decoded.CompareTickHashes(bad);
    EXPECT_TRUE(desync.Desynced);
    EXPECT_EQ(1u, desync.Tick);
    EXPECT_EQ(4444ull, desync.ExpectedEntityHash);
    EXPECT_EQ(9999ull, desync.ActualEntityHash);
}

TEST(PhysicsRollbackTest, CaptureEncodeDecodeAndRestoreEquality)
{
    PhysicsWorldSnapshot snap;
    snap.Tick = 17u;
    snap.LayoutHash = 0xCAFEBABEu;
    snap.Bodies.push_back(PhysicsBodySnapshot{
        42ull,
        Mathematics::Vector3(1.0f, 2.5f, -3.0f),
        Mathematics::Quaternion::FromAxisAngle(Mathematics::Vector3(0.0f, 1.0f, 0.0f), 0.75f),
        Mathematics::Vector3(0.1f, -4.0f, 0.2f),
        Mathematics::Vector3(0.0f, 0.5f, 0.0f),
        7u,
        true,
    });
    snap.OpaqueSolverBlob = {9u, 8u, 7u, 6u};

    const uint64 originalHash = snap.ComputeStateHash();
    const std::vector<uint8> encoded = PhysicsSnapshotBuffer::Encode(snap);
    PhysicsWorldSnapshot decoded;
    ASSERT_TRUE(PhysicsSnapshotBuffer::Decode(encoded, decoded));
    EXPECT_EQ(snap, decoded);
    EXPECT_EQ(originalHash, decoded.ComputeStateHash());

    PhysicsSnapshotBuffer ring(4u);
    ring.Capture(snap);
    PhysicsWorldSnapshot restored;
    ASSERT_TRUE(ring.RestoreTick(17u, restored));
    EXPECT_EQ(originalHash, restored.ComputeStateHash());
}

// ── SteamClient, SteamTransport & SteamProvider tests ────────────────────────

TEST(SteamIntegrationTest, MissingSharedLibraryFailsGracefully)
{
    SteamClient client;
    EXPECT_FALSE(client.Initialize(480u, "/nonexistent/path/libsteam_api.missing"));
    EXPECT_FALSE(client.IsInitialized());
    EXPECT_FALSE(client.GetLastError().empty());
}

TEST(SteamIntegrationTest, ClientTransportAndProviderEndToEndWithMockTable)
{
    MockSteamState mock;
    mock.OwnedDlcs.InsertOrAssign(48001u, true);
    mock.DlcCatalog.emplace_back(48001u, "Expansion");
    g_MockSteam = &mock;
    const SteamApiTable table = MakeMockSteamTable();

    // 1. SteamClient + Callback pump + SteamTransport (steam:// & steamip://)
    {
        SteamClient client;
        ASSERT_TRUE(client.InitializeWithTableForTesting(table, 480u));
        EXPECT_EQ(76561198000000123ull, client.GetSteamId64());
        EXPECT_EQ("LuciaTester", client.GetPersonaName());

        bool sawCallback = false;
        client.RegisterCallbackListener(999, [&](const SteamCallbackEvent& ev) {
            sawCallback = (ev.CallbackId == 999 && ev.Payload.size() == 2u);
        });
        mock.PendingCallbacks.emplace_back(999, std::vector<uint8_t>{0xAAu, 0xBBu});
        client.PumpCallbacks();
        EXPECT_TRUE(sawCallback);

        auto transport = CreateSteamTransport(client, true);
        ASSERT_TRUE(transport->Listen(7u));
        const ConnectionId c = transport->Connect("steam://76561198000000456:7");
        ASSERT_NE(c, kInvalidConnectionId);
        EXPECT_EQ(5, mock.ConfiguredLaneCount);

        NetEvent ev;
        ASSERT_TRUE(transport->Poll(ev));
        EXPECT_EQ(NetEventType::Connected, ev.Type);

        ASSERT_TRUE(transport->Send(c, 3u, BytesFromString("hello-steam")));
        ASSERT_TRUE(transport->SendDatagram(c, BytesFromString("dgram-steam")));
        ASSERT_EQ(2u, mock.SentPackets.size());

        // Inject reply packet back via poll group.
        std::vector<uint8_t> reply{3u, 'o', 'k'};
        mock.InboxPackets.emplace_back(std::get<0>(mock.SentPackets[0]), std::move(reply));
        transport->Update();
        ASSERT_TRUE(transport->Poll(ev));
        EXPECT_EQ(NetEventType::Message, ev.Type);
        EXPECT_EQ(3u, ev.Channel);
        EXPECT_EQ("ok", StringFromBytes(ev.Data));
        EXPECT_FLOAT_EQ(24.0f, transport->GetStats(c).RttMs);
    }

    // 2. GE_PlatformProviderV1 SteamProvider full contract
    {
        GameEngine::PlatformProviders::SetSteamProviderTestTable(&table, 480u);
        const GE_PlatformProviderV1* prov = GE_GetSteamPlatformProviderV1();
        ASSERT_NE(prov, nullptr);
        EXPECT_EQ(1u, prov->abiMajor);
        EXPECT_EQ(sizeof(GE_PlatformProviderV1), prov->sizeBytes);

        const char* appName = "480";
        GE_PS_ConfigV1 cfg{};
        cfg.appName = GE_PS_Str{appName, 3u};
        ASSERT_EQ(GE_PS_Ok, prov->Initialize(&cfg));

        GE_PS_AccountV1 acc{};
        ASSERT_EQ(GE_PS_Ok, prov->GetPrimaryAccount(&acc));
        EXPECT_EQ("76561198000000123", std::string(acc.id.data, acc.id.length));
        EXPECT_EQ("LuciaTester", std::string(acc.displayName.data, acc.displayName.length));
        EXPECT_EQ(1, acc.signedIn);

        // Cloud save write/list/info/read/delete + traversal rejection.
        const char* badSlot = "../escape";
        const char* slot = "slot1";
        const char* file = "save.bin";
        const uint8_t data[3] = {10u, 20u, 30u};
        EXPECT_EQ(GE_PS_InvalidArgument,
                  prov->WriteFile(GE_PS_Str{badSlot, 9u}, GE_PS_Str{file, 8u}, data, 3u));
        ASSERT_EQ(GE_PS_Ok,
                  prov->WriteFile(GE_PS_Str{slot, 5u}, GE_PS_Str{file, 8u}, data, 3u));

        GE_PS_FileInfoV1 info{};
        ASSERT_EQ(GE_PS_Ok, prov->GetFileInfo(GE_PS_Str{slot, 5u}, GE_PS_Str{file, 8u}, &info));
        EXPECT_EQ(3u, info.sizeBytes);

        std::vector<uint8_t> readBack;
        ASSERT_EQ(GE_PS_Ok,
                  prov->ReadFile(
                      GE_PS_Str{slot, 5u}, GE_PS_Str{file, 8u},
                      [](const uint8_t* p, uint64_t n, void* ud) {
                          static_cast<std::vector<uint8_t>*>(ud)->assign(p, p + n);
                      },
                      &readBack));
        EXPECT_EQ((std::vector<uint8_t>{10u, 20u, 30u}), readBack);

        // Achievements & entitlements & overlay UI.
        const char* ach = "FIRST_WIN";
        ASSERT_EQ(GE_PS_Ok, prov->SetAchievementProgress(GE_PS_Str{ach, 9u}, 5u, 5u));
        GE_PS_AchievementStateV1 achState{};
        ASSERT_EQ(GE_PS_Ok, prov->GetAchievementState(GE_PS_Str{ach, 9u}, &achState));
        EXPECT_EQ(1, achState.unlocked);
        EXPECT_EQ(5u, achState.current);
        EXPECT_EQ(5u, achState.target);

        int32_t hasDlc = 0;
        const char* dlcId = "48001";
        ASSERT_EQ(GE_PS_Ok, prov->HasEntitlement(GE_PS_Str{dlcId, 5u}, &hasDlc));
        EXPECT_EQ(1, hasDlc);

        ASSERT_EQ(GE_PS_Ok, prov->ShowAchievements());
        EXPECT_EQ("Achievements", mock.LastOverlay);
        ASSERT_EQ(GE_PS_Ok, prov->ShowStorePage(GE_PS_Str{dlcId, 5u}));
        EXPECT_EQ(48001u, mock.LastStoreAppId);

        ASSERT_EQ(GE_PS_Ok, prov->DeleteSlot(GE_PS_Str{slot, 5u}));
        EXPECT_EQ(GE_PS_NotFound,
                  prov->ReadFile(
                      GE_PS_Str{slot, 5u}, GE_PS_Str{file, 8u},
                      [](const uint8_t*, uint64_t, void*) {}, nullptr));

        prov->Shutdown();
        GameEngine::PlatformProviders::SetSteamProviderTestTable(nullptr, 0u);
    }

    g_MockSteam = nullptr;
}

TEST(SteamLobbyTest, CreateMetadataInviteAndResolveP2PAddress)
{
    MockSteamState mock{};
    g_MockSteam = &mock;
    const SteamApiTable table = MakeMockSteamTable();

    SteamClient client;
    ASSERT_TRUE(client.InitializeWithTableForTesting(table));

    SteamLobbyManager lobby(client);
    uint64_t readyLobbyId = 0ull;
    bool readyIsOwner = false;
    lobby.SetOnLobbyReady([&](uint64_t id, bool owner)
    {
        readyLobbyId = id;
        readyIsOwner = owner;
    });

    ASSERT_TRUE(lobby.CreateLobby("Lucia Coop Room", 4u, SteamLobbyVisibility::FriendsOnly, 7u));
    EXPECT_TRUE(lobby.IsCreatingLobby());

    lobby.Update();
    EXPECT_FALSE(lobby.IsCreatingLobby());
    EXPECT_TRUE(lobby.IsInLobby());
    EXPECT_TRUE(lobby.IsLobbyOwner());
    EXPECT_EQ(readyLobbyId, lobby.CurrentLobbyId());
    EXPECT_TRUE(readyIsOwner);

    EXPECT_EQ("Lucia Coop Room", lobby.GetLobbyData(kLobbyMetaName));
    EXPECT_EQ("7", lobby.GetLobbyData(kLobbyMetaVirtualPort));
    EXPECT_EQ("steam://76561198000000123:7", lobby.ResolveHostSteamP2PAddress());

    EXPECT_TRUE(lobby.InviteFriend(76561198000000999ull));
    EXPECT_EQ(lobby.CurrentLobbyId(), mock.InvitedLobbyId);
    EXPECT_EQ(76561198000000999ull, mock.InvitedFriendSteamId);

    EXPECT_TRUE(lobby.OpenInviteOverlay());
    EXPECT_EQ(lobby.CurrentLobbyId(), mock.OverlayInviteLobbyId);

    lobby.LeaveLobby();
    EXPECT_FALSE(lobby.IsInLobby());
    client.Shutdown();
    g_MockSteam = nullptr;
}

TEST(NetworkSessionTest, DeltaSnapshotsInterestCullingAndRpcs)
{
    NetworkSession host;
    NetworkSession client;

    NetworkSessionConfig hostCfg{};
    hostCfg.Role = NetworkRole::Host;
    hostCfg.Transport = NetworkTransportKind::Loopback;
    hostCfg.Port = 28801u;
    hostCfg.InterestRadius = 50.0f;
    ASSERT_TRUE(host.StartHost(hostCfg));

    NetworkSessionConfig clientCfg{};
    clientCfg.Role = NetworkRole::Client;
    clientCfg.Transport = NetworkTransportKind::Loopback;
    clientCfg.Port = 28801u;
    clientCfg.ConnectAddress = "loopback://127.0.0.1:28801";
    ASSERT_TRUE(client.Connect(clientCfg));

    for (int i = 0; i < 6; ++i)
    {
        host.StepNetworkTick();
        client.StepNetworkTick();
    }

    ASSERT_EQ(1u, host.PeerCount());
    const uint32_t peerId = client.LocalPeerId();
    ASSERT_GE(peerId, 2u);
    host.SetPeerInterestOrigin(peerId, Mathematics::Vector3(0.0f, 0.0f, 0.0f));

    ReplicatedEntityRecord nearEntity{};
    nearEntity.Position = Mathematics::Vector3(5.0f, 1.0f, 0.0f);
    nearEntity.CustomState = {10u, 20u, 30u};
    const uint64_t nearId = host.RegisterReplicatedEntity(nearEntity);

    ReplicatedEntityRecord farEntity{};
    farEntity.Position = Mathematics::Vector3(500.0f, 0.0f, 0.0f);
    const uint64_t farId = host.RegisterReplicatedEntity(farEntity);

    for (int i = 0; i < 6; ++i)
    {
        host.StepNetworkTick();
        client.StepNetworkTick();
    }

    const ReplicatedEntityRecord* clientNear = client.FindEntity(nearId);
    ASSERT_NE(clientNear, nullptr);
    EXPECT_FLOAT_EQ(5.0f, clientNear->Position.x);
    EXPECT_EQ((std::vector<uint8>{10u, 20u, 30u}), clientNear->CustomState);
    EXPECT_EQ(client.FindEntity(farId), nullptr);
    EXPECT_GT(host.Stats().SnapshotEntitiesInterestCulled, 0ull);

    const uint64_t deltaCulledBefore = host.Stats().SnapshotEntitiesDeltaCulled;
    for (int i = 0; i < 4; ++i)
    {
        host.StepNetworkTick();
        client.StepNetworkTick();
    }
    EXPECT_GT(host.Stats().SnapshotEntitiesDeltaCulled, deltaCulledBefore);

    const std::vector<uint8> rpcPayload{7u, 8u, 9u};
    ASSERT_TRUE(client.SendRpc(nearId, 0x12345678u, rpcPayload, 1u));
    host.StepNetworkTick();

    NetRpcEvent received{};
    ASSERT_TRUE(host.PollRpc(received));
    EXPECT_EQ(peerId, received.SenderPeerId);
    EXPECT_EQ(nearId, received.TargetNetId);
    EXPECT_EQ(0x12345678u, received.MethodHash);
    EXPECT_EQ(rpcPayload, received.Payload);

    client.Stop();
    host.Stop();
}

TEST(NetworkSessionTest, LoopbackPieClusterMultiClientWithConditioner)
{
    LoopbackPieCluster cluster;
    ASSERT_TRUE(cluster.Start(2u, NetConditionerPreset::Broadband, 28900u));
    ASSERT_TRUE(cluster.IsRunning());
    EXPECT_EQ(2u, cluster.ClientCount());

    ReplicatedEntityRecord rec{};
    rec.Position = Mathematics::Vector3(12.0f, 3.0f, -4.0f);
    rec.AlwaysRelevant = true;
    const uint64_t id = cluster.Host().RegisterReplicatedEntity(rec);

    // Advance enough simulated time to clear Broadband ~35ms latency + acks.
    for (int i = 0; i < 20; ++i)
    {
        cluster.Update(1.0f / 60.0f);
        std::this_thread::sleep_for(std::chrono::milliseconds(5));
    }

    EXPECT_EQ(2u, cluster.Host().PeerCount());
    for (uint32_t c = 0; c < cluster.ClientCount(); ++c)
    {
        const auto* e = cluster.Client(c).FindEntity(id);
        ASSERT_NE(e, nullptr) << "client " << c;
        EXPECT_FLOAT_EQ(12.0f, e->Position.x);
        EXPECT_FLOAT_EQ(3.0f, e->Position.y);
    }

    cluster.Stop();
    EXPECT_FALSE(cluster.IsRunning());
}

TEST(NetworkSessionTest, LargeSnapshotReplicatesEveryChangedEntity)
{
    for (uint32 count : {20u, 100u, 1000u})
    {
        SCOPED_TRACE(count);
        LoopbackPieCluster cluster;
        ASSERT_TRUE(cluster.Start(1u, NetConditionerPreset::None, 28925u));
        ReplicatedEntityRecord record{};
        record.AlwaysRelevant = true;
        std::vector<uint64> ids;
        for (uint32 i = 0; i < count; ++i)
            ids.push_back(cluster.Host().RegisterReplicatedEntity(record));
        cluster.StepAllTicks(4);
        EXPECT_GT(cluster.Host().Stats().SnapshotPacketsSent, 1u);
        for (uint64 id : ids)
        {
            record.Position.x = static_cast<float32>(id);
            record.CustomState.assign(kMaxReplicatedCustomBytes, static_cast<uint8>(id));
            cluster.Host().UpdateEntityState(id, record);
        }
        cluster.StepAllTicks(5);
        for (uint64 id : ids)
        {
            const auto* received = cluster.Client(0).FindEntity(id);
            ASSERT_NE(received, nullptr);
            ASSERT_EQ(received->Position.x, static_cast<float32>(id));
            ASSERT_EQ(received->CustomState.size(), kMaxReplicatedCustomBytes);
            ASSERT_EQ(received->CustomState.back(), static_cast<uint8>(id));
        }
    }
}

TEST(NetworkSessionTest, SplitSnapshotRetainsItsFirstPartAcrossAnOlderDatagram)
{
    auto host = CreateLoopbackTransport();
    ASSERT_TRUE(host->Listen(0));
    NetworkSession client;
    NetworkSessionConfig config{};
    config.ConnectAddress = "loopback://127.0.0.1:" + std::to_string(host->BoundPort());
    ASSERT_TRUE(client.Connect(config));
    NetEvent connection;
    ASSERT_TRUE(host->Poll(connection));
    ASSERT_EQ(connection.Type, NetEventType::Connected);

    constexpr uint8 kPart = 10;
    constexpr uint8 kFinal = 20;
    auto position = [](uint8 kind, uint32 sequence, uint64 entity, float x) {
        std::vector<uint8> packet{kind};
        LittleEndianWriter writer(packet);
        writer.Write<uint32>(sequence);
        writer.Write<uint32>(1); // One entity with a position delta.
        writer.Write<uint64>(entity);
        writer.Write<uint8>(1);
        writer.WriteFloat32(x);
        writer.WriteFloat32(0);
        writer.WriteFloat32(0);
        return packet;
    };
    ASSERT_TRUE(host->Send(connection.Connection, 0, position(kPart, 2, 1, 2)));
    ASSERT_TRUE(host->SendDatagram(connection.Connection, position(kFinal, 1, 1, 1)));
    ASSERT_TRUE(host->Send(connection.Connection, 0, position(kFinal, 2, 2, 3)));
    client.StepNetworkTick();
    ASSERT_NE(client.FindEntity(1), nullptr);
    ASSERT_NE(client.FindEntity(2), nullptr);
    EXPECT_FLOAT_EQ(client.FindEntity(1)->Position.x, 2);
    EXPECT_FLOAT_EQ(client.FindEntity(2)->Position.x, 3);
}

TEST(NetworkSessionTest, MultipleSnapshotsWithinOneTickStayDistinct)
{
    LoopbackPieCluster cluster;
    ASSERT_TRUE(cluster.Start(1u, NetConditionerPreset::None, 28926u));
    ReplicatedEntityRecord record{};
    const uint64 id = cluster.Host().RegisterReplicatedEntity(record);
    const uint32 tick = cluster.Host().CurrentTick();
    cluster.Update(0.0f);
    record.Position.x = 9.0f;
    cluster.Host().UpdateEntityState(id, record);
    cluster.Update(0.0f);
    cluster.Update(0.0f);
    ASSERT_EQ(cluster.Host().CurrentTick(), tick);
    ASSERT_NE(cluster.Client(0).FindEntity(id), nullptr);
    EXPECT_EQ(cluster.Client(0).FindEntity(id)->Position.x, 9.0f);
}

TEST(NetTransportTest, ReliableReceiveBoundsAssemblyAndExpiresStalledChannels)
{
    using Receiver = GameEngine::Networking::Detail::UdpReassembly;
    constexpr size_t kBytes = Receiver::kPayloadBytes;
    constexpr uint32 kLast = kNetMaxMessageBytes / kBytes;
    EXPECT_FALSE(Receiver::InWindow(7 + Receiver::kReceiveWindow, 7));
    EXPECT_TRUE(Receiver::InWindow(6 + Receiver::kReceiveWindow, 7));
    EXPECT_TRUE(Receiver::InWindow(0, UINT32_MAX));
    EXPECT_TRUE(Receiver::ValidFragment(kLast, kLast + 1, kNetMaxMessageBytes % kBytes));
    EXPECT_FALSE(Receiver::ValidFragment(kLast, kLast + 1, kNetMaxMessageBytes % kBytes + 1));
    EXPECT_FALSE(Receiver::ValidFragment(0, kLast + 2, kBytes));
    EXPECT_FALSE(Receiver::ValidFragment(0, 2, 1));
    EXPECT_FALSE(Receiver::ValidFragment(0, 1, kBytes + 1));
    Receiver receiver;
    const auto now = Receiver::Clock::now();
    receiver.TrackGap(now);
    EXPECT_TRUE(receiver.Expired(now + Receiver::kTimeout));
    ASSERT_TRUE(receiver.Append(1, 0, 2, std::vector<uint8>(kBytes, 7), now));
    EXPECT_FALSE(receiver.Append(2, 1, 2, {8}, now));
    EXPECT_FALSE(receiver.Append(1, 1, 3, std::vector<uint8>(kBytes), now));
    EXPECT_TRUE(receiver.Expired(now + Receiver::kTimeout));
    ASSERT_TRUE(receiver.Append(1, 1, 2, {8}, now));
    auto message = receiver.Take();
    ASSERT_EQ(message.size(), kBytes + 1);
    EXPECT_EQ(message.back(), 8);
    EXPECT_FALSE(receiver.Expired(now + Receiver::kTimeout));
}

TEST(NetworkSessionTest, UnacknowledgedMovementCanReturnToTheBaseline)
{
    LoopbackPieCluster cluster;
    ASSERT_TRUE(cluster.Start(1u, NetConditionerPreset::None, 28927u));
    ReplicatedEntityRecord record{};
    const uint64 id = cluster.Host().RegisterReplicatedEntity(record);
    cluster.StepAllTicks(8);
    ASSERT_NE(cluster.Client(0).FindEntity(id), nullptr);

    // Both updates leave the host before the client can acknowledge either.
    record.Position.x = 9.0f;
    cluster.Host().UpdateEntityState(id, record);
    cluster.Host().StepNetworkTick();
    record.Position.x = 0.0f;
    record.LinearVelocity.x = 3.0f;
    cluster.Host().UpdateEntityState(id, record);
    cluster.Host().StepNetworkTick();
    cluster.StepAllTicks(8);

    const auto* received = cluster.Client(0).FindEntity(id);
    ASSERT_NE(received, nullptr);
    EXPECT_EQ(received->Position.x, 0.0f);
    EXPECT_EQ(received->LinearVelocity.x, 3.0f);
    const auto sent = cluster.Host().Stats().SnapshotPacketsSent;
    cluster.StepAllTicks(4);
    EXPECT_EQ(cluster.Host().Stats().SnapshotPacketsSent, sent);
}

TEST(NetworkSessionTest, ExistingEntityReceivesOwnershipAndArchetypeChanges)
{
    LoopbackPieCluster cluster;
    ASSERT_TRUE(cluster.Start(1u, NetConditionerPreset::None, 28928u));
    ReplicatedEntityRecord record{};
    record.OwnerPeerId = 1u;
    record.ArchetypeHash = 11u;
    const uint64 id = cluster.Host().RegisterReplicatedEntity(record);
    cluster.StepAllTicks(8);
    ASSERT_NE(cluster.Client(0).FindEntity(id), nullptr);
    record.OwnerPeerId = cluster.Client(0).LocalPeerId();
    ASSERT_NE(record.OwnerPeerId, 1u);
    record.ArchetypeHash = 22u;
    record.AlwaysRelevant = true;
    cluster.Host().UpdateEntityState(id, record);
    cluster.StepAllTicks(8);
    const auto* received = cluster.Client(0).FindEntity(id);
    ASSERT_NE(received, nullptr);
    EXPECT_EQ(received->OwnerPeerId, record.OwnerPeerId);
    EXPECT_EQ(received->ArchetypeHash, record.ArchetypeHash);
    EXPECT_TRUE(received->AlwaysRelevant);
}

TEST(SteamLobbyTest, HostAndJoinSteamLobbyKeepLobbyManagerAlive)
{
    MockSteamState mock{};
    g_MockSteam = &mock;
    const SteamApiTable table = MakeMockSteamTable();

    SteamClient client;
    ASSERT_TRUE(client.InitializeWithTableForTesting(table, 480u));

    {
        NetworkSession host;
        ASSERT_TRUE(host.HostSteamLobby(client, "HostRoom", 4u, SteamLobbyVisibility::FriendsOnly, 7u));
        ASSERT_NE(host.SteamLobby(), nullptr);
        EXPECT_TRUE(host.IsRunning());
        EXPECT_TRUE(host.SteamLobby()->IsInLobby());
        host.Stop();
        EXPECT_EQ(host.SteamLobby(), nullptr);
    }

    {
        NetworkSession joiner;
        ASSERT_TRUE(joiner.JoinSteamLobby(client, 9123ull));
        ASSERT_NE(joiner.SteamLobby(), nullptr);
        EXPECT_TRUE(joiner.SteamLobby()->IsInLobby());
        EXPECT_TRUE(joiner.IsRunning());
        joiner.Stop();
        EXPECT_EQ(joiner.SteamLobby(), nullptr);
    }

    client.Shutdown();
    g_MockSteam = nullptr;
}

TEST(SteamTransportTest, ConnectionStatusCallbackUsesGameNetworkingSocketsAbi)
{
    MockSteamState mock{};
    g_MockSteam = &mock;
    const SteamApiTable table = MakeMockSteamTable();

    SteamClient client;
    ASSERT_TRUE(client.InitializeWithTableForTesting(table, 480u));

    auto transport = CreateSteamTransport(client, true);
    ASSERT_TRUE(transport->Listen(7u));

    // Official Valve GameNetworkingSockets SteamNetConnectionStatusChangedCallback_t layout.
    constexpr size_t kInfoOffset =
#ifdef _WIN32
        8u;
    constexpr size_t kPayloadSize = 712u;
#else
        4u;
    constexpr size_t kPayloadSize = 704u;
#endif
    std::vector<uint8_t> payload(kPayloadSize, 0u);
    const SteamNetConnection conn = 777u;
    const int32 stateConnecting = 1;
    std::memcpy(payload.data(), &conn, sizeof(conn));
    std::memcpy(payload.data() + kInfoOffset + 176u, &stateConnecting, sizeof(stateConnecting));
    mock.PendingCallbacks.emplace_back(1221, std::move(payload));
    client.PumpCallbacks();

    NetEvent ev;
    ASSERT_TRUE(transport->Poll(ev));
    EXPECT_EQ(NetEventType::Connected, ev.Type);

    client.Shutdown();
    g_MockSteam = nullptr;
}

TEST(SteamClientTest, UnregisterAndReentrancyDuringPumpCallbacksAreSafe)
{
    MockSteamState mock{};
    g_MockSteam = &mock;
    const SteamApiTable table = MakeMockSteamTable();

    SteamClient client;
    ASSERT_TRUE(client.InitializeWithTableForTesting(table, 480u));

    int destroyedHits = 0;
    {
        SteamLobbyManager tempLobby(client);
        tempLobby.SetOnJoinRequested([&](uint64, uint64) { ++destroyedHits; });
    }
    {
        auto tempTransport = CreateSteamTransport(client, true);
        ASSERT_TRUE(tempTransport->Listen(9u));
    }

    // Pumping after owners are destroyed must not touch freed listeners.
    SteamGameLobbyJoinRequestedPayload joinReq{42ull, 76561198000000999ull};
    std::vector<uint8_t> joinBytes(sizeof(joinReq));
    std::memcpy(joinBytes.data(), &joinReq, sizeof(joinReq));
    mock.PendingCallbacks.emplace_back(kSteamCallbackGameLobbyJoinRequested, std::move(joinBytes));
    mock.PendingCallbacks.emplace_back(1221, std::vector<uint8_t>(712u, 0u));
    client.PumpCallbacks();
    EXPECT_EQ(0, destroyedHits);

    // Unregistering another listener from inside a callback prevents it from running.
    int secondHits = 0;
    uint64 secondId = 0ull;
    const uint64 firstId = client.RegisterCallbackListener(888, [&](const SteamCallbackEvent&) {
        client.UnregisterCallbackListener(secondId);
    });
    secondId = client.RegisterCallbackListener(888, [&](const SteamCallbackEvent&) {
        ++secondHits;
    });
    EXPECT_NE(firstId, 0ull);
    EXPECT_NE(secondId, 0ull);
    mock.PendingCallbacks.emplace_back(888, std::vector<uint8_t>{1u});
    client.PumpCallbacks();
    EXPECT_EQ(0, secondHits);

    client.UnregisterCallbackListener(firstId);
    client.Shutdown();
    g_MockSteam = nullptr;
}
