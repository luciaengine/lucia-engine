#pragma once

#include "AjianGaitController.h"
#include "AjianMotionBridge.h"
#include "Animation/PoseToSkinMatrices.h"
#include "Components/HierarchyQueries.h"
#include "ECS/ECS.h"
#include "ECS/Systems.h"

#include <cstdint>
#include <vector>

namespace GameEngine::Engine::Renderer
{
class RenderServices;
}

namespace GameEngine::AjianMotion
{

/// Evaluates procedural locomotion, Skills65 presets, sparse 7/13/21-pose reconstruction,
/// or an imported AjianMotionClip per entity and writes CompactSkinMatrices + ExternalPoseActive = true
/// into SkeletonStore.
class AjianMotionSystem : public ECS::ISystem
{
  public:
    explicit AjianMotionSystem(Engine::Renderer::RenderServices* renderServices = nullptr);
    ~AjianMotionSystem() override = default;

    const char* GetName() const override { return "AjianMotionSystem"; }
    bool RequiresExclusiveUpdate() const override { return true; }
    bool HasScheduledWork(ECS::World& world) override;
    void Update(ECS::World& world, float32 deltaTime) override;

    static void SetEntityClip(std::uint64_t worldId, ECS::EntityHandle entity, AjianMotionClip clip);
    static void ClearEntityClip(std::uint64_t worldId, ECS::EntityHandle entity);
    static bool GetRuntimeReadout(std::uint64_t worldId,
                                  ECS::EntityHandle entity,
                                  float& outPhaseRadians,
                                  float& outGestureTimeSeconds,
                                  std::uint32_t& outMappedBones);

    static void ReleaseEntity(std::uint64_t worldId, ECS::EntityHandle entity);
    static void ClearWorld(std::uint64_t worldId);
    static void ClearAll();

  private:
    Engine::Renderer::RenderServices* m_RenderServices = nullptr;
    Components::ParentRelationIndex m_ParentIndex;
    std::vector<ECS::EntityHandle> m_Subtree;
    Animation::AnimationPose m_Pose;
    Animation::PoseSampleWorkspace m_Workspace;
};

} // namespace GameEngine::AjianMotion
