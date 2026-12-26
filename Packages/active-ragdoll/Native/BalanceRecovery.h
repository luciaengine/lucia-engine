#pragma once

#include "Mathematics/Vector2.h"
#include "Mathematics/Vector3.h"

#include <vector>

namespace GameEngine::ActiveRagdoll
{

enum class BalanceState
{
    Balanced,
    Recovering,
    DelayedTrip,
    LostSupport
};

const char* ToString(BalanceState state);

struct BalanceConfig
{
    float MassKg = 75.0f;
    float Gravity = 9.81f;
    float CenterOfMassHeight = 1.0f;
    float FootRadius = 0.14f;
    float StanceWidthHalf = 0.18f;
    float VelocityDecayRate = 2.8f;
    float FootChaseRate = 9.0f;
    float MaxRecoveryStepSpeed = 5.5f;
    float BalancedSpeedThreshold = 0.12f;
    float RecoverableCaptureMargin = 0.60f;
    float TripCaptureMargin = 1.35f;
    float TripDelaySeconds = 0.28f;
    float MinImpulseThreshold = 5.0f;
};

struct ContactImpulse
{
    Mathematics::Vector3 WorldPosition{0.0f, 0.0f, 0.0f};
    Mathematics::Vector3 Impulse{0.0f, 0.0f, 0.0f};
};

// Convex support polygon on the ground XZ plane (Vector2.x = world X, Vector2.y = world Z).
struct SupportPolygon2D
{
    std::vector<Mathematics::Vector2> Vertices;

    bool Contains(const Mathematics::Vector2& point) const;
    // Negative or zero when inside the polygon, positive distance outside otherwise.
    float SignedDistanceToEdge(const Mathematics::Vector2& point) const;
    Mathematics::Vector2 Centroid() const;
};

struct BalanceSnapshot
{
    BalanceState State = BalanceState::Balanced;
    Mathematics::Vector3 CenterOfMass{0.0f, 1.0f, 0.0f};
    Mathematics::Vector3 BodyVelocity{0.0f, 0.0f, 0.0f};
    Mathematics::Vector3 CapturePoint{0.0f, 0.0f, 0.0f};
    Mathematics::Vector3 ChaseFootTargetLeft{-0.18f, 0.0f, 0.0f};
    Mathematics::Vector3 ChaseFootTargetRight{0.18f, 0.0f, 0.0f};
    float CaptureDistanceOutsideSupport = 0.0f;
    float InstabilityFactor = 0.0f;
    float TripTimer = 0.0f;
    float RecoveryElapsed = 0.0f;
    SupportPolygon2D SupportPolygon;
};

// Evaluates external hit/contact impulses against the extrapolated capture point
// and support polygon, driving decaying body velocity chased by recovery feet.
class BalanceRecoveryController
{
  public:
    explicit BalanceRecoveryController(BalanceConfig config = {});

    void Configure(const BalanceConfig& config);
    const BalanceConfig& GetConfig() const { return m_Config; }

    void Reset(const Mathematics::Vector3& centerOfMass,
               const Mathematics::Vector3& leftFoot,
               const Mathematics::Vector3& rightFoot);

    void SetSupportFeet(const std::vector<Mathematics::Vector3>& feet);
    void ApplyImpulse(const ContactImpulse& contact);

    const BalanceSnapshot& Update(float deltaSeconds);
    const BalanceSnapshot& GetSnapshot() const { return m_Snapshot; }
    BalanceState GetState() const { return m_Snapshot.State; }

    static SupportPolygon2D BuildSupportPolygon(const std::vector<Mathematics::Vector3>& feet,
                                                float footRadius);

  private:
    float ComputeNaturalFrequency() const;
    void RebuildSupportPolygon();
    void EvaluateBalanceState(float deltaSeconds);

    BalanceConfig m_Config;
    std::vector<Mathematics::Vector3> m_SupportFeet;
    BalanceSnapshot m_Snapshot;
    float m_GroundHeight = 0.0f;
};

} // namespace GameEngine::ActiveRagdoll
