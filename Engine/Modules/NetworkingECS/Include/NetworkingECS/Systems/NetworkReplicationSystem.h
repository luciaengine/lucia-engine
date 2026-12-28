#pragma once

#include "ECS/Systems.h"
#include "Networking/LagCompensation.h"
#include "Networking/PredictionReconciliation.h"
#include "Types/FlatSet.h"
#include "Types/Types.h"

#include <cstdint>

namespace GameEngine::Networking
{
class NetworkSession;
}

namespace GameEngine::NetworkingECS
{

// Authoritative Host -> Client ECS replication system operating on NetIdentity,
// ReplicatedTransform, ReplicatedState, and Components::Transform during Play.
// Preserves full 64-bit WorldPosition coordinates, integrates client-side prediction/
// reconciliation for ClientPredicted entities, and optionally feeds host lag-compensation history.
class NetworkReplicationSystem : public ECS::ISystem
{
  public:
    static constexpr ECS::SystemCadence Cadence = ECS::SystemCadence::Simulation;
    static constexpr ECS::SystemTime Time = ECS::SystemTime::Gameplay;
    static constexpr ECS::SystemRunsIn RunsIn = ECS::SystemRunsIn::PlayOnly;

    void Update(ECS::World& world, float32 deltaTime) override;
    const char* GetName() const override { return "NetworkReplication"; }
    bool RequiresExclusiveUpdate() const override { return true; }

    /// Configures reconciliation thresholds/smoothing for newly created entity reconcilers.
    void SetPredictionConfig(const Networking::PredictionReconcileConfig& config);
    /// Installs the fixed-step simulation callback used to replay unacked inputs on misprediction.
    void SetPredictionSimulator(Networking::PredictionSimulateFn simulateFn);
    void SetFixedSimulationStep(float32 fixedDt);

    /// Records a local input command into the client prediction ring buffer for `netId`.
    void SubmitPredictedInput(uint64 netId, const Networking::SimInputFrame& input);
    /// Records the client-predicted state for `netId` at `state.Tick`.
    void RecordPredictedEntityState(uint64 netId, const Networking::PredictedEntityState& state);

    Networking::PredictionReconciler* FindReconciler(uint64 netId);
    const Networking::PredictionReconciler* FindReconciler(uint64 netId) const;

    /// Optional host-side lag-compensation history populated automatically each host update.
    void SetLagCompensationHistory(Networking::LagCompensationHistory* history);

  private:
    void StepHost(ECS::World& world, Networking::NetworkSession& session, float32 deltaTime);
    void StepClient(ECS::World& world, Networking::NetworkSession& session, float32 deltaTime);
    Networking::PredictionReconciler& GetOrCreateReconciler(uint64 netId);

    FlatSet<uint64> m_HostTrackedNetIds;
    FlatSet<uint64> m_ClientSpawnedNetIds;
    Networking::PredictionReconcileConfig m_PredictionConfig{};
    Networking::PredictionSimulateFn m_PredictionSimulateFn;
    float32 m_FixedSimDt = 1.0f / 60.0f;
    FastHashMap<uint64, Networking::PredictionReconciler> m_Reconcilers;
    FastHashMap<uint64, uint32> m_LastReconciledStateVersion;
    Networking::LagCompensationHistory* m_LagCompHistory = nullptr;
    float64 m_HostElapsedSeconds = 0.0;
};

} // namespace GameEngine::NetworkingECS
