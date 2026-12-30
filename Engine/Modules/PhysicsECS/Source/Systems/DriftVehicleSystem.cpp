// Adapted from diffusionstudio/fuji-drift (MIT License, Copyright (c) 2026 Diffusion Studio Inc.).

#include "PhysicsECS/Systems/DriftVehicleSystem.h"

#include "Components/Transform.h"
#include "Components/TransformDirtyFeed.h"
#include "ECS/Query.h"
#include "ECS/World.h"
#include "Mathematics/Interpolation.h"
#include "Physics/PhysicsWorld.h"
#include "PhysicsECS/Components/DriftVehicleController.h"
#include "PhysicsECS/Components/PhysicsBody.h"
#include "PhysicsECS/Components/WheeledVehicle.h"
#include "PhysicsECS/PhysicsWorldService.h"
#include "Types/FlatMap.h"

#include <algorithm>
#include <atomic>
#include <cmath>
#include <mutex>

namespace GameEngine::PhysicsECS
{
namespace
{

std::atomic<const Physics::ISurfaceHeightAndMaterialSampler*> s_GlobalSurfaceSampler{nullptr};

struct DriftVehicleRuntimeStore
{
    std::mutex Mutex;
    std::uint64_t NextId = 1u;
    std::uint64_t LastWorldGeneration = 0u;
    FlatMap<std::uint64_t, Physics::DriftVehicleModel> Models;
};

DriftVehicleRuntimeStore& GetStore()
{
    static DriftVehicleRuntimeStore s_Store;
    return s_Store;
}

Physics::DriftVehicleConfig BuildConfigFromComponent(const Components::DriftVehicleController& comp)
{
    Physics::DriftVehicleConfig cfg = Physics::MakeSportCoupeConfig();
    if (comp.preset == 1u)
        cfg = Physics::MakeRallySedanConfig();
    else if (comp.preset == 2u)
        cfg = Physics::MakeOffroadTruckConfig();

    if (comp.wheelbase > 0.5f)
        cfg.Wheelbase = comp.wheelbase;
    if (comp.wheelRadius > 0.05f)
        cfg.WheelRadius = comp.wheelRadius;
    if (comp.frontTrack > 0.2f)
        cfg.FrontTrack = comp.frontTrack;
    if (comp.rearTrack > 0.2f)
        cfg.RearTrack = comp.rearTrack;
    if (comp.massKg > 100.0f)
        cfg.MassKg = comp.massKg;

    const uint32 mode = std::min<uint32>(comp.drivetrainMode, 2u);
    cfg.Drivetrain = static_cast<Physics::DrivetrainMode>(mode);
    cfg.RearTorqueBiasGrip = Math::Clamp01(comp.rearTorqueBiasGrip);
    cfg.RearTorqueBiasSlide = Math::Clamp01(comp.rearTorqueBiasSlide);
    cfg.PowerScale = std::max(0.1f, comp.powerScale);
    cfg.GripScale = std::max(0.1f, comp.gripScale);
    cfg.SuspensionStiffness = std::max(10.0f, comp.suspensionStiffness);
    cfg.SuspensionDamping = std::max(1.0f, comp.suspensionDamping);
    cfg.MaxSteerRadians = std::clamp(comp.maxSteerRadians, 0.1f, 1.2f);
    return cfg;
}

float32 ExtractYawRadians(const Mathematics::Quaternion& rot) noexcept
{
    const Mathematics::Vector3 fwd = rot.Rotate(Mathematics::Vector3(0.0f, 0.0f, -1.0f));
    return std::atan2(fwd.x, -fwd.z);
}

void CopyTelemetryToComponent(const Physics::DriftVehicleState& state,
                              Components::DriftVehicleController& comp) noexcept
{
    comp.forwardSpeedMps = state.ForwardSpeed;
    comp.sidewaysSpeedMps = state.SidewaysSpeed;
    comp.speedMps = std::hypot(state.ForwardSpeed, state.SidewaysSpeed);
    comp.bodySlipAngleRadians = state.BodySlipAngle;
    comp.engineRpm = state.Rpm;
    comp.currentGear = state.Gear;
    comp.skidIntensity = state.Skid;
    comp.boost = state.Boost;
    comp.rearTorqueSplit = state.RearTorqueSplit;
    comp.afterfireIntensity = state.Afterfire.Intensity;
    comp.afterfireActive = state.Afterfire.Active;
    comp.nitroActive = state.Afterfire.NitroActive;
    comp.nitroCooldownSeconds = state.Afterfire.NitroCooldownRemainingSeconds;
    comp.rumbleLow = state.RumbleLow;
    comp.rumbleHigh = state.RumbleHigh;

    uint32 grounded = 0u;
    for (const auto& wheel : state.Wheels)
    {
        if (wheel.Grounded)
            ++grounded;
    }
    comp.groundedWheelCount = grounded;
    comp.averageWheelRotation = 0.5f * (state.FrontSpin + state.RearSpin);
    comp.chaseCameraPosition = state.ChaseCamera.CameraPosition;
    comp.chaseCameraLookTarget = state.ChaseCamera.LookTarget;
    comp.chaseCameraFovBoostDegrees = state.ChaseCamera.FovBoostDegrees;
    comp.chaseCameraBankAngle = state.ChaseCamera.BankAngle;
}

} // namespace

DriftVehicleSystem::DriftVehicleSystem(const Physics::ISurfaceHeightAndMaterialSampler* sampler)
    : m_Sampler(sampler)
{
}

void DriftVehicleSystem::SetGlobalSurfaceSampler(
    const Physics::ISurfaceHeightAndMaterialSampler* sampler) noexcept
{
    s_GlobalSurfaceSampler.store(sampler, std::memory_order_release);
}

const Physics::ISurfaceHeightAndMaterialSampler* DriftVehicleSystem::GetGlobalSurfaceSampler() noexcept
{
    return s_GlobalSurfaceSampler.load(std::memory_order_acquire);
}

bool DriftVehicleSystem::CopyVehicleState(std::uint64_t runtimeId, Physics::DriftVehicleState& outState)
{
    if (runtimeId == 0u)
        return false;
    auto& store = GetStore();
    std::lock_guard<std::mutex> lock(store.Mutex);
    const Physics::DriftVehicleModel* model = store.Models.Find(runtimeId);
    if (!model)
        return false;
    outState = model->GetState();
    return true;
}

void DriftVehicleSystem::ClearRuntimeState()
{
    auto& store = GetStore();
    std::lock_guard<std::mutex> lock(store.Mutex);
    store.Models.Clear();
    store.NextId = 1u;
    store.LastWorldGeneration = 0u;
}

void DriftVehicleSystem::Update(ECS::World& world, float32 deltaTime)
{
    const std::uint64_t gen = PhysicsWorldService::GetWorldGeneration();
    const Physics::ISurfaceHeightAndMaterialSampler* sampler =
        m_Sampler ? m_Sampler : GetGlobalSurfaceSampler();
    Physics::PhysicsWorld* pw = PhysicsWorldService::TryGet();

    auto& store = GetStore();
    std::lock_guard<std::mutex> lock(store.Mutex);
    if (store.LastWorldGeneration != gen)
    {
        store.Models.Clear();
        store.LastWorldGeneration = gen;
    }

    auto query = world.Query<ECS::Write<Components::DriftVehicleController>,
                             ECS::Optional<Components::Transform>,
                             ECS::Optional<Components::WorldTransform>,
                             ECS::Optional<Components::PhysicsBody>,
                             ECS::Optional<Components::WheeledVehicle>>();
    query.Each(
        [&](ECS::EntityHandle entity,
            Components::DriftVehicleController& ctrl,
            Components::Transform* transform,
            Components::WorldTransform* worldTransform,
            Components::PhysicsBody* body,
            Components::WheeledVehicle* wheeled)
        {
            if (ctrl.initialized && ctrl.worldGeneration != gen)
            {
                ctrl.initialized = false;
                ctrl.runtimeId = 0u;
            }

            Physics::DriftVehicleModel* model =
                (ctrl.runtimeId != 0u) ? store.Models.Find(ctrl.runtimeId) : nullptr;
            if (!ctrl.initialized || !model)
            {
                const std::uint64_t id = store.NextId++;
                Physics::DriftVehicleModel newModel(BuildConfigFromComponent(ctrl));
                const Mathematics::WorldPosition initPos =
                    transform ? transform->Position
                              : (worldTransform ? worldTransform->Position : Mathematics::WorldPosition{});
                const float32 initYaw =
                    transform ? ExtractYawRadians(transform->GetRotation()) : 0.0f;
                newModel.Reset(initPos, initYaw, sampler);
                ctrl.runtimeId = id;
                ctrl.worldGeneration = gen;
                ctrl.initialized = true;
                model = &store.Models.InsertOrAssign(id, std::move(newModel));
            }
            else
            {
                model->SetConfig(BuildConfigFromComponent(ctrl));
            }

            if (ctrl.resetRequested)
            {
                const Mathematics::WorldPosition resetPos =
                    transform ? transform->Position
                              : (worldTransform ? worldTransform->Position : Mathematics::WorldPosition{});
                const float32 resetYaw =
                    transform ? ExtractYawRadians(transform->GetRotation()) : 0.0f;
                model->Reset(resetPos, resetYaw, sampler);
                ctrl.resetRequested = false;

                if (ctrl.syncToPhysicsBody && pw && body && body->initialized &&
                    body->motionType == Physics::MotionType::Kinematic && pw->IsBodyValid(body->body))
                {
                    pw->SetBodyTransform(body->body,
                                         Physics::Transform{resetPos, model->GetChassisRotation()});
                }
            }

            if (ctrl.enabled && deltaTime > 0.0f)
            {
                Physics::DriftVehicleInput input{};
                input.Steer = std::clamp(ctrl.steer, -1.0f, 1.0f);
                input.Throttle = Math::Clamp01(ctrl.throttle);
                input.Brake = Math::Clamp01(ctrl.brake);
                input.Handbrake = ctrl.handbrake;
                input.Nitro = ctrl.nitro;
                model->Advance(static_cast<float64>(deltaTime), input, sampler);
            }

            const Physics::DriftVehicleState& state = model->GetState();
            CopyTelemetryToComponent(state, ctrl);

            const Physics::Quaternion chassisRot = model->GetChassisRotation();
            if (ctrl.driveTransform)
            {
                if (transform)
                {
                    const Mathematics::Vector3 scale = transform->GetScale();
                    *transform = Components::Transform::FromTRS(state.Position, chassisRot, scale);
                }
                if (worldTransform)
                {
                    const Mathematics::Vector3 scale =
                        transform ? transform->GetScale() : Mathematics::Vector3(1.0f, 1.0f, 1.0f);
                    const Components::Transform composed =
                        Components::Transform::FromTRS(state.Position, chassisRot, scale);
                    worldTransform->Position = composed.Position;
                    worldTransform->Basis = composed.Basis;
                    Components::BumpWorldTransform(world, entity, *worldTransform);
                }
            }

            if (ctrl.syncToPhysicsBody && pw && body && body->initialized &&
                body->motionType == Physics::MotionType::Kinematic && pw->IsBodyValid(body->body) &&
                deltaTime > 0.0f)
            {
                pw->MoveKinematic(body->body,
                                  Physics::Transform{state.Position, chassisRot},
                                  deltaTime);
            }

            // Mirror telemetry into WheeledVehicle only when its Jolt solver is disabled so the two never fight.
            if (wheeled && !wheeled->enabled)
            {
                wheeled->engineRpm = ctrl.engineRpm;
                wheeled->currentGear = ctrl.currentGear;
                wheeled->speedMps = ctrl.speedMps;
                wheeled->groundedWheelCount = ctrl.groundedWheelCount;
                wheeled->averageWheelRotation = ctrl.averageWheelRotation;
            }
        });
}

} // namespace GameEngine::PhysicsECS
