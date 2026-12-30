#include "Engine/Rendering/ClusterLOD/ClusterLODStreamingPolicy.h"

#include "Mathematics/Interpolation.h"

#include <algorithm>
#include <cmath>

namespace GameEngine::Engine::Renderer
{

Mathematics::WorldPosition UpdateClusterLODViewMotion(ClusterLODViewMotionState& state,
                                                      const Mathematics::WorldPosition& eye,
                                                      const Mathematics::Vector3& forward,
                                                      float dtSec,
                                                      float lookaheadSec)
{
    constexpr double kJumpResetDistSq = 2500.0; // 50 m
    constexpr float kCutAngularSpeedRad = 20.0f;
    constexpr float kTurnLeadSec = 0.6f;
    constexpr float kMaxTurnMarginRad = 1.2f;
    constexpr float kTurnDecayRate = 2.0f;
    constexpr float kVelBlendRate = 6.0f;

    Mathematics::Vector3 fwd = forward;
    const float fwdLenSq = fwd.LengthSquared();
    if (fwdLenSq > 1.0e-8f)
        fwd = fwd * (1.0f / std::sqrt(fwdLenSq));
    else
        fwd = Mathematics::Vector3{0.0f, 0.0f, 1.0f};

    const float dt = (std::isfinite(dtSec) && dtSec > 0.0f) ? std::min(dtSec, 0.25f) : 0.0f;
    const float ahead = (std::isfinite(lookaheadSec) && lookaheadSec > 0.0f) ? lookaheadSec : 0.0f;

    if (!state.Valid)
    {
        state.PrevEye = eye;
        state.PrevForward = fwd;
        state.SmoothedVelocity = Mathematics::Vector3{0.0f, 0.0f, 0.0f};
        state.TurnMarginRad = 0.0f;
        state.Valid = true;
        return eye;
    }

    const double dx = eye.X - state.PrevEye.X;
    const double dy = eye.Y - state.PrevEye.Y;
    const double dz = eye.Z - state.PrevEye.Z;
    const double distSq = dx * dx + dy * dy + dz * dz;
    const bool jumped = distSq > kJumpResetDistSq;

    if (jumped)
    {
        state.SmoothedVelocity = Mathematics::Vector3{0.0f, 0.0f, 0.0f};
        state.TurnMarginRad = 0.0f;
    }
    else if (dt > 0.0f)
    {
        const float invDt = 1.0f / dt;
        const Mathematics::Vector3 instVel{
            static_cast<float>(dx) * invDt,
            static_cast<float>(dy) * invDt,
            static_cast<float>(dz) * invDt,
        };
        const float alpha = std::min(1.0f, dt * kVelBlendRate);
        state.SmoothedVelocity = state.SmoothedVelocity + (instVel - state.SmoothedVelocity) * alpha;

        const float dot = std::clamp(Mathematics::Vector3::Dot(fwd, state.PrevForward), -1.0f, 1.0f);
        const float angle = std::acos(dot);
        const float angularSpeed = angle * invDt;
        if (angularSpeed > kCutAngularSpeedRad)
        {
            state.TurnMarginRad = 0.0f;
        }
        else
        {
            const float decayed = state.TurnMarginRad * std::exp(-dt * kTurnDecayRate);
            state.TurnMarginRad = std::max(decayed, std::min(kMaxTurnMarginRad, angularSpeed * kTurnLeadSec));
        }
    }

    state.PrevEye = eye;
    state.PrevForward = fwd;

    return Mathematics::WorldPosition{
        eye.X + static_cast<double>(state.SmoothedVelocity.x) * static_cast<double>(ahead),
        eye.Y + static_cast<double>(state.SmoothedVelocity.y) * static_cast<double>(ahead),
        eye.Z + static_cast<double>(state.SmoothedVelocity.z) * static_cast<double>(ahead),
    };
}

float ComputeClusterLODViewConeBeside(const Mathematics::WorldPosition& eye,
                                      const Mathematics::Vector3& forward,
                                      float halfConeRad,
                                      float turnMarginRad,
                                      const Mathematics::WorldPosition& center,
                                      float radius)
{
    constexpr double kCloseKeepRadiusM = 30.0;
    constexpr float kMarginRad = 0.12f;
    constexpr float kFalloffRad = 0.6f;

    const double dx = center.X - eye.X;
    const double dy = center.Y - eye.Y;
    const double dz = center.Z - eye.Z;
    const double dist = std::sqrt(dx * dx + dy * dy + dz * dz);
    const double safeRadius = std::max(0.0, static_cast<double>(radius));
    if (dist < safeRadius + kCloseKeepRadiusM || dist <= 1.0e-6)
        return 0.0f;

    Mathematics::Vector3 fwd = forward;
    const float fwdLenSq = fwd.LengthSquared();
    if (fwdLenSq > 1.0e-8f)
        fwd = fwd * (1.0f / std::sqrt(fwdLenSq));
    else
        fwd = Mathematics::Vector3{0.0f, 0.0f, 1.0f};

    const double invDist = 1.0 / dist;
    const double cosAngle = std::clamp(
        (dx * static_cast<double>(fwd.x) + dy * static_cast<double>(fwd.y) + dz * static_cast<double>(fwd.z)) * invDist,
        -1.0, 1.0);
    const double sphereHalfAngle = std::asin(Math::Clamp01(safeRadius * invDist));
    const float angle = static_cast<float>(std::acos(cosAngle) - sphereHalfAngle);
    return Math::Clamp01((angle - halfConeRad - kMarginRad - turnMarginRad) / kFalloffRad);
}

float UpdateClusterLODMemoryPressure(float currentShortage, float fillRatio)
{
    constexpr float kHighWatermark = 0.85f;
    constexpr float kLowWatermark = 0.75f;
    constexpr float kMaxShortage = 32.0f;
    const float shortage = (std::isfinite(currentShortage) && currentShortage >= 1.0f) ? currentShortage : 1.0f;
    const float fill = std::isfinite(fillRatio) ? std::clamp(fillRatio, 0.0f, 2.0f) : 0.0f;

    if (fill > kHighWatermark)
        return std::min(kMaxShortage, shortage * std::min(1.15f, 1.0f + (fill - kHighWatermark)));
    if (fill < kLowWatermark && shortage > 1.0f)
        return std::max(1.0f, shortage * (1.0f - std::min(0.12f, 0.01f + (kLowWatermark - fill) * 0.2f)));
    return shortage;
}

ClusterLODMemoryPressureSplit SplitClusterLODMemoryPressure(float shortage, float maxBesideFactor)
{
    const float safeShortage = (std::isfinite(shortage) && shortage >= 1.0f) ? shortage : 1.0f;
    const float safeMax = (std::isfinite(maxBesideFactor) && maxBesideFactor >= 1.0f) ? maxBesideFactor : 1.0f;
    return ClusterLODMemoryPressureSplit{
        std::min(safeShortage, safeMax),
        std::max(1.0f, safeShortage / safeMax),
    };
}

} // namespace GameEngine::Engine::Renderer
