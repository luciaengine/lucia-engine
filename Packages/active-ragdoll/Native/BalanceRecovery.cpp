#include "BalanceRecovery.h"

#include <algorithm>
#include <cmath>
#include <limits>

namespace GameEngine::ActiveRagdoll
{
namespace
{

float Cross2D(const Mathematics::Vector2& o,
              const Mathematics::Vector2& a,
              const Mathematics::Vector2& b)
{
    return (a.x - o.x) * (b.y - o.y) - (a.y - o.y) * (b.x - o.x);
}

float DistanceToSegment(const Mathematics::Vector2& point,
                        const Mathematics::Vector2& a,
                        const Mathematics::Vector2& b)
{
    const Mathematics::Vector2 ab = b - a;
    const float lenSq = Mathematics::Vector2::Dot(ab, ab);
    if (lenSq <= 1.0e-8f)
        return (point - a).Length();

    const float t = std::clamp(Mathematics::Vector2::Dot(point - a, ab) / lenSq, 0.0f, 1.0f);
    const Mathematics::Vector2 closest = a + ab * t;
    return (point - closest).Length();
}

std::vector<Mathematics::Vector2> ComputeConvexHull(std::vector<Mathematics::Vector2> points)
{
    if (points.size() <= 2)
        return points;

    std::sort(points.begin(), points.end(),
              [](const Mathematics::Vector2& a, const Mathematics::Vector2& b) {
                  if (a.x != b.x)
                      return a.x < b.x;
                  return a.y < b.y;
              });

    points.erase(std::unique(points.begin(), points.end(),
                             [](const Mathematics::Vector2& a, const Mathematics::Vector2& b) {
                                 return std::abs(a.x - b.x) < 1.0e-5f && std::abs(a.y - b.y) < 1.0e-5f;
                             }),
                 points.end());

    if (points.size() <= 2)
        return points;

    std::vector<Mathematics::Vector2> hull;
    hull.reserve(points.size() * 2);

    for (const auto& p : points)
    {
        while (hull.size() >= 2 && Cross2D(hull[hull.size() - 2], hull.back(), p) <= 0.0f)
            hull.pop_back();
        hull.push_back(p);
    }

    const std::size_t lowerSize = hull.size() + 1;
    for (std::size_t i = points.size(); i > 0; --i)
    {
        const auto& p = points[i - 1];
        while (hull.size() >= lowerSize && Cross2D(hull[hull.size() - 2], hull.back(), p) <= 0.0f)
            hull.pop_back();
        hull.push_back(p);
    }

    hull.pop_back();
    return hull;
}

} // namespace

const char* ToString(BalanceState state)
{
    switch (state)
    {
    case BalanceState::Balanced:
        return "Balanced";
    case BalanceState::Recovering:
        return "Recovering";
    case BalanceState::DelayedTrip:
        return "DelayedTrip";
    case BalanceState::LostSupport:
        return "LostSupport";
    }
    return "Unknown";
}

bool SupportPolygon2D::Contains(const Mathematics::Vector2& point) const
{
    if (Vertices.size() < 3)
        return false;

    for (std::size_t i = 0; i < Vertices.size(); ++i)
    {
        const auto& a = Vertices[i];
        const auto& b = Vertices[(i + 1) % Vertices.size()];
        if (Cross2D(a, b, point) < -1.0e-5f)
            return false;
    }
    return true;
}

float SupportPolygon2D::SignedDistanceToEdge(const Mathematics::Vector2& point) const
{
    if (Vertices.empty())
        return std::numeric_limits<float>::infinity();
    if (Vertices.size() == 1)
        return (point - Vertices[0]).Length();

    float minDistance = std::numeric_limits<float>::max();
    for (std::size_t i = 0; i < Vertices.size(); ++i)
    {
        const auto& a = Vertices[i];
        const auto& b = Vertices[(i + 1) % Vertices.size()];
        minDistance = std::min(minDistance, DistanceToSegment(point, a, b));
    }

    return Contains(point) ? -minDistance : minDistance;
}

Mathematics::Vector2 SupportPolygon2D::Centroid() const
{
    if (Vertices.empty())
        return Mathematics::Vector2(0.0f, 0.0f);

    Mathematics::Vector2 sum(0.0f, 0.0f);
    for (const auto& v : Vertices)
        sum = sum + v;
    return sum / static_cast<float>(Vertices.size());
}

BalanceRecoveryController::BalanceRecoveryController(BalanceConfig config) : m_Config(config)
{
    Reset(Mathematics::Vector3(0.0f, m_Config.CenterOfMassHeight, 0.0f),
          Mathematics::Vector3(-m_Config.StanceWidthHalf, 0.0f, 0.0f),
          Mathematics::Vector3(m_Config.StanceWidthHalf, 0.0f, 0.0f));
}

void BalanceRecoveryController::Configure(const BalanceConfig& config)
{
    m_Config = config;
    m_Config.MassKg = std::max(1.0f, m_Config.MassKg);
    m_Config.Gravity = std::max(0.1f, m_Config.Gravity);
    m_Config.CenterOfMassHeight = std::max(0.1f, m_Config.CenterOfMassHeight);
    m_Config.FootRadius = std::max(0.02f, m_Config.FootRadius);
    m_Config.VelocityDecayRate = std::max(0.05f, m_Config.VelocityDecayRate);
    m_Config.FootChaseRate = std::max(0.1f, m_Config.FootChaseRate);
    m_Config.MaxRecoveryStepSpeed = std::max(0.1f, m_Config.MaxRecoveryStepSpeed);
    m_Config.RecoverableCaptureMargin = std::max(0.05f, m_Config.RecoverableCaptureMargin);
    m_Config.TripCaptureMargin =
        std::max(m_Config.RecoverableCaptureMargin + 0.05f, m_Config.TripCaptureMargin);
    m_Config.TripDelaySeconds = std::max(0.02f, m_Config.TripDelaySeconds);
    RebuildSupportPolygon();
}

void BalanceRecoveryController::Reset(const Mathematics::Vector3& centerOfMass,
                                      const Mathematics::Vector3& leftFoot,
                                      const Mathematics::Vector3& rightFoot)
{
    m_GroundHeight = 0.5f * (leftFoot.y + rightFoot.y);
    m_SupportFeet = {leftFoot, rightFoot};

    m_Snapshot = BalanceSnapshot{};
    m_Snapshot.State = BalanceState::Balanced;
    m_Snapshot.CenterOfMass = centerOfMass;
    m_Snapshot.BodyVelocity = Mathematics::Vector3(0.0f, 0.0f, 0.0f);
    m_Snapshot.CapturePoint = Mathematics::Vector3(centerOfMass.x, m_GroundHeight, centerOfMass.z);
    m_Snapshot.ChaseFootTargetLeft = leftFoot;
    m_Snapshot.ChaseFootTargetRight = rightFoot;
    m_Snapshot.CaptureDistanceOutsideSupport = 0.0f;
    m_Snapshot.InstabilityFactor = 0.0f;
    m_Snapshot.TripTimer = 0.0f;
    m_Snapshot.RecoveryElapsed = 0.0f;

    RebuildSupportPolygon();
}

void BalanceRecoveryController::SetSupportFeet(const std::vector<Mathematics::Vector3>& feet)
{
    if (feet.empty())
        return;

    m_SupportFeet = feet;
    if (feet.size() >= 2)
    {
        m_Snapshot.ChaseFootTargetLeft = feet[0];
        m_Snapshot.ChaseFootTargetRight = feet[1];
    }
    RebuildSupportPolygon();
}

SupportPolygon2D BalanceRecoveryController::BuildSupportPolygon(
    const std::vector<Mathematics::Vector3>& feet,
    float footRadius)
{
    SupportPolygon2D polygon;
    const float r = std::max(0.01f, footRadius);
    std::vector<Mathematics::Vector2> expanded;
    expanded.reserve(feet.size() * 4);

    // Inflate each contact point into a diamond footprint so bipeds always produce a valid 2D hull.
    for (const auto& foot : feet)
    {
        expanded.emplace_back(foot.x + r, foot.z);
        expanded.emplace_back(foot.x - r, foot.z);
        expanded.emplace_back(foot.x, foot.z + r);
        expanded.emplace_back(foot.x, foot.z - r);
    }

    polygon.Vertices = ComputeConvexHull(std::move(expanded));
    return polygon;
}

float BalanceRecoveryController::ComputeNaturalFrequency() const
{
    return std::sqrt(m_Config.Gravity / m_Config.CenterOfMassHeight);
}

void BalanceRecoveryController::RebuildSupportPolygon()
{
    m_Snapshot.SupportPolygon = BuildSupportPolygon(m_SupportFeet, m_Config.FootRadius);
}

void BalanceRecoveryController::ApplyImpulse(const ContactImpulse& contact)
{
    const float impulseMagnitude = contact.Impulse.Length();
    if (impulseMagnitude < m_Config.MinImpulseThreshold)
        return;

    const Mathematics::Vector3 deltaVelocity = contact.Impulse / m_Config.MassKg;
    m_Snapshot.BodyVelocity = m_Snapshot.BodyVelocity + deltaVelocity;

    const float omega0 = ComputeNaturalFrequency();
    const Mathematics::Vector2 captureXZ(
        m_Snapshot.CenterOfMass.x + m_Snapshot.BodyVelocity.x / omega0,
        m_Snapshot.CenterOfMass.z + m_Snapshot.BodyVelocity.z / omega0);
    m_Snapshot.CapturePoint = Mathematics::Vector3(captureXZ.x, m_GroundHeight, captureXZ.y);

    const float outsideDistance = m_Snapshot.SupportPolygon.SignedDistanceToEdge(captureXZ);
    m_Snapshot.CaptureDistanceOutsideSupport = outsideDistance;

    if (outsideDistance > m_Config.TripCaptureMargin)
    {
        m_Snapshot.State = BalanceState::LostSupport;
    }
    else if (outsideDistance > m_Config.RecoverableCaptureMargin)
    {
        if (m_Snapshot.State != BalanceState::LostSupport)
            m_Snapshot.State = BalanceState::DelayedTrip;
    }
    else if (m_Snapshot.State == BalanceState::Balanced)
    {
        m_Snapshot.State = BalanceState::Recovering;
    }

    m_Snapshot.InstabilityFactor =
        std::clamp(std::max(0.0f, outsideDistance) / m_Config.TripCaptureMargin, 0.0f, 1.0f);
    m_Snapshot.RecoveryElapsed = 0.0f;
}

void BalanceRecoveryController::EvaluateBalanceState(float deltaSeconds)
{
    const float omega0 = ComputeNaturalFrequency();
    const Mathematics::Vector2 captureXZ(
        m_Snapshot.CenterOfMass.x + m_Snapshot.BodyVelocity.x / omega0,
        m_Snapshot.CenterOfMass.z + m_Snapshot.BodyVelocity.z / omega0);
    m_Snapshot.CapturePoint = Mathematics::Vector3(captureXZ.x, m_GroundHeight, captureXZ.y);

    const float outsideDistance = m_Snapshot.SupportPolygon.SignedDistanceToEdge(captureXZ);
    m_Snapshot.CaptureDistanceOutsideSupport = outsideDistance;

    const float horizontalSpeed = std::sqrt(m_Snapshot.BodyVelocity.x * m_Snapshot.BodyVelocity.x +
                                            m_Snapshot.BodyVelocity.z * m_Snapshot.BodyVelocity.z);
    m_Snapshot.InstabilityFactor =
        std::clamp(std::max(0.0f, outsideDistance) / m_Config.TripCaptureMargin, 0.0f, 1.0f);

    if (m_Snapshot.State == BalanceState::LostSupport)
    {
        m_Snapshot.InstabilityFactor = 1.0f;
        return;
    }

    if (outsideDistance > m_Config.TripCaptureMargin)
    {
        m_Snapshot.State = BalanceState::LostSupport;
        m_Snapshot.InstabilityFactor = 1.0f;
        return;
    }

    if (m_Snapshot.State == BalanceState::DelayedTrip)
    {
        m_Snapshot.TripTimer += deltaSeconds;
        if (outsideDistance <= m_Config.RecoverableCaptureMargin * 0.65f)
        {
            m_Snapshot.State = BalanceState::Recovering;
            m_Snapshot.TripTimer = 0.0f;
        }
        else if (m_Snapshot.TripTimer >= m_Config.TripDelaySeconds)
        {
            m_Snapshot.State = BalanceState::LostSupport;
            m_Snapshot.InstabilityFactor = 1.0f;
        }
        return;
    }

    if (outsideDistance > m_Config.RecoverableCaptureMargin)
    {
        m_Snapshot.State = BalanceState::DelayedTrip;
        m_Snapshot.TripTimer = 0.0f;
        return;
    }

    if (outsideDistance <= 0.0f && horizontalSpeed <= m_Config.BalancedSpeedThreshold)
    {
        m_Snapshot.State = BalanceState::Balanced;
        m_Snapshot.TripTimer = 0.0f;
        m_Snapshot.RecoveryElapsed = 0.0f;
        return;
    }

    m_Snapshot.State = BalanceState::Recovering;
    m_Snapshot.RecoveryElapsed += deltaSeconds;
}

const BalanceSnapshot& BalanceRecoveryController::Update(float deltaSeconds)
{
    if (deltaSeconds <= 0.0f)
        return m_Snapshot;

    // Integrate center of mass and decay body velocity while actively recovering.
    const float dampingRate = m_Snapshot.State == BalanceState::LostSupport
                                  ? m_Config.VelocityDecayRate * 0.25f
                                  : m_Config.VelocityDecayRate;
    const float decayFactor = std::exp(-dampingRate * deltaSeconds);

    m_Snapshot.CenterOfMass.x += m_Snapshot.BodyVelocity.x * deltaSeconds;
    m_Snapshot.CenterOfMass.z += m_Snapshot.BodyVelocity.z * deltaSeconds;
    m_Snapshot.BodyVelocity.x *= decayFactor;
    m_Snapshot.BodyVelocity.z *= decayFactor;

    if (m_Snapshot.State == BalanceState::LostSupport)
    {
        m_Snapshot.BodyVelocity.y -= m_Config.Gravity * deltaSeconds;
        m_Snapshot.CenterOfMass.y = std::max(m_GroundHeight, m_Snapshot.CenterOfMass.y + m_Snapshot.BodyVelocity.y * deltaSeconds);
    }

    // Feet chase the decaying body velocity / capture point unless support is lost.
    if (m_Snapshot.State == BalanceState::Recovering || m_Snapshot.State == BalanceState::DelayedTrip)
    {
        const float omega0 = ComputeNaturalFrequency();
        const Mathematics::Vector3 desiredCenter(
            m_Snapshot.CenterOfMass.x + m_Snapshot.BodyVelocity.x / omega0,
            m_GroundHeight,
            m_Snapshot.CenterOfMass.z + m_Snapshot.BodyVelocity.z / omega0);

        const Mathematics::Vector3 currentLeft = m_Snapshot.ChaseFootTargetLeft;
        const Mathematics::Vector3 currentRight = m_Snapshot.ChaseFootTargetRight;
        const Mathematics::Vector3 lateralAxis =
            (currentRight - currentLeft).NormalizeOr(Mathematics::Vector3(1.0f, 0.0f, 0.0f));

        const Mathematics::Vector3 targetLeft = desiredCenter - lateralAxis * m_Config.StanceWidthHalf;
        const Mathematics::Vector3 targetRight = desiredCenter + lateralAxis * m_Config.StanceWidthHalf;

        // During a delayed trip, recovery foot speed is reduced by stumbling lag.
        const float effectiveness = m_Snapshot.State == BalanceState::DelayedTrip ? 0.30f : 1.0f;
        const float maxMove = m_Config.MaxRecoveryStepSpeed * effectiveness * deltaSeconds;
        const float chaseAlpha = std::clamp(m_Config.FootChaseRate * effectiveness * deltaSeconds, 0.0f, 1.0f);

        auto chaseFoot = [maxMove, chaseAlpha](const Mathematics::Vector3& current,
                                               const Mathematics::Vector3& goal) -> Mathematics::Vector3 {
            Mathematics::Vector3 delta = (goal - current) * chaseAlpha;
            delta.y = 0.0f;
            const float len = delta.Length();
            if (len > maxMove && len > 1.0e-6f)
                delta = delta * (maxMove / len);
            return current + delta;
        };

        m_Snapshot.ChaseFootTargetLeft = chaseFoot(currentLeft, targetLeft);
        m_Snapshot.ChaseFootTargetRight = chaseFoot(currentRight, targetRight);
        m_SupportFeet = {m_Snapshot.ChaseFootTargetLeft, m_Snapshot.ChaseFootTargetRight};
        RebuildSupportPolygon();
    }

    EvaluateBalanceState(deltaSeconds);
    return m_Snapshot;
}

} // namespace GameEngine::ActiveRagdoll
