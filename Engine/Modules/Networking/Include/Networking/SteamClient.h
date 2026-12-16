// Dynamic Steamworks client adapted from Falcon (MIT, Copyright (c) 2026 Tebarem,
// https://github.com/Tebarem/falcon).

#pragma once

#include "Networking/SteamApiTable.h"
#include "Types/Types.h"

#include <filesystem>
#include <functional>
#include <string>
#include <string_view>
#include <vector>

namespace GameEngine::Networking
{

struct SteamCallbackEvent
{
    int32 CallbackId = 0;
    std::vector<uint8> Payload;
};

using SteamCallbackListener = std::function<void(const SteamCallbackEvent&)>;

// Dynamic Steamworks client wrapper loading libsteam_api at runtime via
// dlopen/LoadLibrary and dispatching SteamAPI_ManualDispatch callbacks.
class SteamClient
{
  public:
    SteamClient() = default;
    ~SteamClient();

    SteamClient(const SteamClient&) = delete;
    SteamClient& operator=(const SteamClient&) = delete;

    bool Initialize(uint32 appId = 0, const std::filesystem::path& libraryOverride = {});
    bool InitializeWithTableForTesting(const SteamApiTable& table, uint32 appId = 0);
    void Shutdown();

    bool IsInitialized() const { return m_Initialized; }
    uint32 GetAppId() const { return m_AppId; }
    const std::string& GetLastError() const { return m_LastError; }

    void PumpCallbacks();
    void RegisterCallbackListener(int32 callbackId, SteamCallbackListener listener);
    void ClearCallbackListeners();

    const SteamApiTable& Table() const { return m_Table; }

    uint64 GetSteamId64() const;
    std::string GetPersonaName() const;
    bool IsLoggedOn() const;

    static const char* DefaultLibraryName();

  private:
    bool FinishInit(uint32 appId);

    void* m_LibraryHandle = nullptr;
    bool m_OwnsLibrary = false;
    bool m_Initialized = false;
    uint32 m_AppId = 0;
    SteamPipe m_Pipe = 0;
    SteamApiTable m_Table{};
    std::string m_LastError;
    std::vector<std::pair<int32, SteamCallbackListener>> m_Listeners;
};

} // namespace GameEngine::Networking
