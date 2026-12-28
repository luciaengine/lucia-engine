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

Mathematics::WorldPosition EffectiveRecordPosition(const Networking::ReplicatedEntityRecord& rec)
{
    return rec.HasWorldPosition ? rec.WorldPos
                                : Mathematics::WorldPosition::FromVector3(rec.Position);
}

} // namespace

void NetworkReplicationSystem::SetPredictionConfig(
    const Networking::PredictionReconcileConfig& config)
{
    m_PredictionConfig = config;
    for (auto& [netId, reconciler] : m_Reconcilers)
    {
        (void)netId;
        reconciler.Configure(config);
    }
}

void NetworkReplicationSystem::SetPredictionSimulator(Networking::PredictionSimulateFn simulateFn)
{
    m_PredictionSimulateFn = std::move(simulateFn);
}

void NetworkReplicationSystem::SetFixedSimulationStep(float32 fixedDt)
{
    if (fixedDt > 0.0f && std::isfinite(fixedDt))
        m_FixedSimDt = fixedDt;
}

Networking::PredictionReconciler& NetworkReplicationSystem::GetOrCreateReconciler(uint64 netId)
{
    auto it = m_Reconcilers.find(netId);
    if (it == m_Reconcilers.end())
    {
        auto [inserted, ok] =
            m_Reconcilers.emplace(netId, Networking::PredictionReconciler(m_PredictionConfig));
        (void)ok;
        return inserted->second;
    }
    return it->second;
}

void NetworkReplicationSystem::SubmitPredictedInput(uint64 netId,
                                                    const Networking::SimInputFrame& input)
{
    if (netId == 0ull)
        return;
    GetOrCreateReconciler(netId).PushInput(input);
}

void NetworkReplicationSystem::RecordPredictedEntityState(
    uint64 netId,
    const Networking::PredictedEntityState& state)
{
    if (netId == 0ull)
        return;
    GetOrCreateReconciler(netId).RecordPredictedState(state);
}

Networking::PredictionReconciler* NetworkReplicationSystem::FindReconciler(uint64 netId)
{
    const auto it = m_Reconcilers.find(netId);
    return (it != m_Reconcilers.end()) ? &it->second : nullptr;
}

const Networking::PredictionReconciler* NetworkReplicationSystem::FindReconciler(
    uint64 netId) const
{
    const auto it = m_Reconcilers.find(netId);
    return (it != m_Reconcilers.end()) ? &it->second : nullptr;
}

void NetworkReplicationSystem::SetLagCompensationHistory(
    Networking::LagCompensationHistory* history)
{
    m_LagCompHistory = history;
}

void NetworkReplicationSystem::Update(ECS::World& world, float32 deltaTime)
{
    Networking::NetworkSession* session = NetworkWorldService::FindSession(world);
    if (!session || !session->IsRunning())
        return;

    session->Update(deltaTime);

    if (session->IsHost())
        StepHost(world, *session, deltaTime);
    else
        StepClient(world, *session, deltaTime);
}

void NetworkReplicationSystem::StepHost(ECS::World& world,
                                        Networking::NetworkSession& session,
                                        float32 deltaTime)
{
    FlatSet<uint64> seenNetIds;
    std::vector<Networking::EntityLagSnapshot> lagSnapshots;
    m_HostElapsedSeconds += static_cast<float64>(std::max(0.0f, deltaTime));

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
            // Preserve exact 64-bit WorldPosition alongside legacy float32 Position.
            rec.WorldPos = transform.Position;
            rec.HasWorldPosition = true;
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

            if (!id.RegisteredInSession || id.NetId == 0ull || !session.FindEntity(id.NetId))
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

            if (m_LagCompHistory != nullptr)
            {
                Networking::EntityLagSnapshot snap{};
                snap.NetId = id.NetId;
                snap.Position = transform.Position;
                snap.Rotation = transform.GetRotation();
                Networking::HitboxVolume defaultBody{};
                defaultBody.HitboxId = 1u;
                defaultBody.Shape = Networking::HitboxShapeType::Capsule;
                defaultBody.Radius = 0.4f;
                defaultBody.HalfHeight = 0.5f;
                snap.Hitboxes.push_back(defaultBody);
                lagSnapshots.push_back(std::move(snap));
            }

            seenNetIds.Insert(id.NetId);
            m_HostTrackedNetIds.Insert(id.NetId);
        });

    if (m_LagCompHistory != nullptr && !lagSnapshots.empty())
        m_LagCompHistory->RecordFrame(m_HostElapsedSeconds, session.CurrentTick(), lagSnapshots);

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

void NetworkReplicationSystem::StepClient(ECS::World& world,
                                          Networking::NetworkSession& session,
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
                m_Reconcilers.erase(id.NetId);
                m_LastReconciledStateVersion.erase(id.NetId);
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
        id->ArchetypeHash = rec.ArchetypeHash;
        id->AlwaysRelevant = rec.AlwaysRelevant;
        id->IsLocallyOwned = (rec.OwnerPeerId == session.LocalPeerId());
        id->RegisteredInSession = true;

        const Mathematics::WorldPosition targetWorldPos = EffectiveRecordPosition(rec);

        if (!(id->IsLocallyOwned && id->Authority == NetAuthority::ClientPredicted))
        {
            replTransform->TargetPosition = ToVec3(targetWorldPos);
            replTransform->TargetRotation = rec.Rotation;
            replTransform->LinearVelocity = rec.LinearVelocity;
            replTransform->AngularVelocity = rec.AngularVelocity;
            replTransform->LastSnapshotTick = session.CurrentTick();
            replTransform->HasRemoteSnapshot = true;

            const Mathematics::Vector3F64 diff64 = targetWorldPos.ExactOffsetFrom(transform->Position);
            const float64 distSq64 = diff64.X * diff64.X + diff64.Y * diff64.Y + diff64.Z * diff64.Z;
            const float32 alpha =
                (replTransform->InterpolationSpeed > 0.0f && deltaTime > 0.0f && distSq64 <= 100.0)
                    ? Math::Clamp01(deltaTime * replTransform->InterpolationSpeed)
                    : 1.0f;

            // Double-precision interpolation preserves large-world coordinates without float32 truncation.
            const Mathematics::WorldPosition blendedPos =
                Mathematics::WorldPosition::Lerp(transform->Position, targetWorldPos, alpha);
            const Mathematics::Quaternion blendedRot =
                Mathematics::Quaternion::Slerp(transform->GetRotation(), rec.Rotation, alpha);
            const Mathematics::Vector3 currentScale = transform->GetScale();
            *transform = Components::Transform::FromTRS(blendedPos, blendedRot, currentScale);
        }
        else if (auto recIt = m_Reconcilers.find(rec.NetId); recIt != m_Reconcilers.end())
        {
            Networking::PredictionReconciler& reconciler = recIt->second;
            const uint32 ackVersion = (rec.StateVersion != 0u) ? rec.StateVersion : session.CurrentTick();
            auto verIt = m_LastReconciledStateVersion.find(rec.NetId);
            if (m_PredictionSimulateFn &&
                (verIt == m_LastReconciledStateVersion.end() || verIt->second != ackVersion))
            {
                Networking::PredictedEntityState serverState{};
                serverState.Tick = ackVersion;
                serverState.Position = targetWorldPos;
                serverState.Rotation = rec.Rotation;
                serverState.LinearVelocity = rec.LinearVelocity;
                serverState.AngularVelocity = rec.AngularVelocity;
                serverState.CustomState = rec.CustomState;

                const uint32 latestLocalTick = std::max(
                    ackVersion,
                    reconciler.HasRecordedTick() ? reconciler.LatestRecordedTick()
                                                 : session.CurrentTick());
                const Networking::ReconciliationResult result = reconciler.Reconcile(
                    serverState, latestLocalTick, m_FixedSimDt, m_PredictionSimulateFn);
                m_LastReconciledStateVersion[rec.NetId] = ackVersion;

                if (result.Reconciled)
                {
                    replTransform->TargetPosition = ToVec3(result.CorrectedState.Position);
                    replTransform->TargetRotation = result.CorrectedState.Rotation;
                    replTransform->LinearVelocity = result.CorrectedState.LinearVelocity;
                    replTransform->AngularVelocity = result.CorrectedState.AngularVelocity;
                    replTransform->LastSnapshotTick = ackVersion;
                    replTransform->HasRemoteSnapshot = true;

                    const Mathematics::WorldPosition visualPos =
                        reconciler.ApplyVisualOffset(result.CorrectedState.Position);
                    const Mathematics::Quaternion visualRot =
                        reconciler.ApplyVisualRotationOffset(result.CorrectedState.Rotation);
                    *transform = Components::Transform::FromTRS(
                        visualPos, visualRot, transform->GetScale());
                }
            }
            reconciler.UpdateSmoothing(deltaTime);
        }

        auto* state = world.GetComponentForWrite<ReplicatedState>(entity);
        if (!state && !rec.CustomState.empty())
        {
            ReplicatedState newState{};
            newState.SetBytes(rec.CustomState);
            newState.Version = rec.StateVersion;
            newState.Dirty = false;
            world.AddComponentImmediate<ReplicatedState>(entity, newState);
        }
        else if (state && (rec.StateVersion != state->Version || state->PayloadSize != rec.CustomState.size()))
        {
            state->SetBytes(rec.CustomState);
            state->Version = rec.StateVersion;
            state->Dirty = false;
        }
    });

    for (const auto& rec : spawned)
    {
        const Mathematics::WorldPosition spawnWorldPos = EffectiveRecordPosition(rec);
        ECS::EntityHandle entity = world.CreateEntity();
        const Components::Transform initialTx = Components::Transform::FromTRS(
            spawnWorldPos,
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
        replTransform.TargetPosition = ToVec3(spawnWorldPos);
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
