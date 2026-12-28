#pragma once

#include "Core/EngineAPI.h"
#include "ECS/Systems.h"
#include "Engine/Camera/CameraShake.h"
#include "Engine/Camera/FollowCamera2D.h"
#include "Engine/Camera/SubjectFraming.h"
#include "Engine/Camera/ThirdPersonCamera.h"
#include "Engine/Camera/VirtualCameraComponent.h"
#include "Engine/Camera/VirtualCameraRig.h"

#include <cstdint>
#include <unordered_map>

namespace GameEngine::Camera
{

/// ECS system ticking Components::VirtualCameraRig entities using ThirdPersonCamera,
/// FollowCamera2D, SubjectFraming, CameraShake, and VirtualCameraRig stack blending to
/// drive Components::Transform cleanly.
class VirtualCameraSystem : public ECS::ISystem
{
public:
    static constexpr ECS::SystemCadence Cadence = ECS::SystemCadence::Frame;
    static constexpr ECS::SystemRunsIn RunsIn = ECS::SystemRunsIn::PlayOnly;

    GE_API VirtualCameraSystem() = default;

    const char* GetName() const override { return "VirtualCameraSystem"; }
    bool RequiresExclusiveUpdate() const override { return true; }
    GE_API void Update(ECS::World& world, float32 deltaTime) override;

    /// Optional occlusion sphere-cast callback forwarded to ThirdPersonCamera rigs.
    GE_API void SetSphereCastCallback(SphereCastCallback callback);

    /// Adds trauma in [0, 1] to the specified camera rig entity.
    GE_API void AddTrauma(ECS::World& world, ECS::EntityHandle entity, float amount);

    /// Returns the blended pose produced by the per-world VirtualCameraRig stack.
    GE_API const CameraPose* GetBlendedPose(const ECS::World& world) const;

    /// Removes cached runtime state for a world.
    GE_API void ClearWorld(uint64_t worldId);

private:
    struct RigRuntimeState
    {
        VirtualCameraId StackId = kInvalidVirtualCameraId;
        ThirdPersonCamera ThirdPerson{};
        FollowCamera2D Follow2D{};
        CameraShake Shake{};
        bool ThirdPersonInitialized = false;
        bool Follow2DInitialized = false;
    };

    struct WorldCameraState
    {
        VirtualCameraRig Stack{};
        VirtualCameraId NextStackId = 1u;
        std::unordered_map<uint64_t, RigRuntimeState> Rigs;
    };

    WorldCameraState& GetOrCreateWorldState(uint64_t worldId);
    const WorldCameraState* FindWorldState(uint64_t worldId) const;

    SphereCastCallback m_SphereCast;
    std::unordered_map<uint64_t, WorldCameraState> m_WorldStates;
};

} // namespace GameEngine::Camera
