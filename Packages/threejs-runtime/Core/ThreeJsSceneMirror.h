#pragma once

#include "AssetCore/GUID.h"
#include "Components/Transform.h"
#include "ECS/Entity.h"

#include <cstdint>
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
}
} // namespace GameEngine

namespace GameEngine::ThreeJsRuntime
{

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
    bool HasBounds = false;
    float BoundsMin[3] = {0.0f, 0.0f, 0.0f};
    float BoundsMax[3] = {0.0f, 0.0f, 0.0f};
    bool IsCamera = false;
    bool CameraPerspective = true;
    float CameraFovY = 45.0f;
    float CameraNear = 0.1f;
    float CameraFar = 1000.0f;
    float CameraOrthoSize = 10.0f;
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
    ThreeJsSceneMirror() = default;
    ~ThreeJsSceneMirror();

    ThreeJsSceneMirror(const ThreeJsSceneMirror&) = delete;
    ThreeJsSceneMirror& operator=(const ThreeJsSceneMirror&) = delete;

    void Attach(ECS::World* world, Engine::Renderer::RenderServices* renderServices,
                ECS::EntityHandle authoredRoot = {}, std::function<void()> onStructureChanged = {},
                std::function<void(ECS::EntityHandle)> onRootComponentEdited = {});
    void Shutdown();

    void RegisterOutlineGeometry(uint32_t geoId, const float* positions, uint32_t vertexCount,
                                 const uint32_t* indices, uint32_t indexCount);
    void PullUserEdits(std::vector<UserNodeOverride>& outOverrides);
    void PullUserEdits(std::vector<UserNodeOverride>& outOverrides, bool& outResetJsOverrides);
    void SyncFromScene(const std::vector<MirrorNodeDesc>& nodes);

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

private:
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
        bool HasBounds = false;
        float BoundsMin[3] = {0.0f, 0.0f, 0.0f};
        float BoundsMax[3] = {0.0f, 0.0f, 0.0f};
        std::string LastName;
        std::string NodePath;
    };

    void EnsureRootEntity();

    ECS::World* m_World = nullptr;
    Engine::Renderer::RenderServices* m_RenderServices = nullptr;
    uint64_t m_GuidSalt = 0;
    std::function<void()> m_OnStructureChanged;
    std::function<void(ECS::EntityHandle)> m_OnRootComponentEdited;
    ECS::EntityHandle m_RootEntity{};
    bool m_OwnsRootEntity = false;
    bool m_PendingResetJsOverrides = false;
    std::unordered_set<uint32_t> m_AppliedSavedOverrideIds;
    std::vector<UserNodeOverride> m_PendingReplayOverrides;
    std::unordered_map<uint32_t, TrackedNode> m_Nodes;
    std::unordered_map<uint64_t, uint32_t> m_EntityBitsToMirrorId;
    std::unordered_map<uint32_t, RegisteredMesh> m_RegisteredMeshes;
};

} // namespace GameEngine::ThreeJsRuntime
