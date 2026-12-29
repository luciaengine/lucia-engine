#include "IslandData.h"

#include <algorithm>
#include <cstring>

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
