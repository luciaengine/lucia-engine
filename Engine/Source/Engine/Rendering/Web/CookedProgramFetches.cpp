#include "Engine/Rendering/Web/CookedProgramFetches.h"

#include "Logger/Logger.h"
#include "Platform/BrowserFetch.h"

#include <atomic>
#include <format>
#include <utility>

#include <emscripten/emscripten.h>

namespace GameEngine::Engine::Renderer
{

namespace
{

std::atomic<CookedProgramFetches*> g_Installed{nullptr};

EM_JS_DEPS(CookedProgramFetches, "$lengthBytesUTF8,$stringToUTF8");

// The UTF-8 byte count of the absolute URL of `name` beside the engine module's glue.
EM_JS(int32_t, LocatedUrlLength, (const char* name), {
    return lengthBytesUTF8(locateFile(UTF8ToString(name)));
});

// Writes that URL and its terminator into `destination`, `capacity` bytes.
EM_JS(void, WriteLocatedUrl, (const char* name, char* destination, int32_t capacity), {
    stringToUTF8(locateFile(UTF8ToString(name)), destination, capacity);
});

std::string LocateBesideModule(const std::string& name)
{
    const int32_t length = LocatedUrlLength(name.c_str());
    std::string url(static_cast<size_t>(length) + 1, '\0');
    WriteLocatedUrl(name.c_str(), url.data(), length + 1);
    url.resize(static_cast<size_t>(length));
    return url;
}

} // namespace

CookedProgramFetches::CookedProgramFetches(std::string programFolder)
    : m_ProgramFolder(std::move(programFolder))
{
}

CookedProgramFetches::~CookedProgramFetches()
{
    if (!m_Installed)
        return;
    Rendering::ShaderCompileService::SetCookedProgramFetcher(nullptr);
    g_Installed.store(nullptr, std::memory_order_release);
    for (const Fetch& fetch : m_Fetching)
        Platform::Web::DropBrowserFetch(fetch.FetchId);
}

void CookedProgramFetches::Install()
{
    g_Installed.store(this, std::memory_order_release);
    Rendering::ShaderCompileService::SetCookedProgramFetcher(&CookedProgramFetches::Request);
    m_Installed = true;
}

Rendering::CookedProgramFetch CookedProgramFetches::Request(std::string_view key,
                                                            const std::filesystem::path& destination)
{
    CookedProgramFetches* fetches = g_Installed.load(std::memory_order_acquire);
    if (!fetches)
        return Rendering::CookedProgramFetch::Unavailable;
    std::lock_guard lock(fetches->m_Mutex);
    return fetches->RequestLocked(key, destination);
}

Rendering::CookedProgramFetch CookedProgramFetches::RequestLocked(std::string_view key,
                                                                  const std::filesystem::path& destination)
{
    std::string name(key);
    if (m_Unavailable.Contains(name))
        return Rendering::CookedProgramFetch::Unavailable;
    if (m_Pending.Insert(name))
        m_Requested.push_back({std::move(name), destination, 0});
    return Rendering::CookedProgramFetch::Pending;
}

void CookedProgramFetches::Advance()
{
    std::vector<Fetch> requested;
    {
        std::lock_guard lock(m_Mutex);
        requested.swap(m_Requested);
    }
    for (Fetch& fetch : requested)
    {
        const std::string file = std::format("{}/{}.shaderpkg", m_ProgramFolder, fetch.Key);
        fetch.FetchId = Platform::Web::StartBrowserFetch(LocateBesideModule(file).c_str());
        m_Fetching.push_back(std::move(fetch));
    }

    for (size_t index = 0; index < m_Fetching.size();)
    {
        Fetch& fetch = m_Fetching[index];
        const Platform::Web::BrowserFetchResult fetched = Platform::Web::PollBrowserFetch(fetch.FetchId);
        if (fetched.State == Platform::Web::BrowserFetchState::Running)
        {
            ++index;
            continue;
        }
        bool arrived = false;
        if (fetched.State == Platform::Web::BrowserFetchState::Arrived)
        {
            arrived = Platform::Web::WriteFileBytes(fetch.Destination, fetched.Bytes.data(), fetched.Bytes.size());
            if (!arrived)
                Logger::Log::Error("Could not write the cooked shader program {} to {}.", fetch.Key,
                                   fetch.Destination.generic_string());
        }
        else
        {
            Logger::Log::Error("Could not fetch the cooked shader program {}/{}.shaderpkg from beside the engine "
                               "module: {}. Serve the {} folder with the module.",
                               m_ProgramFolder, fetch.Key,
                               fetched.Status > 0 ? std::format("HTTP {}", fetched.Status) : std::string("the request failed"),
                               m_ProgramFolder);
        }
        Settle(fetch, arrived);
        m_Fetching[index] = std::move(m_Fetching.back());
        m_Fetching.pop_back();
    }
}

void CookedProgramFetches::Settle(Fetch& fetch, bool arrived)
{
    {
        std::lock_guard lock(m_Mutex);
        m_Pending.Erase(fetch.Key);
        if (!arrived)
            m_Unavailable.Insert(fetch.Key);
    }
    Rendering::ShaderCompileService::OnCookedProgramFetchSettled();
}

} // namespace GameEngine::Engine::Renderer
