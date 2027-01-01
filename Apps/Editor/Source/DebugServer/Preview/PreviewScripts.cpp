#include "DebugServer/Preview/PreviewScripts.h"

#if GE_ENABLE_SCRIPTING
#include "Core/Engine.h"
#include "Scripting/CoreCLRHost.h"
#include "Scripting/PathResolver.h"
#include "Scripting/ScriptManager.h"
#endif

#include <nlohmann/json.hpp>

#include <filesystem>
#include <memory>

namespace GameEngine::Editor
{
namespace
{
nlohmann::json UnavailableScripts()
{
    return {{"version", 1}, {"available", false}, {"systems", nlohmann::json::array()}, {"skipped", 0}};
}

#if GE_ENABLE_SCRIPTING
// Shared with GameEngine.Editor.Managed.PreviewScripts. An on-demand command
// avoids registering a callback or collecting any script data on normal ticks.
constexpr int kMaxEnvelopeBytes = 1024 * 1024;

bool ResolvePreviewMethod(const char* method, void*& address, std::string& error)
{
    auto& scripts = EngineCore::GetInstance().GetScriptManager();
    auto& host = scripts.GetCLRHost();
    address = nullptr;
    if (!host.IsInitialized())
        return true;
    if (scripts.IsHotReloadCriticalSection())
    {
        error = "Wait for the script reload to finish before switching versions.";
        return false;
    }

    const auto path = ScriptingPaths::ResolveEngineManagedDirectory() / "GameEngine.Editor.Managed.dll";
    std::error_code ec;
    if (std::filesystem::exists(path, ec))
        address = host.GetManagedFunction(path.string(),
            "GameEngine.Editor.Managed.PreviewScripts, GameEngine.Editor.Managed", method);
    if (!address)
    {
        error = "The running editor lacks the managed preview state API.";
        return false;
    }
    return true;
}
#endif
} // namespace

bool CapturePreviewScripts(nlohmann::json& state, std::string& error)
{
#if GE_ENABLE_SCRIPTING
    void* address = nullptr;
    if (!ResolvePreviewMethod("Capture", address, error))
        return false;
    if (address)
    {
        using Capture = int (GE_CDECL*)(char*, int);
        auto bytes = std::make_unique_for_overwrite<char[]>(kMaxEnvelopeBytes);
        const int length = reinterpret_cast<Capture>(address)(bytes.get(), kMaxEnvelopeBytes);
        if (length <= 0 || length > kMaxEnvelopeBytes)
        {
            error = "Could not capture preview state from the running game systems.";
            return false;
        }
        auto result = nlohmann::json::parse(bytes.get(), bytes.get() + length, nullptr, false);
        if (!result.is_object() || !result.contains("systems") || !result.at("systems").is_array() ||
            !result.contains("skipped") || !result.at("skipped").is_number_unsigned())
        {
            error = "The managed editor returned an invalid game system record.";
            return false;
        }
        state = std::move(result);
        return true;
    }
#endif
    state = UnavailableScripts();
    return true;
}

bool RestorePreviewScripts(const nlohmann::json& state, std::string& error)
{
#if GE_ENABLE_SCRIPTING
    void* address = nullptr;
    if (!ResolvePreviewMethod("Restore", address, error))
        return false;
    if (address)
    {
        const std::string bytes = state.dump();
        using Restore = int (GE_CDECL*)(const char*, int);
        if (bytes.size() > kMaxEnvelopeBytes ||
            reinterpret_cast<Restore>(address)(bytes.data(), static_cast<int>(bytes.size())) != 0)
        {
            error = "Preview game systems changed or rejected the saved state.";
            return false;
        }
        return true;
    }
#endif
    if (state != UnavailableScripts())
    {
        error = "The preview has no managed runtime for this game system state.";
        return false;
    }
    return true;
}
} // namespace GameEngine::Editor
