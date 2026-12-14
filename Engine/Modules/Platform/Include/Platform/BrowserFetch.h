#pragma once

#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <string>
#include <vector>

namespace GameEngine::Platform::Web
{

/// What PollBrowserFetch reports.
enum class BrowserFetchState : int32_t
{
    Running = 0,
    Arrived = 1,
    Failed = 2,
};

/// Starts the browser's fetch of `url` and returns its id. The result waits in JavaScript until
/// PollBrowserFetch takes it, so nothing reaches the module between two of its calls. Call it on
/// the main thread, which runs the browser's event loop.
int32_t StartBrowserFetch(const char* url);

/// A fetch as PollBrowserFetch finds it. Arrived: Bytes holds the body. Failed: Status holds the
/// HTTP status, or -1 when the request failed outright.
struct BrowserFetchResult
{
    BrowserFetchState State = BrowserFetchState::Running;
    std::vector<uint8_t> Bytes;
    int32_t Status = 0;
};

/// The state of fetch `id`. A finished fetch is forgotten here.
BrowserFetchResult PollBrowserFetch(int32_t id);

/// Forgets a fetch; its result is dropped when it lands.
void DropBrowserFetch(int32_t id);

/// The absolute URL of `name` beside the engine module's JavaScript glue (Emscripten's locateFile).
std::string LocateBesideModule(const std::string& name);

/// Writes `size` bytes to `file`, creating its folders. False when the write failed.
bool WriteFileBytes(const std::filesystem::path& file, const uint8_t* data, size_t size);

} // namespace GameEngine::Platform::Web
