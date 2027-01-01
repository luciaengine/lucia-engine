#pragma once

#include "AssetCore/GUID.h"
#include "ECS/ECS.h"
#include "Engine/Rendering/MeshGPURegistry.h"
#include "Engine/Rendering/ShadowCasterChanges.h"
#include "Mathematics/Geometry.h"
#include "Mathematics/Matrix3x3.h"
#include "Mathematics/Quaternion.h"
#include "Mathematics/Vector3.h"
#include "Mathematics/WorldPosition.h"
#include "Physics/PhysicsTypes.h"
#include "ProcThreeTreeComponent.h"
#include "ProcThreeTreeTypes.h"
#include "Stylized/PlantCycle.h"
#include "Rendering/Core/GPUScene.h"
#include "Rendering/Core/Handle.h"
#include "Types/FlatMap.h"
#include "Types/Fnv1a.h"

#include <atomic>
#include <condition_variable>
#include <memory>
#include <mutex>
#include <optional>
#include <span>
#include <string>
#include <thread>
#include <vector>

namespace GameEngine::Engine::Renderer
{
class RenderServices;
}

namespace GameEngine::ProcThreeTree
{

struct ProcThreeTreeTextureSet
{
    uint64_t TextureHash = 0;
    uint32_t RefCount = 0;
    uint64_t IdleSinceSweep = 0;
    Rendering::TextureHandle BarkAlbedo;
    Rendering::TextureHandle BarkNormal;
    Rendering::TextureHandle BarkOrm;
    Rendering::TextureHandle CutAlbedo;
    Rendering::TextureHandle CutNormal;
    Rendering::TextureHandle CutOrm;
    Rendering::TextureHandle LeafAlbedo;
    Rendering::TextureHandle LeafNormal;
    Rendering::TextureHandle LeafOrm;
    bool LeafCoverageKept = false;
};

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
    uint64_t TextureHash = 0;
    uint64_t BoundTextureHash = 0;
    uint64_t MaterialPropsHash = 0;
    bool HasCutWood = false;
    uint64_t GeometryHash = 0;
    bool IsRigid = false;
    bool IsGrassTile = false;
    PlantCycle Cycle;
    bool DisableLeafFlutter = false;
    uint64_t IdleSinceSweep = 0;
    Mathematics::BoundingBox Bounds{};
    uint32_t VertexCount = 0;
    uint32_t TriangleCount = 0;
    uint32_t LeafCount = 0;
    std::shared_ptr<const Mesh> CpuSurfaceMesh;
    std::vector<CapsuleCollider> Colliders;
};

struct ProcThreeTreeRenderInfo
{
    uint64_t Hash = 0;
    GUID MeshKey;
    GUID WoodMaterialGuid;
    GUID CutWoodMaterialGuid;
    GUID FoliageMaterialGuid;
    Rendering::MeshGPUHandle Combined;
    Rendering::MeshGPUHandle Wood;
    Rendering::MeshGPUHandle CutWood;
    Rendering::MeshGPUHandle Foliage;
    uint64_t GeometryHash = 0;
    bool IsRigid = false;
    bool IsGrassTile = false;
    PlantCycle Cycle;
    bool HasColliders = false;
    Mathematics::BoundingBox Bounds{};
    uint32_t VertexCount = 0;
    uint32_t TriangleCount = 0;
    uint32_t LeafCount = 0;
};

struct ProcThreeTreeRuntimeState
{
    uint64_t VariantHash = 0;
    uint64_t LastDataId = 0;
    uint64_t LastDataRevision = 0;
    uint64_t LastCompSettingsHash = 0;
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
    PlantCycle Cycle;
    double ElapsedSeconds = 0;
    float ColliderGrowth = -1;
    Mathematics::Matrix3x3 LastAuthoredBasis = Mathematics::Matrix3x3::Identity();
    bool HasSubmittedTransform = false;
    Mathematics::WorldPosition LastSubmittedPos{};
    Mathematics::Matrix3x3 LastSubmittedBasis = Mathematics::Matrix3x3::Identity();
    float LastSubmittedWindInflate = 0.0f;
    Rendering::MeshGPUHandle LastSubmittedWoodMesh{};
    Rendering::MeshGPUHandle LastSubmittedCutWoodMesh{};
    Rendering::MeshGPUHandle LastSubmittedFoliageMesh{};
    uint64_t LastSubmittedDeviceGen = 0;
    bool ColliderTransformDirty = true;
    bool IsPreview = false;
    bool HasFullMaps = false;
};

void ReleaseCollider(ProcThreeTreeRuntimeState& state);

void ResetComponentRuntimeFields(Components::ProcThreeTree& comp);
void SyncComponentRuntimeFields(Components::ProcThreeTree& comp, const ProcThreeTreeRuntimeState& state,
                                const ProcThreeTreeVariant& variant);
void SyncComponentRuntimeFields(Components::ProcThreeTree& comp, const ProcThreeTreeRuntimeState& state,
                                const ProcThreeTreeRenderInfo& info);
uint64_t ComputeGeometryHash(const Components::ProcThreeTree& comp, const std::string& recipeJson);
uint64_t ComputeTextureHash(const std::string& recipeJson);
uint64_t ComputeVariantHash(const Components::ProcThreeTree& comp, const std::string& recipeJson);
uint64_t ComputeComponentSettingsHash(const Components::ProcThreeTree& comp);

class ProcThreeTreeService
{
public:
    static constexpr uint64_t kZeroRefGraceSweeps = 60u;
    static constexpr std::size_t kMaxIdleVariants = 32u;
    static constexpr uint64_t kZeroRefTexGraceSweeps = 600u;
    static constexpr std::size_t kMaxIdleTextureSets = 64u;

    struct VariantCacheStats
    {
        uint64_t BuildCount = 0;
        std::size_t CachedVariants = 0;
        std::size_t IdleVariants = 0;
        std::size_t CachedTextureSets = 0;
        uint64_t TextureUploadCount = 0;
    };

    static ProcThreeTreeService& Get();

    /// Pass nullptr for a headless runtime that needs bounds, statistics and colliders only.
    void Initialize(Engine::Renderer::RenderServices* renderServices);
    void Shutdown();

    struct AsyncBuildResult
    {
        uint64_t WorldId = 0;
        ECS::EntityHandle Entity{};
        uint64_t DesiredHash = 0;
        bool InteractivePreview = false;
        bool GeneratedMaps = true;
        bool Succeeded = false;
        GeneratedAsset Asset{};
    };

    ProcThreeTreeVariant AcquireVariant(uint64_t hash, const Components::ProcThreeTree& comp,
                                        const std::string& recipeJson);
    /// Returns a cached variant and increments its refcount without triggering a build.
    /// Returns an empty variant (Hash == 0) on cache miss.
    ProcThreeTreeVariant TryAcquireCachedVariant(uint64_t hash);
    void ReleaseVariant(uint64_t hash);
    void SweepUnusedVariants();
    bool HasTextureSet(uint64_t textureHash) const;
    ProcThreeTreeVariant FindVariant(uint64_t hash);
    ProcThreeTreeVariant FindRuntimeVariant(uint64_t worldId, ECS::EntityHandle entity,
                                            const ProcThreeTreeRuntimeState& state);
    bool FindRuntimeRenderInfo(uint64_t worldId, ECS::EntityHandle entity,
                               const ProcThreeTreeRuntimeState& state,
                               ProcThreeTreeRenderInfo& outInfo) const;
    std::vector<CapsuleCollider> FindRuntimeColliders(uint64_t worldId, ECS::EntityHandle entity,
                                                      const ProcThreeTreeRuntimeState& state) const;
    bool HasIdleResources() const;
    bool HasWorkForWorld(uint64_t worldId) const;
    uint64_t CompletedVariantBuildCount() const noexcept
    {
        return m_CompletedVariantBuildCount.load(std::memory_order_acquire);
    }
    VariantCacheStats GetCacheStats() const;
    void Refresh(uint64_t deviceRebuildGeneration);

    void SetInteractivePreview(uint64_t worldId, ECS::EntityHandle entity, bool active,
                               bool affectsTextures = true);
    bool IsInteractivePreview(uint64_t worldId, ECS::EntityHandle entity,
                              bool* outAffectsTextures = nullptr) const;
    bool TryUpdateWindInPlace(uint64_t worldId, ECS::EntityHandle entity,
                              ProcThreeTreeRuntimeState& state,
                              uint64_t desiredHash,
                              const Components::ProcThreeTree& comp,
                              const std::string& recipeJson);
    void EnqueueAsyncBuild(uint64_t worldId, ECS::EntityHandle entity,
                           uint64_t desiredHash, const Components::ProcThreeTree& comp,
                           const std::string& recipeJson,
                           bool interactivePreview, bool generateMaps);
    /// Drains completed async builds for `worldId`. When `maxCount > 0`, returns
    /// at most that many results so GPU uploads stay spread across frames.
    std::vector<AsyncBuildResult> TakeCompletedAsyncBuilds(uint64_t worldId,
                                                           std::size_t maxCount = 0);
    std::size_t CommitCompletedVariantBuilds(std::size_t maxCount = 8u);
    ProcThreeTreeVariant ApplyAsyncBuildResult(const AsyncBuildResult& result,
                                               ProcThreeTreeRuntimeState& state,
                                               const Components::ProcThreeTree& comp,
                                               const std::string& recipeJson);
    void ReleasePreviewResources(uint64_t worldId, ECS::EntityHandle entity);

    std::optional<ProcThreeTreeRuntimeState> FindRuntime(uint64_t worldId, ECS::EntityHandle entity) const;
    void StoreRuntime(uint64_t worldId, ECS::EntityHandle entity, const ProcThreeTreeRuntimeState& state);
    void EraseRuntime(uint64_t worldId, ECS::EntityHandle entity);
    bool ResolveExternalMesh(ECS::World& world, ECS::EntityHandle entity,
                             std::shared_ptr<const Mesh>& outMesh,
                             GUID& outGuid,
                             uint64_t& outGeometryRevision,
                             bool& outIsTreeOrFoliage,
                             float& outLocalRadius) const;
    void CollectSurfaceBlendInstances(
        ECS::World& world,
        std::vector<std::tuple<ECS::EntityHandle, uint32_t, bool, float>>& outInstances) const;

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
        bool GenerateLODs = true;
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

    // A shared build has no single live component to read back at publication.
    struct CompletedVariantBuild
    {
        VariantBuildInputs Inputs;
        AsyncBuildResult Result;
    };

    struct InteractivePreviewState
    {
        bool Active = false;
        bool AffectsTextures = true;
    };

    struct AsyncBuildRequest
    {
        uint64_t WorldId = 0;
        ECS::EntityHandle Entity{};
        uint64_t DesiredHash = 0;
        VariantBuildInputs Inputs{};
        bool InteractivePreview = false;
        bool GenerateMaps = true;
    };

    void BuildVariant(ProcThreeTreeVariant& variant, const VariantBuildInputs& inputs);
    void UploadVariantFromAsset(ProcThreeTreeVariant& variant, const VariantBuildInputs& inputs,
                                GeneratedAsset& asset, bool hasMaps,
                                const ProcThreeTreeVariant* reuseTexturesFrom);
    bool HasTextureSetLocked(uint64_t textureHash) const;
    void AcquireTextureSetLocked(uint64_t textureHash);
    void ReleaseTextureSetLocked(uint64_t textureHash);
    static void DiscardTextureSetResources(Engine::Renderer::RenderServices* renderServices,
                                           ProcThreeTreeTextureSet& texSet);
    void FreeVariantResources(Engine::Renderer::RenderServices* renderServices, ProcThreeTreeVariant& variant);
    void EnsureWorkerStartedLocked();
    void StopWorker();
    void WorkerLoop();
    Engine::Renderer::RenderServices* ResolveRenderServices() const;

    mutable std::mutex m_Mutex;
    bool m_Initialized = false;
    Engine::Renderer::RenderServices* m_RenderServices = nullptr;
    FlatMap<uint64_t, ProcThreeTreeVariant> m_Variants;
    FlatMap<uint64_t, VariantBuildInputs> m_Inputs;
    FlatMap<uint64_t, ProcThreeTreeTextureSet> m_TextureSets;
    std::vector<uint32_t> m_FreeSlots;
    uint32_t m_NextSlot = 0;
    uint64_t m_SweepTick = 0;
    uint64_t m_BuildCount = 0;
    uint64_t m_TextureUploadCount = 0;
    uint64_t m_DeviceRebuildGeneration = 0;
    FastHashMap<RuntimeKey, ProcThreeTreeRuntimeState, RuntimeKeyHash> m_Runtimes;
    FastHashMap<RuntimeKey, ProcThreeTreeVariant, RuntimeKeyHash> m_PreviewVariants;
    FastHashMap<RuntimeKey, VariantBuildInputs, RuntimeKeyHash> m_PreviewInputs;
    FastHashMap<RuntimeKey, InteractivePreviewState, RuntimeKeyHash> m_InteractivePreviews;
    FastHashMap<RuntimeKey, uint64_t, RuntimeKeyHash> m_InFlightHashes;
    FlatMap<uint64_t, std::vector<Engine::Renderer::ShadowCasterChangeSphere>> m_PendingCasterChanges;

    mutable std::mutex m_WorkerMutex;
    std::condition_variable m_WorkerCv;
    std::vector<std::thread> m_WorkerThreads;
    bool m_WorkerStop = false;
    FastHashMap<RuntimeKey, AsyncBuildRequest, RuntimeKeyHash> m_PendingAsyncBuilds;
    FastHashMap<RuntimeKey, uint64_t, RuntimeKeyHash> m_LatestRequestedTags;
    FastHashSet<RuntimeKey, RuntimeKeyHash> m_InFlightEntities;
    FastHashMap<RuntimeKey, AsyncBuildResult, RuntimeKeyHash> m_CompletedAsyncBuilds;
    FlatMap<uint64_t, AsyncBuildRequest> m_PendingVariantBuilds;
    FlatMap<uint64_t, uint8_t> m_InFlightVariantHashes;
    FlatMap<uint64_t, CompletedVariantBuild> m_CompletedVariantBuilds;
    std::atomic<bool> m_HasIdleResources{false};
    std::atomic<uint64_t> m_CompletedVariantBuildCount{0u};
};

} // namespace GameEngine::ProcThreeTree
