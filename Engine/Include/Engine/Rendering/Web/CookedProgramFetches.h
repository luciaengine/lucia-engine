#pragma once

#include "Rendering/Materials/Shader/ShaderCompileService.h"

#include <cstdint>
#include <filesystem>
#include <mutex>
#include <string>
#include <string_view>
#include <unordered_set>
#include <vector>

namespace GameEngine::Engine::Renderer
{

/// The cooked shader programs a web build fetches when a material first needs one. The shipped
/// packs hold none: each program is its own file, `<program folder>/<key>.shaderpkg` beside the
/// engine module, which the browser's HTTP cache keeps. While installed, a cache miss of the shader
/// compile service asks this table for the program (from any thread); Advance, on the main
/// thread, starts the fetches, writes each arrival into the shader cache and tells the compile
/// service that a fetch settled, so the material asks again.
class CookedProgramFetches
{
public:
    /// `programFolder`: the folder beside the engine module that serves the programs.
    explicit CookedProgramFetches(std::string programFolder);
    ~CookedProgramFetches();
    CookedProgramFetches(const CookedProgramFetches&) = delete;
    CookedProgramFetches& operator=(const CookedProgramFetches&) = delete;

    /// Makes this table the compile service's fetcher. One table is installed at a time.
    void Install();

    /// Starts the requested fetches and settles the finished ones. Main thread only.
    void Advance();

private:
    struct Fetch
    {
        std::string Key;
        std::filesystem::path Destination;
        int32_t FetchId = 0;
    };

    static Rendering::CookedProgramFetch Request(std::string_view key, const std::filesystem::path& destination);
    Rendering::CookedProgramFetch RequestLocked(std::string_view key, const std::filesystem::path& destination);
    void Settle(Fetch& fetch, bool arrived);

    std::mutex m_Mutex;
    // Requested since the last Advance, not fetched yet.
    std::vector<Fetch> m_Requested;
    // Requested or fetching: a second request for the key is already pending.
    std::unordered_set<std::string> m_Pending;
    // The server has none of these: a request for one is an error.
    std::unordered_set<std::string> m_Unavailable;
    // Main thread only.
    std::vector<Fetch> m_Fetching;
    std::string m_ProgramFolder;
    bool m_Installed = false;
};

} // namespace GameEngine::Engine::Renderer
