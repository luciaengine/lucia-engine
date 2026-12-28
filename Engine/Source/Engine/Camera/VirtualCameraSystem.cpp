#include "Engine/Camera/VirtualCameraSystem.h"

#include "Components/Transform.h"
#include "ECS/ECSTemplates.h"
#include "Mathematics/Angle.h"
#include "Mathematics/Geometry.h"
#include "Mathematics/Vector2.h"
#include "Mathematics/Vector3.h"
#include "Mathematics/WorldPosition.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <utility>

namespace GameEngine::Camera
{

namespace
{

Mathematics::Vector3 ResolveTargetPosition(const ECS::World& world, uint64_t targetBits)
{
    if (targetBits == 0u)
    {
        return Mathematics::Vector3{0.0f, 0.0f, 0.0f};
    }

    const ECS::EntityHandle target = ECS::EntityHandle::FromBits(targetBits);
    if (!target.IsValid() || !world.IsValid(target))
    {
        return Mathematics::Vector3{0.0f, 0.0f, 0.0f};
    }

    const Components::WorldTransform* worldTransform = world.GetComponent<Components::WorldTransform>(target);
    const Components::Transform* localTransform = world.GetComponent<Components::Transform>(target);
    if (worldTransform != nullptr && worldTransform->HoldsPose(localTransform != nullptr))
    {
        return worldTransform->Position - Mathematics::WorldPosition{};
    }
    if (localTransform != nullptr)
    {
        return localTransform->Position - Mathematics::WorldPosition{};
    }
    return Mathematics::Vector3{0.0f, 0.0f, 0.0f};
}

Mathematics::Vector3 ComputeDirectionFromAngles(float yawRadians, float pitchRadians)
{
    const float cosPitch = std::cos(pitchRadians);
    return Mathematics::Vector3{
        std::sin(yawRadians) * cosPitch,
        std::sin(pitchRadians),
        std::cos(yawRadians) * cosPitch}.NormalizeOr(Mathematics::Vector3{0.0f, 0.0f, 1.0f});
}

} // namespace

VirtualCameraSystem::WorldCameraState& VirtualCameraSystem::GetOrCreateWorldState(uint64_t worldId)
{
    return m_WorldStates[worldId];
}

const VirtualCameraSystem::WorldCameraState* VirtualCameraSystem::FindWorldState(uint64_t worldId) const
{
    const auto it = m_WorldStates.find(worldId);
    return it != m_WorldStates.end() ? &it->second : nullptr;
}

void VirtualCameraSystem::SetSphereCastCallback(SphereCastCallback callback)
{
    m_SphereCast = std::move(callback);
}

void VirtualCameraSystem::AddTrauma(ECS::World& world, ECS::EntityHandle entity, float amount)
{
    if (!entity.IsValid() || amount <= 0.0f || !std::isfinite(amount))
    {
        return;
    }

    Components::VirtualCameraRig* rig = world.GetComponentForWrite<Components::VirtualCameraRig>(entity);
    if (rig == nullptr)
    {
        return;
    }
    rig->ShakeTrauma = std::clamp(rig->ShakeTrauma + amount, 0.0f, 1.0f);
}

const CameraPose* VirtualCameraSystem::GetBlendedPose(const ECS::World& world) const
{
    const WorldCameraState* state = FindWorldState(world.GetWorldId());
    if (state == nullptr || state->Stack.GetCameraCount() == 0u)
    {
        return nullptr;
    }
    return &state->Stack.GetCurrentPose();
}

void VirtualCameraSystem::ClearWorld(uint64_t worldId)
{
    m_WorldStates.erase(worldId);
}

void VirtualCameraSystem::Update(ECS::World& world, float32 deltaTime)
{
    WorldCameraState& state = GetOrCreateWorldState(world.GetWorldId());

    for (auto it = state.Rigs.begin(); it != state.Rigs.end();)
    {
        const ECS::EntityHandle entity = ECS::EntityHandle::FromBits(it->first);
        if (!world.IsValid(entity) || !world.HasComponent<Components::VirtualCameraRig>(entity))
        {
            state.Stack.RemoveCamera(it->second.StackId);
            it = state.Rigs.erase(it);
        }
        else
        {
            ++it;
        }
    }

    world.Query<ECS::Write<Components::VirtualCameraRig>, ECS::Write<Components::Transform>>().Each(
        [&](ECS::EntityHandle entity,
            Components::VirtualCameraRig& rig,
            Components::Transform& transform)
        {
            const uint64_t entityBits = entity.Bits();
            RigRuntimeState& runtime = state.Rigs[entityBits];
            if (runtime.StackId == kInvalidVirtualCameraId)
            {
                runtime.StackId = state.NextStackId++;
            }

            if (!rig.Active)
            {
                state.Stack.SetCameraEnabled(runtime.StackId, false);
                return;
            }

            const Mathematics::Vector3 targetPos = ResolveTargetPosition(world, rig.FollowTargetBits);
            const float yawRad = Mathematics::ToRadians(rig.YawDeg);
            const float pitchRad = Mathematics::ToRadians(rig.PitchDeg);
            const float armLength = std::max(rig.ArmLength, 0.1f);
            const float damping = std::max(rig.Damping, 0.0f);

            CameraPose basePose{};
            switch (rig.Mode)
            {
            case Components::VirtualCameraMode::ThirdPerson:
            {
                ThirdPersonCameraConfig tpConfig = runtime.ThirdPerson.GetConfig();
                tpConfig.DefaultDistance = armLength;
                tpConfig.MinDistance = std::min(tpConfig.MinDistance, armLength);
                tpConfig.MaxDistance = std::max(tpConfig.MaxDistance, armLength);
                tpConfig.PivotOffset = Mathematics::Vector3{0.0f, rig.HeightOffset, 0.0f};
                tpConfig.FollowDamping = damping;
                runtime.ThirdPerson.SetConfig(tpConfig);
                if (!runtime.ThirdPersonInitialized)
                {
                    runtime.ThirdPerson.Reset(targetPos, yawRad, pitchRad);
                    runtime.ThirdPersonInitialized = true;
                }
                runtime.ThirdPerson.SetOrbitAngles(yawRad, pitchRad);
                runtime.ThirdPerson.SetDesiredDistance(armLength);
                basePose = runtime.ThirdPerson.Update(deltaTime, targetPos, m_SphereCast).Pose;
                break;
            }
            case Components::VirtualCameraMode::Follow2D:
            {
                FollowCamera2DConfig followConfig = runtime.Follow2D.GetConfig();
                followConfig.BaseOffset = Mathematics::Vector2{0.0f, rig.HeightOffset};
                followConfig.HorizontalDamping = damping;
                followConfig.VerticalDamping = damping;
                runtime.Follow2D.SetConfig(followConfig);
                const Mathematics::Vector2 target2D{targetPos.x, targetPos.y};
                if (!runtime.Follow2DInitialized)
                {
                    runtime.Follow2D.Reset(target2D);
                    runtime.Follow2DInitialized = true;
                }
                (void)runtime.Follow2D.Update(deltaTime, target2D);
                basePose = runtime.Follow2D.BuildCameraPose(-armLength);
                break;
            }
            case Components::VirtualCameraMode::Framing:
            {
                const float halfExtent = std::max(0.5f, std::abs(rig.HeightOffset) * 0.5f);
                const Mathematics::Vector3 center =
                    targetPos + Mathematics::Vector3{0.0f, rig.HeightOffset * 0.5f, 0.0f};
                const Mathematics::AABB subjectBounds{
                    center - Mathematics::Vector3{halfExtent, halfExtent, halfExtent},
                    center + Mathematics::Vector3{halfExtent, halfExtent, halfExtent}};
                SubjectFramingConfig framingConfig;
                framingConfig.ViewDirection = ComputeDirectionFromAngles(yawRad, pitchRad);
                framingConfig.MinDistance = std::max(armLength, 0.25f);
                const std::array<Mathematics::AABB, 1> samples{subjectBounds};
                const SubjectFramingResult solved = SolveSubjectFraming(samples, framingConfig);
                basePose = solved.Success ? solved.Pose : basePose;
                break;
            }
            }

            runtime.Shake.SetTrauma(std::clamp(rig.ShakeTrauma, 0.0f, 1.0f));
            const CameraShakeOffset shakeOffset = runtime.Shake.Update(deltaTime);
            rig.ShakeTrauma = runtime.Shake.GetTrauma();

            const CameraPose finalPose = shakeOffset.ApplyToPose(basePose);
            transform = Components::Transform::FromTRS(
                Mathematics::WorldPosition::FromVector3(finalPose.Position),
                finalPose.Rotation,
                Mathematics::Vector3{1.0f, 1.0f, 1.0f});

            VirtualCamera stackCamera;
            stackCamera.Id = runtime.StackId;
            stackCamera.Enabled = true;
            stackCamera.Priority = 0;
            stackCamera.Pose = finalPose;
            state.Stack.RegisterOrUpdateCamera(stackCamera);
        });

    (void)state.Stack.Update(deltaTime);
}

} // namespace GameEngine::Camera
