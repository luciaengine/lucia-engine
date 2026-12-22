// Steam Matchmaking Lobby manager over dynamic SteamApiTable.

#pragma once

#include "Networking/SteamClient.h"
#include "Types/FlatMap.h"
#include "Types/Types.h"

#include <cstdint>
#include <functional>
#include <string>
#include <string_view>
#include <vector>

namespace GameEngine::Networking
{

inline constexpr int32 kSteamCallbackLobbyEnter = 504;
inline constexpr int32 kSteamCallbackLobbyDataUpdate = 505;
inline constexpr int32 kSteamCallbackLobbyCreated = 513;
inline constexpr int32 kSteamCallbackGameLobbyJoinRequested = 333;
inline constexpr int32 kSteamCallbackApiCallCompleted = 703;

inline constexpr const char* kLobbyMetaName = "name";
inline constexpr const char* kLobbyMetaHostSteamId = "lucia_host_steamid";
inline constexpr const char* kLobbyMetaVirtualPort = "lucia_virtual_port";

enum class SteamLobbyVisibility : uint8
{
    Private = 0,
    FriendsOnly = 1,
    Public = 2,
    Invisible = 3,
};

struct SteamLobbyCreatedPayload
{
    int32 Result = 0; // EResult::k_EResultOK == 1
    uint64 LobbyId = 0;
};

struct SteamLobbyEnterPayload
{
    uint64 LobbyId = 0;
    uint32 ChatPermissions = 0;
    bool Locked = false;
    uint32 ChatRoomEnterResponse = 1; // k_EChatRoomEnterResponseSuccess == 1
};

struct SteamGameLobbyJoinRequestedPayload
{
    uint64 LobbyId = 0;
    uint64 FriendSteamId = 0;
};

struct SteamApiCallCompletedPayload
{
    SteamApiCall AsyncCall = 0;
    int32 CallbackId = 0;
    uint32 ParamSize = 0;
};

struct SteamLobbyInfo
{
    uint64 LobbyId = 0;
    uint64 OwnerSteamId = 0;
    uint32 MaxMembers = 0;
    uint32 MemberCount = 0;
    SteamLobbyVisibility Visibility = SteamLobbyVisibility::FriendsOnly;
    std::string Name;
};

// High-level Steam lobby lifecycle, metadata exchange, friend invite, and P2P address resolution
// layered over SteamClient's dynamic C ABI table.
class SteamLobbyManager
{
  public:
    explicit SteamLobbyManager(SteamClient& client);
    ~SteamLobbyManager();

    SteamLobbyManager(const SteamLobbyManager&) = delete;
    SteamLobbyManager& operator=(const SteamLobbyManager&) = delete;

    bool CreateLobby(std::string_view name, uint32 maxMembers,
                     SteamLobbyVisibility visibility = SteamLobbyVisibility::FriendsOnly,
                     uint16 virtualPort = 0);
    bool JoinLobby(uint64 lobbyId);
    void LeaveLobby();

    bool InviteFriend(uint64 friendSteamId64) const;
    bool OpenInviteOverlay() const;

    bool SetLobbyData(std::string_view key, std::string_view value) const;
    std::string GetLobbyData(std::string_view key) const;

    uint64 CurrentLobbyId() const { return m_CurrentLobbyId; }
    uint64 LobbyOwnerSteamId() const;
    uint32 MemberCount() const;
    std::vector<uint64> Members() const;
    bool IsInLobby() const { return m_CurrentLobbyId != 0ull; }
    bool IsLobbyOwner() const;
    bool IsCreatingLobby() const { return m_PendingCreateCall != 0ull; }
    bool IsJoiningLobby() const { return m_PendingJoinCall != 0ull; }

    SteamLobbyInfo GetInfo() const;

    // Formats `steam://<ownerSteamId64>:<virtualPort>` using lobby metadata or owner fallback.
    std::string ResolveHostSteamP2PAddress() const;

    void Update();

    void SetOnLobbyReady(std::function<void(uint64 lobbyId, bool isOwner)> callback);
    void SetOnJoinRequested(std::function<void(uint64 lobbyId, uint64 friendSteamId)> callback);

  private:
    void RegisterCallbacks();
    void HandleLobbyCreated(const SteamLobbyCreatedPayload& payload);
    void HandleLobbyEnter(const SteamLobbyEnterPayload& payload);
    void HandleJoinRequested(const SteamGameLobbyJoinRequestedPayload& payload);
    void HandleApiCallCompleted(const SteamApiCallCompletedPayload& payload);

    SteamClient& m_Client;
    uint64 m_CurrentLobbyId = 0ull;
    uint32 m_RequestedMaxMembers = 4u;
    SteamLobbyVisibility m_RequestedVisibility = SteamLobbyVisibility::FriendsOnly;
    uint16 m_RequestedVirtualPort = 0u;
    std::string m_RequestedName;
    SteamApiCall m_PendingCreateCall = 0ull;
    SteamApiCall m_PendingJoinCall = 0ull;
    bool m_CallbacksRegistered = false;
    std::vector<uint64> m_ListenerIds;
    std::function<void(uint64 lobbyId, bool isOwner)> m_OnLobbyReady;
    std::function<void(uint64 lobbyId, uint64 friendSteamId)> m_OnJoinRequested;
};

} // namespace GameEngine::Networking
