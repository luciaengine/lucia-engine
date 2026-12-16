#include "NetworkingECS/Systems/NetworkReplicationSystem.h"

#include "Components/Transform.h"
#include "ECS/World.h"
#include "Mathematics/Interpolation.h"
#include "Mathematics/Quaternion.h"
#include "Mathematics/Vector3.h"
#include "Mathematics/WorldPosition.h"
#include "Networking/NetworkSession.h"
#include "NetworkingECS/Components/NetIdentity.h"
#include "NetworkingECS/Components/ReplicatedState.h"
#include "NetworkingECS/Components/ReplicatedTransform.h"
#include "NetworkingECS/NetworkWorldService.h"
#include "Types/FlatMap.h"

#include <algorithm>
#include <cmath>
#include <vector>

namespace GameEngine::NetworkingECS
{

namespace
{

Mathematics::Vector3 ToVec3(const Mathematics::WorldPosition& pos)
{
    return Mathematics::Vector3(static_cast<float32>(pos.X), static_cast<float32>(pos.Y),
                                static_cast<float32>(pos.Z));
}

float32 DistanceSq(const Mathematics::Vector3& a, const Mathematics::Vector3& b)
{
    const float32 dx = a.x - b.x;
    const float32 dy = a.y - b.y;
    const float32 dz = a.z - b.z;
    return dx * dx + dy * dy + dz * dz;
}

} // namespace

void NetworkReplicationSystem::Update(ECS::World& world, float32 deltaTime)
{
    Networking::NetworkSession* session = NetworkWorldService::FindSession(world);
    if (!session || !session->IsRunning())
        return;

    session->Update(deltaTime);

    if (session->IsHost())
        StepHost(world, *session);
    else
        StepClient(world, *session, deltaTime);
}

void NetworkReplicationSystem::StepHost(ECS::World& world, Networking::NetworkSession& session)
{
    FlatSet<uint64> seenNetIds;

    world.Query<ECS::Write<NetIdentity>, ECS::Read<Components::Transform>, ECS::Write<ReplicatedTransform>>().Each(
        [&](ECS::EntityHandle entity, NetIdentity& id, const Components::Transform& transform,
            ReplicatedTransform& replTransform)
        {
            if (id.Authority == NetAuthority::LocalOnly)
                return;

            Networking::ReplicatedEntityRecord rec{};
            rec.NetId = id.NetId;
            rec.OwnerPeerId = (id.OwnerPeerId != 0u) ? id.OwnerPeerId : session.LocalPeerId();
            rec.ArchetypeHash = id.ArchetypeHash;
            rec.AlwaysRelevant = id.AlwaysRelevant;
            rec.Position = ToVec3(transform.Position);
            rec.Rotation = transform.GetRotation();
            if (replTransform.ReplicateVelocity)
            {
                rec.LinearVelocity = replTransform.LinearVelocity;
                rec.AngularVelocity = replTransform.AngularVelocity;
            }

            if (auto* state = world.GetComponentForWrite<ReplicatedState>(entity))
            {
                const auto span = state->Bytes();
                rec.CustomState.assign(span.begin(), span.end());
                rec.StateVersion = state->Version;
                state->Dirty = false;
            }

            if (!id.RegisteredInSession || id.NetId == 0ull)
            {
                const uint64 assigned = session.RegisterReplicatedEntity(rec);
                id.NetId = assigned;
                id.OwnerPeerId = rec.OwnerPeerId;
                id.IsLocallyOwned = (id.OwnerPeerId == session.LocalPeerId());
                id.RegisteredInSession = true;
            }
            else
            {
                id.IsLocallyOwned = (id.OwnerPeerId == session.LocalPeerId());
                session.UpdateEntityState(id.NetId, rec);
            }

            seenNetIds.Insert(id.NetId);
            m_HostTrackedNetIds.Insert(id.NetId);
        });

    std::vector<uint64> stale;
    for (uint64 netId : m_HostTrackedNetIds)
    {
        if (!seenNetIds.Contains(netId))
            stale.push_back(netId);
    }
    for (uint64 netId : stale)
    {
        session.UnregisterReplicatedEntity(netId);
        m_HostTrackedNetIds.Erase(netId);
    }
}

void NetworkReplicationSystem::StepClient(ECS::World& world, Networking::NetworkSession& session,
                                          float32 deltaTime)
{
    FlatMap<uint64, ECS::EntityHandle> existingByNetId;
    std::vector<ECS::EntityHandle> toDestroy;

    world.Query<ECS::Write<NetIdentity>>().Each(
        [&](ECS::EntityHandle entity, NetIdentity& id)
        {
            if (id.Authority == NetAuthority::LocalOnly || id.NetId == 0ull)
                return;

            id.IsLocallyOwned = (id.OwnerPeerId == session.LocalPeerId());
            const auto* remote = session.FindEntity(id.NetId);
            if (!remote && id.RegisteredInSession && m_ClientSpawnedNetIds.Contains(id.NetId))
            {
                toDestroy.push_back(entity);
                m_ClientSpawnedNetIds.Erase(id.NetId);
                return;
            }

            existingByNetId.InsertOrAssign(id.NetId, entity);
        });

    for (ECS::EntityHandle entity : toDestroy)
        world.DestroyEntityImmediate(entity);

    std::vector<Networking::ReplicatedEntityRecord> spawned;
    session.ForEachEntity([&](const Networking::ReplicatedEntityRecord& rec)
    {
        auto* existing = existingByNetId.Find(rec.NetId);
        if (!existing)
        {
            spawned.push_back(rec);
            return;
        }

        ECS::EntityHandle entity = *existing;
        auto* id = world.GetComponentForWrite<NetIdentity>(entity);
        auto* transform = world.GetComponentForWrite<Components::Transform>(entity);
        auto* replTransform = world.GetComponentForWrite<ReplicatedTransform>(entity);
        if (!id || !transform || !replTransform)
            return;

        id->OwnerPeerId = rec.OwnerPeerId;
        id->IsLocallyOwned = (rec.OwnerPeerId == session.LocalPeerId());
        id->RegisteredInSession = true;

        if (!(id->IsLocallyOwned && id->Authority == NetAuthority::ClientPredicted))
        {
            replTransform->TargetPosition = rec.Position;
            replTransform->TargetRotation = rec.Rotation;
            replTransform->LinearVelocity = rec.LinearVelocity;
            replTransform->AngularVelocity = rec.AngularVelocity;
            replTransform->LastSnapshotTick = session.CurrentTick();
            replTransform->HasRemoteSnapshot = true;

            const Mathematics::Vector3 currentPos = ToVec3(transform->Position);
            const float32 alpha =
                (replTransform->InterpolationSpeed > 0.0f && deltaTime > 0.0f &&
                 DistanceSq(currentPos, rec.Position) <= 100.0f)
                    ? Math::Clamp01(deltaTime * replTransform->InterpolationSpeed)
                    : 1.0f;

            const Mathematics::Vector3 blendedPos =
                currentPos + (rec.Position - currentPos) * alpha;
            const Mathematics::Quaternion blendedRot =
                Mathematics::Quaternion::Slerp(transform->GetRotation(), rec.Rotation, alpha);
            const Mathematics::Vector3 currentScale = transform->GetScale();
            *transform = Components::Transform::FromTRS(
                Mathematics::WorldPosition::FromVector3(blendedPos), blendedRot, currentScale);
        }

        if (!rec.CustomState.empty())
        {
            auto* state = world.GetComponentForWrite<ReplicatedState>(entity);
            if (!state)
            {
                ReplicatedState newState{};
                newState.SetBytes(rec.CustomState);
                newState.Version = rec.StateVersion;
                newState.Dirty = false;
                world.AddComponentImmediate<ReplicatedState>(entity, newState);
            }
            else if (rec.StateVersion != state->Version || state->PayloadSize != rec.CustomState.size())
            {
                state->SetBytes(rec.CustomState);
                state->Version = rec.StateVersion;
                state->Dirty = false;
            }
        }
    });

    for (const auto& rec : spawned)
    {
        ECS::EntityHandle entity = world.CreateEntity();
        const Components::Transform initialTx = Components::Transform::FromTRS(
            Mathematics::WorldPosition::FromVector3(rec.Position),
            rec.Rotation,
            Mathematics::Vector3(1.0f, 1.0f, 1.0f));
        if (auto* transform = world.GetComponentForWrite<Components::Transform>(entity))
            *transform = initialTx;
        else
            world.AddComponentImmediate<Components::Transform>(entity, initialTx);

        NetIdentity id{};
        id.NetId = rec.NetId;
        id.OwnerPeerId = rec.OwnerPeerId;
        id.ArchetypeHash = rec.ArchetypeHash;
        id.AlwaysRelevant = rec.AlwaysRelevant;
        id.IsLocallyOwned = (rec.OwnerPeerId == session.LocalPeerId());
        id.RegisteredInSession = true;
        world.AddComponentImmediate<NetIdentity>(entity, id);

        ReplicatedTransform replTransform{};
        replTransform.TargetPosition = rec.Position;
        replTransform.TargetRotation = rec.Rotation;
        replTransform.LinearVelocity = rec.LinearVelocity;
        replTransform.AngularVelocity = rec.AngularVelocity;
        replTransform.LastSnapshotTick = session.CurrentTick();
        replTransform.HasRemoteSnapshot = true;
        world.AddComponentImmediate<ReplicatedTransform>(entity, replTransform);

        if (!rec.CustomState.empty())
        {
            ReplicatedState state{};
            state.SetBytes(rec.CustomState);
            state.Version = rec.StateVersion;
            state.Dirty = false;
            world.AddComponentImmediate<ReplicatedState>(entity, state);
        }

        m_ClientSpawnedNetIds.Insert(rec.NetId);
    }
}

} // namespace GameEngine::NetworkingECS
