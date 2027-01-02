#pragma once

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

namespace GameEngine::CrayonHumans
{

/// Applies live stylized body proportions, A/T rest-pose normalization, and preview poses
/// to SkeletonStore and entity Transform scale.
class CrayonCharacterSystem : public ECS::ISystem
{
  public:
    explicit CrayonCharacterSystem(Engine::Renderer::RenderServices* renderServices = nullptr);
    ~CrayonCharacterSystem() override = default;

    const char* GetName() const override { return "CrayonCharacterSystem"; }
    bool RequiresExclusiveUpdate() const override { return true; }
    bool HasScheduledWork(ECS::World& world) override;
    void Update(ECS::World& world, float32 deltaTime) override;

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

} // namespace GameEngine::CrayonHumans
