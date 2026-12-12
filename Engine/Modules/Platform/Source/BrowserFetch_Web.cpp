#include "Platform/BrowserFetch.h"

#include <fstream>
#include <system_error>

#include <emscripten/emscripten.h>

namespace GameEngine::Platform::Web
{

namespace
{

EM_JS(int, StartUrlFetch, (const char* url), {
    var fetches = Module['geUrlFetches'] || (Module['geUrlFetches'] = { next: 1, pending: {} });
    var id = fetches.next++;
    var entry = { done: false, status: 0, bytes: null };
    fetches.pending[id] = entry;
    fetch(UTF8ToString(url))
        .then(function(response) {
            entry.status = response.status;
            return response.ok ? response.arrayBuffer() : null;
        })
        .then(function(buffer) {
            entry.bytes = buffer ? new Uint8Array(buffer) : null;
            entry.done = true;
        }, function() {
            entry.status = -1;
            entry.done = true;
        });
    return id;
});

EM_JS(int, PollUrlFetch, (int id, uint8_t** outData, int32_t* outSize), {
    var fetches = Module['geUrlFetches'];
    var entry = fetches && fetches.pending[id];
    if (!entry || !entry.done)
        return 0;
    delete fetches.pending[id];
    if (!entry.bytes) {
        HEAP32[outSize >> 2] = entry.status;
        return 2;
    }
    var data = _malloc(entry.bytes.length);
    HEAPU8.set(entry.bytes, data);
    HEAPU32[outData >> 2] = data;
    HEAP32[outSize >> 2] = entry.bytes.length;
    return 1;
});

EM_JS(void, DropUrlFetch, (int id), {
    var fetches = Module['geUrlFetches'];
    if (fetches)
        delete fetches.pending[id];
});

} // namespace

int32_t StartBrowserFetch(const char* url)
{
    return StartUrlFetch(url);
}

BrowserFetchState PollBrowserFetch(int32_t id, uint8_t** outData, int32_t* outSize)
{
    return static_cast<BrowserFetchState>(PollUrlFetch(id, outData, outSize));
}

void DropBrowserFetch(int32_t id)
{
    DropUrlFetch(id);
}

bool WriteFileBytes(const std::filesystem::path& file, const uint8_t* data, size_t size)
{
    std::error_code ec;
    std::filesystem::create_directories(file.parent_path(), ec);
    std::ofstream out(file, std::ios::binary | std::ios::trunc);
    out.write(reinterpret_cast<const char*>(data), static_cast<std::streamsize>(size));
    return static_cast<bool>(out);
}

} // namespace GameEngine::Platform::Web
