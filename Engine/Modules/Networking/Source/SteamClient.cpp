// Dynamic Steamworks client adapted from Falcon (MIT, Copyright (c) 2026 Tebarem,
// https://github.com/Tebarem/falcon).

#include "Networking/SteamClient.h"

#include "Logger/Logger.h"

#include <algorithm>
#include <cstdlib>
#include <string>

#ifdef _WIN32
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>
#else
#include <dlfcn.h>
#endif

namespace GameEngine::Networking
{
namespace
{

void* OpenSharedLib(const std::filesystem::path& path)
{
#ifdef _WIN32
    return static_cast<void*>(LoadLibraryW(path.c_str()));
#else
    return dlopen(path.c_str(), RTLD_NOW | RTLD_LOCAL);
#endif
}

void CloseSharedLib(void* handle)
{
    if (handle == nullptr)
        return;
#ifdef _WIN32
    FreeLibrary(static_cast<HMODULE>(handle));
#else
    dlclose(handle);
#endif
}

void* LookupSymbol(void* handle, const char* name)
{
    if (handle == nullptr || name == nullptr)
        return nullptr;
#ifdef _WIN32
    return reinterpret_cast<void*>(GetProcAddress(static_cast<HMODULE>(handle), name));
#else
    return dlsym(handle, name);
#endif
}

template <typename Fn>
void Resolve(void* handle, const char* name, Fn& outFn)
{
    outFn = reinterpret_cast<Fn>(LookupSymbol(handle, name));
}

void SetAppIdEnv(const char* name, uint32 appId)
{
    const std::string val = std::to_string(appId);
#ifdef _WIN32
    _putenv_s(name, val.c_str());
#else
    setenv(name, val.c_str(), 1);
#endif
}

bool PopulateTableFromLibrary(void* lib, SteamApiTable& t)
{
    Resolve(lib, "SteamAPI_InitFlat", t.InitFlat);
    Resolve(lib, "SteamAPI_Shutdown", t.Shutdown);
    Resolve(lib, "SteamAPI_ManualDispatch_Init", t.ManualDispatchInit);
    Resolve(lib, "SteamAPI_GetHSteamPipe", t.GetHSteamPipe);
    Resolve(lib, "SteamAPI_ManualDispatch_RunFrame", t.ManualDispatchRunFrame);
    Resolve(lib, "SteamAPI_ManualDispatch_GetNextCallback", t.ManualDispatchGetNextCallback);
    Resolve(lib, "SteamAPI_ManualDispatch_FreeLastCallback", t.ManualDispatchFreeLastCallback);
    Resolve(lib, "SteamAPI_ManualDispatch_GetAPICallResult", t.ManualDispatchGetAPICallResult);

    Resolve(lib, "SteamAPI_SteamUser_v023", t.UserAccessor);
    Resolve(lib, "SteamAPI_SteamFriends_v017", t.FriendsAccessor);
    Resolve(lib, "SteamAPI_SteamRemoteStorage_v016", t.RemoteStorageAccessor);
    Resolve(lib, "SteamAPI_SteamUserStats_v013", t.UserStatsAccessor);
    Resolve(lib, "SteamAPI_SteamApps_v008", t.AppsAccessor);
    Resolve(lib, "SteamAPI_SteamMatchmaking_v009", t.MatchmakingAccessor);
    Resolve(lib, "SteamAPI_SteamNetworkingSockets_SteamAPI_v012", t.NetworkingSocketsAccessor);
    if (t.NetworkingSocketsAccessor == nullptr)
        Resolve(lib, "SteamAPI_SteamNetworkingSockets_v013", t.NetworkingSocketsAccessor);
    Resolve(lib, "SteamAPI_SteamNetworkingUtils_SteamAPI_v004", t.NetworkingUtilsAccessor);
    if (t.NetworkingUtilsAccessor == nullptr)
        Resolve(lib, "SteamAPI_SteamNetworkingUtils_v004", t.NetworkingUtilsAccessor);

    Resolve(lib, "SteamAPI_ISteamUser_GetSteamID", t.UserGetSteamID);
    Resolve(lib, "SteamAPI_ISteamUser_BLoggedOn", t.UserLoggedOn);
    Resolve(lib, "SteamAPI_ISteamFriends_GetPersonaName", t.FriendsGetPersonaName);
    Resolve(lib, "SteamAPI_ISteamFriends_ActivateGameOverlay", t.FriendsActivateGameOverlay);
    Resolve(lib, "SteamAPI_ISteamFriends_ActivateGameOverlayToStore",
            t.FriendsActivateGameOverlayToStore);
    Resolve(lib, "SteamAPI_ISteamFriends_ActivateGameOverlayInviteDialog",
            t.FriendsActivateGameOverlayInviteDialog);

    Resolve(lib, "SteamAPI_ISteamMatchmaking_CreateLobby", t.MatchmakingCreateLobby);
    Resolve(lib, "SteamAPI_ISteamMatchmaking_JoinLobby", t.MatchmakingJoinLobby);
    Resolve(lib, "SteamAPI_ISteamMatchmaking_LeaveLobby", t.MatchmakingLeaveLobby);
    Resolve(lib, "SteamAPI_ISteamMatchmaking_InviteUserToLobby", t.MatchmakingInviteUserToLobby);
    Resolve(lib, "SteamAPI_ISteamMatchmaking_SetLobbyData", t.MatchmakingSetLobbyData);
    Resolve(lib, "SteamAPI_ISteamMatchmaking_GetLobbyData", t.MatchmakingGetLobbyData);
    Resolve(lib, "SteamAPI_ISteamMatchmaking_GetLobbyOwner", t.MatchmakingGetLobbyOwner);
    Resolve(lib, "SteamAPI_ISteamMatchmaking_GetNumLobbyMembers", t.MatchmakingGetNumLobbyMembers);
    Resolve(lib, "SteamAPI_ISteamMatchmaking_GetLobbyMemberByIndex",
            t.MatchmakingGetLobbyMemberByIndex);

    Resolve(lib, "SteamAPI_ISteamRemoteStorage_GetFileCount", t.RemoteStorageGetFileCount);
    Resolve(lib, "SteamAPI_ISteamRemoteStorage_GetFileNameAndSize",
            t.RemoteStorageGetFileNameAndSize);
    Resolve(lib, "SteamAPI_ISteamRemoteStorage_GetFileTimestamp", t.RemoteStorageGetFileTimestamp);
    Resolve(lib, "SteamAPI_ISteamRemoteStorage_GetFileSize", t.RemoteStorageGetFileSize);
    Resolve(lib, "SteamAPI_ISteamRemoteStorage_FileExists", t.RemoteStorageFileExists);
    Resolve(lib, "SteamAPI_ISteamRemoteStorage_FileRead", t.RemoteStorageFileRead);
    Resolve(lib, "SteamAPI_ISteamRemoteStorage_FileWrite", t.RemoteStorageFileWrite);
    Resolve(lib, "SteamAPI_ISteamRemoteStorage_FileDelete", t.RemoteStorageFileDelete);

    Resolve(lib, "SteamAPI_ISteamUserStats_RequestCurrentStats", t.UserStatsRequestCurrentStats);
    Resolve(lib, "SteamAPI_ISteamUserStats_GetAchievement", t.UserStatsGetAchievement);
    Resolve(lib, "SteamAPI_ISteamUserStats_SetAchievement", t.UserStatsSetAchievement);
    Resolve(lib, "SteamAPI_ISteamUserStats_IndicateAchievementProgress",
            t.UserStatsIndicateAchievementProgress);
    Resolve(lib, "SteamAPI_ISteamUserStats_StoreStats", t.UserStatsStoreStats);

    Resolve(lib, "SteamAPI_ISteamApps_BIsSubscribedApp", t.AppsBIsSubscribedApp);
    Resolve(lib, "SteamAPI_ISteamApps_BIsDlcInstalled", t.AppsBIsDlcInstalled);
    Resolve(lib, "SteamAPI_ISteamApps_GetDLCCount", t.AppsGetDLCCount);
    Resolve(lib, "SteamAPI_ISteamApps_BGetDLCDataByIndex", t.AppsGetDLCDataByIndex);

    Resolve(lib, "SteamAPI_ISteamNetworkingSockets_CreateListenSocketIP", t.NetCreateListenSocketIP);
    Resolve(lib, "SteamAPI_ISteamNetworkingSockets_CreateListenSocketP2P", t.NetCreateListenSocketP2P);
    Resolve(lib, "SteamAPI_ISteamNetworkingSockets_ConnectByIPAddress", t.NetConnectByIPAddress);
    Resolve(lib, "SteamAPI_ISteamNetworkingSockets_ConnectP2P", t.NetConnectP2P);
    Resolve(lib, "SteamAPI_ISteamNetworkingSockets_AcceptConnection", t.NetAcceptConnection);
    Resolve(lib, "SteamAPI_ISteamNetworkingSockets_CloseConnection", t.NetCloseConnection);
    Resolve(lib, "SteamAPI_ISteamNetworkingSockets_CloseListenSocket", t.NetCloseListenSocket);
    Resolve(lib, "SteamAPI_ISteamNetworkingSockets_CreatePollGroup", t.NetCreatePollGroup);
    Resolve(lib, "SteamAPI_ISteamNetworkingSockets_DestroyPollGroup", t.NetDestroyPollGroup);
    Resolve(lib, "SteamAPI_ISteamNetworkingSockets_SetConnectionPollGroup",
            t.NetSetConnectionPollGroup);
    Resolve(lib, "SteamAPI_ISteamNetworkingSockets_ConfigureConnectionLanes",
            t.NetConfigureConnectionLanes);
    Resolve(lib, "SteamAPI_ISteamNetworkingSockets_SendMessageToConnection",
            t.NetSendMessageToConnection);
    Resolve(lib, "SteamAPI_ISteamNetworkingSockets_ReceiveMessagesOnPollGroup",
            t.NetReceiveMessagesOnPollGroup);
    Resolve(lib, "SteamAPI_ISteamNetworkingSockets_GetConnectionRealTimeStatus",
            t.NetGetConnectionRealTimeStatus);
    Resolve(lib, "SteamAPI_SteamNetworkingIdentity_SetSteamID64", t.NetIdentitySetSteamID64);
    Resolve(lib, "SteamAPI_SteamNetworkingIdentity_GetSteamID64", t.NetIdentityGetSteamID64);
    Resolve(lib, "SteamAPI_SteamNetworkingIPAddr_ParseString", t.NetIPAddrParseString);

    return t.InitFlat != nullptr && t.Shutdown != nullptr;
}

} // namespace

SteamClient::~SteamClient()
{
    Shutdown();
}

const char* SteamClient::DefaultLibraryName()
{
#ifdef _WIN32
    return "steam_api64.dll";
#elif defined(__APPLE__)
    return "libsteam_api.dylib";
#else
    return "libsteam_api.so";
#endif
}

bool SteamClient::Initialize(uint32 appId, const std::filesystem::path& libraryOverride)
{
    Shutdown();
    const std::filesystem::path target =
        libraryOverride.empty() ? std::filesystem::path(DefaultLibraryName()) : libraryOverride;
    m_LibraryHandle = OpenSharedLib(target);
    if (m_LibraryHandle == nullptr)
    {
        m_LastError = "Unable to load Steam runtime library: " + target.string();
        return false;
    }
    m_OwnsLibrary = true;

    SteamApiTable loaded{};
    if (!PopulateTableFromLibrary(m_LibraryHandle, loaded))
    {
        m_LastError = "Steam runtime library missing required SteamAPI_InitFlat/Shutdown symbols";
        CloseSharedLib(m_LibraryHandle);
        m_LibraryHandle = nullptr;
        m_OwnsLibrary = false;
        return false;
    }
    m_Table = loaded;
    return FinishInit(appId);
}

bool SteamClient::InitializeWithTableForTesting(const SteamApiTable& table, uint32 appId)
{
    Shutdown();
    m_Table = table;
    m_OwnsLibrary = false;
    m_LibraryHandle = nullptr;
    return FinishInit(appId);
}

bool SteamClient::FinishInit(uint32 appId)
{
    if (m_Table.InitFlat == nullptr || m_Table.Shutdown == nullptr)
    {
        m_LastError = "SteamApiTable missing InitFlat or Shutdown";
        return false;
    }
    if (appId != 0u)
    {
        SetAppIdEnv("SteamAppId", appId);
        SetAppIdEnv("SteamGameId", appId);
    }

    char errMsg[1024]{};
    const int32 initResult = m_Table.InitFlat(errMsg);
    if (initResult != 0)
    {
        m_LastError = errMsg[0] != '\0' ? std::string(errMsg) : "SteamAPI_InitFlat failed";
        if (m_OwnsLibrary)
        {
            CloseSharedLib(m_LibraryHandle);
            m_LibraryHandle = nullptr;
            m_OwnsLibrary = false;
        }
        m_Table = SteamApiTable{};
        return false;
    }

    if (m_Table.ManualDispatchInit != nullptr)
        m_Table.ManualDispatchInit();
    if (m_Table.GetHSteamPipe != nullptr)
        m_Pipe = m_Table.GetHSteamPipe();

    m_AppId = appId;
    m_Initialized = true;
    m_LastError.clear();
    return true;
}

void SteamClient::Shutdown()
{
    if (m_Initialized && m_Table.Shutdown != nullptr)
        m_Table.Shutdown();
    m_Initialized = false;
    m_Pipe = 0;
    m_AppId = 0;
    m_Table = SteamApiTable{};
    if (m_OwnsLibrary && m_LibraryHandle != nullptr)
        CloseSharedLib(m_LibraryHandle);
    m_LibraryHandle = nullptr;
    m_OwnsLibrary = false;
    m_Listeners.clear();
}

void SteamClient::PumpCallbacks()
{
    if (!m_Initialized || m_Table.ManualDispatchRunFrame == nullptr ||
        m_Table.ManualDispatchGetNextCallback == nullptr ||
        m_Table.ManualDispatchFreeLastCallback == nullptr)
    {
        return;
    }

    m_Table.ManualDispatchRunFrame(m_Pipe);
    SteamCallbackMsg msg{};
    while (m_Table.ManualDispatchGetNextCallback(m_Pipe, &msg))
    {
        SteamCallbackEvent ev;
        ev.CallbackId = msg.CallbackId;
        if (msg.ParamData != nullptr && msg.ParamSize > 0)
            ev.Payload.assign(msg.ParamData, msg.ParamData + msg.ParamSize);
        m_Table.ManualDispatchFreeLastCallback(m_Pipe);

        // Snapshot listeners so callbacks can safely register, unregister, or destroy owners.
        const std::vector<CallbackListenerEntry> snapshot = m_Listeners;
        for (const CallbackListenerEntry& entry : snapshot)
        {
            if (entry.CallbackId != 0 && entry.CallbackId != ev.CallbackId)
                continue;
            const bool stillRegistered =
                std::any_of(m_Listeners.begin(), m_Listeners.end(),
                            [id = entry.Id](const CallbackListenerEntry& cur) {
                                return cur.Id == id;
                            });
            if (stillRegistered && entry.Callback)
                entry.Callback(ev);
        }
    }
}

uint64 SteamClient::RegisterCallbackListener(int32 callbackId, SteamCallbackListener listener)
{
    if (!listener)
        return 0ull;
    const uint64 id = m_NextListenerId++;
    m_Listeners.push_back(CallbackListenerEntry{id, callbackId, std::move(listener)});
    return id;
}

void SteamClient::UnregisterCallbackListener(uint64 listenerId)
{
    if (listenerId == 0ull)
        return;
    std::erase_if(m_Listeners,
                  [listenerId](const CallbackListenerEntry& entry) {
                      return entry.Id == listenerId;
                  });
}

void SteamClient::ClearCallbackListeners()
{
    m_Listeners.clear();
}

uint64 SteamClient::GetSteamId64() const
{
    if (!m_Initialized || m_Table.UserAccessor == nullptr || m_Table.UserGetSteamID == nullptr)
        return 0ull;
    void* user = m_Table.UserAccessor();
    return user != nullptr ? m_Table.UserGetSteamID(user) : 0ull;
}

std::string SteamClient::GetPersonaName() const
{
    if (!m_Initialized || m_Table.FriendsAccessor == nullptr ||
        m_Table.FriendsGetPersonaName == nullptr)
    {
        return {};
    }
    void* friends = m_Table.FriendsAccessor();
    if (friends == nullptr)
        return {};
    const char* name = m_Table.FriendsGetPersonaName(friends);
    return name != nullptr ? std::string(name) : std::string{};
}

bool SteamClient::IsLoggedOn() const
{
    if (!m_Initialized || m_Table.UserAccessor == nullptr || m_Table.UserLoggedOn == nullptr)
        return false;
    void* user = m_Table.UserAccessor();
    return user != nullptr && m_Table.UserLoggedOn(user);
}

} // namespace GameEngine::Networking
