#include "MlsMpmSimulationSystem.h"

#include "ECS/ECSTemplates.h"
#include "ECS/Query.h"
#include "ECS/World.h"
#include "ECS/WorldTemplateImplementations.inl"

#include <algorithm>
#include <cmath>
#include <utility>

namespace GameEngine::FluidPhysics
{
namespace
{

constexpr float kAccumulatorEpsilon = 1.0e-7f;
constexpr float kMinFixedTimeStep = 1.0e-5f;

float SanitizeFixedTimeStep(float value) noexcept
{
    if (!std::isfinite(value) || value < kMinFixedTimeStep)
        return 1.0f / 240.0f;
    return value;
}

float SanitizeMaxFrameDelta(float value) noexcept
{
    if (!std::isfinite(value) || value < 0.0f)
        return 0.0f;
    return value;
}

} // namespace

void MlsMpmSimulationSystem::RegisterVolume(std::uint64_t volumeId, const MlsMpmVolumeConfig& config)
{
    VolumeEntry entry{};
    entry.Config = config;
    entry.Config.FixedTimeStep = SanitizeFixedTimeStep(config.FixedTimeStep);
    entry.Config.MaxFrameDelta = SanitizeMaxFrameDelta(config.MaxFrameDelta);
    entry.Solver = std::make_unique<MlsMpmSolver>(config.SolverParams);
    m_Volumes.InsertOrAssign(volumeId, std::move(entry));
}

bool MlsMpmSimulationSystem::UnregisterVolume(std::uint64_t volumeId)
{
    return m_Volumes.Erase(volumeId);
}

bool MlsMpmSimulationSystem::HasVolume(std::uint64_t volumeId) const
{
    return m_Volumes.Contains(volumeId);
}

void MlsMpmSimulationSystem::SetVolumeActive(std::uint64_t volumeId, bool active)
{
    if (VolumeEntry* entry = m_Volumes.Find(volumeId))
        entry->Config.Active = active;
}

MlsMpmSolver* MlsMpmSimulationSystem::GetSolver(std::uint64_t volumeId)
{
    VolumeEntry* entry = m_Volumes.Find(volumeId);
    return entry ? entry->Solver.get() : nullptr;
}

const MlsMpmSolver* MlsMpmSimulationSystem::GetSolver(std::uint64_t volumeId) const
{
    const VolumeEntry* entry = m_Volumes.Find(volumeId);
    return entry ? entry->Solver.get() : nullptr;
}

float MlsMpmSimulationSystem::GetAccumulator(std::uint64_t volumeId) const
{
    const VolumeEntry* entry = m_Volumes.Find(volumeId);
    return entry ? entry->Accumulator : 0.0f;
}

void MlsMpmSimulationSystem::SetFractureCallback(MlsMpmFractureCallback callback)
{
    m_FractureCallback = std::move(callback);
}

void MlsMpmSimulationSystem::SetCoupledBodySyncCallbacks(MlsMpmCoupledBodyPullCallback pullCallback,
                                                         MlsMpmCoupledBodyPushCallback pushCallback)
{
    m_PullCoupledBodies = std::move(pullCallback);
    m_PushCoupledBodies = std::move(pushCallback);
}

void MlsMpmSimulationSystem::SetCoupledBodies(std::uint64_t volumeId, std::span<const MpmCoupledBody> bodies)
{
    VolumeEntry* entry = m_Volumes.Find(volumeId);
    if (!entry)
        return;
    entry->CoupledBodies.assign(bodies.begin(), bodies.end());
}

std::span<const MpmCoupledBody> MlsMpmSimulationSystem::GetCoupledBodies(std::uint64_t volumeId) const
{
    const VolumeEntry* entry = m_Volumes.Find(volumeId);
    if (!entry)
        return {};
    return entry->CoupledBodies;
}

void MlsMpmSimulationSystem::StepVolume(std::uint64_t volumeId,
                                        VolumeEntry& entry,
                                        float deltaTime,
                                        MlsMpmTickResult& inOutResult)
{
    if (!entry.Config.Active || !entry.Solver)
        return;

    const float fixedDt = SanitizeFixedTimeStep(entry.Config.FixedTimeStep);
    const float maxFrameDelta = SanitizeMaxFrameDelta(entry.Config.MaxFrameDelta);
    const float clampedDt = std::isfinite(deltaTime) ? std::clamp(deltaTime, 0.0f, maxFrameDelta) : 0.0f;
    entry.Accumulator += clampedDt;

    std::uint32_t substepsRun = 0u;
    std::vector<Mathematics::Vector3> accumulatedImpulses;
    bool pulledBodies = false;

    while (substepsRun < entry.Config.MaxSubstepsPerTick && entry.Accumulator + kAccumulatorEpsilon >= fixedDt)
    {
        if (!pulledBodies)
        {
            if (m_PullCoupledBodies)
                m_PullCoupledBodies(volumeId, entry.CoupledBodies);
            accumulatedImpulses.assign(entry.CoupledBodies.size(), Mathematics::Vector3{});
            pulledBodies = true;
        }

        entry.Accumulator = std::max(0.0f, entry.Accumulator - fixedDt);
        entry.Solver->Step(fixedDt, entry.CoupledBodies);
        for (std::size_t bodyIndex = 0u; bodyIndex < entry.CoupledBodies.size(); ++bodyIndex)
            accumulatedImpulses[bodyIndex] =
                accumulatedImpulses[bodyIndex] + entry.CoupledBodies[bodyIndex].OutImpulseApplied;
        ++substepsRun;
    }

    if (entry.Accumulator + kAccumulatorEpsilon >= fixedDt)
        entry.Accumulator = std::min(entry.Accumulator, fixedDt * 0.9999f);

    if (substepsRun == 0u)
        return;

    ++inOutResult.VolumesStepped;
    inOutResult.TotalSubsteps += substepsRun;

    for (std::size_t bodyIndex = 0u; bodyIndex < entry.CoupledBodies.size(); ++bodyIndex)
        entry.CoupledBodies[bodyIndex].OutImpulseApplied = accumulatedImpulses[bodyIndex];

    if (m_PushCoupledBodies)
        m_PushCoupledBodies(volumeId, entry.CoupledBodies);
    inOutResult.CoupledBodiesSynced += entry.CoupledBodies.size();

    if (entry.Config.DrainFractureEvents)
    {
        const std::vector<MpmFractureEvent> events = entry.Solver->ConsumeFractureEvents();
        inOutResult.FractureEventsEmitted += events.size();
        if (m_FractureCallback)
        {
            for (const MpmFractureEvent& event : events)
                m_FractureCallback(MlsMpmFractureNotification{volumeId, event});
        }
    }
}

bool MlsMpmSimulationSystem::HasScheduledWork(ECS::World& world)
{
    return world.Query<ECS::Read<Components::MlsMpmVolumeComponent>>().Count() != 0u;
}

void MlsMpmSimulationSystem::Update(ECS::World& world, float32 deltaTime)
{
    MlsMpmTickResult result{};
    world.Query<ECS::Read<Components::MlsMpmVolumeComponent>>().Each(
        [&](ECS::EntityHandle entity, const Components::MlsMpmVolumeComponent& component)
        {
            const std::uint64_t volumeId = component.VolumeId != 0u ? component.VolumeId : entity.Bits();
            VolumeEntry& entry = m_Volumes.GetOrInsert(volumeId);
            if (!entry.Solver)
                entry.Solver = std::make_unique<MlsMpmSolver>(entry.Config.SolverParams);

            entry.Config.FixedTimeStep = SanitizeFixedTimeStep(component.FixedTimeStep);
            entry.Config.MaxFrameDelta = SanitizeMaxFrameDelta(component.MaxFrameDelta);
            entry.Config.MaxSubstepsPerTick = component.MaxSubstepsPerTick;
            entry.Config.Active = component.Active;
            entry.Config.DrainFractureEvents = component.DrainFractureEvents;

            StepVolume(volumeId, entry, deltaTime, result);
        });
}

MlsMpmTickResult MlsMpmSimulationSystem::Tick(float deltaTime)
{
    MlsMpmTickResult result{};
    for (auto& [volumeId, entry] : m_Volumes)
        StepVolume(volumeId, entry, deltaTime, result);
    return result;
}

void MlsMpmSimulationSystem::Clear()
{
    m_Volumes.Clear();
}

} // namespace GameEngine::FluidPhysics
