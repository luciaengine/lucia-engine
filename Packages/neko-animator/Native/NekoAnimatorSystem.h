#pragma once

#include "Animation/PoseToSkinMatrices.h"
#include "Components/HierarchyQueries.h"
#include "ECS/ECS.h"
#include "ECS/Systems.h"
#include "NekoAnimator.h"
#include "NekoLimbIK.h"
#include "NekoTimeline.h"

#include <cstddef>
#include <cstdint>
#include <string>
#include <vector>

namespace GameEngine::Engine::Renderer
{
class RenderServices;
}

namespace GameEngine::NekoAnimator
{

struct NekoEntityReadout
{
    float CurrentTime = 0.0f;
    float Duration = 0.0f;
    std::size_t KeyframeCount = 0u;
    float MaxPinErrorMeters = 0.0f;
    std::uint32_t MappedBones = 0u;
    std::string ActiveState;
};

/// Evaluates NekoTimeline + NekoAnimatorEvaluator + analytical 2-bone limb IK & world-space
/// limb pinning, writing CompactSkinMatrices + ExternalPoseActive = true into SkeletonStore.
class NekoAnimatorSystem : public ECS::ISystem
{
  public:
    explicit NekoAnimatorSystem(Engine::Renderer::RenderServices* renderServices = nullptr);
    ~NekoAnimatorSystem() override = default;

    const char* GetName() const override { return "NekoAnimatorSystem"; }
    bool RequiresExclusiveUpdate() const override { return true; }
    bool HasScheduledWork(ECS::World& world) override;
    void Update(ECS::World& world, float32 deltaTime) override;

    static bool GetEntityReadout(std::uint64_t worldId, ECS::EntityHandle entity, NekoEntityReadout& outReadout);
    static void AddKeyframeAtCurrent(std::uint64_t worldId, ECS::EntityHandle entity);
    static void DeleteKeyframeNearest(std::uint64_t worldId, ECS::EntityHandle entity);
    static void StepEntityFrames(std::uint64_t worldId, ECS::EntityHandle entity, int deltaFrames);
    static void SetEntityScrubTime(std::uint64_t worldId, ECS::EntityHandle entity, float timeSeconds);
    static void ResetEntityTimeline(std::uint64_t worldId, ECS::EntityHandle entity);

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

} // namespace GameEngine::NekoAnimator
