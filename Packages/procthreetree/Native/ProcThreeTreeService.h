#pragma once

#include "AssetCore/GUID.h"
#include "ECS/ECS.h"
#include "Engine/Rendering/MeshGPURegistry.h"
#include "Engine/Rendering/ShadowCasterChanges.h"
#include "Mathematics/Geometry.h"
#include "Mathematics/Quaternion.h"
#include "Mathematics/Vector3.h"
#include "Mathematics/WorldPosition.h"
#include "Physics/PhysicsTypes.h"
#include "ProcThreeTreeComponent.h"
#include "ProcThreeTreeTypes.h"
#include "Rendering/Core/GPUScene.h"
#include "Rendering/Core/Handle.h"
#include "Types/FlatMap.h"
#include "Types/Fnv1a.h"

#include <mutex>
#include <optional>
#include <span>
#include <string>
#include <vector>

namespace GameEngine::Engine::Renderer
{
class RenderServices;
}

namespace GameEngine::ProcThreeTree
{

struct ProcThreeTreeVariant
{
    uint64_t Hash = 0;
    uint32_t Slot = 0;
    uint32_t RefCount = 0;
    GUID MeshKey;
    GUID WoodMaterialGuid;
    GUID CutWoodMaterialGuid;
    GUID FoliageMaterialGuid;
    Rendering::MeshGPUHandle Combined;
    Rendering::MeshGPUHandle Wood;
    Rendering::MeshGPUHandle CutWood;
    Rendering::MeshGPUHandle Foliage;
    Rendering::TextureHandle BarkAlbedo;
    Rendering::TextureHandle BarkNormal;
    Rendering::TextureHandle BarkOrm;
    Rendering::TextureHandle CutAlbedo;
    Rendering::TextureHandle CutNormal;
    Rendering::TextureHandle CutOrm;
    Rendering::TextureHandle LeafAlbedo;
    Rendering::TextureHandle LeafNormal;
    Rendering::TextureHandle LeafOrm;
    bool MaterialsReady = false;
    bool LeafCoverageKept = false;
    uint64_t IdleSinceSweep = 0;
    Mathematics::BoundingBox Bounds{};
    uint32_t VertexCount = 0;
    uint32_t TriangleCount = 0;
    uint32_t LeafCount = 0;
    std::vector<CapsuleCollider> Colliders;
};

struct ProcThreeTreeRuntimeState
{
    uint64_t VariantHash = 0;
    uint64_t CombinedMeshHandleId = 0;
    uint64_t WoodMeshHandleId = 0;
    uint64_t CutWoodMeshHandleId = 0;
    uint64_t FoliageMeshHandleId = 0;
    uint32_t WoodInstanceIndex = Rendering::GPUScene::kInvalidInstanceIndex;
    uint32_t CutWoodInstanceIndex = Rendering::GPUScene::kInvalidInstanceIndex;
    uint32_t FoliageInstanceIndex = Rendering::GPUScene::kInvalidInstanceIndex;
    GUID MeshGuid{};
    Physics::BodyHandle ColliderBody{};
    Physics::ShapeHandle ColliderShape{};
    std::vector<Physics::ShapeHandle> ColliderChildShapes;
    uint64_t ColliderWorldGen = 0;
    Mathematics::WorldPosition ColliderPos{};
    Mathematics::Quaternion ColliderRot = Mathematics::Quaternion::Identity();
    Mathematics::Vector3 ColliderScale{1.0f, 1.0f, 1.0f};
    bool HasColliderPose = false;
};

void ReleaseCollider(ProcThreeTreeRuntimeState& state);

void ResetComponentRuntimeFields(Components::ProcThreeTree& comp);
void SyncComponentRuntimeFields(Components::ProcThreeTree& comp, const ProcThreeTreeRuntimeState& state,
                                const ProcThreeTreeVariant& variant);
uint64_t ComputeVariantHash(const Components::ProcThreeTree& comp, const std::string& recipeJson);

class ProcThreeTreeService
{
public:
    static constexpr uint64_t kZeroRefGraceSweeps = 60u;
    static constexpr std::size_t kMaxIdleVariants = 32u;

    struct VariantCacheStats
    {
        uint64_t BuildCount = 0;
        std::size_t CachedVariants = 0;
        std::size_t IdleVariants = 0;
    };

    static ProcThreeTreeService& Get();

    void Initialize(Engine::Renderer::RenderServices* renderServices);
    void Shutdown();

    ProcThreeTreeVariant AcquireVariant(uint64_t hash, const Components::ProcThreeTree& comp,
                                        const std::string& recipeJson);
    void ReleaseVariant(uint64_t hash);
    void SweepUnusedVariants();
    ProcThreeTreeVariant FindVariant(uint64_t hash);
    VariantCacheStats GetCacheStats() const;
    void Refresh(uint64_t deviceRebuildGeneration);

    std::optional<ProcThreeTreeRuntimeState> FindRuntime(uint64_t worldId, ECS::EntityHandle entity) const;
    void StoreRuntime(uint64_t worldId, ECS::EntityHandle entity, const ProcThreeTreeRuntimeState& state);
    void EraseRuntime(uint64_t worldId, ECS::EntityHandle entity);

    uint32_t ReleasePartInstances(Engine::Renderer::RenderServices& renderServices,
                                  ProcThreeTreeRuntimeState& state,
                                  std::vector<Engine::Renderer::ShadowCasterChangeSphere>& changedCasters);
    void ReleaseForEntity(uint64_t worldId, ECS::EntityHandle entity, Components::ProcThreeTree& comp);
    void DrainPendingCasterChanges(uint64_t worldId,
                                   std::vector<Engine::Renderer::ShadowCasterChangeSphere>& outChanges);

private:
    struct RuntimeKey
    {
        uint64_t WorldId = 0;
        uint64_t EntityBits = 0;
        bool operator==(const RuntimeKey&) const = default;
    };

    struct RuntimeKeyHash
    {
        std::size_t operator()(const RuntimeKey& key) const noexcept
        {
            return static_cast<std::size_t>(
                Hashing::HashCombine(Hashing::SplitMix64(key.WorldId), Hashing::SplitMix64(key.EntityBits)));
        }
    };

    struct VariantBuildInputs
    {
        std::string RecipeJson;
        bool GenerateLODs = false;
        Components::ProcThreeTreeLodProfile LodProfile = Components::ProcThreeTreeLodProfile::Balanced;
        bool GenerateColliders = true;
        Components::ProcThreeTreeColliderMode ColliderMode = Components::ProcThreeTreeColliderMode::Trunk;
        bool WindEnabled = true;
        bool UseSceneWindVolumes = true;
        float WindStrength = 0.65f;
        float WindSpeed = 1.0f;
        float WindFlutter = 1.0f;
        float WindDirectionDeg = 0.0f;
    };

    void BuildVariant(ProcThreeTreeVariant& variant, const VariantBuildInputs& inputs);
    void FreeVariantResources(Engine::Renderer::RenderServices* renderServices, ProcThreeTreeVariant& variant);
    Engine::Renderer::RenderServices* ResolveRenderServices() const;

    mutable std::mutex m_Mutex;
    Engine::Renderer::RenderServices* m_RenderServices = nullptr;
    FlatMap<uint64_t, ProcThreeTreeVariant> m_Variants;
    FlatMap<uint64_t, VariantBuildInputs> m_Inputs;
    std::vector<uint32_t> m_FreeSlots;
    uint32_t m_NextSlot = 0;
    uint64_t m_SweepTick = 0;
    uint64_t m_BuildCount = 0;
    uint64_t m_DeviceRebuildGeneration = 0;
    FastHashMap<RuntimeKey, ProcThreeTreeRuntimeState, RuntimeKeyHash> m_Runtimes;
    FlatMap<uint64_t, std::vector<Engine::Renderer::ShadowCasterChangeSphere>> m_PendingCasterChanges;
};

} // namespace GameEngine::ProcThreeTree
