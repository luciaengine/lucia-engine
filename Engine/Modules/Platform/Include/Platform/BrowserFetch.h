#pragma once

#include <cstddef>
#include <cstdint>
#include <filesystem>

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

/// Arrived: the bytes are at *outData (malloc, the caller frees) and their count at *outSize.
/// Failed: *outSize holds the HTTP status, or -1 when the request failed outright. A finished
/// fetch is forgotten here.
BrowserFetchState PollBrowserFetch(int32_t id, uint8_t** outData, int32_t* outSize);

/// Forgets a fetch; its result is dropped when it lands.
void DropBrowserFetch(int32_t id);

/// Writes `size` bytes to `file`, creating its folders. False when the write failed.
bool WriteFileBytes(const std::filesystem::path& file, const uint8_t* data, size_t size);

} // namespace GameEngine::Platform::Web
