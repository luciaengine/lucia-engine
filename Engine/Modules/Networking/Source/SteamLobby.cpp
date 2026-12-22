#include "Networking/SteamLobby.h"

#include "Logger/Logger.h"
#include "Types/ParseNumber.h"

#include <cstring>

namespace GameEngine::Networking
{
namespace
{

constexpr int32 kSteamResultOk = 1;
constexpr uint32 kSteamChatRoomEnterSuccess = 1u;

template <typename T>
bool ReadPayload(std::span<const uint8> bytes, T& outPayload)
{
    if (bytes.size() < sizeof(T))
        return false;
    std::memcpy(&outPayload, bytes.data(), sizeof(T));
    return true;
}

} // namespace

SteamLobbyManager::SteamLobbyManager(SteamClient& client) : m_Client(client)
{
    RegisterCallbacks();
}

SteamLobbyManager::~SteamLobbyManager()
{
    for (const uint64 listenerId : m_ListenerIds)
        m_Client.UnregisterCallbackListener(listenerId);
    m_ListenerIds.clear();
    m_CallbacksRegistered = false;
    LeaveLobby();
}

void SteamLobbyManager::RegisterCallbacks()
{
    if (m_CallbacksRegistered)
        return;
    m_CallbacksRegistered = true;

    m_ListenerIds.push_back(m_Client.RegisterCallbackListener(
        kSteamCallbackLobbyCreated,
        [this](const SteamCallbackEvent& ev)
        {
            SteamLobbyCreatedPayload payload{};
            if (ReadPayload(ev.Payload, payload))
                HandleLobbyCreated(payload);
        }));

    m_ListenerIds.push_back(m_Client.RegisterCallbackListener(
        kSteamCallbackLobbyEnter,
        [this](const SteamCallbackEvent& ev)
        {
            SteamLobbyEnterPayload payload{};
            if (ReadPayload(ev.Payload, payload))
                HandleLobbyEnter(payload);
        }));

    m_ListenerIds.push_back(m_Client.RegisterCallbackListener(
        kSteamCallbackGameLobbyJoinRequested,
        [this](const SteamCallbackEvent& ev)
        {
            SteamGameLobbyJoinRequestedPayload payload{};
            if (ReadPayload(ev.Payload, payload))
                HandleJoinRequested(payload);
        }));

    m_ListenerIds.push_back(m_Client.RegisterCallbackListener(
        kSteamCallbackApiCallCompleted,
        [this](const SteamCallbackEvent& ev)
        {
            SteamApiCallCompletedPayload payload{};
            if (ReadPayload(ev.Payload, payload))
                HandleApiCallCompleted(payload);
        }));
}

bool SteamLobbyManager::CreateLobby(std::string_view name, uint32 maxMembers,
                                    SteamLobbyVisibility visibility, uint16 virtualPort)
{
    if (!m_Client.IsInitialized())
        return false;
    const auto& t = m_Client.Table();
    void* mm = t.MatchmakingAccessor != nullptr ? t.MatchmakingAccessor() : nullptr;
    if (mm == nullptr || t.MatchmakingCreateLobby == nullptr)
        return false;

    LeaveLobby();
    RegisterCallbacks();

    m_RequestedName = std::string(name);
    m_RequestedMaxMembers = maxMembers > 0u ? maxMembers : 2u;
    m_RequestedVisibility = visibility;
    m_RequestedVirtualPort = virtualPort;

    const SteamApiCall call = t.MatchmakingCreateLobby(mm, static_cast<int32_t>(visibility),
                                                       static_cast<int32_t>(m_RequestedMaxMembers));
    if (call == 0ull)
        return false;

    m_PendingCreateCall = call;
    return true;
}

bool SteamLobbyManager::JoinLobby(uint64 lobbyId)
{
    if (!m_Client.IsInitialized() || lobbyId == 0ull)
        return false;
    const auto& t = m_Client.Table();
    void* mm = t.MatchmakingAccessor != nullptr ? t.MatchmakingAccessor() : nullptr;
    if (mm == nullptr || t.MatchmakingJoinLobby == nullptr)
        return false;

    LeaveLobby();
    RegisterCallbacks();

    const SteamApiCall call = t.MatchmakingJoinLobby(mm, lobbyId);
    if (call == 0ull)
        return false;

    m_PendingJoinCall = call;
    return true;
}

void SteamLobbyManager::LeaveLobby()
{
    const uint64 lobbyId = m_CurrentLobbyId;
    m_CurrentLobbyId = 0ull;
    m_PendingCreateCall = 0ull;
    m_PendingJoinCall = 0ull;

    if (lobbyId == 0ull || !m_Client.IsInitialized())
        return;

    const auto& t = m_Client.Table();
    void* mm = t.MatchmakingAccessor != nullptr ? t.MatchmakingAccessor() : nullptr;
    if (mm != nullptr && t.MatchmakingLeaveLobby != nullptr)
        t.MatchmakingLeaveLobby(mm, lobbyId);
}

bool SteamLobbyManager::InviteFriend(uint64 friendSteamId64) const
{
    if (m_CurrentLobbyId == 0ull || friendSteamId64 == 0ull || !m_Client.IsInitialized())
        return false;
    const auto& t = m_Client.Table();
    void* mm = t.MatchmakingAccessor != nullptr ? t.MatchmakingAccessor() : nullptr;
    if (mm == nullptr || t.MatchmakingInviteUserToLobby == nullptr)
        return false;
    return t.MatchmakingInviteUserToLobby(mm, m_CurrentLobbyId, friendSteamId64);
}

bool SteamLobbyManager::OpenInviteOverlay() const
{
    if (m_CurrentLobbyId == 0ull || !m_Client.IsInitialized())
        return false;
    const auto& t = m_Client.Table();
    void* friends = t.FriendsAccessor != nullptr ? t.FriendsAccessor() : nullptr;
    if (friends == nullptr || t.FriendsActivateGameOverlayInviteDialog == nullptr)
        return false;
    t.FriendsActivateGameOverlayInviteDialog(friends, m_CurrentLobbyId);
    return true;
}

bool SteamLobbyManager::SetLobbyData(std::string_view key, std::string_view value) const
{
    if (m_CurrentLobbyId == 0ull || key.empty() || !m_Client.IsInitialized())
        return false;
    const auto& t = m_Client.Table();
    void* mm = t.MatchmakingAccessor != nullptr ? t.MatchmakingAccessor() : nullptr;
    if (mm == nullptr || t.MatchmakingSetLobbyData == nullptr)
        return false;
    const std::string keyStr(key);
    const std::string valStr(value);
    return t.MatchmakingSetLobbyData(mm, m_CurrentLobbyId, keyStr.c_str(), valStr.c_str());
}

std::string SteamLobbyManager::GetLobbyData(std::string_view key) const
{
    if (m_CurrentLobbyId == 0ull || key.empty() || !m_Client.IsInitialized())
        return {};
    const auto& t = m_Client.Table();
    void* mm = t.MatchmakingAccessor != nullptr ? t.MatchmakingAccessor() : nullptr;
    if (mm == nullptr || t.MatchmakingGetLobbyData == nullptr)
        return {};
    const std::string keyStr(key);
    const char* value = t.MatchmakingGetLobbyData(mm, m_CurrentLobbyId, keyStr.c_str());
    return value != nullptr ? std::string(value) : std::string();
}

uint64 SteamLobbyManager::LobbyOwnerSteamId() const
{
    if (m_CurrentLobbyId == 0ull || !m_Client.IsInitialized())
        return 0ull;
    const auto& t = m_Client.Table();
    void* mm = t.MatchmakingAccessor != nullptr ? t.MatchmakingAccessor() : nullptr;
    if (mm == nullptr || t.MatchmakingGetLobbyOwner == nullptr)
        return 0ull;
    return t.MatchmakingGetLobbyOwner(mm, m_CurrentLobbyId);
}

uint32 SteamLobbyManager::MemberCount() const
{
    if (m_CurrentLobbyId == 0ull || !m_Client.IsInitialized())
        return 0u;
    const auto& t = m_Client.Table();
    void* mm = t.MatchmakingAccessor != nullptr ? t.MatchmakingAccessor() : nullptr;
    if (mm == nullptr || t.MatchmakingGetNumLobbyMembers == nullptr)
        return 0u;
    const int32_t count = t.MatchmakingGetNumLobbyMembers(mm, m_CurrentLobbyId);
    return count > 0 ? static_cast<uint32>(count) : 0u;
}

std::vector<uint64> SteamLobbyManager::Members() const
{
    std::vector<uint64> out;
    if (m_CurrentLobbyId == 0ull || !m_Client.IsInitialized())
        return out;
    const auto& t = m_Client.Table();
    void* mm = t.MatchmakingAccessor != nullptr ? t.MatchmakingAccessor() : nullptr;
    if (mm == nullptr || t.MatchmakingGetLobbyMemberByIndex == nullptr)
        return out;

    const uint32 count = MemberCount();
    out.reserve(count);
    for (uint32 i = 0u; i < count; ++i)
    {
        const uint64 memberId = t.MatchmakingGetLobbyMemberByIndex(mm, m_CurrentLobbyId, static_cast<int32_t>(i));
        if (memberId != 0ull)
            out.push_back(memberId);
    }
    return out;
}

bool SteamLobbyManager::IsLobbyOwner() const
{
    if (m_CurrentLobbyId == 0ull || !m_Client.IsInitialized())
        return false;
    const uint64 selfId = m_Client.GetSteamId64();
    return selfId != 0ull && selfId == LobbyOwnerSteamId();
}

SteamLobbyInfo SteamLobbyManager::GetInfo() const
{
    SteamLobbyInfo info{};
    info.LobbyId = m_CurrentLobbyId;
    info.OwnerSteamId = LobbyOwnerSteamId();
    info.MaxMembers = m_RequestedMaxMembers;
    info.MemberCount = MemberCount();
    info.Visibility = m_RequestedVisibility;
    info.Name = GetLobbyData(kLobbyMetaName);
    if (info.Name.empty())
        info.Name = m_RequestedName;
    return info;
}

std::string SteamLobbyManager::ResolveHostSteamP2PAddress() const
{
    if (m_CurrentLobbyId == 0ull)
        return {};

    uint64 hostId = 0ull;
    const std::string hostMeta = GetLobbyData(kLobbyMetaHostSteamId);
    if (!hostMeta.empty())
    {
        if (const auto parsed = ParseUnsigned(hostMeta))
            hostId = *parsed;
    }
    if (hostId == 0ull)
        hostId = LobbyOwnerSteamId();
    if (hostId == 0ull)
        return {};

    uint64 virtualPort = m_RequestedVirtualPort;
    const std::string portMeta = GetLobbyData(kLobbyMetaVirtualPort);
    if (!portMeta.empty())
    {
        if (const auto parsedPort = ParseUnsigned(portMeta); parsedPort && *parsedPort <= 65535ull)
            virtualPort = *parsedPort;
    }

    return "steam://" + std::to_string(hostId) + ":" + std::to_string(virtualPort);
}

void SteamLobbyManager::Update()
{
    if (!m_Client.IsInitialized())
        return;
    m_Client.PumpCallbacks();
}

void SteamLobbyManager::SetOnLobbyReady(std::function<void(uint64 lobbyId, bool isOwner)> callback)
{
    m_OnLobbyReady = std::move(callback);
}

void SteamLobbyManager::SetOnJoinRequested(
    std::function<void(uint64 lobbyId, uint64 friendSteamId)> callback)
{
    m_OnJoinRequested = std::move(callback);
}

void SteamLobbyManager::HandleLobbyCreated(const SteamLobbyCreatedPayload& payload)
{
    m_PendingCreateCall = 0ull;
    if (payload.Result != kSteamResultOk || payload.LobbyId == 0ull)
    {
        Logger::Log::Warning("SteamLobby: CreateLobby failed (result={})", payload.Result);
        return;
    }

    m_CurrentLobbyId = payload.LobbyId;
    if (!m_RequestedName.empty())
        (void)SetLobbyData(kLobbyMetaName, m_RequestedName);
    if (const uint64 selfId = m_Client.GetSteamId64(); selfId != 0ull)
        (void)SetLobbyData(kLobbyMetaHostSteamId, std::to_string(selfId));
    (void)SetLobbyData(kLobbyMetaVirtualPort, std::to_string(m_RequestedVirtualPort));

    if (m_OnLobbyReady)
        m_OnLobbyReady(m_CurrentLobbyId, true);
}

void SteamLobbyManager::HandleLobbyEnter(const SteamLobbyEnterPayload& payload)
{
    m_PendingJoinCall = 0ull;
    if (payload.ChatRoomEnterResponse != kSteamChatRoomEnterSuccess || payload.LobbyId == 0ull)
    {
        Logger::Log::Warning("SteamLobby: JoinLobby failed (response={})", payload.ChatRoomEnterResponse);
        return;
    }

    const bool newlyEntered = (m_CurrentLobbyId != payload.LobbyId);
    m_CurrentLobbyId = payload.LobbyId;
    if (newlyEntered && m_OnLobbyReady)
        m_OnLobbyReady(m_CurrentLobbyId, IsLobbyOwner());
}

void SteamLobbyManager::HandleJoinRequested(const SteamGameLobbyJoinRequestedPayload& payload)
{
    if (m_OnJoinRequested)
        m_OnJoinRequested(payload.LobbyId, payload.FriendSteamId);
    else if (payload.LobbyId != 0ull)
        (void)JoinLobby(payload.LobbyId);
}

void SteamLobbyManager::HandleApiCallCompleted(const SteamApiCallCompletedPayload& payload)
{
    const auto& t = m_Client.Table();
    if (t.ManualDispatchGetAPICallResult == nullptr)
        return;
    const SteamPipe pipe = t.GetHSteamPipe != nullptr ? t.GetHSteamPipe() : 0;
    bool failed = false;

    if (payload.CallbackId == kSteamCallbackLobbyCreated ||
        (m_PendingCreateCall != 0ull && payload.AsyncCall == m_PendingCreateCall))
    {
        SteamLobbyCreatedPayload created{};
        if (t.ManualDispatchGetAPICallResult(pipe, payload.AsyncCall, &created, sizeof(created),
                                             kSteamCallbackLobbyCreated, &failed) &&
            !failed)
        {
            HandleLobbyCreated(created);
        }
        else
        {
            m_PendingCreateCall = 0ull;
        }
    }
    else if (payload.CallbackId == kSteamCallbackLobbyEnter ||
             (m_PendingJoinCall != 0ull && payload.AsyncCall == m_PendingJoinCall))
    {
        SteamLobbyEnterPayload entered{};
        if (t.ManualDispatchGetAPICallResult(pipe, payload.AsyncCall, &entered, sizeof(entered),
                                             kSteamCallbackLobbyEnter, &failed) &&
            !failed)
        {
            HandleLobbyEnter(entered);
        }
        else
        {
            m_PendingJoinCall = 0ull;
        }
    }
}

} // namespace GameEngine::Networking
