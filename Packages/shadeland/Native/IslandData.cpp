#include "IslandData.h"

#include <cstring>

#if defined(_WIN32) && defined(GE_SHADELAND_WIN32_RCDATA)

#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>

namespace GameEngine::Shadeland
{
namespace
{
template <class T>
void LoadRcData(HMODULE module, WORD resourceId, T& out)
{
    out.clear();
    if (!module)
        return;
    // Explicit wide RT_RCDATA (10) so FindResourceW compiles when UNICODE is not defined.
    HRSRC info = FindResourceW(module, MAKEINTRESOURCEW(resourceId), MAKEINTRESOURCEW(10));
    if (!info)
        return;
    const DWORD size = SizeofResource(module, info);
    if (size == 0)
        return;
    HGLOBAL loaded = LoadResource(module, info);
    if (!loaded)
        return;
    const void* data = LockResource(loaded);
    if (!data)
        return;
    out.resize(size);
    std::memcpy(out.data(), data, size);
}
} // namespace

void LoadIslandData(std::string& manifest, std::vector<uint8_t>& payload)
{
    HMODULE self = nullptr;
    GetModuleHandleExW(
        GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT,
        reinterpret_cast<LPCWSTR>(&LoadIslandData), &self);
    LoadRcData(self, 101, manifest);
    LoadRcData(self, 102, payload);
}
} // namespace GameEngine::Shadeland

#else

#include <algorithm>

namespace GameEngine::Shadeland
{
namespace
{
#include "IslandData.inl"

template <class T, size_t Rows>
void Unpack(T& bytes, const unsigned char (&chunks)[Rows][kChunk + 1], size_t size)
{
    bytes.resize(size);
    for (size_t offset = 0; offset < size; offset += kChunk)
        std::memcpy(bytes.data() + offset, chunks[offset / kChunk], std::min(kChunk, size - offset));
}
} // namespace

void LoadIslandData(std::string& manifest, std::vector<uint8_t>& payload)
{
    Unpack(manifest, kManifest, kManifestSize);
    Unpack(payload, kPayload, kPayloadSize);
}
} // namespace GameEngine::Shadeland

#endif
