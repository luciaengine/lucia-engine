#pragma once

// ECS component and path lookup table for AF-NTC neural PBR materials.
// The component itself stays trivially copyable and standard layout; scene
// paths live in AfntcPathStore keyed by FNV-1a 64-bit hash.

#include "Types/FlatMap.h"
#include "Types/Fnv1a.h"

#include <cstdint>
#include <mutex>
#include <string>
#include <string_view>
#include <type_traits>

namespace GameEngine::Components
{

struct AfntcSurface
{
    uint64_t AssetPathHash = 0u;
    float UvScaleX = 1.0f;
    float UvScaleY = 1.0f;
    float UvOffsetX = 0.0f;
    float UvOffsetY = 0.0f;
    float LodBiasShift = 0.0f;
    bool Enabled = true;
    uint8_t Padding[3]{0u, 0u, 0u};
    uint32_t Revision = 1u;
};

static_assert(std::is_trivially_copyable_v<AfntcSurface>, "AfntcSurface must be trivially copyable for ECS");
static_assert(std::is_standard_layout_v<AfntcSurface>, "AfntcSurface must be standard layout for ECS");
static_assert(sizeof(AfntcSurface) <= 128u, "AfntcSurface must stay compact");

} // namespace GameEngine::Components

namespace GameEngine::Afntc
{

inline uint64_t HashAfntcPath(std::string_view path) noexcept
{
    if (path.empty())
        return 0u;
    const uint64_t h = Hashing::Fnv1a64(path.data(), path.size());
    return h == 0u ? 1u : h;
}

class AfntcPathStore
{
public:
    static AfntcPathStore& Get()
    {
        static AfntcPathStore store;
        return store;
    }

    uint64_t Intern(std::string_view path)
    {
        const uint64_t hash = HashAfntcPath(path);
        if (hash == 0u)
            return 0u;
        std::lock_guard lock(m_Mutex);
        m_Paths.InsertOrAssign(hash, std::string(path));
        return hash;
    }

    std::string Resolve(uint64_t hash) const
    {
        if (hash == 0u)
            return {};
        std::lock_guard lock(m_Mutex);
        if (const std::string* found = m_Paths.Find(hash))
            return *found;
        return {};
    }

    void Clear()
    {
        std::lock_guard lock(m_Mutex);
        m_Paths.Clear();
    }

private:
    mutable std::mutex m_Mutex;
    FlatMap<uint64_t, std::string> m_Paths;
};

} // namespace GameEngine::Afntc
