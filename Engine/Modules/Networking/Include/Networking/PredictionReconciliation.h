#pragma once

#include "Mathematics/Quaternion.h"
#include "Mathematics/Vector3.h"
#include "Mathematics/WorldPosition.h"
#include "Networking/RollbackSession.h"
#include "Networking/SimRecorder.h"
#include "Types/Types.h"

#include <cstdint>
#include <functional>
#include <vector>

namespace GameEngine::Networking
{

/// Snapshot of a client-predicted entity state at a single simulation tick.
struct PredictedEntityState
{
    uint32 Tick = 0u;
    Mathematics::WorldPosition Position{};
    Mathematics::Quaternion Rotation = Mathematics::Quaternion::Identity();
    Mathematics::Vector3 LinearVelocity{};
    Mathematics::Vector3 AngularVelocity{};
    uint32 Flags = 0u;
    std::vector<uint8> CustomState;
};

struct PredictionReconcileConfig
{
    /// Ring capacity for buffered input commands and predicted state snapshots.
    uint32 HistoryCapacity = 128u;
    /// Minimum positional discrepancy (meters) before triggering rewind and replay.
    float32 PositionErrorThreshold = 0.02f;
    /// Discrepancy above which the visual position snaps instead of smoothing.
    float32 SnapDistanceThreshold = 5.0f;
    /// Minimum angular discrepancy (radians) before triggering rewind and replay.
    float32 RotationErrorThresholdRad = 0.01f;
    /// Exponential decay rate (1/seconds) applied to visual correction offsets.
    float32 SmoothingRate = 18.0f;
    /// Upper bound on replayed ticks per reconciliation pass.
    uint32 MaxReplayTicks = 64u;
};

struct ReconciliationResult
{
    bool Reconciled = false;
    bool Snapped = false;
    uint32 AckedTick = 0u;
    uint32 ReplayedTicks = 0u;
    float32 PositionError = 0.0f;
    float32 RotationErrorRad = 0.0f;
    PredictedEntityState CorrectedState{};
};

/// Pure simulation callback advancing `prevState` by one `fixedDt` step under `input`.
using PredictionSimulateFn = std::function<PredictedEntityState(
    const PredictedEntityState& prevState,
    const SimInputFrame& input,
    float32 fixedDt)>;

/// Client-side prediction input ring buffer, predicted state history, server acknowledgment
/// replay reconciler, and exponential visual correction smoother. Composable with RollbackSession.
class PredictionReconciler
{
  public:
    explicit PredictionReconciler(const PredictionReconcileConfig& config = {});

    void Configure(const PredictionReconcileConfig& config);
    void Reset();

    /// Records a local input command into the ring buffer indexed by `input.Tick`.
    void PushInput(const SimInputFrame& input);
    const SimInputFrame* FindInput(uint32 tick) const;

    /// Returns buffered input commands with `Tick > afterTick` in ascending tick order.
    std::vector<SimInputFrame> GetUnackedInputs(uint32 afterTick) const;

    /// Records the client-predicted state resulting from simulating `state.Tick`.
    void RecordPredictedState(const PredictedEntityState& state);
    const PredictedEntityState* FindPredictedState(uint32 tick) const;

    /// Compares authoritative `serverState` against the recorded prediction at `serverState.Tick`.
    /// When error exceeds configured thresholds, rewinds to `serverState`, replays buffered inputs
    /// up to `latestLocalTick`, updates state history, and computes the visual smoothing offset.
    ReconciliationResult Reconcile(const PredictedEntityState& serverState,
                                   uint32 latestLocalTick,
                                   float32 fixedDt,
                                   const PredictionSimulateFn& simulateFn);

    /// Decays the pending visual correction offset exponentially over `deltaTime` seconds.
    void UpdateSmoothing(float32 deltaTime);

    Mathematics::WorldPosition ApplyVisualOffset(
        const Mathematics::WorldPosition& authoritativePos) const;
    Mathematics::Quaternion ApplyVisualRotationOffset(
        const Mathematics::Quaternion& authoritativeRot) const;

    const Mathematics::Vector3& VisualPositionOffset() const { return m_VisualPosOffset; }
    const Mathematics::Quaternion& VisualRotationOffset() const { return m_VisualRotOffset; }
    bool HasPendingSmoothing() const;

    bool HasAcked() const { return m_HasAcked; }
    uint32 LastAckedTick() const { return m_LastAckedTick; }
    bool HasRecordedTick() const { return m_HasRecordedTick; }
    uint32 LatestRecordedTick() const { return m_LatestRecordedTick; }
    uint32 PendingInputCount() const;
    const PredictionReconcileConfig& Config() const { return m_Config; }

    /// Packs core SimInputFrame fields (20 bytes) into a RollbackInputData for RollbackSession interop.
    static RollbackInputData PackInputToRollback(const SimInputFrame& input);
    /// Unpacks a RollbackInputData produced by PackInputToRollback back into a SimInputFrame.
    static bool UnpackInputFromRollback(const RollbackInputData& data, SimInputFrame& outInput);

  private:
    struct InputSlot
    {
        uint32 Tick = 0u;
        bool Valid = false;
        SimInputFrame Frame{};
    };

    struct StateSlot
    {
        uint32 Tick = 0u;
        bool Valid = false;
        PredictedEntityState State{};
    };

    void PruneAcknowledged(uint32 ackedTick);

    PredictionReconcileConfig m_Config{};
    std::vector<InputSlot> m_InputRing;
    std::vector<StateSlot> m_StateRing;
    bool m_HasAcked = false;
    uint32 m_LastAckedTick = 0u;
    bool m_HasRecordedTick = false;
    uint32 m_LatestRecordedTick = 0u;
    Mathematics::Vector3 m_VisualPosOffset{};
    Mathematics::Quaternion m_VisualRotOffset = Mathematics::Quaternion::Identity();
};

} // namespace GameEngine::Networking
