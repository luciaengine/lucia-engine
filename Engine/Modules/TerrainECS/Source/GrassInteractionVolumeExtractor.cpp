#include "TerrainECS/GrassInteractionVolumeExtractor.h"

#include "Components/Transform.h"
#include "ECS/Query.h"
#include "ECS/World.h"
#include "Mathematics/Interpolation.h"
#include "Mathematics/Vector3.h"
#include "Physics/PhysicsWorld.h"
#include "PhysicsECS/Components/BoxColliderShape.h"
#include "PhysicsECS/Components/CapsuleColliderShape.h"
#include "PhysicsECS/Components/CharacterController.h"
#include "PhysicsECS/Components/PhysicsBody.h"
#include "PhysicsECS/Components/PhysicsCollider.h"
#include "PhysicsECS/Components/PhysicsColliderOwner.h"
#include "PhysicsECS/Components/SphereColliderShape.h"
#include "PhysicsECS/Components/WheeledVehicle.h"
#include "PhysicsECS/PhysicsWorldService.h"
#include "TerrainGrass/GrassInteractionModel.h"
#include "Types/FlatMap.h"

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <span>
#include <vector>

namespace GameEngine::TerrainECS
{
namespace
{
using Components::WorldTransform;
using Mathematics::Vector3;
using Mathematics::WorldPosition;

struct Proxy
{
    std::uint64_t EntityBits = 0u;
    WorldPosition Start;
    WorldPosition End;
    WorldPosition Center;
    float Radius = 0.0f;
    Physics::CharacterHandle Character{};
    bool HasCharacter = false;
};

struct ScoredRecord
{
    GrassInteractionVolumeGPU Record;
    float Priority = 0.0f;
};

struct TrackedInteractor
{
    WorldPosition LastStart;
    WorldPosition LastEnd;
    WorldPosition LastCenter;
    WorldPosition LastTrailCenter;
    float LastRadius = 0.0f;
    float LastStrength = 0.0f;
    float LastDirX = 0.0f;
    float LastDirZ = 0.0f;
    float LastDirWeight = 0.0f;
    float LastCrushBias = 0.0f;
    float LastVy = 0.0f;
    std::uint64_t LastSeenFrame = 0u;
};

struct WakeSpringNode
{
    WorldPosition Start;
    WorldPosition End;
    float Radius = 0.0f;
    float PeakStrength = 0.0f;
    float DirX = 0.0f;
    float DirZ = 0.0f;
    float DirectionalWeight = 0.0f;
    float CrushBias = 0.0f;
    float Displacement = 1.0f;
    float Velocity = 0.0f;
    float AgeSeconds = 0.0f;
    std::uint64_t OwnerEntityBits = 0u;
};

struct WorldInteractionState
{
    FlatMap<std::uint64_t, TrackedInteractor> Tracked;
    std::vector<WakeSpringNode> Wakes;
    std::uint64_t FrameCounter = 0u;
};

struct Scratch
{
    std::vector<Proxy> Proxies;
    std::vector<Vector3> Velocities;
    std::vector<Physics::BodyHandle> Bodies;
    std::vector<std::size_t> BodyProxies;
    std::vector<Physics::Vector3> BodyVelocities;
    std::vector<std::uint64_t> ColliderBodyBits;
    std::vector<ScoredRecord> ActiveScored;
    std::vector<ScoredRecord> WakeScored;
};

Scratch& GetScratch()
{
    static thread_local Scratch scratch;
    return scratch;
}

bool ReadBasis(const WorldTransform& transform, Vector3 axes[3], Vector3& scales)
{
    for (int i = 0; i < 3; ++i)
    {
        const Vector3 column(transform.Basis[i]);
        const float scale = column.Length();
        if (!(scale > 1.0e-6f))
            return false;
        scales[i] = scale;
        axes[i] = column / scale;
    }
    return true;
}

void AddProxy(Scratch& scratch, std::uint64_t entityBits, const WorldPosition& start, const WorldPosition& end,
              const WorldPosition& center, float radius)
{
    if (!(radius > 0.0f) || !std::isfinite(radius))
        return;
    Proxy proxy{};
    proxy.EntityBits = entityBits;
    proxy.Start = start;
    proxy.End = end;
    proxy.Center = center;
    proxy.Radius = radius;
    scratch.Proxies.push_back(proxy);
    scratch.Velocities.emplace_back();
}

void AddBodyProxy(Scratch& scratch, std::uint64_t entityBits, const WorldPosition& start, const WorldPosition& end,
                  const WorldPosition& center, float radius, const Components::PhysicsBody& body)
{
    const std::size_t index = scratch.Proxies.size();
    AddProxy(scratch, entityBits, start, end, center, radius);
    if (scratch.Proxies.size() == index)
        return;
    if (body.body.IsValid())
    {
        scratch.Bodies.push_back(body.body);
        scratch.BodyProxies.push_back(index);
    }
}

void AddBoxProxy(Scratch& scratch, std::uint64_t entityBits, const WorldTransform& transform,
                 const Vector3& localHalfExtents, const Components::PhysicsBody& body, const WorldPosition& center)
{
    Vector3 axes[3];
    Vector3 scales;
    if (!ReadBasis(transform, axes, scales))
        return;
    const float halfX = std::max(localHalfExtents.x * scales[0], 0.0f);
    const float halfY = std::max(localHalfExtents.y * scales[1], 0.0f);
    const float halfZ = std::max(localHalfExtents.z * scales[2], 0.0f);
    int longAxis = 0;
    float longest = halfX;
    if (halfY > longest)
    {
        longest = halfY;
        longAxis = 1;
    }
    if (halfZ > longest)
    {
        longest = halfZ;
        longAxis = 2;
    }
    const float crossA = longAxis == 0 ? halfY : halfX;
    const float crossB = longAxis == 2 ? halfY : halfZ;
    const float crossRadius = std::max(crossA, crossB);
    const float halfLength = std::max(longest - crossRadius, 0.0f);
    const Vector3 offset = axes[longAxis] * halfLength;
    AddBodyProxy(scratch, entityBits, center + (offset * -1.0f), center + offset, center,
                 crossRadius + TerrainGrass::kGrassInteractionReachMeters, body);
}

float WakeEnergy(const WakeSpringNode& node)
{
    const float invOmega = 1.0f / TerrainGrass::kGrassInteractionSpringOmega;
    return std::sqrt(node.Displacement * node.Displacement + (node.Velocity * invOmega) * (node.Velocity * invOmega));
}

void PushWake(std::vector<WakeSpringNode>& wakes, const WakeSpringNode& node)
{
    if (!(node.Radius > 0.0f) || !(node.PeakStrength > 0.001f))
        return;
    if (wakes.size() < TerrainGrass::kMaxGrassWakeNodes)
    {
        wakes.push_back(node);
        return;
    }
    auto weakest = wakes.begin();
    float weakestScore = std::abs(weakest->PeakStrength) * WakeEnergy(*weakest) * weakest->Radius;
    for (auto it = wakes.begin() + 1; it != wakes.end(); ++it)
    {
        const float score = std::abs(it->PeakStrength) * WakeEnergy(*it) * it->Radius;
        if (score < weakestScore)
        {
            weakest = it;
            weakestScore = score;
        }
    }
    const float newScore = std::abs(node.PeakStrength) * WakeEnergy(node) * node.Radius;
    if (newScore >= weakestScore)
        *weakest = node;
}

GrassInteractionVolumeGPU MakeRecord(const WorldPosition& start, const WorldPosition& end,
                                     const WorldPosition& frameOrigin, float radius, float strength,
                                     float dirX, float dirY, float dirZ, float dirWeight)
{
    const Vector3 startRel = start - frameOrigin;
    const Vector3 endRel = end - frameOrigin;
    GrassInteractionVolumeGPU record{};
    record.SegmentStartX = startRel.x;
    record.SegmentStartY = startRel.y;
    record.SegmentStartZ = startRel.z;
    record.Radius = radius;
    record.SegmentEndX = endRel.x;
    record.SegmentEndY = endRel.y;
    record.SegmentEndZ = endRel.z;
    record.Strength = strength;
    record.DirectionX = dirX;
    record.DirectionY = dirY;
    record.DirectionZ = dirZ;
    record.DirectionalWeight = dirWeight;
    return record;
}

} // namespace

struct GrassInteractionVolumeExtractor::State
{
    FlatMap<uint64, WorldInteractionState> Worlds;
};

GrassInteractionVolumeExtractor::GrassInteractionVolumeExtractor()
    : m_State(std::make_unique<State>())
{
}

GrassInteractionVolumeExtractor::~GrassInteractionVolumeExtractor() = default;

GrassInteractionVolumeExtractor::GrassInteractionVolumeExtractor(GrassInteractionVolumeExtractor&&) noexcept = default;

GrassInteractionVolumeExtractor& GrassInteractionVolumeExtractor::operator=(
    GrassInteractionVolumeExtractor&&) noexcept = default;

void GrassInteractionVolumeExtractor::Reset()
{
    if (m_State)
        m_State->Worlds.Clear();
    m_Volumes.clear();
}

const std::vector<GrassInteractionVolumeGPU>& GrassInteractionVolumeExtractor::Extract(
    ECS::World& world, const Mathematics::WorldPosition& bladeFrameOrigin, float32 deltaTimeSeconds)
{
    Scratch& scratch = GetScratch();
    scratch.Proxies.clear();
    scratch.Velocities.clear();
    scratch.Bodies.clear();
    scratch.BodyProxies.clear();
    scratch.BodyVelocities.clear();
    scratch.ColliderBodyBits.clear();
    scratch.ActiveScored.clear();
    scratch.WakeScored.clear();
    m_Volumes.clear();

    const float reach = TerrainGrass::kGrassInteractionReachMeters;
    const Physics::PhysicsWorld* physics = PhysicsECS::PhysicsWorldService::TryGet();

    world.Query<ECS::Read<Components::CharacterController>, ECS::Read<WorldTransform>>()
        .Each([&](ECS::EntityHandle entity, const Components::CharacterController& controller,
                  const WorldTransform& transform) {
            if (!(controller.radius > 0.0f) || !(controller.height > 0.0f))
                return;
            Vector3 axes[3];
            Vector3 scales;
            if (!ReadBasis(transform, axes, scales))
                return;
            const float radius = controller.radius;
            const float halfHeight = std::max(0.5f * controller.height - radius, 0.0f);
            const WorldPosition feet = transform.GetPosition();
            const WorldPosition center = feet + axes[1] * (0.5f * controller.height);
            const Vector3 offset = axes[1] * halfHeight;
            const std::size_t index = scratch.Proxies.size();
            AddProxy(scratch, entity.Bits(), center + (offset * -1.0f), center + offset, center, radius + reach);
            if (scratch.Proxies.size() == index)
                return;
            if (controller.character.IsValid())
            {
                scratch.Proxies[index].Character = controller.character;
                scratch.Proxies[index].HasCharacter = true;
            }
        });

    world.Query<ECS::Read<WorldTransform>, ECS::Read<Components::PhysicsCollider>,
                ECS::Read<Components::BoxColliderShape>, ECS::Optional<Components::PhysicsColliderOwner>>()
        .Each([&](ECS::EntityHandle entity, const WorldTransform& transform, const Components::PhysicsCollider& collider,
                  const Components::BoxColliderShape& shape, const Components::PhysicsColliderOwner* owner) {
            if (collider.isTrigger)
                return;
            const ECS::EntityHandle bodyEntity = owner && owner->body.IsValid() ? owner->body : entity;
            const auto* body = world.GetComponent<Components::PhysicsBody>(bodyEntity);
            if (!body || body->motionType == Physics::MotionType::Static)
                return;
            AddBoxProxy(scratch, entity.Bits(), transform,
                        Vector3(shape.halfExtentsX, shape.halfExtentsY, shape.halfExtentsZ), *body,
                        transform.GetPosition());
            scratch.ColliderBodyBits.push_back(bodyEntity.Bits());
        });

    world.Query<ECS::Read<WorldTransform>, ECS::Read<Components::PhysicsCollider>,
                ECS::Read<Components::SphereColliderShape>, ECS::Optional<Components::PhysicsColliderOwner>>()
        .Each([&](ECS::EntityHandle entity, const WorldTransform& transform, const Components::PhysicsCollider& collider,
                  const Components::SphereColliderShape& shape, const Components::PhysicsColliderOwner* owner) {
            if (collider.isTrigger || !(shape.radius > 0.0f))
                return;
            const ECS::EntityHandle bodyEntity = owner && owner->body.IsValid() ? owner->body : entity;
            const auto* body = world.GetComponent<Components::PhysicsBody>(bodyEntity);
            if (!body || body->motionType == Physics::MotionType::Static)
                return;
            Vector3 axes[3];
            Vector3 scales;
            if (!ReadBasis(transform, axes, scales))
                return;
            const float scale = std::max({scales[0], scales[1], scales[2]});
            const WorldPosition center = transform.GetPosition();
            AddBodyProxy(scratch, entity.Bits(), center, center, center, shape.radius * scale + reach, *body);
            scratch.ColliderBodyBits.push_back(bodyEntity.Bits());
        });

    world.Query<ECS::Read<WorldTransform>, ECS::Read<Components::PhysicsCollider>,
                ECS::Read<Components::CapsuleColliderShape>, ECS::Optional<Components::PhysicsColliderOwner>>()
        .Each([&](ECS::EntityHandle entity, const WorldTransform& transform, const Components::PhysicsCollider& collider,
                  const Components::CapsuleColliderShape& shape, const Components::PhysicsColliderOwner* owner) {
            if (collider.isTrigger || !(shape.radius > 0.0f))
                return;
            const ECS::EntityHandle bodyEntity = owner && owner->body.IsValid() ? owner->body : entity;
            const auto* body = world.GetComponent<Components::PhysicsBody>(bodyEntity);
            if (!body || body->motionType == Physics::MotionType::Static)
                return;
            Vector3 axes[3];
            Vector3 scales;
            if (!ReadBasis(transform, axes, scales))
                return;
            const int axis = shape.axis < 3u ? static_cast<int>(shape.axis) : 1;
            const float heightScale = scales[axis];
            const float radiusScale = (scales[(axis + 1) % 3] + scales[(axis + 2) % 3]) * 0.5f;
            const WorldPosition center = transform.GetPosition();
            const Vector3 offset = axes[axis] * (shape.halfHeight * heightScale);
            AddBodyProxy(scratch, entity.Bits(), center + (offset * -1.0f), center + offset, center,
                         shape.radius * radiusScale + reach, *body);
            scratch.ColliderBodyBits.push_back(bodyEntity.Bits());
        });

    world.Query<ECS::Read<Components::WheeledVehicle>, ECS::Read<Components::PhysicsBody>,
                ECS::Read<WorldTransform>>()
        .Each([&](ECS::EntityHandle entity, const Components::WheeledVehicle& vehicle,
                  const Components::PhysicsBody& body, const WorldTransform& transform) {
            if (!vehicle.enabled || body.motionType == Physics::MotionType::Static)
                return;
            const std::uint64_t bits = entity.Bits();
            if (std::find(scratch.ColliderBodyBits.begin(), scratch.ColliderBodyBits.end(), bits)
                != scratch.ColliderBodyBits.end())
                return;
            AddBoxProxy(scratch, bits, transform,
                        Vector3(vehicle.chassisHalfWidth, vehicle.wheelRadius, vehicle.chassisHalfLength), body,
                        transform.GetPosition());
        });

    if (physics)
    {
        scratch.BodyVelocities.resize(scratch.Bodies.size());
        if (!scratch.Bodies.empty())
            physics->GetLinearVelocities(scratch.Bodies, std::span(scratch.BodyVelocities));
        for (std::size_t i = 0; i < scratch.BodyProxies.size(); ++i)
        {
            const Physics::Vector3 velocity = scratch.BodyVelocities[i];
            scratch.Velocities[scratch.BodyProxies[i]] = Vector3(velocity.x, velocity.y, velocity.z);
        }
        for (std::size_t i = 0; i < scratch.Proxies.size(); ++i)
        {
            if (!scratch.Proxies[i].HasCharacter)
                continue;
            const Physics::Vector3 velocity = physics->GetCharacterLinearVelocity(scratch.Proxies[i].Character);
            scratch.Velocities[i] = Vector3(velocity.x, velocity.y, velocity.z);
        }
    }

    const bool stateful = std::isfinite(deltaTimeSeconds) && deltaTimeSeconds > 0.0f;
    const float dt = stateful ? std::min(deltaTimeSeconds, 0.1f) : 0.0f;
    WorldInteractionState* state = nullptr;
    if (stateful)
    {
        state = &m_State->Worlds.GetOrInsert(world.GetWorldId());
        ++state->FrameCounter;
        for (WakeSpringNode& node : state->Wakes)
        {
            TerrainGrass::AdvanceVegetationSpring(node.Displacement, node.Velocity, dt,
                                                  TerrainGrass::kGrassInteractionSpringOmega,
                                                  TerrainGrass::kGrassInteractionSpringDampingRatio);
            node.AgeSeconds += dt;
        }
        std::erase_if(state->Wakes, [](const WakeSpringNode& node) {
            return node.AgeSeconds > TerrainGrass::kGrassInteractionWakeMaxAgeSeconds ||
                   WakeEnergy(node) < TerrainGrass::kGrassInteractionWakeMinEnergy;
        });
    }

    for (std::size_t i = 0; i < scratch.Proxies.size(); ++i)
    {
        const Proxy& proxy = scratch.Proxies[i];
        Vector3 velocity = scratch.Velocities[i];
        TrackedInteractor* prev = state ? state->Tracked.Find(proxy.EntityBits) : nullptr;
        if (state && prev && velocity.LengthSquared() < 1.0e-6f && dt > 0.0f)
        {
            velocity = (proxy.Center - prev->LastCenter) * (1.0f / dt);
        }

        const float horizSpeed = std::sqrt(velocity.x * velocity.x + velocity.z * velocity.z);
        const float downSpeed = std::max(-velocity.y, 0.0f);
        const float effectiveSpeed = std::max(horizSpeed, downSpeed * 0.85f);
        const float speedT = Math::Clamp01(effectiveSpeed / TerrainGrass::kGrassInteractionFullSpeedMps);
        const float horizT = Math::Clamp01(horizSpeed / TerrainGrass::kGrassInteractionFullSpeedMps);
        const float downT = Math::Clamp01(downSpeed / TerrainGrass::kGrassInteractionFullSpeedMps);
        const float strength = TerrainGrass::kGrassInteractionStationaryStrength +
            (TerrainGrass::kGrassInteractionMovingStrength - TerrainGrass::kGrassInteractionStationaryStrength) * speedT;
        const float dirX = horizSpeed > 0.0001f ? velocity.x / horizSpeed : 0.0f;
        const float dirZ = horizSpeed > 0.0001f ? velocity.z / horizSpeed : 0.0f;
        const float dirWeight = horizSpeed > 0.0001f ? TerrainGrass::kGrassInteractionMaxDirectionalShare * horizT : 0.0f;
        const float crushBias = stateful
            ? std::clamp(TerrainGrass::kGrassInteractionRestingCrushBias * (1.0f - 0.5f * horizT) + downT * 0.55f,
                         0.0f, 1.0f)
            : 0.0f;

        if (state)
        {
            WorldPosition trailCenter = proxy.Center;
            if (prev)
            {
                // Detect downward landing impact and emit a radial outward burst wake.
                if (prev->LastVy < -TerrainGrass::kGrassInteractionImpactSpeedThresholdMps &&
                    velocity.y > prev->LastVy + 0.8f)
                {
                    WakeSpringNode impact{};
                    impact.Start = proxy.Center;
                    impact.End = proxy.Center;
                    impact.Radius = proxy.Radius * 1.25f;
                    impact.PeakStrength = std::clamp(std::abs(prev->LastVy) / TerrainGrass::kGrassInteractionFullSpeedMps,
                                                     0.45f, 1.0f) *
                                          TerrainGrass::kGrassInteractionImpactStrength;
                    impact.DirX = 0.0f;
                    impact.DirZ = 0.0f;
                    impact.DirectionalWeight = 0.0f;
                    impact.CrushBias = 0.9f;
                    impact.Displacement = 1.0f;
                    impact.Velocity = 2.0f;
                    impact.OwnerEntityBits = proxy.EntityBits;
                    PushWake(state->Wakes, impact);
                }

                const Vector3 jumpDelta = proxy.Center - prev->LastCenter;
                if (jumpDelta.Length() > 1.5f * prev->LastRadius)
                {
                    // Body jumped or was lifted away: let the vacated spot spring back up.
                    WakeSpringNode release{};
                    release.Start = prev->LastStart;
                    release.End = prev->LastEnd;
                    release.Radius = prev->LastRadius;
                    release.PeakStrength = prev->LastStrength;
                    release.DirX = prev->LastDirX;
                    release.DirZ = prev->LastDirZ;
                    release.DirectionalWeight = prev->LastDirWeight;
                    release.CrushBias = prev->LastCrushBias;
                    release.Displacement = 1.0f;
                    release.Velocity = 0.0f;
                    release.OwnerEntityBits = proxy.EntityBits;
                    PushWake(state->Wakes, release);
                    trailCenter = proxy.Center;
                }
                else
                {
                    const Vector3 trailDelta = proxy.Center - prev->LastTrailCenter;
                    const float trailHoriz = std::sqrt(trailDelta.x * trailDelta.x + trailDelta.z * trailDelta.z);
                    if (trailHoriz >= TerrainGrass::kGrassInteractionWakeStepMeters)
                    {
                        WakeSpringNode wake{};
                        wake.Start = prev->LastStart;
                        wake.End = prev->LastEnd;
                        wake.Radius = proxy.Radius;
                        wake.PeakStrength = strength * 0.92f;
                        wake.DirX = dirX;
                        wake.DirZ = dirZ;
                        wake.DirectionalWeight = dirWeight;
                        wake.CrushBias = 0.35f;
                        wake.Displacement = 1.0f;
                        wake.Velocity = 0.0f;
                        wake.OwnerEntityBits = proxy.EntityBits;
                        PushWake(state->Wakes, wake);
                        trailCenter = proxy.Center;
                    }
                    else
                    {
                        trailCenter = prev->LastTrailCenter;
                    }
                }
            }

            TrackedInteractor next{};
            next.LastStart = proxy.Start;
            next.LastEnd = proxy.End;
            next.LastCenter = proxy.Center;
            next.LastTrailCenter = trailCenter;
            next.LastRadius = proxy.Radius;
            next.LastStrength = strength;
            next.LastDirX = dirX;
            next.LastDirZ = dirZ;
            next.LastDirWeight = dirWeight;
            next.LastCrushBias = crushBias;
            next.LastVy = velocity.y;
            next.LastSeenFrame = state->FrameCounter;
            state->Tracked.InsertOrAssign(proxy.EntityBits, next);
        }

        ScoredRecord scored{};
        scored.Record = MakeRecord(proxy.Start, proxy.End, bladeFrameOrigin, proxy.Radius, strength,
                                   dirX, crushBias, dirZ, dirWeight);
        scored.Priority = std::abs(strength) * proxy.Radius;
        scratch.ActiveScored.push_back(scored);
    }

    if (state)
    {
        const std::uint64_t currentFrame = state->FrameCounter;
        state->Tracked.EraseIf([&](std::uint64_t entityBits, const TrackedInteractor& prev) {
            if (prev.LastSeenFrame == currentFrame)
                return false;
            WakeSpringNode release{};
            release.Start = prev.LastStart;
            release.End = prev.LastEnd;
            release.Radius = prev.LastRadius;
            release.PeakStrength = prev.LastStrength;
            release.DirX = prev.LastDirX;
            release.DirZ = prev.LastDirZ;
            release.DirectionalWeight = prev.LastDirWeight;
            release.CrushBias = prev.LastCrushBias;
            release.Displacement = 1.0f;
            release.Velocity = 0.0f;
            release.OwnerEntityBits = entityBits;
            PushWake(state->Wakes, release);
            return true;
        });

        for (const WakeSpringNode& node : state->Wakes)
        {
            const float currentStrength = node.PeakStrength * node.Displacement;
            if (std::abs(currentStrength) <= 0.01f)
                continue;
            const float currentCrush = node.CrushBias * std::max(node.Displacement, 0.0f);
            ScoredRecord scored{};
            scored.Record = MakeRecord(node.Start, node.End, bladeFrameOrigin, node.Radius, currentStrength,
                                       node.DirX, currentCrush, node.DirZ, node.DirectionalWeight);
            scored.Priority = std::abs(currentStrength) * node.Radius;
            scratch.WakeScored.push_back(scored);
        }
    }

    if (scratch.ActiveScored.size() > TerrainGrass::kMaxGrassInteractionVolumes)
    {
        std::stable_sort(scratch.ActiveScored.begin(), scratch.ActiveScored.end(),
                         [](const ScoredRecord& a, const ScoredRecord& b) { return a.Priority > b.Priority; });
        scratch.ActiveScored.resize(TerrainGrass::kMaxGrassInteractionVolumes);
    }

    const std::size_t remaining = TerrainGrass::kMaxGrassInteractionVolumes - scratch.ActiveScored.size();
    if (scratch.WakeScored.size() > remaining)
    {
        std::stable_sort(scratch.WakeScored.begin(), scratch.WakeScored.end(),
                         [](const ScoredRecord& a, const ScoredRecord& b) { return a.Priority > b.Priority; });
        scratch.WakeScored.resize(remaining);
    }

    m_Volumes.reserve(scratch.ActiveScored.size() + scratch.WakeScored.size());
    for (const ScoredRecord& scored : scratch.ActiveScored)
        m_Volumes.push_back(scored.Record);
    for (const ScoredRecord& scored : scratch.WakeScored)
        m_Volumes.push_back(scored.Record);
    return m_Volumes;
}

} // namespace GameEngine::TerrainECS
