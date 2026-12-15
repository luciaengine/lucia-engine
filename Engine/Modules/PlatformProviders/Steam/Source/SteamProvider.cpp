#include "PlatformProviders/SteamProvider.h"

#include "Networking/SteamClient.h"
#include "PlatformServices/PlatformServicesTypes.h"
#include "Types/FlatMap.h"
#include "Types/ParseNumber.h"

#include <algorithm>
#include <cstdint>
#include <limits>
#include <mutex>
#include <string>
#include <string_view>
#include <vector>

namespace
{

namespace Limits = GameEngine::PlatformServices::Limits;
namespace Net = GameEngine::Networking;

constexpr std::string_view kProviderName = "Steam";
constexpr std::string_view kProviderVersion = "1.0";
constexpr std::string_view kSavePrefix = "saves/";

struct SteamProviderState
{
    bool Initialized = false;
    Net::SteamClient Client;
    std::string AccountIdBuffer;
    std::string AccountNameBuffer;
    GameEngine::FlatMap<std::string, GE_PS_AchievementStateV1> AchievementCache;

    bool HasTestTable = false;
    Net::SteamApiTable TestTable{};
    uint32_t TestAppId = 0;
};

SteamProviderState& State()
{
    static SteamProviderState s_State;
    return s_State;
}

std::mutex& StateMutex()
{
    static std::mutex s_Mutex;
    return s_Mutex;
}

std::string_view ToView(GE_PS_Str str)
{
    return std::string_view(str.data ? str.data : "", str.length);
}

GE_PS_Str ToStr(std::string_view view)
{
    return GE_PS_Str{view.data(), static_cast<uint32_t>(view.size())};
}

bool IsValidName(std::string_view name, size_t maxLength)
{
    if (name.empty() || name.size() > maxLength || name.front() == '.')
        return false;
    for (const char c : name)
    {
        const bool valid = (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') ||
                           (c >= '0' && c <= '9') || c == '.' || c == '_' || c == '-';
        if (!valid)
            return false;
    }
    return true;
}

bool IsValidSlot(std::string_view slot)
{
    return IsValidName(slot, Limits::kMaxSlotNameLength);
}

bool IsValidFile(std::string_view file)
{
    return IsValidName(file, Limits::kMaxFileNameLength);
}

std::string MakeRemoteKey(std::string_view slot, std::string_view file)
{
    std::string key;
    key.reserve(kSavePrefix.size() + slot.size() + 1u + file.size());
    key.append(kSavePrefix);
    key.append(slot);
    key.push_back('/');
    key.append(file);
    return key;
}

bool ParseRemoteKey(std::string_view key, std::string_view& outSlot, std::string_view& outFile)
{
    if (!key.starts_with(kSavePrefix))
        return false;
    const std::string_view rest = key.substr(kSavePrefix.size());
    const size_t slash = rest.find('/');
    if (slash == std::string_view::npos)
        return false;
    const std::string_view slot = rest.substr(0u, slash);
    const std::string_view file = rest.substr(slash + 1u);
    if (!IsValidSlot(slot) || !IsValidFile(file))
        return false;
    outSlot = slot;
    outFile = file;
    return true;
}

void* RemoteStorage(const SteamProviderState& state)
{
    const auto fn = state.Client.Table().RemoteStorageAccessor;
    return fn != nullptr ? fn() : nullptr;
}

void* UserStats(const SteamProviderState& state)
{
    const auto fn = state.Client.Table().UserStatsAccessor;
    return fn != nullptr ? fn() : nullptr;
}

void* Apps(const SteamProviderState& state)
{
    const auto fn = state.Client.Table().AppsAccessor;
    return fn != nullptr ? fn() : nullptr;
}

void* Friends(const SteamProviderState& state)
{
    const auto fn = state.Client.Table().FriendsAccessor;
    return fn != nullptr ? fn() : nullptr;
}

GE_PS_Result Steam_Initialize(const GE_PS_ConfigV1* config)
{
    const std::lock_guard<std::mutex> lock(StateMutex());
    SteamProviderState& state = State();
    if (state.Initialized)
        return GE_PS_AlreadyInitialized;
    if (config == nullptr || ToView(config->appName).empty())
        return GE_PS_InvalidArgument;

    uint32_t appId = state.TestAppId;
    if (appId == 0u)
    {
        if (const auto parsed = GameEngine::ParseUnsigned(ToView(config->appName)))
            appId = static_cast<uint32_t>(*parsed);
    }

    const bool ok = state.HasTestTable
                        ? state.Client.InitializeWithTableForTesting(state.TestTable, appId)
                        : state.Client.Initialize(appId);
    if (!ok)
        return GE_PS_ProviderError;

    if (void* stats = UserStats(state);
        stats != nullptr && state.Client.Table().UserStatsRequestCurrentStats != nullptr)
    {
        state.Client.Table().UserStatsRequestCurrentStats(stats);
    }

    state.AchievementCache.Clear();
    state.Initialized = true;
    return GE_PS_Ok;
}

void Steam_Shutdown(void)
{
    const std::lock_guard<std::mutex> lock(StateMutex());
    SteamProviderState& state = State();
    state.Client.Shutdown();
    state.AchievementCache.Clear();
    state.AccountIdBuffer.clear();
    state.AccountNameBuffer.clear();
    state.Initialized = false;
}

void Steam_Tick(void)
{
    const std::lock_guard<std::mutex> lock(StateMutex());
    SteamProviderState& state = State();
    if (state.Initialized)
        state.Client.PumpCallbacks();
}

void Steam_GetProviderInfo(GE_PS_ProviderInfoV1* outInfo)
{
    if (outInfo == nullptr)
        return;
    outInfo->name = ToStr(kProviderName);
    outInfo->version = ToStr(kProviderVersion);
}

uint32_t Steam_GetCapabilities(void)
{
    return GE_PS_Cap_Accounts | GE_PS_Cap_CloudSaves | GE_PS_Cap_Achievements |
           GE_PS_Cap_Entitlements | GE_PS_Cap_PlatformUI;
}

GE_PS_Result Steam_GetPrimaryAccount(GE_PS_AccountV1* outAccount)
{
    const std::lock_guard<std::mutex> lock(StateMutex());
    SteamProviderState& state = State();
    if (!state.Initialized)
        return GE_PS_NotInitialized;
    if (outAccount == nullptr)
        return GE_PS_InvalidArgument;

    const uint64_t steamId = state.Client.GetSteamId64();
    if (steamId == 0ull)
        return GE_PS_ProviderError;

    state.AccountIdBuffer = std::to_string(steamId);
    state.AccountNameBuffer = state.Client.GetPersonaName();
    outAccount->id = ToStr(state.AccountIdBuffer);
    outAccount->displayName = ToStr(state.AccountNameBuffer);
    outAccount->signedIn = state.Client.IsLoggedOn() ? 1 : 0;
    outAccount->guestOrOffline = 0;
    return GE_PS_Ok;
}

GE_PS_Result Steam_RequestSignIn(void)
{
    const std::lock_guard<std::mutex> lock(StateMutex());
    if (!State().Initialized)
        return GE_PS_NotInitialized;
    return GE_PS_Unsupported;
}

GE_PS_Result Steam_RequestSignOut(void)
{
    const std::lock_guard<std::mutex> lock(StateMutex());
    if (!State().Initialized)
        return GE_PS_NotInitialized;
    return GE_PS_Unsupported;
}

GE_PS_Result Steam_ListSlots(GE_PS_StringSinkFn sink, void* userData)
{
    const std::lock_guard<std::mutex> lock(StateMutex());
    SteamProviderState& state = State();
    if (!state.Initialized)
        return GE_PS_NotInitialized;
    void* rs = RemoteStorage(state);
    const Net::SteamApiTable& t = state.Client.Table();
    if (rs == nullptr || t.RemoteStorageGetFileCount == nullptr ||
        t.RemoteStorageGetFileNameAndSize == nullptr)
    {
        return GE_PS_Unsupported;
    }

    std::vector<std::string> slots;
    const int32_t count = t.RemoteStorageGetFileCount(rs);
    for (int32_t i = 0; i < count; ++i)
    {
        int32_t size = 0;
        const char* rawName = t.RemoteStorageGetFileNameAndSize(rs, i, &size);
        if (rawName == nullptr)
            continue;
        std::string_view slot;
        std::string_view file;
        if (ParseRemoteKey(rawName, slot, file))
        {
            if (std::find(slots.begin(), slots.end(), slot) == slots.end())
                slots.emplace_back(slot);
        }
    }
    for (const std::string& slot : slots)
        sink(ToStr(slot), userData);
    return GE_PS_Ok;
}

GE_PS_Result Steam_ListFiles(GE_PS_Str slotStr, GE_PS_StringSinkFn sink, void* userData)
{
    const std::lock_guard<std::mutex> lock(StateMutex());
    SteamProviderState& state = State();
    if (!state.Initialized)
        return GE_PS_NotInitialized;
    const std::string_view targetSlot = ToView(slotStr);
    if (!IsValidSlot(targetSlot))
        return GE_PS_InvalidArgument;
    void* rs = RemoteStorage(state);
    const Net::SteamApiTable& t = state.Client.Table();
    if (rs == nullptr || t.RemoteStorageGetFileCount == nullptr ||
        t.RemoteStorageGetFileNameAndSize == nullptr)
    {
        return GE_PS_Unsupported;
    }

    std::vector<std::string> files;
    const int32_t count = t.RemoteStorageGetFileCount(rs);
    for (int32_t i = 0; i < count; ++i)
    {
        int32_t size = 0;
        const char* rawName = t.RemoteStorageGetFileNameAndSize(rs, i, &size);
        if (rawName == nullptr)
            continue;
        std::string_view slot;
        std::string_view file;
        if (ParseRemoteKey(rawName, slot, file) && slot == targetSlot)
            files.emplace_back(file);
    }
    if (files.empty())
        return GE_PS_NotFound;
    for (const std::string& file : files)
        sink(ToStr(file), userData);
    return GE_PS_Ok;
}

GE_PS_Result Steam_ReadFile(GE_PS_Str slotStr, GE_PS_Str fileStr, GE_PS_BytesSinkFn sink,
                            void* userData)
{
    const std::lock_guard<std::mutex> lock(StateMutex());
    SteamProviderState& state = State();
    if (!state.Initialized)
        return GE_PS_NotInitialized;
    const std::string_view slot = ToView(slotStr);
    const std::string_view file = ToView(fileStr);
    if (!IsValidSlot(slot) || !IsValidFile(file))
        return GE_PS_InvalidArgument;
    void* rs = RemoteStorage(state);
    const Net::SteamApiTable& t = state.Client.Table();
    if (rs == nullptr || t.RemoteStorageFileExists == nullptr ||
        t.RemoteStorageGetFileSize == nullptr || t.RemoteStorageFileRead == nullptr)
    {
        return GE_PS_Unsupported;
    }

    const std::string key = MakeRemoteKey(slot, file);
    if (!t.RemoteStorageFileExists(rs, key.c_str()))
        return GE_PS_NotFound;

    const int32_t size = t.RemoteStorageGetFileSize(rs, key.c_str());
    if (size < 0)
        return GE_PS_IOError;
    std::vector<uint8_t> buf(static_cast<size_t>(size));
    if (size > 0 && t.RemoteStorageFileRead(rs, key.c_str(), buf.data(), size) != size)
        return GE_PS_IOError;
    sink(buf.data(), buf.size(), userData);
    return GE_PS_Ok;
}

GE_PS_Result Steam_WriteFile(GE_PS_Str slotStr, GE_PS_Str fileStr, const uint8_t* data,
                             uint64_t size)
{
    const std::lock_guard<std::mutex> lock(StateMutex());
    SteamProviderState& state = State();
    if (!state.Initialized)
        return GE_PS_NotInitialized;
    const std::string_view slot = ToView(slotStr);
    const std::string_view file = ToView(fileStr);
    if (!IsValidSlot(slot) || !IsValidFile(file))
        return GE_PS_InvalidArgument;
    if (size > Limits::kMaxSaveFileBytes)
        return GE_PS_FileTooLarge;
    if (data == nullptr && size > 0u)
        return GE_PS_InvalidArgument;
    void* rs = RemoteStorage(state);
    const Net::SteamApiTable& t = state.Client.Table();
    if (rs == nullptr || t.RemoteStorageFileWrite == nullptr)
        return GE_PS_Unsupported;

    const std::string key = MakeRemoteKey(slot, file);
    if (!t.RemoteStorageFileWrite(rs, key.c_str(), data, static_cast<int32_t>(size)))
        return GE_PS_IOError;
    return GE_PS_Ok;
}

GE_PS_Result Steam_DeleteFile(GE_PS_Str slotStr, GE_PS_Str fileStr)
{
    const std::lock_guard<std::mutex> lock(StateMutex());
    SteamProviderState& state = State();
    if (!state.Initialized)
        return GE_PS_NotInitialized;
    const std::string_view slot = ToView(slotStr);
    const std::string_view file = ToView(fileStr);
    if (!IsValidSlot(slot) || !IsValidFile(file))
        return GE_PS_InvalidArgument;
    void* rs = RemoteStorage(state);
    const Net::SteamApiTable& t = state.Client.Table();
    if (rs == nullptr || t.RemoteStorageFileExists == nullptr ||
        t.RemoteStorageFileDelete == nullptr)
    {
        return GE_PS_Unsupported;
    }

    const std::string key = MakeRemoteKey(slot, file);
    if (!t.RemoteStorageFileExists(rs, key.c_str()))
        return GE_PS_NotFound;
    return t.RemoteStorageFileDelete(rs, key.c_str()) ? GE_PS_Ok : GE_PS_IOError;
}

GE_PS_Result Steam_Commit(GE_PS_Str slotStr)
{
    const std::lock_guard<std::mutex> lock(StateMutex());
    if (!State().Initialized)
        return GE_PS_NotInitialized;
    if (!IsValidSlot(ToView(slotStr)))
        return GE_PS_InvalidArgument;
    return GE_PS_Ok;
}

GE_PS_Result Steam_DeleteSlot(GE_PS_Str slotStr)
{
    const std::lock_guard<std::mutex> lock(StateMutex());
    SteamProviderState& state = State();
    if (!state.Initialized)
        return GE_PS_NotInitialized;
    const std::string_view targetSlot = ToView(slotStr);
    if (!IsValidSlot(targetSlot))
        return GE_PS_InvalidArgument;
    void* rs = RemoteStorage(state);
    const Net::SteamApiTable& t = state.Client.Table();
    if (rs == nullptr || t.RemoteStorageGetFileCount == nullptr ||
        t.RemoteStorageGetFileNameAndSize == nullptr || t.RemoteStorageFileDelete == nullptr)
    {
        return GE_PS_Unsupported;
    }

    std::vector<std::string> keys;
    const int32_t count = t.RemoteStorageGetFileCount(rs);
    for (int32_t i = 0; i < count; ++i)
    {
        int32_t size = 0;
        const char* rawName = t.RemoteStorageGetFileNameAndSize(rs, i, &size);
        if (rawName == nullptr)
            continue;
        std::string_view slot;
        std::string_view file;
        if (ParseRemoteKey(rawName, slot, file) && slot == targetSlot)
            keys.emplace_back(rawName);
    }
    if (keys.empty())
        return GE_PS_NotFound;
    for (const std::string& key : keys)
    {
        if (!t.RemoteStorageFileDelete(rs, key.c_str()))
            return GE_PS_IOError;
    }
    return GE_PS_Ok;
}

GE_PS_Result Steam_GetFileInfo(GE_PS_Str slotStr, GE_PS_Str fileStr, GE_PS_FileInfoV1* outInfo)
{
    const std::lock_guard<std::mutex> lock(StateMutex());
    SteamProviderState& state = State();
    if (!state.Initialized)
        return GE_PS_NotInitialized;
    const std::string_view slot = ToView(slotStr);
    const std::string_view file = ToView(fileStr);
    if (outInfo == nullptr || !IsValidSlot(slot) || !IsValidFile(file))
        return GE_PS_InvalidArgument;
    void* rs = RemoteStorage(state);
    const Net::SteamApiTable& t = state.Client.Table();
    if (rs == nullptr || t.RemoteStorageFileExists == nullptr ||
        t.RemoteStorageGetFileSize == nullptr)
    {
        return GE_PS_Unsupported;
    }

    const std::string key = MakeRemoteKey(slot, file);
    if (!t.RemoteStorageFileExists(rs, key.c_str()))
        return GE_PS_NotFound;

    const int32_t size = t.RemoteStorageGetFileSize(rs, key.c_str());
    const int64_t tsSec = t.RemoteStorageGetFileTimestamp != nullptr
                              ? t.RemoteStorageGetFileTimestamp(rs, key.c_str())
                              : 0;
    outInfo->sizeBytes = static_cast<uint64_t>(std::max<int32_t>(0, size));
    outInfo->lastWriteUnixMs = tsSec * 1000LL;
    return GE_PS_Ok;
}

GE_PS_Result Steam_UnlockAchievement(GE_PS_Str idStr)
{
    const std::lock_guard<std::mutex> lock(StateMutex());
    SteamProviderState& state = State();
    if (!state.Initialized)
        return GE_PS_NotInitialized;
    const std::string_view idView = ToView(idStr);
    if (idView.empty())
        return GE_PS_InvalidArgument;
    void* stats = UserStats(state);
    const Net::SteamApiTable& t = state.Client.Table();
    if (stats == nullptr || t.UserStatsSetAchievement == nullptr ||
        t.UserStatsStoreStats == nullptr)
    {
        return GE_PS_Unsupported;
    }

    const std::string id(idView);
    if (!t.UserStatsSetAchievement(stats, id.c_str()) || !t.UserStatsStoreStats(stats))
        return GE_PS_IOError;
    GE_PS_AchievementStateV1& cached = state.AchievementCache.GetOrInsert(id);
    cached.unlocked = 1;
    if (cached.target > 0u)
        cached.current = cached.target;
    return GE_PS_Ok;
}

GE_PS_Result Steam_SetAchievementProgress(GE_PS_Str idStr, uint32_t current, uint32_t target)
{
    const std::lock_guard<std::mutex> lock(StateMutex());
    SteamProviderState& state = State();
    if (!state.Initialized)
        return GE_PS_NotInitialized;
    const std::string_view idView = ToView(idStr);
    if (idView.empty() || target == 0u)
        return GE_PS_InvalidArgument;
    void* stats = UserStats(state);
    const Net::SteamApiTable& t = state.Client.Table();
    if (stats == nullptr || t.UserStatsIndicateAchievementProgress == nullptr ||
        t.UserStatsStoreStats == nullptr)
    {
        return GE_PS_Unsupported;
    }

    const std::string id(idView);
    if (!t.UserStatsIndicateAchievementProgress(stats, id.c_str(), current, target))
        return GE_PS_IOError;
    if (current >= target && t.UserStatsSetAchievement != nullptr)
        t.UserStatsSetAchievement(stats, id.c_str());
    if (!t.UserStatsStoreStats(stats))
        return GE_PS_IOError;

    GE_PS_AchievementStateV1& cached = state.AchievementCache.GetOrInsert(id);
    cached.current = current;
    cached.target = target;
    if (current >= target)
        cached.unlocked = 1;
    return GE_PS_Ok;
}

GE_PS_Result Steam_GetAchievementState(GE_PS_Str idStr, GE_PS_AchievementStateV1* outState)
{
    const std::lock_guard<std::mutex> lock(StateMutex());
    SteamProviderState& state = State();
    if (!state.Initialized)
        return GE_PS_NotInitialized;
    const std::string_view idView = ToView(idStr);
    if (idView.empty() || outState == nullptr)
        return GE_PS_InvalidArgument;
    void* stats = UserStats(state);
    const Net::SteamApiTable& t = state.Client.Table();
    if (stats == nullptr || t.UserStatsGetAchievement == nullptr)
        return GE_PS_Unsupported;

    const std::string id(idView);
    bool achieved = false;
    if (!t.UserStatsGetAchievement(stats, id.c_str(), &achieved))
    {
        *outState = GE_PS_AchievementStateV1{};
        return GE_PS_Ok;
    }
    const GE_PS_AchievementStateV1* cached = state.AchievementCache.Find(id);
    *outState = cached != nullptr ? *cached : GE_PS_AchievementStateV1{};
    outState->unlocked = achieved ? 1 : 0;
    return GE_PS_Ok;
}

GE_PS_Result Steam_HasEntitlement(GE_PS_Str idStr, int32_t* outHas)
{
    const std::lock_guard<std::mutex> lock(StateMutex());
    SteamProviderState& state = State();
    if (!state.Initialized)
        return GE_PS_NotInitialized;
    if (outHas == nullptr)
        return GE_PS_InvalidArgument;
    void* apps = Apps(state);
    const Net::SteamApiTable& t = state.Client.Table();
    if (apps == nullptr || t.AppsBIsDlcInstalled == nullptr)
        return GE_PS_Unsupported;

    *outHas = 0;
    const auto parsed = GameEngine::ParseUnsigned(ToView(idStr));
    if (!parsed || *parsed > std::numeric_limits<uint32_t>::max())
        return GE_PS_InvalidArgument;
    const uint32_t appId = static_cast<uint32_t>(*parsed);
    bool owned = t.AppsBIsDlcInstalled(apps, appId);
    if (!owned && t.AppsBIsSubscribedApp != nullptr && appId == state.Client.GetAppId())
        owned = t.AppsBIsSubscribedApp(apps, appId);
    *outHas = owned ? 1 : 0;
    return GE_PS_Ok;
}

GE_PS_Result Steam_ListEntitlements(GE_PS_StringSinkFn sink, void* userData)
{
    const std::lock_guard<std::mutex> lock(StateMutex());
    SteamProviderState& state = State();
    if (!state.Initialized)
        return GE_PS_NotInitialized;
    void* apps = Apps(state);
    const Net::SteamApiTable& t = state.Client.Table();
    if (apps == nullptr || t.AppsGetDLCCount == nullptr || t.AppsGetDLCDataByIndex == nullptr ||
        t.AppsBIsDlcInstalled == nullptr)
    {
        return GE_PS_Unsupported;
    }

    const int32_t dlcCount = t.AppsGetDLCCount(apps);
    for (int32_t i = 0; i < dlcCount; ++i)
    {
        uint32_t dlcId = 0;
        bool available = false;
        char nameBuf[128]{};
        if (t.AppsGetDLCDataByIndex(apps, i, &dlcId, &available, nameBuf, sizeof(nameBuf)) &&
            t.AppsBIsDlcInstalled(apps, dlcId))
        {
            const std::string idText = std::to_string(dlcId);
            sink(ToStr(idText), userData);
        }
    }
    return GE_PS_Ok;
}

GE_PS_Result Steam_ShowAchievements(void)
{
    const std::lock_guard<std::mutex> lock(StateMutex());
    SteamProviderState& state = State();
    if (!state.Initialized)
        return GE_PS_NotInitialized;
    void* friends = Friends(state);
    if (friends == nullptr || state.Client.Table().FriendsActivateGameOverlay == nullptr)
        return GE_PS_Unsupported;
    state.Client.Table().FriendsActivateGameOverlay(friends, "Achievements");
    return GE_PS_Ok;
}

GE_PS_Result Steam_ShowAccountPicker(void)
{
    const std::lock_guard<std::mutex> lock(StateMutex());
    SteamProviderState& state = State();
    if (!state.Initialized)
        return GE_PS_NotInitialized;
    void* friends = Friends(state);
    if (friends == nullptr || state.Client.Table().FriendsActivateGameOverlay == nullptr)
        return GE_PS_Unsupported;
    state.Client.Table().FriendsActivateGameOverlay(friends, "Friends");
    return GE_PS_Ok;
}

GE_PS_Result Steam_ShowStorePage(GE_PS_Str productId)
{
    const std::lock_guard<std::mutex> lock(StateMutex());
    SteamProviderState& state = State();
    if (!state.Initialized)
        return GE_PS_NotInitialized;
    void* friends = Friends(state);
    if (friends == nullptr || state.Client.Table().FriendsActivateGameOverlayToStore == nullptr)
        return GE_PS_Unsupported;
    uint32_t appId = state.Client.GetAppId();
    const std::string_view pid = ToView(productId);
    if (!pid.empty())
    {
        const auto parsed = GameEngine::ParseUnsigned(pid);
        if (!parsed || *parsed > std::numeric_limits<uint32_t>::max())
            return GE_PS_InvalidArgument;
        appId = static_cast<uint32_t>(*parsed);
    }
    state.Client.Table().FriendsActivateGameOverlayToStore(friends, appId, 0);
    return GE_PS_Ok;
}

const GE_PlatformProviderV1 kSteamProviderTable = {
    /*abiMajor*/ 1,
    /*abiMinor*/ 1,
    /*sizeBytes*/ sizeof(GE_PlatformProviderV1),
    &Steam_Initialize,
    &Steam_Shutdown,
    &Steam_Tick,
    &Steam_GetProviderInfo,
    &Steam_GetCapabilities,
    &Steam_GetPrimaryAccount,
    &Steam_RequestSignIn,
    &Steam_RequestSignOut,
    &Steam_ListSlots,
    &Steam_ListFiles,
    &Steam_ReadFile,
    &Steam_WriteFile,
    &Steam_DeleteFile,
    &Steam_Commit,
    &Steam_UnlockAchievement,
    &Steam_SetAchievementProgress,
    &Steam_GetAchievementState,
    &Steam_HasEntitlement,
    &Steam_ListEntitlements,
    &Steam_ShowAchievements,
    &Steam_ShowAccountPicker,
    &Steam_ShowStorePage,
    &Steam_DeleteSlot,
    &Steam_GetFileInfo,
};

} // namespace

namespace GameEngine::PlatformProviders
{

void SetSteamProviderTestTable(const Networking::SteamApiTable* table, uint32_t appId)
{
    const std::lock_guard<std::mutex> lock(StateMutex());
    SteamProviderState& state = State();
    if (table != nullptr)
    {
        state.HasTestTable = true;
        state.TestTable = *table;
        state.TestAppId = appId;
    }
    else
    {
        state.HasTestTable = false;
        state.TestTable = Networking::SteamApiTable{};
        state.TestAppId = 0u;
    }
}

} // namespace GameEngine::PlatformProviders

extern "C" const GE_PlatformProviderV1* GE_GetSteamPlatformProviderV1(void)
{
    return &kSteamProviderTable;
}

#ifdef GE_STEAM_PROVIDER_IS_PRIMARY
extern "C" const GE_PlatformProviderV1* GE_GetPlatformProviderV1(void)
{
    return &kSteamProviderTable;
}
#endif
