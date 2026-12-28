#include "Networking/PredictionReconciliation.h"

#include "Mathematics/Interpolation.h"

#include <algorithm>
#include <cmath>
#include <cstring>

namespace GameEngine::Networking
{
namespace
{

constexpr uint32 kMinHistoryCapacity = 4u;
constexpr uint32 kPackedRollbackInputBytes = 20u; // u32 ButtonsMask + 4x f32 move/aim

float32 ComputeRotationErrorRad(const Mathematics::Quaternion& a,
                                const Mathematics::Quaternion& b)
{
    const glm::quat& ga = a.Normalized().GetGLM();
    const glm::quat& gb = b.Normalized().GetGLM();
    const float32 dot = std::fabs(ga.w * gb.w + ga.x * gb.x + ga.y * gb.y + ga.z * gb.z);
    return 2.0f * std::acos(Math::Clamp01(dot));
}

void WriteLe32(uint8* dst, uint32 value)
{
    dst[0] = static_cast<uint8>(value & 0xFFu);
    dst[1] = static_cast<uint8>((value >> 8u) & 0xFFu);
    dst[2] = static_cast<uint8>((value >> 16u) & 0xFFu);
    dst[3] = static_cast<uint8>((value >> 24u) & 0xFFu);
}

uint32 ReadLe32(const uint8* src)
{
    return static_cast<uint32>(src[0]) | (static_cast<uint32>(src[1]) << 8u) |
           (static_cast<uint32>(src[2]) << 16u) | (static_cast<uint32>(src[3]) << 24u);
}

void WriteLeF32(uint8* dst, float32 value)
{
    uint32 bits = 0u;
    std::memcpy(&bits, &value, sizeof(bits));
    WriteLe32(dst, bits);
}

float32 ReadLeF32(const uint8* src)
{
    const uint32 bits = ReadLe32(src);
    float32 value = 0.0f;
    std::memcpy(&value, &bits, sizeof(value));
    return value;
}

} // namespace

PredictionReconciler::PredictionReconciler(const PredictionReconcileConfig& config)
{
    Configure(config);
}

void PredictionReconciler::Configure(const PredictionReconcileConfig& config)
{
    m_Config = config;
    m_Config.HistoryCapacity = std::max(kMinHistoryCapacity, m_Config.HistoryCapacity);
    m_Config.PositionErrorThreshold = std::max(0.0f, m_Config.PositionErrorThreshold);
    m_Config.SnapDistanceThreshold =
        std::max(m_Config.PositionErrorThreshold, m_Config.SnapDistanceThreshold);
    m_Config.RotationErrorThresholdRad = std::max(0.0f, m_Config.RotationErrorThresholdRad);
    m_Config.SmoothingRate = std::max(0.0f, m_Config.SmoothingRate);
    m_Config.MaxReplayTicks = std::max(1u, m_Config.MaxReplayTicks);

    m_InputRing.assign(m_Config.HistoryCapacity, InputSlot{});
    m_StateRing.assign(m_Config.HistoryCapacity, StateSlot{});
    Reset();
}

void PredictionReconciler::Reset()
{
    for (InputSlot& slot : m_InputRing)
        slot = InputSlot{};
    for (StateSlot& slot : m_StateRing)
        slot = StateSlot{};
    m_HasAcked = false;
    m_LastAckedTick = 0u;
    m_HasRecordedTick = false;
    m_LatestRecordedTick = 0u;
    m_VisualPosOffset = Mathematics::Vector3{};
    m_VisualRotOffset = Mathematics::Quaternion::Identity();
}

void PredictionReconciler::PushInput(const SimInputFrame& input)
{
    if (m_InputRing.empty())
        return;
    InputSlot& slot = m_InputRing[input.Tick % m_InputRing.size()];
    slot.Tick = input.Tick;
    slot.Valid = true;
    slot.Frame = input;
    if (!m_HasRecordedTick || input.Tick > m_LatestRecordedTick)
    {
        m_HasRecordedTick = true;
        m_LatestRecordedTick = input.Tick;
    }
}

const SimInputFrame* PredictionReconciler::FindInput(uint32 tick) const
{
    if (m_InputRing.empty())
        return nullptr;
    const InputSlot& slot = m_InputRing[tick % m_InputRing.size()];
    return (slot.Valid && slot.Tick == tick) ? &slot.Frame : nullptr;
}

std::vector<SimInputFrame> PredictionReconciler::GetUnackedInputs(uint32 afterTick) const
{
    std::vector<SimInputFrame> result;
    for (const InputSlot& slot : m_InputRing)
    {
        if (slot.Valid && slot.Tick > afterTick)
            result.push_back(slot.Frame);
    }
    std::sort(result.begin(), result.end(),
              [](const SimInputFrame& a, const SimInputFrame& b) { return a.Tick < b.Tick; });
    return result;
}

void PredictionReconciler::RecordPredictedState(const PredictedEntityState& state)
{
    if (m_StateRing.empty())
        return;
    StateSlot& slot = m_StateRing[state.Tick % m_StateRing.size()];
    slot.Tick = state.Tick;
    slot.Valid = true;
    slot.State = state;
    if (!m_HasRecordedTick || state.Tick > m_LatestRecordedTick)
    {
        m_HasRecordedTick = true;
        m_LatestRecordedTick = state.Tick;
    }
}

const PredictedEntityState* PredictionReconciler::FindPredictedState(uint32 tick) const
{
    if (m_StateRing.empty())
        return nullptr;
    const StateSlot& slot = m_StateRing[tick % m_StateRing.size()];
    return (slot.Valid && slot.Tick == tick) ? &slot.State : nullptr;
}

void PredictionReconciler::PruneAcknowledged(uint32 ackedTick)
{
    for (InputSlot& slot : m_InputRing)
    {
        if (slot.Valid && slot.Tick <= ackedTick)
            slot.Valid = false;
    }
    for (StateSlot& slot : m_StateRing)
    {
        if (slot.Valid && slot.Tick < ackedTick)
            slot.Valid = false;
    }
}

ReconciliationResult PredictionReconciler::Reconcile(const PredictedEntityState& serverState,
                                                       uint32 latestLocalTick,
                                                       float32 fixedDt,
                                                       const PredictionSimulateFn& simulateFn)
{
    ReconciliationResult result{};
    result.AckedTick = serverState.Tick;
    result.CorrectedState = serverState;

    if (m_HasAcked && serverState.Tick <= m_LastAckedTick)
        return result;

    const PredictedEntityState* predictedAtAck = FindPredictedState(serverState.Tick);
    const PredictedEntityState* previousLatestPtr = FindPredictedState(latestLocalTick);
    const bool hadPreviousLatest = (previousLatestPtr != nullptr);
    const PredictedEntityState previousLatest =
        hadPreviousLatest ? *previousLatestPtr : serverState;

    float32 posError = 0.0f;
    float32 rotError = 0.0f;
    bool mismatch = (predictedAtAck == nullptr);
    if (predictedAtAck != nullptr)
    {
        const Mathematics::Vector3F64 diff =
            serverState.Position.ExactOffsetFrom(predictedAtAck->Position);
        posError = static_cast<float32>(diff.Length());
        rotError = ComputeRotationErrorRad(serverState.Rotation, predictedAtAck->Rotation);
        mismatch = (posError > m_Config.PositionErrorThreshold) ||
                   (rotError > m_Config.RotationErrorThresholdRad);
    }

    result.PositionError = posError;
    result.RotationErrorRad = rotError;

    m_HasAcked = true;
    m_LastAckedTick = serverState.Tick;
    PruneAcknowledged(serverState.Tick);

    if (!mismatch)
    {
        RecordPredictedState(serverState);
        if (hadPreviousLatest)
            result.CorrectedState = previousLatest;
        return result;
    }

    result.Reconciled = true;
    PredictedEntityState state = serverState;
    RecordPredictedState(state);

    if (simulateFn && latestLocalTick > serverState.Tick)
    {
        const uint32 replaySpan = std::min(latestLocalTick - serverState.Tick, m_Config.MaxReplayTicks);
        const uint32 endTick = serverState.Tick + replaySpan;
        for (uint32 tick = serverState.Tick + 1u; tick <= endTick; ++tick)
        {
            const SimInputFrame* input = FindInput(tick);
            SimInputFrame fallback{};
            fallback.Tick = tick;
            state = simulateFn(state, input ? *input : fallback, fixedDt);
            state.Tick = tick;
            RecordPredictedState(state);
            ++result.ReplayedTicks;
        }
    }

    result.CorrectedState = state;

    if (hadPreviousLatest)
    {
        const Mathematics::Vector3F64 renderDiff =
            previousLatest.Position.ExactOffsetFrom(state.Position);
        const float64 renderErrorDist = renderDiff.Length();
        if (renderErrorDist >= static_cast<float64>(m_Config.SnapDistanceThreshold))
        {
            m_VisualPosOffset = Mathematics::Vector3{};
            m_VisualRotOffset = Mathematics::Quaternion::Identity();
            result.Snapped = true;
        }
        else
        {
            m_VisualPosOffset = m_VisualPosOffset + Mathematics::Vector3(
                static_cast<float32>(renderDiff.X),
                static_cast<float32>(renderDiff.Y),
                static_cast<float32>(renderDiff.Z));
            const Mathematics::Quaternion deltaRot =
                (previousLatest.Rotation * state.Rotation.Conjugated()).Normalized();
            m_VisualRotOffset = (deltaRot * m_VisualRotOffset).Normalized();
        }
    }
    else if (posError >= m_Config.SnapDistanceThreshold)
    {
        m_VisualPosOffset = Mathematics::Vector3{};
        m_VisualRotOffset = Mathematics::Quaternion::Identity();
        result.Snapped = true;
    }

    return result;
}

void PredictionReconciler::UpdateSmoothing(float32 deltaTime)
{
    if (deltaTime <= 0.0f)
        return;
    if (m_Config.SmoothingRate <= 0.0f)
    {
        m_VisualPosOffset = Mathematics::Vector3{};
        m_VisualRotOffset = Mathematics::Quaternion::Identity();
        return;
    }

    const float32 keep = std::exp(-m_Config.SmoothingRate * deltaTime);
    m_VisualPosOffset = m_VisualPosOffset * keep;
    if (m_VisualPosOffset.LengthSquared() < 1.0e-8f)
        m_VisualPosOffset = Mathematics::Vector3{};

    m_VisualRotOffset =
        Mathematics::Quaternion::Slerp(Mathematics::Quaternion::Identity(), m_VisualRotOffset, keep);
    if (ComputeRotationErrorRad(m_VisualRotOffset, Mathematics::Quaternion::Identity()) < 1.0e-4f)
        m_VisualRotOffset = Mathematics::Quaternion::Identity();
}

Mathematics::WorldPosition PredictionReconciler::ApplyVisualOffset(
    const Mathematics::WorldPosition& authoritativePos) const
{
    return authoritativePos + m_VisualPosOffset;
}

Mathematics::Quaternion PredictionReconciler::ApplyVisualRotationOffset(
    const Mathematics::Quaternion& authoritativeRot) const
{
    return (m_VisualRotOffset * authoritativeRot).Normalized();
}

bool PredictionReconciler::HasPendingSmoothing() const
{
    return m_VisualPosOffset.LengthSquared() > 1.0e-8f ||
           ComputeRotationErrorRad(m_VisualRotOffset, Mathematics::Quaternion::Identity()) > 1.0e-4f;
}

uint32 PredictionReconciler::PendingInputCount() const
{
    uint32 count = 0u;
    for (const InputSlot& slot : m_InputRing)
    {
        if (slot.Valid && (!m_HasAcked || slot.Tick > m_LastAckedTick))
            ++count;
    }
    return count;
}

RollbackInputData PredictionReconciler::PackInputToRollback(const SimInputFrame& input)
{
    RollbackInputData packed{};
    packed.Size = static_cast<uint8>(kPackedRollbackInputBytes);
    WriteLe32(packed.Bytes.data() + 0u, input.ButtonsMask);
    WriteLeF32(packed.Bytes.data() + 4u, input.MoveX);
    WriteLeF32(packed.Bytes.data() + 8u, input.MoveY);
    WriteLeF32(packed.Bytes.data() + 12u, input.AimYaw);
    WriteLeF32(packed.Bytes.data() + 16u, input.AimPitch);
    return packed;
}

bool PredictionReconciler::UnpackInputFromRollback(const RollbackInputData& data,
                                                   SimInputFrame& outInput)
{
    if (data.Size != kPackedRollbackInputBytes)
        return false;
    outInput.ButtonsMask = ReadLe32(data.Bytes.data() + 0u);
    outInput.MoveX = ReadLeF32(data.Bytes.data() + 4u);
    outInput.MoveY = ReadLeF32(data.Bytes.data() + 8u);
    outInput.AimYaw = ReadLeF32(data.Bytes.data() + 12u);
    outInput.AimPitch = ReadLeF32(data.Bytes.data() + 16u);
    return true;
}

} // namespace GameEngine::Networking
