#pragma once

#include "Animation/Facial/FacialPose.h"
#include "ECS/ECS.h"
#include "ECS/Systems.h"

#include <cstdint>

namespace GameEngine::Audio2Face
{

/// Evaluates audio-driven 52-channel facial animation each frame and writes
/// MorphTargetWeights (value-gated, bumping `version`) plus optional child face-rig transforms.
class Audio2FaceSystem : public ECS::ISystem
{
  public:
    Audio2FaceSystem() = default;
    ~Audio2FaceSystem() override = default;

    const char* GetName() const override { return "Audio2FaceSystem"; }
    bool RequiresExclusiveUpdate() const override { return true; }
    bool HasScheduledWork(ECS::World& world) override;
    void Update(ECS::World& world, float32 deltaTime) override;

    static bool GetLastPose(std::uint64_t worldId,
                            ECS::EntityHandle entity,
                            Animation::FacialPose& outPose);
    static void ReleaseEntity(std::uint64_t worldId, ECS::EntityHandle entity);
    static void ClearWorld(std::uint64_t worldId);
    static void ClearAll();
};

} // namespace GameEngine::Audio2Face
