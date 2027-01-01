#pragma once

#include <algorithm>
#include <array>
#include <cstdint>
#include <string>
#include <string_view>
#include <type_traits>

namespace GameEngine::ProcThreeTree
{
class IProcThreeTreeDataStore;
}

namespace GameEngine::Components
{

enum class ProcThreeTreeLodProfile : uint8_t
{
    Balanced = 0,
    Game = 1,
    Mobile = 2,
};

enum class ProcThreeTreeColliderMode : uint8_t
{
    Trunk = 0,
    Branches = 1,
};

struct ProcThreeTree
{
    static constexpr uint32_t kInvalidInstanceIndex = 0xFFFFFFFFu;

    // Out-of-line thread-safe JSON recipe storage so ECS chunks stay compact and future
    // upstream recipe fields round-trip cleanly without schema churn.
    uint64_t DataId = 0;
    ::GameEngine::ProcThreeTree::IProcThreeTreeDataStore* DataStore = nullptr;

    // Host wind integration (combined with Lucia Weather / WindVolume when UseSceneWindVolumes is true).
    bool WindEnabled = true;
    bool UseSceneWindVolumes = true;
    float WindStrength = 0.65f;
    float WindSpeed = 1.0f;
    float WindFlutter = 1.0f;
    float WindFlutterHz = 0.0f;
    float WindDirectionDeg = 0.0f;

    // Generation toggles
    bool GenerateLODs = true;
    ProcThreeTreeLodProfile LodProfile = ProcThreeTreeLodProfile::Balanced;
    bool GenerateColliders = true;
    ProcThreeTreeColliderMode ColliderMode = ProcThreeTreeColliderMode::Trunk;
    bool ImpostorEnabled = true;
    uint8_t ImpostorScreenHeightPercent = 0; // 0 = automatic (one atlas pixel per screen pixel), 1..100

    // Cached variant & GPU runtime state (not serialized)
    uint64_t RuntimeVariantHash = 0;
    std::array<uint8_t, 16> RuntimeMeshGuid{};
    uint64_t RuntimeCombinedMeshHandleId = 0;
    uint64_t RuntimeWoodMeshHandleId = 0;
    uint64_t RuntimeFoliageMeshHandleId = 0;
    uint32_t RuntimeWoodInstanceIndex = kInvalidInstanceIndex;
    uint32_t RuntimeFoliageInstanceIndex = kInvalidInstanceIndex;
    uint32_t RuntimeVertexCount = 0;
    uint32_t RuntimeTriangleCount = 0;
    uint32_t RuntimeLeafCount = 0;
    uint32_t RuntimeCutWoodInstanceIndex = kInvalidInstanceIndex;
    uint64_t RuntimeCutWoodMeshHandleId = 0;
};

static_assert(std::is_trivially_copyable_v<ProcThreeTree>,
              "ProcThreeTree must remain trivially copyable for ECS");
static_assert(sizeof(ProcThreeTree) <= 128,
              "ProcThreeTree must stay <= 128 bytes so ECS chunks stay compact");

} // namespace GameEngine::Components

namespace GameEngine::ProcThreeTree
{

class IProcThreeTreeDataStore
{
public:
    virtual ~IProcThreeTreeDataStore() = default;
    virtual uint64_t Allocate() = 0;
    virtual uint64_t GetRevision(uint64_t /*id*/) const { return 0; }
    virtual std::string GetRecipeJson(uint64_t id) const = 0;
    virtual void SetRecipeJson(uint64_t id, std::string_view json) = 0;
    virtual std::string GetSpecies(uint64_t id) const = 0;
    virtual std::string GetKind(uint64_t id) const = 0;
    virtual void SetInteractivePreview(uint64_t /*id*/, bool /*active*/, bool /*affectsTextures*/) {}
    virtual bool IsInteractivePreview(uint64_t /*id*/, bool* outAffectsTextures) const
    {
        if (outAffectsTextures)
            *outAffectsTextures = true;
        return false;
    }
};

IProcThreeTreeDataStore& GetLocalProcThreeTreeDataStore();

inline IProcThreeTreeDataStore& EnsureDataStore(Components::ProcThreeTree& comp)
{
    if (!comp.DataStore)
        comp.DataStore = &GetLocalProcThreeTreeDataStore();
    if (comp.DataId == 0u)
        comp.DataId = comp.DataStore->Allocate();
    return *comp.DataStore;
}

inline uint64_t GetRecipeRevision(const Components::ProcThreeTree& comp)
{
    return (comp.DataStore && comp.DataId != 0u) ? comp.DataStore->GetRevision(comp.DataId) : 0u;
}

inline std::string GetRecipeJson(const Components::ProcThreeTree& comp)
{
    return (comp.DataStore && comp.DataId != 0u) ? comp.DataStore->GetRecipeJson(comp.DataId) : std::string{};
}

inline void SetRecipeJson(Components::ProcThreeTree& comp, std::string_view json)
{
    EnsureDataStore(comp).SetRecipeJson(comp.DataId, json);
}

inline std::string GetSpecies(const Components::ProcThreeTree& comp)
{
    return (comp.DataStore && comp.DataId != 0u) ? comp.DataStore->GetSpecies(comp.DataId) : std::string{};
}

inline std::string GetKind(const Components::ProcThreeTree& comp)
{
    return (comp.DataStore && comp.DataId != 0u) ? comp.DataStore->GetKind(comp.DataId) : std::string{};
}

inline void SetInteractivePreview(Components::ProcThreeTree& comp, bool active, bool affectsTextures = true)
{
    EnsureDataStore(comp).SetInteractivePreview(comp.DataId, active, affectsTextures);
}

inline bool IsInteractivePreview(const Components::ProcThreeTree& comp, bool* outAffectsTextures = nullptr)
{
    if (comp.DataStore && comp.DataId != 0u)
        return comp.DataStore->IsInteractivePreview(comp.DataId, outAffectsTextures);
    if (outAffectsTextures)
        *outAffectsTextures = true;
    return false;
}

} // namespace GameEngine::ProcThreeTree
