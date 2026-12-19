#include "TerrainECS/GrassInteractionVolumeExtractor.h"

#include "Components/Transform.h"
#include "ECS/Query.h"
#include "ECS/World.h"
#include "Mathematics/Vector3.h"
#include "Mathematics/Interpolation.h"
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

struct Proxy
{
    Vector3 Start;
    Vector3 End;
    float Radius = 0.0f;
    Physics::CharacterHandle Character{};
    bool HasCharacter = false;
};

struct ScoredRecord
{
    GrassInteractionVolumeGPU Record;
    float Priority = 0.0f;
};

struct Scratch
{
    std::vector<Proxy> Proxies;
    std::vector<Vector3> Velocities;
    std::vector<Physics::BodyHandle> Bodies;
    std::vector<std::size_t> BodyProxies;
    std::vector<Physics::Vector3> BodyVelocities;
    std::vector<std::uint64_t> ColliderBodyBits;
    std::vector<ScoredRecord> Scored;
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

void AddProxy(Scratch& scratch, const Vector3& start, const Vector3& end, float radius)
{
    if (!(radius > 0.0f) || !std::isfinite(radius))
        return;
    Proxy proxy{};
    proxy.Start = start;
    proxy.End = end;
    proxy.Radius = radius;
    scratch.Proxies.push_back(proxy);
    scratch.Velocities.emplace_back();
}

void AddBodyProxy(Scratch& scratch, const Vector3& start, const Vector3& end, float radius,
                  const Components::PhysicsBody& body)
{
    const std::size_t index = scratch.Proxies.size();
    AddProxy(scratch, start, end, radius);
    if (scratch.Proxies.size() == index)
        return;
    if (body.body.IsValid())
    {
        scratch.Bodies.push_back(body.body);
        scratch.BodyProxies.push_back(index);
    }
}

void AddBoxProxy(Scratch& scratch, const WorldTransform& transform, const Vector3& localHalfExtents,
                 const Components::PhysicsBody& body, const Vector3& center)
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
    AddBodyProxy(scratch, center - offset, center + offset,
                 crossRadius + TerrainGrass::kGrassInteractionReachMeters, body);
}

} // namespace

const std::vector<GrassInteractionVolumeGPU>& GrassInteractionVolumeExtractor::Extract(
    ECS::World& world, const Mathematics::WorldPosition& bladeFrameOrigin)
{
    Scratch& scratch = GetScratch();
    scratch.Proxies.clear();
    scratch.Velocities.clear();
    scratch.Bodies.clear();
    scratch.BodyProxies.clear();
    scratch.BodyVelocities.clear();
    scratch.ColliderBodyBits.clear();
    scratch.Scored.clear();
    m_Volumes.clear();

    const float reach = TerrainGrass::kGrassInteractionReachMeters;
    const Physics::PhysicsWorld* physics = PhysicsECS::PhysicsWorldService::TryGet();

    world.Query<ECS::Read<Components::CharacterController>, ECS::Read<WorldTransform>>()
        .Each([&](const Components::CharacterController& controller, const WorldTransform& transform) {
            if (!(controller.radius > 0.0f) || !(controller.height > 0.0f))
                return;
            Vector3 axes[3];
            Vector3 scales;
            if (!ReadBasis(transform, axes, scales))
                return;
            const float radius = controller.radius;
            const float halfHeight = std::max(0.5f * controller.height - radius, 0.0f);
            const Vector3 feet = transform.GetPosition() - bladeFrameOrigin;
            const Vector3 center = feet + axes[1] * (0.5f * controller.height);
            const Vector3 offset = axes[1] * halfHeight;
            const std::size_t index = scratch.Proxies.size();
            AddProxy(scratch, center - offset, center + offset, radius + reach);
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
            const Vector3 center = transform.GetPosition() - bladeFrameOrigin;
            AddBoxProxy(scratch, transform, Vector3(shape.halfExtentsX, shape.halfExtentsY, shape.halfExtentsZ),
                        *body, center);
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
            const Vector3 center = transform.GetPosition() - bladeFrameOrigin;
            AddBodyProxy(scratch, center, center, shape.radius * scale + reach, *body);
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
            const Vector3 center = transform.GetPosition() - bladeFrameOrigin;
            const Vector3 offset = axes[axis] * (shape.halfHeight * heightScale);
            AddBodyProxy(scratch, center - offset, center + offset,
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
            const Vector3 center = transform.GetPosition() - bladeFrameOrigin;
            AddBoxProxy(scratch, transform,
                        Vector3(vehicle.chassisHalfWidth, vehicle.wheelRadius, vehicle.chassisHalfLength),
                        body, center);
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

    for (std::size_t i = 0; i < scratch.Proxies.size(); ++i)
    {
        const Proxy& proxy = scratch.Proxies[i];
        const Vector3 velocity = scratch.Velocities[i];
        const float speed = std::sqrt(velocity.x * velocity.x + velocity.z * velocity.z);
        const float speedT = Math::Clamp01(speed / TerrainGrass::kGrassInteractionFullSpeedMps);
        const float strength = TerrainGrass::kGrassInteractionStationaryStrength
            + (TerrainGrass::kGrassInteractionMovingStrength - TerrainGrass::kGrassInteractionStationaryStrength) * speedT;
        ScoredRecord scored{};
        GrassInteractionVolumeGPU& record = scored.Record;
        record.SegmentStartX = proxy.Start.x;
        record.SegmentStartY = proxy.Start.y;
        record.SegmentStartZ = proxy.Start.z;
        record.Radius = proxy.Radius;
        record.SegmentEndX = proxy.End.x;
        record.SegmentEndY = proxy.End.y;
        record.SegmentEndZ = proxy.End.z;
        record.Strength = strength;
        record.DirectionX = speed > 0.0001f ? velocity.x / speed : 0.0f;
        record.DirectionY = 0.0f;
        record.DirectionZ = speed > 0.0001f ? velocity.z / speed : 0.0f;
        record.DirectionalWeight = TerrainGrass::kGrassInteractionMaxDirectionalShare * speedT;
        scored.Priority = strength * proxy.Radius;
        scratch.Scored.push_back(scored);
    }

    if (scratch.Scored.size() > TerrainGrass::kMaxGrassInteractionVolumes)
    {
        std::stable_sort(scratch.Scored.begin(), scratch.Scored.end(),
                         [](const ScoredRecord& a, const ScoredRecord& b) { return a.Priority > b.Priority; });
        scratch.Scored.resize(TerrainGrass::kMaxGrassInteractionVolumes);
    }
    m_Volumes.reserve(scratch.Scored.size());
    for (const ScoredRecord& scored : scratch.Scored)
        m_Volumes.push_back(scored.Record);
    return m_Volumes;
}

} // namespace GameEngine::TerrainECS
