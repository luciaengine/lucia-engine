#pragma once

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <string_view>
#include <type_traits>

namespace GameEngine::Components
{

struct ThreeJsNodeOverrideEntry
{
    static constexpr std::size_t kPathCapacity = 128;

    char NodePath[kPathCapacity]{};
    bool HasTransformDelta = false;
    float DeltaPos[3] = {0.0f, 0.0f, 0.0f};
    float DeltaQuat[4] = {0.0f, 0.0f, 0.0f, 1.0f};
    float ScaleMult[3] = {1.0f, 1.0f, 1.0f};
    bool HasVisibilityOverride = false;
    bool Visible = true;
    bool Deleted = false;
};

// Authored scene root component identifying the Three.js entry script and persisted
// per-node overrides edited in the Lucia Editor (while child mirror proxies stay runtime-only).
struct ThreeJsScene
{
    static constexpr std::size_t kPathCapacity = 512;
    static constexpr std::uint32_t kMaxNodeOverrides = 64;

    char EntryScript[kPathCapacity]{};
    char ThreeRoot[kPathCapacity]{};
    char WebLibraryRoot[kPathCapacity]{};
    bool AutoStart = true;
    float ResolutionScale = 1.0f;
    bool PathTracingEnabled = false;
    std::uint32_t PathTracingMaxBounces = 4;
    std::uint32_t PathTracingSamplesPerPixel = 1;
    bool PathTracingAccumulate = true;
    float PathTracingExposure = 1.0f;
    float PathTracingSkyIntensity = 1.0f;
    bool PathTracingDenoise = true;
    float PathTracingDenoiseStrength = 1.0f;
    std::uint32_t PathTracingDenoiseIterations = 3;
    std::uint32_t OverrideCount = 0;
    std::array<ThreeJsNodeOverrideEntry, kMaxNodeOverrides> Overrides{};
};

static_assert(std::is_trivially_copyable_v<ThreeJsScene>,
              "ThreeJsScene must be trivially copyable for ECS snapshots and ComponentFactory");
static_assert(sizeof(ThreeJsScene) <= 14000,
              "ThreeJsScene should fit comfortably inside ECS 16 KB archetype chunks");

} // namespace GameEngine::Components

namespace GameEngine::ThreeJsRuntime
{

inline void CopyFixedString(char* dst, std::size_t cap, std::string_view src)
{
    if (!dst || cap == 0)
        return;
    const std::size_t n = std::min(src.size(), cap - 1);
    if (n > 0)
        std::memcpy(dst, src.data(), n);
    dst[n] = '\0';
}

inline std::string_view ViewFixedString(const char* src, std::size_t cap)
{
    if (!src || cap == 0)
        return {};
    const void* nul = std::memchr(src, '\0', cap);
    const std::size_t len = nul ? static_cast<const char*>(nul) - src : cap;
    return std::string_view(src, len);
}

inline const Components::ThreeJsNodeOverrideEntry* FindNodeOverride(const Components::ThreeJsScene& scene,
                                                                    std::string_view nodePath)
{
    if (nodePath.empty())
        return nullptr;
    const std::uint32_t count = std::min(scene.OverrideCount, Components::ThreeJsScene::kMaxNodeOverrides);
    for (std::uint32_t i = 0; i < count; ++i)
    {
        if (ViewFixedString(scene.Overrides[i].NodePath, Components::ThreeJsNodeOverrideEntry::kPathCapacity) ==
            nodePath)
        {
            return &scene.Overrides[i];
        }
    }
    return nullptr;
}

inline Components::ThreeJsNodeOverrideEntry* FindOrAddNodeOverride(Components::ThreeJsScene& scene,
                                                                   std::string_view nodePath)
{
    if (nodePath.empty())
        return nullptr;
    const std::uint32_t count = std::min(scene.OverrideCount, Components::ThreeJsScene::kMaxNodeOverrides);
    for (std::uint32_t i = 0; i < count; ++i)
    {
        if (ViewFixedString(scene.Overrides[i].NodePath, Components::ThreeJsNodeOverrideEntry::kPathCapacity) ==
            nodePath)
        {
            return &scene.Overrides[i];
        }
    }
    if (count >= Components::ThreeJsScene::kMaxNodeOverrides)
        return nullptr;
    auto& entry = scene.Overrides[count];
    entry = Components::ThreeJsNodeOverrideEntry{};
    CopyFixedString(entry.NodePath, Components::ThreeJsNodeOverrideEntry::kPathCapacity, nodePath);
    scene.OverrideCount = count + 1;
    return &entry;
}

inline void ComposeTransformOverride(Components::ThreeJsNodeOverrideEntry& entry, const float dp[3], const float dq[4],
                                     const float sm[3])
{
    entry.DeltaPos[0] += dp[0];
    entry.DeltaPos[1] += dp[1];
    entry.DeltaPos[2] += dp[2];

    // Left-multiply dq * entry.DeltaQuat (matches NativeWebGLBridge quatMulIntoOffset).
    const float ax = dq[0], ay = dq[1], az = dq[2], aw = dq[3];
    const float bx = entry.DeltaQuat[0], by = entry.DeltaQuat[1], bz = entry.DeltaQuat[2], bw = entry.DeltaQuat[3];
    float rx = aw * bx + ax * bw + ay * bz - az * by;
    float ry = aw * by - ax * bz + ay * bw + az * bx;
    float rz = aw * bz + ax * by - ay * bx + az * bw;
    float rw = aw * bw - ax * bx - ay * by - az * bz;
    const float len = std::sqrt(rx * rx + ry * ry + rz * rz + rw * rw);
    if (len > 1.0e-6f)
    {
        const float inv = 1.0f / len;
        rx *= inv;
        ry *= inv;
        rz *= inv;
        rw *= inv;
    }
    else
    {
        rx = 0.0f;
        ry = 0.0f;
        rz = 0.0f;
        rw = 1.0f;
    }
    entry.DeltaQuat[0] = rx;
    entry.DeltaQuat[1] = ry;
    entry.DeltaQuat[2] = rz;
    entry.DeltaQuat[3] = rw;

    entry.ScaleMult[0] *= sm[0];
    entry.ScaleMult[1] *= sm[1];
    entry.ScaleMult[2] *= sm[2];
    entry.HasTransformDelta = true;
}

} // namespace GameEngine::ThreeJsRuntime
