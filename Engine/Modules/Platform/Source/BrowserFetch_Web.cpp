#include "Platform/BrowserFetch.h"

#include <fstream>
#include <system_error>

#include <emscripten/emscripten.h>

namespace GameEngine::Platform::Web
{

namespace
{

EM_JS_DEPS(BrowserFetch, "$lengthBytesUTF8,$stringToUTF8");

// The UTF-8 byte count of the absolute URL of `name` beside the engine module's glue.
EM_JS(int32_t, LocatedUrlLength, (const char* name), {
    return lengthBytesUTF8(locateFile(UTF8ToString(name)));
});

// Writes that URL and its terminator into `destination`, `capacity` bytes.
EM_JS(void, WriteLocatedUrl, (const char* name, char* destination, int32_t capacity), {
    stringToUTF8(locateFile(UTF8ToString(name)), destination, capacity);
});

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

// 0: running. 1: arrived, *outSize holds the byte count. 2: failed, *outSize holds the status.
EM_JS(int, PollUrlFetch, (int id, int32_t* outSize), {
    var fetches = Module['geUrlFetches'];
    var entry = fetches && fetches.pending[id];
    if (!entry || !entry.done)
        return 0;
    HEAP32[outSize >> 2] = entry.bytes ? entry.bytes.length : entry.status;
    return entry.bytes ? 1 : 2;
});

EM_JS(void, CopyUrlFetch, (int id, uint8_t* destination), {
    HEAPU8.set(Module['geUrlFetches'].pending[id].bytes, destination);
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

BrowserFetchResult PollBrowserFetch(int32_t id)
{
    BrowserFetchResult result;
    int32_t size = 0;
    result.State = static_cast<BrowserFetchState>(PollUrlFetch(id, &size));
    if (result.State == BrowserFetchState::Running)
        return result;
    if (result.State == BrowserFetchState::Arrived)
    {
        result.Bytes.resize(static_cast<size_t>(size));
        CopyUrlFetch(id, result.Bytes.data());
    }
    else
    {
        result.Status = size;
    }
    DropUrlFetch(id);
    return result;
}

void DropBrowserFetch(int32_t id)
{
    DropUrlFetch(id);
}

std::string LocateBesideModule(const std::string& name)
{
    const int32_t length = LocatedUrlLength(name.c_str());
    std::string url(static_cast<size_t>(length) + 1, '\0');
    WriteLocatedUrl(name.c_str(), url.data(), length + 1);
    url.resize(static_cast<size_t>(length));
    return url;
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
