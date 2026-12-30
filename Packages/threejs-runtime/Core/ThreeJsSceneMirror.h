#pragma once

#include "AssetCore/GUID.h"
#include "Components/Transform.h"
#include "ECS/Entity.h"
#include "Mathematics/Geometry.h"
#include "Mathematics/Matrix4x4.h"
#include "Types/FunctionRef.h"
#include "Types/ScopedSubscription.h"

#include <array>
#include <atomic>
#include <memory>
#include <cstdint>
#include <optional>
#include <span>
#include <string_view>
#include <functional>
#include <string>
#include <unordered_map>
#include <unordered_set>
#include <vector>

namespace GameEngine
{
namespace ECS
{
class World;
}
namespace Engine::Renderer
{
class RenderServices;
class Material;
}
} // namespace GameEngine

namespace GameEngine::ThreeJsRuntime
{

struct SceneMirrorSyncStats
{
    uint32_t TotalNodes = 0;
    uint32_t DirtyTransformNodes = 0;
    uint32_t DirtyMaterialNodes = 0;
    uint32_t DirtyInstanceSlots = 0;
    uint32_t SkippedCleanNodes = 0;
    uint64_t SyncCount = 0;
};

struct MirrorNodeDesc
{
    uint32_t MirrorId = 0;
    uint32_t ParentMirrorId = 0; // 0 = child of root "Three.js Scene" entity
    uint32_t OutlineGeoId = 0;
    int32_t SiblingOrder = 0;
    std::string Name;
    float LocalMatrix[16] = {1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1};
    float WorldMatrix[16] = {1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1};
    bool Visible = true;
    bool PoseBound = false;
    bool HasBounds = false;
    float BoundsMin[3] = {0.0f, 0.0f, 0.0f};
    float BoundsMax[3] = {0.0f, 0.0f, 0.0f};
    bool IsCamera = false;
    bool CameraPerspective = true;
    float CameraFovY = 45.0f;
    float CameraNear = 0.1f;
    float CameraFar = 1000.0f;
    float CameraOrthoSize = 10.0f;

    // Optional PBR material parameters extracted from Three.js Material for Lucia's unified renderer / PathTracingService
    bool HasMaterial = false;
    bool SupportsSharedScene = false;
    bool IsDrawable = false;
    bool IsInstancedMesh = false;
    uint32_t InstanceArrayIndex = 0;
    bool MeshCastsShadows = false;
    bool MeshReceivesShadows = false;
    float BaseColor[4] = {0.8f, 0.8f, 0.8f, 1.0f};
    float Roughness = 0.5f;
    float Metallic = 0.0f;
    float Emissive[3] = {0.0f, 0.0f, 0.0f};
    float EmissiveIntensity = 1.0f;
    bool DoubleSided = false;

    // Optional Three.js Light mirror (0=None, 1=Directional, 2=Point, 3=Spot, 4=Ambient)
    uint8_t LightKind = 0;
    float LightColor[3] = {1.0f, 1.0f, 1.0f};
    float LightIntensity = 1.0f;
    float LightRange = 10.0f;
    float LightInnerAngle = 0.0f;
    float LightOuterAngle = 0.785398f;
    bool LightCastShadow = false;
};

struct NativePathTracingSyncConfig
{
    bool PathTracingEnabled = false;
    int32_t MaxBounces = 4;
    int32_t SamplesPerPixel = 2;
    bool Accumulate = true;
    bool Denoise = true;
    float DenoiseStrength = 1.0f;
    int32_t DenoiseIterations = 3;
    float SkyIntensity = 0.45f;
};

struct UserNodeOverride
{
    uint32_t MirrorId = 0;
    bool HasTransformDelta = false;
    float DeltaPos[3] = {0.0f, 0.0f, 0.0f};
    float DeltaQuat[4] = {0.0f, 0.0f, 0.0f, 1.0f}; // RH (x, y, z, w)
    float ScaleMult[3] = {1.0f, 1.0f, 1.0f};
    bool HasVisibilityOverride = false;
    bool Visible = true;
    bool Deleted = false;
};

/// Maintains live two-way proxy entities in Lucia's ECS::World for the active
/// Three.js scene graph so Hierarchy, Inspector, Scene View picking, and Transform Gizmos work natively.
class ThreeJsSceneMirror
{
public:
    ThreeJsSceneMirror();
    ~ThreeJsSceneMirror();

    ThreeJsSceneMirror(const ThreeJsSceneMirror&) = delete;
    ThreeJsSceneMirror& operator=(const ThreeJsSceneMirror&) = delete;

    void Attach(ECS::World* world, Engine::Renderer::RenderServices* renderServices,
                ECS::EntityHandle authoredRoot = {}, std::function<void()> onStructureChanged = {},
                std::function<void(ECS::EntityHandle)> onRootComponentEdited = {});
    void Shutdown();

    void RegisterOutlineGeometry(uint32_t geoId, const float* positions, uint32_t vertexCount,
                                 const uint32_t* indices, uint32_t indexCount,
                                 const float* normals = nullptr, const float* uvs = nullptr);
    void SetPresentation(bool sharedScene, const NativePathTracingSyncConfig& ptConfig);
    bool UsesNativePresentation() const { return IsSharedSceneActive() || IsNativePathTracingActive(); }
    bool IsSharedSceneActive() const { return m_SharedScene; }
    bool IsNativePathTracingActive() const { return m_NativePtConfig.PathTracingEnabled; }
    void PullUserEdits(std::vector<UserNodeOverride>& outOverrides);
    void PullUserEdits(std::vector<UserNodeOverride>& outOverrides, bool& outResetJsOverrides);
    bool RefreshRenderer();
    uint64_t GeometryGeneration() const { return m_GeometryGeneration; }
    SceneMirrorSyncStats GetLastSyncStats() const { return m_LastSyncStats; }

    void EnumeratePickableEntities(const std::function<void(ECS::EntityHandle)>& emit) const;
    bool IsPickableEntity(ECS::EntityHandle entity) const;
    uint64_t GetMeshGpuHandleId(ECS::EntityHandle entity) const;
    size_t OwnedEntityCount() const;
    bool HasPendingReplayOverrides() const
    {
        return m_PendingResetJsOverrides || !m_PendingReplayOverrides.empty();
    }
    ECS::EntityHandle RootEntity() const { return m_RootEntity; }
    bool IsAttached() const { return m_World != nullptr; }
    ECS::World* World() const { return m_World; }
    /// The authored entity's current pose in the host's Three.js coordinate space.
    std::optional<std::array<double, 16>> ReadAuthoredPose(std::string_view id, bool refreshIndex = true);

private:
    friend class NativeWebGLBridge;

    struct InstanceBatch
    {
        static constexpr size_t kInstancesPerRange = 64;
        using SourceMatrix = std::array<float, 16>;
        using SourceColor = std::array<float, 3>;

        struct Range
        {
            Mathematics::AABB Bounds = Mathematics::AABB::Empty();
            uint64_t DirtyMatrices = 0;
            uint64_t DirtyColors = 0;
        };

        // Read a borrowed typed-array view synchronously. Keep dirty bits until renderer submission.
        void Update(std::span<const uint8_t> bytes, const Mathematics::BoundingBox& meshBounds);
        void UpdateColors(std::span<const uint8_t> bytes);
        bool IsDirty(size_t index) const;
        bool IsColorDirty(size_t index) const;
        Mathematics::Vector4 ColorPayload(size_t index) const;
        void ClearDirtyRanges();

        std::vector<SourceMatrix> Source;
        std::vector<SourceColor> Colors;
        std::vector<std::optional<Mathematics::Matrix4x4>> Matrices;
        std::vector<Range> Ranges;
        std::vector<uint32_t> Rows;
        Mathematics::BoundingBox MeshBounds{};
        Mathematics::AABB Bounds = Mathematics::AABB::Empty();
        Components::WorldTransform LastWorldPose{};
        uint64_t LastMeshHandle = 0;
        const Engine::Renderer::Material* LastDrawMaterial = nullptr;
        uint32_t LastMeshIndex = ~0u;
        uint32_t LastMaterialIndex = ~0u;
        uint32_t LastFlags = 0u;
    };

    using ReadInstanceAttributes = FunctionRef<void(uint32_t, InstanceBatch&, const Mathematics::BoundingBox&)>;
    void SyncFromScene(std::span<const MirrorNodeDesc> nodes, ReadInstanceAttributes readInstanceAttributes);

    struct RegisteredMesh
    {
        GUID Guid{};
        uint64_t GpuHandleId = 0;
    };

    struct TrackedNode
    {
        ECS::EntityHandle Entity{};
        uint32_t ParentMirrorId = 0;
        uint32_t OutlineGeoId = 0;
        Components::Transform LastWrittenTransform{};
        bool LastEnabled = true;
        bool PoseBound = false;
        bool HasBounds = false;
        float BoundsMin[3] = {0.0f, 0.0f, 0.0f};
        float BoundsMax[3] = {0.0f, 0.0f, 0.0f};
        std::string LastName;
        std::string NodePath;

        // Native rendering / PathTracingService sync cache
        bool HasNativeMeshRenderer = false;
        uint64_t LastRegisteredMeshGpuId = 0;
        bool MeshRendererDirty = true;
        bool HasMaterialDesc = false;
        bool SupportsSharedScene = false;
        bool IsDrawable = false;
        bool ReportedUnsupportedDrawable = false;
        bool IsInstancedMesh = false;
        std::unique_ptr<InstanceBatch> Instances;
        bool InstanceMaterialChanged = false;
        bool MeshCastsShadows = false;
        bool MeshReceivesShadows = false;
        bool HasNativeMaterial = false;
        bool MaterialDocDirty = true;
        GUID NativeMaterialGuid{};
        float LastBaseColor[4] = {0.8f, 0.8f, 0.8f, 1.0f};
        float LastRoughness = 0.5f;
        float LastMetallic = 0.0f;
        float LastEmissive[3] = {0.0f, 0.0f, 0.0f};
        float LastEmissiveIntensity = 1.0f;
        bool LastDoubleSided = false;

        bool HasNativeLight = false;
        bool LightDirty = true;
        uint8_t LastLightKind = 0;
        float LastLightColor[3] = {1.0f, 1.0f, 1.0f};
        float LastLightIntensity = 1.0f;
        float LastLightRange = 10.0f;
        float LastLightInnerAngle = 0.0f;
        float LastLightOuterAngle = 0.785398f;
        bool LastLightCastShadow = false;
    };

    void EnsureRootEntity();
    void SyncNativePathTracingVolume();
    void SyncTrackedNodeNativeRenderables(uint32_t mirrorId, TrackedNode& tracked);
    void ClearTrackedNodeNativeRenderables(TrackedNode& tracked);
    void DestroyNativePathTracingVolume();
    struct InstanceSubmissionScratch;
    void SubmitInstancedMeshes();
    void ReleaseInstanceRows(TrackedNode& node);
    void TrimInstanceRows(TrackedNode& node, size_t count);
    bool HasCurrentRenderer() const;

    ECS::World* m_World = nullptr;
    Engine::Renderer::RenderServices* m_RenderServices = nullptr;
    ScopedSubscription m_InstanceSubmission;
    std::unique_ptr<InstanceSubmissionScratch> m_InstanceScratch;
    std::weak_ptr<std::atomic<bool>> m_RenderServicesLifetime;
    uint64_t m_RendererGeneration = 0;
    uint64_t m_GeometryGeneration = 0;
    uint64_t m_GuidSalt = 0;
    std::function<void()> m_OnStructureChanged;
    std::function<void(ECS::EntityHandle)> m_OnRootComponentEdited;
    ECS::EntityHandle m_RootEntity{};
    ECS::EntityHandle m_NativePtVolumeEntity{};
    bool m_OwnsRootEntity = false;
    bool m_SharedScene = false;
    NativePathTracingSyncConfig m_NativePtConfig{};
    bool m_PendingResetJsOverrides = false;
    std::unordered_set<uint32_t> m_AppliedSavedOverrideIds;
    std::vector<UserNodeOverride> m_PendingReplayOverrides;
    std::unordered_map<uint32_t, TrackedNode> m_Nodes;
    std::unordered_map<std::string, ECS::EntityHandle> m_AuthoredPoseSources;
    std::unordered_map<uint64_t, uint32_t> m_EntityBitsToMirrorId;
    std::unordered_map<uint32_t, RegisteredMesh> m_RegisteredMeshes;
    SceneMirrorSyncStats m_LastSyncStats{};
};

} // namespace GameEngine::ThreeJsRuntime
