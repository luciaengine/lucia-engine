#include "Engine/Rendering/Systems/SurfaceDeformationSystem.h"

#include "Components/Rendering/LocalBounds.h"
#include "Components/Transform.h"
#include "Components/Weather/WeatherManager.h"
#include "ECS/ECSTemplates.h"
#include "ECSModules/Rendering/Systems/SnowPhysicsSystem.h"
#include "Engine/Rendering/RenderServices.h"
#include "Engine/Rendering/SnowFieldFeature.h"
#include "Engine/Rendering/WeatherContactField.h"
#include "Engine/Weather/WeatherSystem.h"
#include "Mathematics/Interpolation.h"
#include "PhysicsECS/Components/BoxColliderShape.h"
#include "PhysicsECS/Components/CapsuleColliderShape.h"
#include "PhysicsECS/Components/CharacterController.h"
#include "PhysicsECS/Components/PhysicsBody.h"
#include "PhysicsECS/Components/SphereColliderShape.h"
#include "PhysicsECS/Components/WheeledVehicle.h"
#include "PhysicsECS/PhysicsWorldService.h"
#include "Physics/PhysicsWorld.h"

#include <algorithm>
#include <cmath>

namespace GameEngine::Engine::Renderer
{
namespace
{

using Mathematics::Quaternion;
using Mathematics::Vector3;
using Mathematics::WorldPosition;

float32 ResolveBodyRadius(ECS::World& world, ECS::EntityHandle entity)
{
    if (const auto* sphere = world.GetComponent<Components::SphereColliderShape>(entity))
        return std::max(0.05f, sphere->radius);
    if (const auto* capsule = world.GetComponent<Components::CapsuleColliderShape>(entity))
        return std::max(0.05f, capsule->radius);
    if (const auto* box = world.GetComponent<Components::BoxColliderShape>(entity))
        return std::max(0.05f, std::min({box->halfExtentsX, box->halfExtentsY, box->halfExtentsZ}));
    if (const auto* bounds = world.GetComponent<Components::LocalBounds>(entity))
    {
        const Vector3& ext = bounds->Box.halfExtents;
        const float32 minExt = std::min({ext.x, ext.y, ext.z});
        if (minExt > 0.02f)
            return minExt;
    }
    return 0.45f;
}

uint64 MakeActorWheelKey(ECS::EntityHandle entity, uint32 slotIndex)
{
    return (static_cast<uint64>(entity.Bits()) << 4u) ^ static_cast<uint64>(slotIndex & 0xFu);
}

} // namespace

SurfaceDeformationSystem::SurfaceDeformationSystem(RenderServices* services)
    : m_Services(services)
{
}

SurfaceDeformationField& SurfaceDeformationSystem::EnableWorld(uint64 worldId, const SurfaceDeformationConfig& config)
{
    auto& entry = m_Worlds.GetOrInsert(worldId);
    entry.Field = std::make_unique<SurfaceDeformationField>(config);
    entry.Vehicles.Clear();
    entry.Characters.Clear();
    entry.Bodies.Clear();
    entry.FxBuffer.clear();
    entry.Enabled = true;
    return *entry.Field;
}

void SurfaceDeformationSystem::DisableWorld(uint64 worldId)
{
    m_Worlds.Erase(worldId);
}

bool SurfaceDeformationSystem::IsWorldEnabled(uint64 worldId) const
{
    const auto* entry = m_Worlds.Find(worldId);
    return entry && entry->Enabled && entry->Field;
}

SurfaceDeformationField* SurfaceDeformationSystem::FindField(uint64 worldId)
{
    auto* entry = m_Worlds.Find(worldId);
    return (entry && entry->Enabled) ? entry->Field.get() : nullptr;
}

const SurfaceDeformationField* SurfaceDeformationSystem::FindField(uint64 worldId) const
{
    const auto* entry = m_Worlds.Find(worldId);
    return (entry && entry->Enabled) ? entry->Field.get() : nullptr;
}

uint32 SurfaceDeformationSystem::ConsumeFxEvents(uint64 worldId, std::vector<SurfaceFxEvent>& outEvents)
{
    outEvents.clear();
    auto* entry = m_Worlds.Find(worldId);
    if (!entry)
        return 0u;
    outEvents.swap(entry->FxBuffer);
    entry->FxBuffer.clear();
    return static_cast<uint32>(outEvents.size());
}

void SurfaceDeformationSystem::StepWorld(ECS::World& world, float32 deltaSeconds)
{
    const uint64 worldId = world.GetWorldId();
    auto* entry = m_Worlds.Find(worldId);
    if (!entry || !entry->Enabled || !entry->Field)
        return;

    SurfaceDeformationField& field = *entry->Field;
    const float32 dt = std::clamp(deltaSeconds, 0.0f, 0.05f);

    if (m_Services)
    {
        if (auto* snowFeature = m_Services->GetFeature<SnowFieldFeature>())
        {
            if (snowFeature->FindTrackField(worldId))
                field.SetExternalSnowTrackField(&snowFeature->AcquireTrackField(worldId));
        }
    }

    const ECS::EntityHandle weatherEntity = WeatherSystem::FindManager(world);
    if (weatherEntity.IsValid())
    {
        if (const auto* manager = world.GetComponent<Components::WeatherManager>(weatherEntity))
        {
            float32 snowDepth = field.GetWeather().SnowDepthMeters;
            if (m_Services)
            {
                if (const WeatherWindGPU* ww = m_Services->FindWorldWeatherWind(worldId))
                    snowDepth = ww->Snow.Cover.x * ww->Snow.Optics.w;
            }
            field.SetWeather(*manager, field.GetWeather().BaseSurface, snowDepth);
        }
    }

    for (auto& pair : entry->Vehicles)
        pair.second.Seen = false;
    for (auto& pair : entry->Characters)
        pair.second.Seen = false;
    for (auto& pair : entry->Bodies)
        pair.second.Seen = false;

    // 1. Wheeled vehicles (reusing SnowPhysicsSystem's chassis wheel contact geometry).
    world.Query<ECS::Read<Components::WheeledVehicle>,
                ECS::Read<Components::PhysicsBody>,
                ECS::Read<Components::WorldTransform>>()
        .Each([&](ECS::EntityHandle entity,
                  const Components::WheeledVehicle& vehicle,
                  const Components::PhysicsBody& body,
                  const Components::WorldTransform& xf)
        {
            if (!vehicle.enabled)
                return;
            auto* physics = PhysicsECS::PhysicsWorldService::TryGet();
            const bool hasPhysicsBody = physics && body.body.IsValid() && physics->IsBodyValid(body.body);
            WorldPosition chassisPos = xf.GetPosition();
            Vector3 velocity{body.linearVelocityX, body.linearVelocityY, body.linearVelocityZ};
            std::vector<SnowWheelContact> wheels;
            if (hasPhysicsBody)
            {
                const Physics::Transform pose = physics->GetBodyTransform(body.body);
                chassisPos = pose.position;
                const Physics::Vector3 lv = physics->GetLinearVelocity(body.body);
                velocity = {lv.x, lv.y, lv.z};
                wheels = SnowPhysicsSystem::ComputeVehicleWheelContacts(vehicle, chassisPos, pose.rotation);
            }
            else
            {
                const uint32 wheelsToBuild = std::clamp(vehicle.wheelCount, 2u, 8u);
                const uint32 pairs = wheelsToBuild / 2u;
                const float32 sweepRadius = std::max(0.08f, vehicle.wheelWidth * (vehicle.tracked ? 0.9f : 0.65f));
                const float32 dropOffset = std::max(0.0f, vehicle.suspensionMaxLength * 0.5f + vehicle.wheelRadius);
                wheels.reserve(pairs * 2u);
                for (uint32 p = 0u; p < pairs; ++p)
                {
                    const float32 t = (pairs > 1u)
                                          ? (1.0f - 2.0f * (static_cast<float32>(p) / static_cast<float32>(pairs - 1u)))
                                          : 0.0f;
                    const float32 zPos = vehicle.chassisHalfLength * t;
                    for (int side : {-1, 1})
                    {
                        const Vector3 worldOffset =
                            xf.Basis.Transform({vehicle.chassisHalfWidth * static_cast<float32>(side), -dropOffset, zPos});
                        const WorldPosition wp = chassisPos + worldOffset;
                        wheels.push_back({{static_cast<float32>(wp.X), static_cast<float32>(wp.Y),
                                           static_cast<float32>(wp.Z)},
                                          sweepRadius,
                                          vehicle.wheelRadius});
                    }
                }
            }
            if (wheels.empty())
                return;

            VehicleHistory& vHistory = entry->Vehicles.GetOrInsert(entity);
            const bool hadHistory = vHistory.WheelCount == wheels.size();
            vHistory.WheelCount = static_cast<uint32>(wheels.size());
            vHistory.Seen = true;

            const float32 speedAbs = std::max(std::abs(vehicle.speedMps), std::hypot(velocity.x, velocity.z));
            const float32 slipEst = Math::Clamp01(std::abs(vehicle.handBrake) * 0.9f +
                                                  std::abs(vehicle.brake) * 0.45f +
                                                  std::abs(vehicle.steer) * std::min(1.0f, speedAbs / 12.0f) * 0.7f);

            for (size_t i = 0u; i < wheels.size(); ++i)
            {
                const SnowWheelContact& wheel = wheels[i];
                const Vector3 prevPos = hadHistory ? vHistory.WheelPositions[i] : wheel.WorldPosition;
                vHistory.WheelPositions[i] = wheel.WorldPosition;

                SurfaceWheelContact contact{};
                contact.StartWorld = prevPos;
                contact.EndWorld = wheel.WorldPosition;
                contact.HalfWidth = std::max(0.08f, wheel.SweepRadius);
                contact.WheelRadius = wheel.WheelRadius;
                contact.LoadScale = 1.0f;
                contact.Slip01 = slipEst;
                contact.SpeedMps = speedAbs;
                contact.ActorId = MakeActorWheelKey(entity, static_cast<uint32>(i));
                field.StampWheel(contact);
            }
        });

    // 2. Character walkers (alternating left/right footsteps).
    world.Query<ECS::Read<Components::CharacterController>, ECS::Read<Components::WorldTransform>>()
        .Each([&](ECS::EntityHandle entity,
                  const Components::CharacterController& cc,
                  const Components::WorldTransform& xf)
        {
            const WorldPosition wp = xf.GetPosition();
            const Vector3 currPos{static_cast<float32>(wp.X), static_cast<float32>(wp.Y), static_cast<float32>(wp.Z)};
            CharacterHistory& ch = entry->Characters.GetOrInsert(entity);
            ch.Seen = true;
            if (!ch.Initialized)
            {
                ch.LastPosition = currPos;
                ch.Initialized = true;
                return;
            }
            const float32 dx = currPos.x - ch.LastPosition.x;
            const float32 dz = currPos.z - ch.LastPosition.z;
            const float32 moved = std::hypot(dx, dz);
            ch.LastPosition = currPos;
            ch.StrideAccumMeters += moved;
            if (ch.StrideAccumMeters < 0.45f)
                return;
            ch.StrideAccumMeters = 0.0f;

            const float32 yaw = std::atan2(dx, dz);
            const float32 side = ch.LeftFootNext ? -1.0f : 1.0f;
            const Vector3 footOffset{std::cos(yaw) * side * 0.14f, 0.0f, -std::sin(yaw) * side * 0.14f};
            SurfaceFootprintContact fp{};
            fp.CenterWorld = currPos + footOffset;
            fp.YawRadians = yaw;
            fp.HalfWidth = 0.10f;
            fp.HalfLength = 0.18f;
            fp.LoadScale = std::clamp(cc.mass / 80.0f, 0.5f, 1.8f);
            fp.SpeedMps = dt > 1e-4f ? moved / dt : 0.0f;
            fp.LeftFoot = ch.LeftFootNext;
            fp.ActorId = MakeActorWheelKey(entity, ch.LeftFootNext ? 0u : 1u);
            field.StampFootprint(fp);
            ch.LeftFootNext = !ch.LeftFootNext;
        });

    // 3. Dynamic rigid bodies (non-vehicle props/spheres).
    world.Query<ECS::Read<Components::PhysicsBody>, ECS::Read<Components::WorldTransform>>()
        .Without<Components::WheeledVehicle>()
        .Each([&](ECS::EntityHandle entity,
                  const Components::PhysicsBody& body,
                  const Components::WorldTransform& xf)
        {
            if (body.motionType != Physics::MotionType::Dynamic)
                return;
            const WorldPosition wp = xf.GetPosition();
            const Vector3 currPos{static_cast<float32>(wp.X), static_cast<float32>(wp.Y), static_cast<float32>(wp.Z)};
            BodyHistory& bh = entry->Bodies.GetOrInsert(entity);
            bh.Seen = true;
            const Vector3 prevPos = bh.Initialized ? bh.LastPosition : currPos;
            bh.LastPosition = currPos;
            bh.Initialized = true;

            const float32 radius = ResolveBodyRadius(world, entity);
            const float32 moved = std::hypot(currPos.x - prevPos.x, currPos.z - prevPos.z);
            const float32 speed = std::max(moved / std::max(dt, 1e-3f),
                                           std::hypot(body.linearVelocityX, body.linearVelocityZ));
            if (moved < 0.02f && speed < 0.1f)
                return;

            SurfaceSphereContact sc{};
            sc.StartWorld = prevPos;
            sc.EndWorld = currPos;
            sc.Radius = radius;
            sc.PenetrationDepth = std::min(radius * 0.5f, 0.2f);
            sc.LoadScale = std::clamp(body.mass / 10.0f, 0.25f, 2.0f);
            sc.Slip01 = Math::Clamp01(speed / 10.0f);
            sc.SpeedMps = speed;
            sc.ActorId = MakeActorWheelKey(entity, 0u);
            field.StampSphere(sc);
        });

    entry->Vehicles.EraseIf([](const ECS::EntityHandle&, const VehicleHistory& h) { return !h.Seen; });
    entry->Characters.EraseIf([](const ECS::EntityHandle&, const CharacterHistory& h) { return !h.Seen; });
    entry->Bodies.EraseIf([](const ECS::EntityHandle&, const BodyHistory& h) { return !h.Seen; });

    field.Step(dt);

    std::vector<SurfaceFxEvent> frameFx;
    if (field.DrainFxEvents(frameFx) > 0u)
    {
        entry->FxBuffer.insert(entry->FxBuffer.end(), frameFx.begin(), frameFx.end());
    }

    if (m_Services)
    {
        std::vector<WeatherContactStampGPU> stamps;
        if (field.DrainWeatherContactStamps(stamps) > 0u)
        {
            if (auto* weatherContact = m_Services->GetFeature<WeatherContactFeature>())
            {
                if (weatherContact->HasWorldData(worldId))
                    weatherContact->SetWorldStamps(worldId, std::move(stamps));
            }
        }
    }
}

void SurfaceDeformationSystem::Update(ECS::World& world, float32 deltaSeconds)
{
    if (!IsWorldEnabled(world.GetWorldId()))
        return;
    StepWorld(world, deltaSeconds);
}

} // namespace GameEngine::Engine::Renderer
