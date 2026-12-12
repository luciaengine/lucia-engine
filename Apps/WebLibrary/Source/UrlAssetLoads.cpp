#include "UrlAssetLoads.h"

#include "Platform/BrowserFetch.h"

#include "Assets/AssetManager.h"
#include "Core/Engine.h"
#include "Types/Fnv1a.h"

#include <cstdlib>
#include <filesystem>
#include <format>
#include <mutex>
#include <optional>
#include <string_view>

namespace GameEngine::WebLibrary
{

// The asset manager's answer, written by its completion callback and read by Advance.
struct UrlAssetLoads::LoadResult
{
    std::mutex Mutex;
    std::optional<Result<SharedPtr<Asset>, AssetError>> Value;
};

namespace
{

// Under the asset root: every URL's file lands in its own folder, named by the URL's hash.
constexpr std::string_view kUrlAssetFolder = "Web";

// The last path segment of the URL, without its query or fragment; empty when it has no
// extension, which the asset manager needs to pick the loader. A blob: URL (a file the page
// opened or had dropped on it) has no name in its path, so it carries the name as its fragment:
// blob:https://host/<uuid>#model.glb.
std::string FileNameOf(const std::string& url)
{
    std::string_view path = url;
    if (path.starts_with("blob:"))
    {
        const size_t fragment = path.find('#');
        path = fragment == std::string_view::npos ? std::string_view{} : path.substr(fragment + 1);
    }
    else if (const size_t end = path.find_first_of("?#"); end != std::string_view::npos)
    {
        path = path.substr(0, end);
    }
    const size_t slash = path.find_last_of('/');
    std::string_view name = slash == std::string_view::npos ? path : path.substr(slash + 1);
    if (name.find('.') == std::string_view::npos || name.back() == '.')
        return {};
    std::string sanitized(name);
    for (char& c : sanitized)
    {
        const bool allowed = (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') ||
                             c == '.' || c == '-' || c == '_';
        if (!allowed)
            c = '_';
    }
    return sanitized;
}

std::filesystem::path AssetPathFor(const std::string& url, const std::string& fileName)
{
    const uint64_t hash = Hashing::Fnv1a64(url.data(), url.size());
    return std::filesystem::path(kUrlAssetFolder) / std::format("{:016x}", hash) / fileName;
}

} // namespace

UrlAssetLoads::~UrlAssetLoads()
{
    Clear();
}

uint32_t UrlAssetLoads::Start(const std::string& url, std::string& outError)
{
    // A blob: URL is absolute without a "://" when its origin is opaque (blob:nodedata:<uuid>).
    if (url.find("://") == std::string::npos && !url.starts_with("blob:"))
    {
        outError = std::format("ge_load_asset needs an absolute URL; '{}' is not one.", url);
        return 0;
    }
    if (FileNameOf(url).empty())
    {
        outError = std::format("ge_load_asset: the URL '{}' must end in a file name with its extension "
                               "(for example model.glb), which picks the loader; a blob: URL carries the "
                               "file's name after '#' (blob:...#model.glb).",
                               url);
        return 0;
    }
    // The file is written once and loaded once: writing it again would replace the bytes under
    // an asset whose textures live materials bind.
    if (const auto known = m_HandleByUrl.find(url); known != m_HandleByUrl.end())
    {
        const auto it = m_Loads.find(known->second);
        if (it != m_Loads.end() && it->second.Status != UrlAssetStatus::Failed)
            return known->second;
    }
    const uint32_t handle = m_NextHandle++;
    m_HandleByUrl[url] = handle;
    Load& load = m_Loads[handle];
    load.Url = url;
    load.FetchId = Platform::Web::StartBrowserFetch(url.c_str());
    return handle;
}

bool UrlAssetLoads::TryGetStatus(uint32_t handle, UrlAssetStatus& outStatus, std::string& outFailure) const
{
    const auto it = m_Loads.find(handle);
    if (it == m_Loads.end())
        return false;
    outStatus = it->second.Status;
    outFailure = it->second.Failure;
    return true;
}

SharedPtr<Asset> UrlAssetLoads::GetAsset(uint32_t handle, GUID& outGuid) const
{
    const auto it = m_Loads.find(handle);
    if (it == m_Loads.end() || it->second.Status != UrlAssetStatus::Ready)
        return nullptr;
    outGuid = it->second.AssetGuid;
    return it->second.LoadedAsset;
}

void UrlAssetLoads::Advance()
{
    for (auto& [handle, load] : m_Loads)
    {
        if (load.Status != UrlAssetStatus::Loading)
            continue;
        if (load.FetchId != 0)
            AdvanceFetch(load);
        if (load.Status == UrlAssetStatus::Loading && load.Result)
            AdvanceAssetLoad(load);
    }
}

void UrlAssetLoads::Clear()
{
    for (auto& [handle, load] : m_Loads)
    {
        if (load.FetchId != 0)
            Platform::Web::DropBrowserFetch(load.FetchId);
    }
    m_Loads.clear();
    m_HandleByUrl.clear();
}

void UrlAssetLoads::AdvanceFetch(Load& load)
{
    uint8_t* data = nullptr;
    int32_t size = 0;
    const Platform::Web::BrowserFetchState state = Platform::Web::PollBrowserFetch(load.FetchId, &data, &size);
    if (state == Platform::Web::BrowserFetchState::Running)
        return;
    load.FetchId = 0;
    if (state == Platform::Web::BrowserFetchState::Failed)
    {
        load.Status = UrlAssetStatus::Failed;
        load.Failure = size > 0
                           ? std::format("could not fetch '{}': HTTP {}.", load.Url, size)
                           : std::format("could not fetch '{}': the request failed (a file on another origin "
                                         "loads only when its host sends CORS headers).",
                                         load.Url);
        return;
    }

    auto& engine = EngineCore::GetInstance();
    const std::filesystem::path relative = AssetPathFor(load.Url, FileNameOf(load.Url));
    const bool written = Platform::Web::WriteFileBytes(engine.GetResolvedAssetRoot() / relative, data, static_cast<size_t>(size));
    std::free(data);
    if (!written)
    {
        load.Status = UrlAssetStatus::Failed;
        load.Failure = std::format("could not store '{}' in the module's memory file system.", load.Url);
        return;
    }

    auto result = std::make_shared<LoadResult>();
    load.Result = result;
    AssetLoadHandle handle = engine.GetAssetManager().LoadAsset(
        relative,
        [result](Result<SharedPtr<Asset>, AssetError> outcome)
        {
            std::lock_guard<std::mutex> lock(result->Mutex);
            result->Value.emplace(std::move(outcome));
        });
    load.AssetGuid = handle.AssetGuid;
}

void UrlAssetLoads::AdvanceAssetLoad(Load& load)
{
    std::optional<Result<SharedPtr<Asset>, AssetError>> outcome;
    {
        std::lock_guard<std::mutex> lock(load.Result->Mutex);
        outcome.swap(load.Result->Value);
    }
    if (!outcome)
        return;
    load.Result.reset();
    if (outcome->IsOk() && outcome->Value())
    {
        load.LoadedAsset = outcome->Value();
        load.Status = UrlAssetStatus::Ready;
        return;
    }
    load.Status = UrlAssetStatus::Failed;
    load.Failure = std::format("the engine could not load '{}' ({}); the browser console has the engine's log.",
                               load.Url, outcome->IsOk() ? "no asset" : ToString(outcome->Error()));
}

} // namespace GameEngine::WebLibrary
