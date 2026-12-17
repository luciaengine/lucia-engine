#pragma once

#include <algorithm>
#include <array>
#include <cstdint>
#include <cstring>
#include <functional>
#include <optional>
#include <string>
#include <string_view>
#include <type_traits>
#include <vector>

namespace GameEngine::Components
{
struct ThreeJsScene;
} // namespace GameEngine::Components

namespace GameEngine::ThreeJsRuntime
{
class IThreeJsSceneDataStore;
} // namespace GameEngine::ThreeJsRuntime

namespace GameEngine::Components
{

struct ThreeJsNodeOverrideEntry
{
    static constexpr std::size_t kPathCapacity = 128;

    char NodePath[kPathCapacity]{};
    bool HasTransformDelta = false;
    float DeltaPos[3]{0.0f, 0.0f, 0.0f};
    float DeltaQuat[4]{0.0f, 0.0f, 0.0f, 1.0f};
    float ScaleMult[3]{1.0f, 1.0f, 1.0f};
    bool HasVisibilityOverride = false;
    bool Visible = true;
    bool Deleted = false;
};

struct ThreeJsScene
{
    static constexpr std::size_t kPathCapacity = 512;
    static constexpr std::uint32_t kMaxNodeOverrides = 64;

    // Out-of-line thread-safe string + override storage so the ECS archetype chunk remains compact.
    // DataStore points to the store holding DataId so static lib boundaries share one live record.
    std::uint64_t DataId = 0;
    ThreeJsRuntime::IThreeJsSceneDataStore* DataStore = nullptr;
    bool AutoStart = true;
    float ResolutionScale = 1.0f;
    bool UseSharedScene = false;

    // Optional native hardware ray-traced path tracer (Vulkan / Metal ray query)
    bool PathTracingEnabled = false;
    bool UseNativePathTracer = false;
    std::uint32_t PathTracingMaxBounces = 4;
    std::uint32_t PathTracingSamplesPerPixel = 2;
    bool PathTracingAccumulate = true;
    float PathTracingExposure = 1.15f;
    float PathTracingSkyIntensity = 0.45f;
    bool PathTracingDenoise = true;
    float PathTracingDenoiseStrength = 1.0f;
    std::uint32_t PathTracingDenoiseIterations = 3;
};

static_assert(std::is_trivially_copyable_v<ThreeJsScene>, "ThreeJsScene must remain trivially copyable for ECS");
static_assert(sizeof(ThreeJsScene) <= 256, "ThreeJsScene must stay <= 256 bytes so ECS chunks stay compact");

} // namespace GameEngine::Components

namespace GameEngine::ThreeJsRuntime
{

inline void CopyFixedString(char* dst, std::size_t capacity, std::string_view src)
{
    if (!dst || capacity == 0)
        return;
    const std::size_t len = std::min(src.size(), capacity - 1);
    std::memset(dst, 0, capacity);
    if (len > 0)
        std::memcpy(dst, src.data(), len);
}

inline std::string_view ViewFixedString(const char* src, std::size_t capacity)
{
    if (!src || capacity == 0)
        return {};
    const char* end = static_cast<const char*>(std::memchr(src, '\0', capacity));
    const std::size_t len = end ? static_cast<std::size_t>(end - src) : capacity;
    return std::string_view(src, len);
}

class IThreeJsSceneDataStore
{
public:
    using OverrideMutator = std::function<void(Components::ThreeJsNodeOverrideEntry&)>;

    virtual ~IThreeJsSceneDataStore() = default;
    virtual std::uint64_t Allocate() = 0;
    virtual std::string GetEntryScript(std::uint64_t id) const = 0;
    virtual void SetEntryScript(std::uint64_t id, std::string_view value) = 0;
    virtual std::string GetThreeRoot(std::uint64_t id) const = 0;
    virtual void SetThreeRoot(std::uint64_t id, std::string_view value) = 0;
    virtual std::string GetWebLibraryRoot(std::uint64_t id) const = 0;
    virtual void SetWebLibraryRoot(std::uint64_t id, std::string_view value) = 0;
    virtual std::uint32_t GetOverrideCount(std::uint64_t id) const = 0;
    virtual std::vector<Components::ThreeJsNodeOverrideEntry> GetOverrides(std::uint64_t id) const = 0;
    virtual std::optional<Components::ThreeJsNodeOverrideEntry> FindNodeOverride(std::uint64_t id,
                                                                                 std::string_view nodePath) const = 0;
    virtual void UpsertNodeOverride(std::uint64_t id, std::string_view nodePath,
                                    const OverrideMutator& mutator) = 0;
    virtual void ReserveOverrides(std::uint64_t id, std::uint32_t count) = 0;
    virtual void SetIndexedNodeOverride(std::uint64_t id, std::uint32_t index,
                                        const OverrideMutator& mutator) = 0;
    virtual void ClearOverrides(std::uint64_t id) = 0;
};

IThreeJsSceneDataStore& GetLocalThreeJsSceneDataStore();

inline IThreeJsSceneDataStore& EnsureThreeJsSceneData(Components::ThreeJsScene& comp)
{
    if (!comp.DataStore)
        comp.DataStore = &GetLocalThreeJsSceneDataStore();
    if (comp.DataId == 0u)
        comp.DataId = comp.DataStore->Allocate();
    return *comp.DataStore;
}

inline std::string GetEntryScript(const Components::ThreeJsScene& comp)
{
    return (comp.DataStore && comp.DataId != 0u) ? comp.DataStore->GetEntryScript(comp.DataId) : std::string{};
}

inline void SetEntryScript(Components::ThreeJsScene& comp, std::string_view value)
{
    EnsureThreeJsSceneData(comp).SetEntryScript(comp.DataId, value);
}

inline std::string GetThreeRoot(const Components::ThreeJsScene& comp)
{
    return (comp.DataStore && comp.DataId != 0u) ? comp.DataStore->GetThreeRoot(comp.DataId) : std::string{};
}

inline void SetThreeRoot(Components::ThreeJsScene& comp, std::string_view value)
{
    EnsureThreeJsSceneData(comp).SetThreeRoot(comp.DataId, value);
}

inline std::string GetWebLibraryRoot(const Components::ThreeJsScene& comp)
{
    return (comp.DataStore && comp.DataId != 0u) ? comp.DataStore->GetWebLibraryRoot(comp.DataId) : std::string{};
}

inline void SetWebLibraryRoot(Components::ThreeJsScene& comp, std::string_view value)
{
    EnsureThreeJsSceneData(comp).SetWebLibraryRoot(comp.DataId, value);
}

inline std::uint32_t GetOverrideCount(const Components::ThreeJsScene& comp)
{
    return (comp.DataStore && comp.DataId != 0u) ? comp.DataStore->GetOverrideCount(comp.DataId) : 0u;
}

inline std::vector<Components::ThreeJsNodeOverrideEntry> GetNodeOverrides(const Components::ThreeJsScene& comp)
{
    return (comp.DataStore && comp.DataId != 0u) ? comp.DataStore->GetOverrides(comp.DataId)
                                                 : std::vector<Components::ThreeJsNodeOverrideEntry>{};
}

inline std::optional<Components::ThreeJsNodeOverrideEntry> FindNodeOverride(const Components::ThreeJsScene& comp,
                                                                            std::string_view nodePath)
{
    if (!comp.DataStore || comp.DataId == 0u)
        return std::nullopt;
    return comp.DataStore->FindNodeOverride(comp.DataId, nodePath);
}

template <typename Fn>
inline void UpsertNodeOverride(Components::ThreeJsScene& comp, std::string_view nodePath, Fn&& fn)
{
    if (nodePath.empty())
        return;
    EnsureThreeJsSceneData(comp).UpsertNodeOverride(comp.DataId, nodePath,
                                                    IThreeJsSceneDataStore::OverrideMutator(std::forward<Fn>(fn)));
}

template <typename Fn>
inline void SetIndexedNodeOverride(Components::ThreeJsScene& comp, std::uint32_t index, Fn&& fn)
{
    if (index >= Components::ThreeJsScene::kMaxNodeOverrides)
        return;
    EnsureThreeJsSceneData(comp).SetIndexedNodeOverride(comp.DataId, index,
                                                        IThreeJsSceneDataStore::OverrideMutator(std::forward<Fn>(fn)));
}

inline void ReserveNodeOverrides(Components::ThreeJsScene& comp, std::uint32_t count)
{
    EnsureThreeJsSceneData(comp).ReserveOverrides(comp.DataId,
                                                  std::min(count, Components::ThreeJsScene::kMaxNodeOverrides));
}

inline void ClearNodeOverrides(Components::ThreeJsScene& comp)
{
    if (comp.DataStore && comp.DataId != 0u)
        comp.DataStore->ClearOverrides(comp.DataId);
}

inline void ComposeTransformOverride(Components::ThreeJsNodeOverrideEntry& entry, const float dpos[3],
                                     const float dquat[4], const float dscale[3])
{
    entry.HasTransformDelta = true;
    entry.DeltaPos[0] += dpos[0];
    entry.DeltaPos[1] += dpos[1];
    entry.DeltaPos[2] += dpos[2];

    const float q1x = dquat[0], q1y = dquat[1], q1z = dquat[2], q1w = dquat[3];
    const float q0x = entry.DeltaQuat[0], q0y = entry.DeltaQuat[1], q0z = entry.DeltaQuat[2], q0w = entry.DeltaQuat[3];
    entry.DeltaQuat[0] = q1w * q0x + q1x * q0w + q1y * q0z - q1z * q0y;
    entry.DeltaQuat[1] = q1w * q0y - q1x * q0z + q1y * q0w + q1z * q0x;
    entry.DeltaQuat[2] = q1w * q0z + q1x * q0y - q1y * q0x + q1z * q0w;
    entry.DeltaQuat[3] = q1w * q0w - q1x * q0x - q1y * q0y - q1z * q0z;

    entry.ScaleMult[0] *= dscale[0];
    entry.ScaleMult[1] *= dscale[1];
    entry.ScaleMult[2] *= dscale[2];
}

} // namespace GameEngine::ThreeJsRuntime
