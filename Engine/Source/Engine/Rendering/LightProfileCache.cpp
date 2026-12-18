#include "Engine/Rendering/LightProfileCache.h"

#include "Assets/AssetManager.h"
#include "Assets/AssetRegistry.h"
#include "Core/Engine.h"
#include "Logger/Logger.h"

#include <algorithm>
#include <chrono>
#include <filesystem>
#include <mutex>
#include <string>
#include <vector>

namespace GameEngine::Engine::Renderer
{
namespace
{
struct ProjectLightProfileCache
{
    std::mutex Mutex;
    std::shared_ptr<const Components::LightProfileLibrary> Library = std::make_shared<Components::LightProfileLibrary>();
    std::string Signature;
    std::chrono::steady_clock::time_point LastCheck{};
    bool Checked = false;
};

ProjectLightProfileCache& Cache()
{
    static ProjectLightProfileCache cache;
    return cache;
}

std::string DirectorySignature(const std::filesystem::path& directory)
{
    std::error_code error;
    if (directory.empty() || !std::filesystem::is_directory(directory, error))
        return {};
    std::string signature = directory.string();
    std::vector<std::filesystem::path> files;
    for (const auto& entry : std::filesystem::directory_iterator(directory, error))
    {
        if (error)
            break;
        std::error_code entryError;
        if (entry.is_regular_file(entryError) && !entryError)
            files.push_back(entry.path());
    }
    std::sort(files.begin(), files.end(), [](const auto& a, const auto& b) {
        return a.filename().string() < b.filename().string();
    });
    for (const auto& file : files)
    {
        std::error_code timeError;
        const auto time = std::filesystem::last_write_time(file, timeError);
        const auto size = std::filesystem::file_size(file, timeError);
        signature += "|" + file.filename().string() + ":" + std::to_string(size) + ":" +
                     std::to_string(static_cast<long long>(time.time_since_epoch().count()));
    }
    return signature;
}

void RefreshLocked(ProjectLightProfileCache& cache)
{
    auto* assetManager = EngineCore::GetInstance().TryGetAssetManager();
    std::filesystem::path directory;
    if (assetManager)
    {
        const std::filesystem::path root = assetManager->GetSourceRoot(kAssetSourceAliasProject);
        if (!root.empty())
            directory = root / "LightProfiles";
    }
    const std::string signature = DirectorySignature(directory);
    if (signature == cache.Signature)
        return;
    cache.Signature = signature;
    auto library = std::make_shared<Components::LightProfileLibrary>();
    if (signature.empty())
    {
        cache.Library = std::move(library);
        return;
    }

    std::vector<std::string> warnings;
    const size_t loaded = library->LoadDirectory(directory, &warnings);
    cache.Library = std::move(library);
    for (const std::string& warning : warnings)
        Logger::Log::Warning("Light profiles: {}", warning);
    if (loaded > 0u)
        Logger::Log::Info("Light profiles: loaded {} IES profile(s) from {}", loaded, directory.string());
    else
        Logger::Log::Warning("Light profiles: no valid IES profiles loaded from {}", directory.string());
}
} // namespace

std::shared_ptr<const Components::LightProfileLibrary> LightProfileCache::Snapshot()
{
    auto& cache = Cache();
    std::lock_guard<std::mutex> lock(cache.Mutex);
    const auto now = std::chrono::steady_clock::now();
    if (!cache.Checked || now - cache.LastCheck >= std::chrono::milliseconds(500))
    {
        cache.Checked = true;
        cache.LastCheck = now;
        RefreshLocked(cache);
    }
    return cache.Library;
}

} // namespace GameEngine::Engine::Renderer
