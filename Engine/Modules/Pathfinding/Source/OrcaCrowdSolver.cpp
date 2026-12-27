#include "Pathfinding/OrcaCrowdSolver.h"
#include "Mathematics/Interpolation.h"

#include <algorithm>
#include <cmath>
#include <limits>
#include <utility>
#include <vector>

namespace GameEngine::Pathfinding
{
namespace
{

constexpr float32 kEpsilon = 1.0e-5f;
constexpr float32 kMinTimeStep = 1.0e-4f;

struct Vec2
{
    float32 x = 0.0f;
    float32 y = 0.0f;

    Vec2 operator+(const Vec2& other) const { return {x + other.x, y + other.y}; }
    Vec2 operator-(const Vec2& other) const { return {x - other.x, y - other.y}; }
    Vec2 operator-() const { return {-x, -y}; }
    Vec2 operator*(float32 scalar) const { return {x * scalar, y * scalar}; }
    Vec2 operator/(float32 scalar) const { return {x / scalar, y / scalar}; }
};

float32 Dot(const Vec2& a, const Vec2& b)
{
    return a.x * b.x + a.y * b.y;
}

float32 Det(const Vec2& a, const Vec2& b)
{
    return a.x * b.y - a.y * b.x;
}

float32 LengthSq(const Vec2& v)
{
    return Dot(v, v);
}

float32 Length(const Vec2& v)
{
    return std::sqrt(LengthSq(v));
}

Vec2 NormalizeOr(const Vec2& v, const Vec2& fallback)
{
    const float32 lenSq = LengthSq(v);
    if (lenSq <= kEpsilon * kEpsilon)
    {
        return fallback;
    }
    return v / std::sqrt(lenSq);
}

Vec2 LeftNormal(const Vec2& d)
{
    return {-d.y, d.x};
}

Vec2 DirectionFromNormal(const Vec2& n)
{
    return {n.y, -n.x};
}

Vec2 ToXZ(const Mathematics::Vector3& v)
{
    return {v.x, v.z};
}

Vec2 ClampLength(const Vec2& v, float32 maxLen)
{
    const float32 lenSq = LengthSq(v);
    if (lenSq <= maxLen * maxLen)
    {
        return v;
    }
    if (lenSq <= kEpsilon * kEpsilon)
    {
        return {};
    }
    return v * (maxLen / std::sqrt(lenSq));
}

/// Half-plane constraint: feasible velocities satisfy Det(Direction, Point - v) <= 0
/// (equivalently Dot(v - Point, LeftNormal(Direction)) >= 0).
struct OrcaLine
{
    Vec2 Point;
    Vec2 Direction; // unit length
};

bool LinearProgram1(const std::vector<OrcaLine>& lines,
                    size_t lineIndex,
                    float32 radius,
                    const Vec2& optVelocity,
                    bool directionOpt,
                    Vec2& outResult)
{
    const Vec2& linePoint = lines[lineIndex].Point;
    const Vec2& lineDir = lines[lineIndex].Direction;

    const float32 dotProduct = Dot(linePoint, lineDir);
    const float32 discriminant = dotProduct * dotProduct + radius * radius - LengthSq(linePoint);
    if (discriminant < 0.0f)
    {
        return false;
    }

    const float32 sqrtDiscriminant = std::sqrt(discriminant);
    float32 tLeft = -dotProduct - sqrtDiscriminant;
    float32 tRight = -dotProduct + sqrtDiscriminant;

    for (size_t i = 0; i < lineIndex; ++i)
    {
        const float32 denominator = Det(lineDir, lines[i].Direction);
        const float32 numerator = Det(lines[i].Direction, linePoint - lines[i].Point);

        if (std::abs(denominator) <= kEpsilon)
        {
            if (numerator < 0.0f)
            {
                return false;
            }
            continue;
        }

        const float32 t = numerator / denominator;
        if (denominator >= 0.0f)
        {
            tRight = std::min(tRight, t);
        }
        else
        {
            tLeft = std::max(tLeft, t);
        }

        if (tLeft > tRight)
        {
            return false;
        }
    }

    if (directionOpt)
    {
        if (Dot(optVelocity, lineDir) > 0.0f)
        {
            outResult = linePoint + lineDir * tRight;
        }
        else
        {
            outResult = linePoint + lineDir * tLeft;
        }
    }
    else
    {
        const float32 t = Dot(lineDir, optVelocity - linePoint);
        if (t < tLeft)
        {
            outResult = linePoint + lineDir * tLeft;
        }
        else if (t > tRight)
        {
            outResult = linePoint + lineDir * tRight;
        }
        else
        {
            outResult = linePoint + lineDir * t;
        }
    }

    return true;
}

size_t LinearProgram2(const std::vector<OrcaLine>& lines,
                      float32 radius,
                      const Vec2& optVelocity,
                      bool directionOpt,
                      Vec2& outResult)
{
    if (directionOpt)
    {
        outResult = optVelocity * radius;
    }
    else if (LengthSq(optVelocity) > radius * radius)
    {
        outResult = NormalizeOr(optVelocity, {}) * radius;
    }
    else
    {
        outResult = optVelocity;
    }

    for (size_t i = 0; i < lines.size(); ++i)
    {
        if (Det(lines[i].Direction, lines[i].Point - outResult) > 0.0f)
        {
            const Vec2 tempResult = outResult;
            if (!LinearProgram1(lines, i, radius, optVelocity, directionOpt, outResult))
            {
                outResult = tempResult;
                return i;
            }
        }
    }

    return lines.size();
}

void LinearProgram3(const std::vector<OrcaLine>& lines,
                    size_t numObstacleLines,
                    size_t beginLine,
                    float32 radius,
                    Vec2& outResult)
{
    float32 distance = 0.0f;

    for (size_t i = beginLine; i < lines.size(); ++i)
    {
        if (Det(lines[i].Direction, lines[i].Point - outResult) > distance)
        {
            std::vector<OrcaLine> projectedLines(lines.begin(),
                                                 lines.begin() + static_cast<std::ptrdiff_t>(numObstacleLines));

            for (size_t j = numObstacleLines; j < i; ++j)
            {
                OrcaLine line;
                const float32 determinant = Det(lines[i].Direction, lines[j].Direction);

                if (std::abs(determinant) <= kEpsilon)
                {
                    if (Dot(lines[i].Direction, lines[j].Direction) > 0.0f)
                    {
                        continue;
                    }
                    line.Point = (lines[i].Point + lines[j].Point) * 0.5f;
                }
                else
                {
                    line.Point = lines[i].Point +
                                 lines[i].Direction *
                                     (Det(lines[j].Direction, lines[i].Point - lines[j].Point) / determinant);
                }

                line.Direction = NormalizeOr(lines[j].Direction - lines[i].Direction, DirectionFromNormal(LeftNormal(lines[i].Direction)));
                projectedLines.push_back(line);
            }

            const Vec2 tempResult = outResult;
            const Vec2 optDir = LeftNormal(lines[i].Direction);
            if (LinearProgram2(projectedLines, radius, optDir, true, outResult) < projectedLines.size())
            {
                outResult = tempResult;
            }

            distance = Det(lines[i].Direction, lines[i].Point - outResult);
        }
    }
}

void AddStaticCircleConstraint(const Vec2& relCenter,
                               float32 radius,
                               float32 timeHorizon,
                               float32 dt,
                               const Vec2& currentVel,
                               const Vec2& preferredVel,
                               std::vector<OrcaLine>& outLines)
{
    const float32 distSq = LengthSq(relCenter);
    const float32 radiusSq = radius * radius;
    const float32 invTau = 1.0f / std::max(timeHorizon, dt);

    OrcaLine line;
    if (distSq <= radiusSq)
    {
        const float32 dist = std::sqrt(distSq);
        const Vec2 fallbackNormal = NormalizeOr(-preferredVel, {1.0f, 0.0f});
        const Vec2 normal = (dist > kEpsilon) ? (-relCenter / dist) : fallbackNormal;
        const float32 penetration = radius - dist;
        line.Point = normal * (penetration / dt);
        line.Direction = DirectionFromNormal(normal);
        outLines.push_back(line);
        return;
    }

    const Vec2 cutoffCenter = relCenter * invTau;
    const float32 cutoffRadius = radius * invTau;
    const Vec2 w = currentVel - cutoffCenter;
    const float32 wLenSq = LengthSq(w);
    const float32 dotProd = Dot(w, relCenter);

    if (dotProd < 0.0f && dotProd * dotProd > radiusSq * wLenSq)
    {
        const float32 wLen = std::sqrt(wLenSq);
        const Vec2 unitW = (wLen > kEpsilon) ? (w / wLen) : NormalizeOr(-relCenter, {1.0f, 0.0f});
        line.Point = cutoffCenter + unitW * cutoffRadius;
        line.Direction = DirectionFromNormal(unitW);
        outLines.push_back(line);
        return;
    }

    const float32 leg = std::sqrt(std::max(0.0f, distSq - radiusSq));
    if (Det(relCenter, w) > 0.0f)
    {
        line.Direction = Vec2{relCenter.x * leg - relCenter.y * radius,
                              relCenter.x * radius + relCenter.y * leg} /
                         distSq;
    }
    else
    {
        line.Direction = -Vec2{relCenter.x * leg + relCenter.y * radius,
                               -relCenter.x * radius + relCenter.y * leg} /
                         distSq;
    }
    line.Point = {};
    outLines.push_back(line);
}

void AddObstacleSegmentConstraint(const OrcaAgent& agent,
                                  const OrcaObstacleSegment& segment,
                                  float32 dt,
                                  std::vector<OrcaLine>& outLines)
{
    const Vec2 agentPos = ToXZ(agent.Position);
    const Vec2 agentVel = ToXZ(agent.Velocity);
    const Vec2 prefVel = ToXZ(agent.PreferredVelocity);
    const float32 radius = std::max(agent.Radius, 0.01f);
    const float32 tau = std::max(agent.TimeHorizonObstacle, dt);
    const float32 invTau = 1.0f / tau;

    const Vec2 segStart = ToXZ(segment.Start);
    const Vec2 segEnd = ToXZ(segment.End);
    const Vec2 segVec = segEnd - segStart;
    const float32 segLenSq = LengthSq(segVec);

    if (segLenSq <= kEpsilon * kEpsilon)
    {
        const Vec2 relCenter = segStart - agentPos;
        const float32 maxReach = tau * std::max(agent.MaxSpeed, 0.0f) + radius;
        if (LengthSq(relCenter) <= maxReach * maxReach)
        {
            AddStaticCircleConstraint(relCenter, radius, tau, dt, agentVel, prefVel, outLines);
        }
        return;
    }

    // Closest point on the segment to the agent.
    const float32 closestT = Math::Clamp01(Dot(agentPos - segStart, segVec) / segLenSq);
    const Vec2 closestPoint = segStart + segVec * closestT;
    const Vec2 toClosest = closestPoint - agentPos;
    const float32 distSq = LengthSq(toClosest);
    const float32 maxReach = tau * std::max(agent.MaxSpeed, 0.0f) + radius;
    if (distSq > maxReach * maxReach)
    {
        return;
    }

    // Already penetrating or touching the capsule around the segment.
    if (distSq <= radius * radius)
    {
        const float32 dist = std::sqrt(distSq);
        Vec2 fallback = LeftNormal(NormalizeOr(segVec, {1.0f, 0.0f}));
        if (Dot(fallback, prefVel) > 0.0f)
        {
            fallback = -fallback;
        }
        const Vec2 normal = (dist > kEpsilon) ? (-toClosest / dist) : fallback;
        OrcaLine line;
        line.Point = normal * ((radius - dist) / dt);
        line.Direction = DirectionFromNormal(normal);
        outLines.push_back(line);
        return;
    }

    // Order endpoints so r1 is to the right of r2 as viewed from the agent (Det(r1, r2) >= 0).
    Vec2 r1 = segStart - agentPos;
    Vec2 r2 = segEnd - agentPos;
    const float32 cross = Det(r1, r2);
    if (std::abs(cross) <= kEpsilon)
    {
        // Segment is collinear with the agent; constrain against the nearer endpoint disc.
        const Vec2 nearer = (LengthSq(r1) <= LengthSq(r2)) ? r1 : r2;
        AddStaticCircleConstraint(nearer, radius, tau, dt, agentVel, prefVel, outLines);
        return;
    }
    if (cross < 0.0f)
    {
        std::swap(r1, r2);
    }

    const Vec2 c1 = r1 * invTau;
    const Vec2 c2 = r2 * invTau;
    const float32 capRadius = radius * invTau;
    const Vec2 faceVec = r2 - r1;
    const Vec2 unitFace = NormalizeOr(faceVec, {1.0f, 0.0f});
    // Because Det(r1, r2) > 0, LeftNormal(unitFace) points from the wall toward the agent (origin).
    const Vec2 frontNormal = LeftNormal(unitFace);

    const float32 d1Sq = LengthSq(r1);
    const float32 d2Sq = LengthSq(r2);
    const float32 leg1 = std::sqrt(std::max(0.0f, d1Sq - radius * radius));
    const float32 leg2 = std::sqrt(std::max(0.0f, d2Sq - radius * radius));

    // Outer tangent rays from the origin keeping the capsule strictly on the obstacle side.
    const Vec2 rightLegDir = Vec2{r1.x * leg1 + r1.y * radius, -r1.x * radius + r1.y * leg1} / d1Sq;
    const Vec2 leftLegDir = Vec2{r2.x * leg2 - r2.y * radius, r2.x * radius + r2.y * leg2} / d2Sq;

    const Vec2 rightLegNormal = -LeftNormal(rightLegDir); // points right (away from obstacle)
    const Vec2 leftLegNormal = LeftNormal(leftLegDir);    // points left (away from obstacle)

    // Evaluate against the velocity that best represents where the agent is trying to go.
    const Vec2 queryVel = prefVel;

    const float32 tRight = Dot(queryVel - c1, rightLegDir);
    const float32 tLeft = Dot(queryVel - c2, leftLegDir);
    const float32 projFace = Dot(queryVel - c1, unitFace);
    const float32 faceLen = Length(c2 - c1);

    OrcaLine line;
    // Region 1: Right leg ray (passing outside endpoint r1).
    if (tRight >= 0.0f && Det(rightLegDir, queryVel) <= 0.0f)
    {
        line.Point = {};
        line.Direction = DirectionFromNormal(rightLegNormal);
        outLines.push_back(line);
        return;
    }

    // Region 2: Left leg ray (passing outside endpoint r2).
    if (tLeft >= 0.0f && Det(leftLegDir, queryVel) >= 0.0f)
    {
        line.Point = {};
        line.Direction = DirectionFromNormal(leftLegNormal);
        outLines.push_back(line);
        return;
    }

    // Region 3: Front wall slab between c1 and c2.
    if (projFace >= 0.0f && projFace <= faceLen)
    {
        const float32 distToLine = Dot(-r1, frontNormal);
        const float32 clearance = distToLine - radius;
        line.Point = frontNormal * (-clearance * invTau);
        line.Direction = unitFace;
        outLines.push_back(line);
        return;
    }

    // Region 4 / 5: Rounded corner caps around c1 or c2.
    if (projFace < 0.0f)
    {
        const Vec2 w = queryVel - c1;
        const float32 wLen = Length(w);
        const Vec2 normal = (wLen > kEpsilon) ? (w / wLen) : frontNormal;
        line.Point = c1 + normal * capRadius;
        line.Direction = DirectionFromNormal(normal);
        outLines.push_back(line);
        return;
    }

    const Vec2 w = queryVel - c2;
    const float32 wLen = Length(w);
    const Vec2 normal = (wLen > kEpsilon) ? (w / wLen) : frontNormal;
    line.Point = c2 + normal * capRadius;
    line.Direction = DirectionFromNormal(normal);
    outLines.push_back(line);
}

void AddAgentConstraint(const OrcaAgent& self,
                        const OrcaAgent& other,
                        float32 dt,
                        std::vector<OrcaLine>& outLines)
{
    const Vec2 relPos = ToXZ(other.Position - self.Position);
    const Vec2 relVel = ToXZ(self.Velocity - other.Velocity);
    const float32 distSq = LengthSq(relPos);
    const float32 combinedRadius = std::max(self.Radius, 0.01f) + std::max(other.Radius, 0.01f);
    const float32 combinedRadiusSq = combinedRadius * combinedRadius;

    const float32 selfWeight = std::max(self.AvoidanceWeight, 0.0f);
    const float32 otherWeight = std::max(other.AvoidanceWeight, 0.0f);
    const float32 weightSum = selfWeight + otherWeight;
    float32 responsibility = (weightSum > kEpsilon) ? (selfWeight / weightSum) : 0.5f;
    // Preserve exact reciprocity (r_i + r_j = 1) while breaking exact radial symmetry deadlocks.
    if (std::abs(selfWeight - otherWeight) <= kEpsilon && selfWeight > 0.0f && self.Id != other.Id)
    {
        responsibility = (self.Id < other.Id) ? 0.52f : 0.48f;
    }

    OrcaLine line;
    Vec2 u;

    if (distSq > combinedRadiusSq)
    {
        const float32 invTimeHorizon = 1.0f / std::max(self.TimeHorizon, dt);
        const Vec2 w = relVel - relPos * invTimeHorizon;
        const float32 wLenSq = LengthSq(w);
        const float32 dotProduct = Dot(w, relPos);

        if (dotProduct < 0.0f && dotProduct * dotProduct > combinedRadiusSq * wLenSq)
        {
            const float32 wLen = std::sqrt(wLenSq);
            const Vec2 fallbackDir = (self.Id < other.Id) ? Vec2{1.0f, 0.0f} : Vec2{-1.0f, 0.0f};
            const Vec2 unitW = (wLen > kEpsilon) ? (w / wLen) : fallbackDir;
            line.Direction = DirectionFromNormal(unitW);
            u = unitW * (combinedRadius * invTimeHorizon - wLen);
        }
        else
        {
            const float32 leg = std::sqrt(std::max(0.0f, distSq - combinedRadiusSq));
            if (Det(relPos, w) > 0.0f)
            {
                line.Direction = Vec2{relPos.x * leg - relPos.y * combinedRadius,
                                      relPos.x * combinedRadius + relPos.y * leg} /
                                 distSq;
            }
            else
            {
                line.Direction = -Vec2{relPos.x * leg + relPos.y * combinedRadius,
                                       -relPos.x * combinedRadius + relPos.y * leg} /
                                 distSq;
            }

            const float32 dotProduct2 = Dot(relVel, line.Direction);
            u = line.Direction * dotProduct2 - relVel;
        }
    }
    else
    {
        const float32 invTimeStep = 1.0f / dt;
        const Vec2 w = relVel - relPos * invTimeStep;
        const float32 wLen = Length(w);
        const Vec2 fallbackDir = (self.Id < other.Id) ? Vec2{1.0f, 0.0f} : Vec2{-1.0f, 0.0f};
        const Vec2 unitW = (wLen > kEpsilon) ? (w / wLen) : fallbackDir;
        line.Direction = DirectionFromNormal(unitW);
        u = unitW * (combinedRadius * invTimeStep - wLen);
    }

    line.Point = ToXZ(self.Velocity) + u * responsibility;
    outLines.push_back(line);
}

} // namespace

void OrcaCrowdSolver::ComputeVelocities(std::span<const OrcaAgent> agents,
                                        std::span<const OrcaObstacleSegment> obstacles,
                                        float32 dt,
                                        std::vector<Mathematics::Vector3>& outVelocities)
{
    outVelocities.resize(agents.size());
    if (agents.empty())
    {
        return;
    }

    const float32 safeDt = std::max(dt, kMinTimeStep);
    std::vector<OrcaLine> lines;
    std::vector<std::pair<float32, size_t>> neighbors;

    for (size_t i = 0; i < agents.size(); ++i)
    {
        const OrcaAgent& agent = agents[i];
        const float32 maxSpeed = std::max(agent.MaxSpeed, 0.0f);
        lines.clear();

        // 1. Static obstacle line segments (strictly honored in LinearProgram3).
        for (const OrcaObstacleSegment& segment : obstacles)
        {
            AddObstacleSegmentConstraint(agent, segment, safeDt, lines);
        }
        const size_t numObstacleLines = lines.size();

        // 2. Gather nearest neighbor agents within NeighborDistance up to MaxNeighbors.
        neighbors.clear();
        if (agent.MaxNeighbors > 0 && agent.NeighborDistance > 0.0f)
        {
            const float32 maxDistSq = agent.NeighborDistance * agent.NeighborDistance;
            const Vec2 posI = ToXZ(agent.Position);
            for (size_t j = 0; j < agents.size(); ++j)
            {
                if (i == j)
                {
                    continue;
                }
                const float32 dSq = LengthSq(ToXZ(agents[j].Position) - posI);
                if (dSq <= maxDistSq)
                {
                    neighbors.emplace_back(dSq, j);
                }
            }

            if (neighbors.size() > agent.MaxNeighbors)
            {
                std::partial_sort(neighbors.begin(),
                                  neighbors.begin() + static_cast<std::ptrdiff_t>(agent.MaxNeighbors),
                                  neighbors.end(),
                                  [](const auto& a, const auto& b) { return a.first < b.first; });
                neighbors.resize(agent.MaxNeighbors);
            }
            else
            {
                std::sort(neighbors.begin(), neighbors.end(),
                          [](const auto& a, const auto& b) { return a.first < b.first; });
            }

            for (const auto& [distSq, neighborIdx] : neighbors)
            {
                (void)distSq;
                AddAgentConstraint(agent, agents[neighborIdx], safeDt, lines);
            }
        }

        // 3. Solve the 2D half-plane linear program inside the MaxSpeed disk.
        const Vec2 prefVel = ClampLength(ToXZ(agent.PreferredVelocity), maxSpeed);
        Vec2 newVel = prefVel;
        const size_t failedLine = LinearProgram2(lines, maxSpeed, prefVel, false, newVel);
        if (failedLine < lines.size())
        {
            LinearProgram3(lines, numObstacleLines, failedLine, maxSpeed, newVel);
        }

        // 4. Enforce acceleration limit if configured.
        const Vec2 oldVel = ToXZ(agent.Velocity);
        if (agent.MaxAcceleration > 0.0f)
        {
            const Vec2 delta = ClampLength(newVel - oldVel, agent.MaxAcceleration * safeDt);
            newVel = ClampLength(oldVel + delta, maxSpeed);
        }
        else
        {
            newVel = ClampLength(newVel, maxSpeed);
        }

        outVelocities[i] = Mathematics::Vector3{newVel.x, agent.Velocity.y, newVel.y};
    }
}

void OrcaCrowdSolver::SolveStep(std::span<OrcaAgent> agents,
                                std::span<const OrcaObstacleSegment> obstacles,
                                float32 dt)
{
    if (dt <= 0.0f || agents.empty())
    {
        return;
    }

    std::vector<Mathematics::Vector3> newVelocities;
    ComputeVelocities(agents, obstacles, dt, newVelocities);

    for (size_t i = 0; i < agents.size(); ++i)
    {
        agents[i].Velocity = newVelocities[i];
        agents[i].Position.x += agents[i].Velocity.x * dt;
        agents[i].Position.z += agents[i].Velocity.z * dt;
    }
}

} // namespace GameEngine::Pathfinding
