#include "ECSModules/Rendering/Systems/SnowPhysicsSystem.h"

// Snow cushion, damping, plowing drag, and tree-impact shedding adapted from dxu/wobble-fx
// (snow/docs/world/ball.mjs, MIT License, Copyright (c) 2026 dxu). See THIRD_PARTY_NOTICES.md.

#include "Components/Rendering/LocalBounds.h"
#include "Components/Transform.h"
#include "ECS/ECSTemplates.h"
#include "Engine/Rendering/RenderServices.h"
#include "Engine/Rendering/SnowFieldFeature.h"
#include "Engine/Rendering/WindVolumeResolver.h"
#include "Engine/Weather/RainShelter.h"
#include "Engine/Weather/SnowTrackField.h"
#include "Mathematics/Interpolation.h"
#include "Physics/PhysicsQuery.h"
#include "Physics/PhysicsWorld.h"
#include "PhysicsECS/Components/BoxColliderShape.h"
#include "PhysicsECS/Components/CapsuleColliderShape.h"
#include "PhysicsECS/Components/PhysicsBody.h"
#include "PhysicsECS/Components/SphereColliderShape.h"
#include "PhysicsECS/Components/WheeledVehicle.h"
#include "PhysicsECS/PhysicsWorldService.h"

#include <algorithm>
#include <cmath>
#include <cstring>
#include <vector>

namespace GameEngine::Engine::Renderer
{
namespace
{

using Mathematics::Quaternion;
using Mathematics::Vector3;
using Mathematics::WorldPosition;

constexpr float32 kGravity = 9.81f;
constexpr float32 kMaxCushionAccel = 60.0f;
constexpr float32 kBaseSinkDepth = 0.165f;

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
    return 0.5f;
}

float32 SampleGroundHeight(const Physics::PhysicsWorld* physics, Physics::BodyHandle ignoreBody,
                           const WorldPosition& origin, float32 maxDropMeters)
{
    if (!physics)
        return 0.0f;
    Physics::RayCastQuery query{};
    query.origin = origin;
    query.direction = Physics::Vector3{0.0f, -1.0f, 0.0f};
    query.maxDistance = std::max(1.0f, maxDropMeters);
    std::vector<Physics::RayCastResult> hits;
    if (physics->RayCastAll(query, hits, 8u))
    {
        float32 bestDist = query.maxDistance + 1.0f;
        float32 bestY = 0.0f;
        bool found = false;
        for (const auto& hit : hits)
        {
            if (hit.body == ignoreBody || !hit.HasHit())
                continue;
            if (hit.distance < bestDist)
            {
                bestDist = hit.distance;
                bestY = static_cast<float32>(hit.hitPoint.Y);
                found = true;
            }
        }
        if (found)
            return bestY;
    }
    return 0.0f;
}

} // namespace

SnowContactResponse SnowPhysicsSystem::ComputeContactResponse(float32 depthMeters, float32 bodyRadiusMeters,
                                                              float32 compaction01, float32 baseSnowHeightMeters,
                                                              const Vector3& velocity, float32 massKg,
                                                              float32 deltaSeconds)
{
    SnowContactResponse out{};
    out.NextVelocity = velocity;
    if (depthMeters <= 0.0f || deltaSeconds <= 0.0f || massKg <= 0.0f)
        return out;

    const float32 dt = std::clamp(deltaSeconds, 0.0f, 0.05f);
    const float32 radius = std::max(bodyRadiusMeters, 0.05f);
    const float32 sinkCap = std::min(kBaseSinkDepth, std::max(0.02f, baseSnowHeightMeters * 0.9f));
    const float32 rest = std::max(0.012f, sinkCap);
    const float32 ratio = depthMeters / rest;
    const float32 cushionAccel = std::min(kMaxCushionAccel, kGravity * ratio * ratio);
    out.Force = {0.0f, cushionAccel * massKg, 0.0f};

    out.NextVelocity.y += cushionAccel * dt;
    out.NextVelocity.y *= std::exp(-dt * 16.0f * Math::Clamp01(ratio));

    const float32 flatSpeed = std::hypot(velocity.x, velocity.z);
    if (flatSpeed > 1e-5f)
    {
        const float32 virginFactor = 1.0f - 0.6f * Math::Clamp01(compaction01);
        const float32 slow = std::min(
            flatSpeed,
            (flatSpeed * (0.28f + 1.5f * (depthMeters / radius) * virginFactor) + 0.30f) * dt);
        const float32 scale = (flatSpeed - slow) / flatSpeed;
        out.NextVelocity.x *= scale;
        out.NextVelocity.z *= scale;
    }

    out.ImpactSplash = velocity.y < -1.2f;
    return out;
}

std::vector<SnowWheelContact> SnowPhysicsSystem::ComputeVehicleWheelContacts(
    const Components::WheeledVehicle& vehicle, const WorldPosition& chassisPos, const Quaternion& chassisRot)
{
    const uint32 wheelsToBuild = std::clamp(vehicle.wheelCount, 2u, 8u);
    const uint32 pairs = wheelsToBuild / 2u;
    const float32 sweepRadius = std::max(0.08f, vehicle.wheelWidth * (vehicle.tracked ? 0.9f : 0.65f));
    const float32 dropOffset = std::max(0.0f, vehicle.suspensionMaxLength * 0.5f + vehicle.wheelRadius);

    std::vector<SnowWheelContact> out;
    out.reserve(pairs * 2u);
    for (uint32 p = 0u; p < pairs; ++p)
    {
        const float32 t = (pairs > 1u)
                              ? (1.0f - 2.0f * (static_cast<float32>(p) / static_cast<float32>(pairs - 1u)))
                              : 0.0f;
        const float32 zPos = vehicle.chassisHalfLength * t;
        for (int side : {-1, 1})
        {
            const Vector3 localOffset{vehicle.chassisHalfWidth * static_cast<float32>(side), -dropOffset, zPos};
            const Vector3 worldOffset = chassisRot.Rotate(localOffset);
            const WorldPosition wp = chassisPos + worldOffset;
            out.push_back({{static_cast<float32>(wp.X), static_cast<float32>(wp.Y), static_cast<float32>(wp.Z)},
                           sweepRadius,
                           vehicle.wheelRadius});
        }
    }
    return out;
}

void SnowPhysicsSystem::StepWorld(ECS::World& world, float32 deltaSeconds, float32 baseSnowHeight,
                                  SnowTrackField& trackField, SnowGPU& snowGpu,
                                  std::vector<SnowPowderEvent>& outPowderEvents)
{
    if (baseSnowHeight <= 0.001f)
        return;

    const float32 dt = std::clamp(deltaSeconds, 0.0f, 0.05f);
    if (dt <= 0.0f)
        return;

    const uint64 worldId = world.GetWorldId();
    auto& history = m_Worlds.GetOrInsert(worldId);
    for (auto& pair : history.Bodies)
        pair.second.Seen = false;
    for (auto& pair : history.Vehicles)
        pair.second.Seen = false;

    auto* physics = PhysicsECS::PhysicsWorldService::TryGet();
    const auto& shelters = CollectRainShelters(world);
    std::vector<Mathematics::Vector4> trunks;
    if (m_Services)
    {
        if (auto* snowFeature = m_Services->GetFeature<SnowFieldFeature>())
            trunks = snowFeature->GetTrunkHollows(worldId);
    }

    // 1. Dynamic rigid bodies (falling/rolling balls, boxes, capsules, props).
    world.Query<ECS::Read<Components::PhysicsBody>, ECS::Read<Components::WorldTransform>>()
        .Without<Components::WheeledVehicle>()
        .Each([&](ECS::EntityHandle entity,
                  const Components::PhysicsBody& body,
                  const Components::WorldTransform& xf)
        {
            if (body.motionType != Physics::MotionType::Dynamic)
                return;

            const bool hasPhysicsBody = physics && body.body.IsValid() && physics->IsBodyValid(body.body);
            WorldPosition worldPos = xf.GetPosition();
            Vector3 velocity{body.linearVelocityX, body.linearVelocityY, body.linearVelocityZ};
            if (hasPhysicsBody)
            {
                worldPos = physics->GetBodyTransform(body.body).position;
                const Physics::Vector3 lv = physics->GetLinearVelocity(body.body);
                velocity = {lv.x, lv.y, lv.z};
            }
            const Vector3 currPos{static_cast<float32>(worldPos.X), static_cast<float32>(worldPos.Y),
                                  static_cast<float32>(worldPos.Z)};
            const float32 radius = ResolveBodyRadius(world, entity);
            if (shelters.Covers(currPos + Vector3{0.0f, radius, 0.0f}, entity.Bits()))
                return;

            BodyHistory& state = history.Bodies.GetOrInsert(entity);
            const bool hadPrev = state.Initialized;
            const Vector3 prevPos = hadPrev ? state.Position : currPos;
            const bool wasIn = state.WasInSnow;
            state.Position = currPos;
            state.Initialized = true;
            state.Seen = true;

            const float32 groundY = SampleGroundHeight(physics, body.body, worldPos, radius + 2.5f);
            const float32 snowSurfaceY = groundY + baseSnowHeight;
            const float32 depth = snowSurfaceY - (currPos.y - radius);
            const bool inSnow = depth > 0.004f;
            if (!inSnow)
            {
                state.WasInSnow = false;
                return;
            }

            if (!trackField.HasMarked())
            {
                const Mathematics::Vector2 center = trackField.GetCenter();
                if (std::hypot(currPos.x - center.x, currPos.z - center.y) > kSnowTrackWorldSizeMeters * 0.3f)
                    trackField.RecenterSnapped({currPos.x, currPos.z});
            }

            const SnowTrackCell sample = trackField.SampleWorld(currPos.x, currPos.z);
            const SnowContactResponse resp =
                ComputeContactResponse(depth, radius, sample.Compaction, baseSnowHeight,
                                       velocity, std::max(0.05f, body.mass), dt);
            if (hasPhysicsBody)
            {
                physics->AddForce(body.body, Physics::Vector3{resp.Force.x, resp.Force.y, resp.Force.z});
                physics->SetLinearVelocity(body.body,
                                           Physics::Vector3{resp.NextVelocity.x, resp.NextVelocity.y, resp.NextVelocity.z});
            }

            const float32 moved = (currPos - prevPos).Length();
            if (!wasIn && resp.ImpactSplash)
            {
                const float32 impactSpeed = -velocity.y;
                outPowderEvents.push_back({{currPos.x, snowSurfaceY + 0.04f, currPos.z},
                                           radius * 1.15f,
                                           {0.0f, std::min(2.2f, 0.8f + impactSpeed * 0.25f), 0.0f},
                                           std::min(3.2f, 1.0f + impactSpeed * 0.35f),
                                           Math::Clamp01(0.25f + impactSpeed * 0.16f)});
                if (snowGpu.Optics.z >= 1.0f)
                {
                    auto& slot = snowGpu.Kicks[0].x == 0.0f || (snowGpu.Kicks[1].x != 0.0f && snowGpu.Kicks[0].y >= snowGpu.Kicks[1].y)
                                     ? snowGpu.Kicks[0]
                                     : snowGpu.Kicks[1];
                    slot = {snowGpu.Optics.z, 0.0f, std::min(2.7f, 0.8f + 0.25f * impactSpeed), 1.0f};
                }
            }

            if (moved > 0.004f || !wasIn)
            {
                trackField.PressSphere(wasIn ? prevPos : currPos, currPos, radius, baseSnowHeight);
                const float32 speed = std::hypot(velocity.x, velocity.z);
                if (speed > 0.25f)
                {
                    outPowderEvents.push_back({{currPos.x, snowSurfaceY + 0.03f, currPos.z},
                                               std::max(0.2f, radius * 1.1f),
                                               {velocity.x * 0.45f, 0.35f * std::min(speed, 3.0f), velocity.z * 0.45f},
                                               std::min(2.0f, 0.3f + 0.28f * speed),
                                               std::min(0.9f, 0.08f * speed * Math::Clamp01(depth / 0.08f))});
                }
            }

            // Trigger branch snow shedding when a moving body strikes a cached tree trunk.
            const float32 bodySpeed = velocity.Length();
            if (bodySpeed > 0.6f)
            {
                for (const auto& trunk : trunks)
                {
                    if (trunk.w <= 0.0f)
                        continue;
                    const float32 dist = std::hypot(currPos.x - trunk.x, currPos.z - trunk.y);
                    if (dist < trunk.z + radius + 0.15f)
                    {
                        for (auto& release : snowGpu.Releases)
                        {
                            if (release.w > 0.0f)
                                continue;
                            release = {trunk.x, currPos.y + 1.8f, trunk.y, 1.0f};
                            outPowderEvents.push_back({{trunk.x, currPos.y + 1.8f, trunk.y},
                                                       0.55f, {0.0f, -1.2f, 0.0f}, 0.7f, 0.65f});
                            break;
                        }
                        break;
                    }
                }
            }

            state.WasInSnow = true;
        });

    // 2. Wheeled and tracked vehicles: parallel tire ruts, rooster-tail powder plumes, and rolling resistance.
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
                wheels = ComputeVehicleWheelContacts(vehicle, chassisPos, pose.rotation);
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
            if (!trackField.HasMarked())
            {
                const Mathematics::Vector2 center = trackField.GetCenter();
                if (std::hypot(static_cast<float32>(chassisPos.X) - center.x,
                               static_cast<float32>(chassisPos.Z) - center.y) > kSnowTrackWorldSizeMeters * 0.3f)
                {
                    trackField.RecenterSnapped({static_cast<float32>(chassisPos.X),
                                                static_cast<float32>(chassisPos.Z)});
                }
            }
            VehicleHistory& vHistory = history.Vehicles.GetOrInsert(entity);
            const bool hadHistory = vHistory.WheelCount == wheels.size();
            vHistory.WheelCount = static_cast<uint32>(wheels.size());
            vHistory.Seen = true;

            const float32 speedAbs = std::max(std::abs(vehicle.speedMps), std::hypot(velocity.x, velocity.z));
            float32 dragAccum = 0.0f;
            uint32 contactingWheels = 0u;
            for (size_t i = 0u; i < wheels.size(); ++i)
            {
                const SnowWheelContact& wheel = wheels[i];
                const Vector3 prevPos = hadHistory ? vHistory.WheelPositions[i] : wheel.WorldPosition;
                vHistory.WheelPositions[i] = wheel.WorldPosition;

                if (shelters.Covers(wheel.WorldPosition + Vector3{0.0f, wheel.WheelRadius, 0.0f}, entity.Bits()))
                    continue;
                const float32 groundY = SampleGroundHeight(
                    physics, body.body,
                    WorldPosition::FromVector3(wheel.WorldPosition + Vector3{0.0f, wheel.WheelRadius, 0.0f}),
                    wheel.WheelRadius + 1.5f);
                const float32 snowSurfaceY = groundY + baseSnowHeight;
                const float32 wheelBottom = wheel.WorldPosition.y - wheel.WheelRadius;
                const float32 depth = snowSurfaceY - wheelBottom;
                const bool touching = vehicle.groundedWheelCount > 0u || depth > 0.0f;
                if (!touching)
                    continue;

                ++contactingWheels;
                const float32 rutDepth = std::max(depth, baseSnowHeight * 0.65f);
                const Vector3 fromPt{prevPos.x, snowSurfaceY - std::min(rutDepth, baseSnowHeight), prevPos.z};
                const Vector3 toPt{wheel.WorldPosition.x, snowSurfaceY - std::min(rutDepth, baseSnowHeight),
                                   wheel.WorldPosition.z};
                trackField.PressSphere(fromPt, toPt, wheel.SweepRadius, baseSnowHeight);

                const SnowTrackCell cell = trackField.SampleWorld(wheel.WorldPosition.x, wheel.WorldPosition.z);
                const float32 virginFactor = 1.0f - 0.6f * Math::Clamp01(cell.Compaction);
                dragAccum += (rutDepth / std::max(wheel.WheelRadius, 0.1f)) * virginFactor;

                if (speedAbs > 0.5f)
                {
                    const Vector3 backDir = speedAbs > 1e-3f
                                                ? Vector3{-velocity.x / speedAbs, 0.35f, -velocity.z / speedAbs}
                                                : Vector3{0.0f, 0.35f, 0.0f};
                    outPowderEvents.push_back({{wheel.WorldPosition.x, snowSurfaceY + 0.08f, wheel.WorldPosition.z},
                                               std::max(0.22f, wheel.SweepRadius * 1.6f),
                                               backDir * std::min(4.0f, 0.45f * speedAbs),
                                               std::min(2.4f, 0.4f + 0.2f * speedAbs),
                                               std::min(1.1f, 0.12f * speedAbs)});
                    if (snowGpu.Optics.z >= 1.0f && i < 2u)
                    {
                        snowGpu.Kicks[i] = {snowGpu.Optics.z, 0.0f, std::min(2.7f, 0.55f + 0.22f * speedAbs),
                                            (i % 2u == 0u) ? -1.0f : 1.0f};
                    }
                }
            }

            if (hasPhysicsBody && contactingWheels > 0u && speedAbs > 0.1f)
            {
                const float32 avgDrag = dragAccum / static_cast<float32>(contactingWheels);
                const float32 flatSpeed = std::hypot(velocity.x, velocity.z);
                if (flatSpeed > 0.05f)
                {
                    const float32 resAccel = std::min(6.0f, avgDrag * 2.2f * (0.4f + 0.12f * flatSpeed));
                    const float32 resForce = resAccel * std::max(1.0f, body.mass);
                    physics->AddForce(body.body,
                                      Physics::Vector3{-(velocity.x / flatSpeed) * resForce, 0.0f,
                                                       -(velocity.z / flatSpeed) * resForce});
                }
            }
        });

    history.Bodies.EraseIf([](const ECS::EntityHandle&, const BodyHistory& s) { return !s.Seen; });
    history.Vehicles.EraseIf([](const ECS::EntityHandle&, const VehicleHistory& s) { return !s.Seen; });
}

void SnowPhysicsSystem::Update(ECS::World& world, float32 deltaSeconds)
{
    if (!m_Services)
        return;
    const uint64 worldId = world.GetWorldId();
    const WeatherWindGPU* weather = m_Services->FindWorldWeatherWind(worldId);
    const float32 baseSnowHeight = weather ? weather->Snow.Cover.x * weather->Snow.Optics.w : 0.0f;
    if (baseSnowHeight <= 0.001f)
    {
        m_Worlds.Erase(worldId);
        return;
    }

    auto& snowFeature = m_Services->EnsureFeature<SnowFieldFeature>();
    SnowTrackField& trackField = snowFeature.AcquireTrackField(worldId);
    WeatherWindGPU updated = *weather;
    std::vector<SnowPowderEvent> powderEvents;
    const auto prevKicks = updated.Snow.Kicks;
    const auto prevReleases = updated.Snow.Releases;
    StepWorld(world, deltaSeconds, baseSnowHeight, trackField, updated.Snow, powderEvents);
    if (!powderEvents.empty())
        snowFeature.PushPowderEvents(worldId, powderEvents);
    if (std::memcmp(updated.Snow.Kicks.data(), prevKicks.data(), sizeof(prevKicks)) != 0 ||
        std::memcmp(updated.Snow.Releases.data(), prevReleases.data(), sizeof(prevReleases)) != 0)
        m_Services->SetWorldWeatherWind(worldId, updated);
}

} // namespace GameEngine::Engine::Renderer
