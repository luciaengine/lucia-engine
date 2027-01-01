#include "Terrain/WorldTopology.h"

#include <algorithm>
#include <cmath>
#include <limits>

namespace GameEngine::Terrain
{
namespace
{

using Mathematics::Vector3;

float32 ClampRadius(float32 r) noexcept
{
    return std::max(1.0f, r);
}

} // namespace

// ---------------------------------------------------------------------------
// CurvedWorldProjection
// ---------------------------------------------------------------------------

CurvedWorldProjection::CurvedWorldProjection(const CurvedWorldConfig& config)
    : m_Config(config)
{
    m_Config.RadiusMeters = ClampRadius(m_Config.RadiusMeters);
}

Vector3 CurvedWorldProjection::BendPoint(const Vector3& flatPos, const Vector3& cameraFlatPos) const noexcept
{
    if (m_Config.Kind == WorldCurveKind::Flat)
        return flatPos;

    const float32 R = m_Config.RadiusMeters;
    const float32 dx = flatPos.x - cameraFlatPos.x;
    const float32 dz = flatPos.z - cameraFlatPos.z;
    const float32 distSq = dx * dx + dz * dz;
    if (distSq <= 1e-8f)
        return flatPos;

    const float32 dist = std::sqrt(distSq);
    const float32 angle = dist / R;
    const float32 radiusAtAlt = (m_Config.Kind == WorldCurveKind::SmallPlanet) ? (R + flatPos.y) : (R - flatPos.y);
    const float32 invDist = 1.0f / dist;
    const float32 arcHoriz = radiusAtAlt * std::sin(angle);
    const float32 dy = (m_Config.Kind == WorldCurveKind::SmallPlanet)
                           ? (radiusAtAlt * std::cos(angle) - R)
                           : (R - radiusAtAlt * std::cos(angle));
    return Vector3(cameraFlatPos.x + dx * invDist * arcHoriz, dy, cameraFlatPos.z + dz * invDist * arcHoriz);
}

Vector3 CurvedWorldProjection::UnbendPoint(const Vector3& curvedPos, const Vector3& cameraFlatPos) const noexcept
{
    if (m_Config.Kind == WorldCurveKind::Flat)
        return curvedPos;

    const float32 R = m_Config.RadiusMeters;
    const float32 dx = curvedPos.x - cameraFlatPos.x;
    const float32 dz = curvedPos.z - cameraFlatPos.z;
    const float32 horiz = std::sqrt(dx * dx + dz * dz);
    if (horiz <= 1e-6f)
        return curvedPos;

    const float32 radialY = (m_Config.Kind == WorldCurveKind::SmallPlanet) ? (curvedPos.y + R) : (R - curvedPos.y);
    const float32 radiusAtAlt = std::sqrt(horiz * horiz + radialY * radialY);
    const float32 angle = std::atan2(horiz, radialY);
    const float32 flatDist = angle * R;
    const float32 invHoriz = 1.0f / horiz;
    const float32 flatY = (m_Config.Kind == WorldCurveKind::SmallPlanet) ? (radiusAtAlt - R) : (R - radiusAtAlt);
    return Vector3(cameraFlatPos.x + dx * invHoriz * flatDist, flatY, cameraFlatPos.z + dz * invHoriz * flatDist);
}

Vector3 CurvedWorldProjection::EffectiveGravity(
    const Vector3& flatPos,
    const Vector3& cameraFlatPos,
    float32 gravityMagnitude) const noexcept
{
    if (m_Config.Kind == WorldCurveKind::Flat)
        return Vector3(0.0f, -gravityMagnitude, 0.0f);

    const float32 R = m_Config.RadiusMeters;
    const Vector3 bent = BendPoint(flatPos, cameraFlatPos);
    const Vector3 center = (m_Config.Kind == WorldCurveKind::SmallPlanet)
                               ? Vector3(cameraFlatPos.x, -R, cameraFlatPos.z)
                               : Vector3(cameraFlatPos.x, R, cameraFlatPos.z);
    const Vector3 radial = bent - center;
    if (radial.LengthSquared() <= 1e-6f)
        return Vector3(0.0f, -gravityMagnitude, 0.0f);

    const Vector3 outward = radial.Normalize();
    return (m_Config.Kind == WorldCurveKind::SmallPlanet)
               ? outward * (-gravityMagnitude)
               : outward * gravityMagnitude;
}

// ---------------------------------------------------------------------------
// WalkSurfaceField
// ---------------------------------------------------------------------------

void WalkSurfaceField::AddPlanarSurface(float32 surfaceY, const Vector3& up)
{
    SurfaceShape s{};
    s.Kind = ShapeKind::Plane;
    s.Center = Vector3(0.0f, surfaceY, 0.0f);
    s.AxisOrUp = up.LengthSquared() > 1e-6f ? up.Normalize() : Vector3(0.0f, 1.0f, 0.0f);
    m_Shapes.push_back(s);
}

void WalkSurfaceField::AddSphericalMoon(const Vector3& center, float32 radius, bool hollowInside)
{
    SurfaceShape s{};
    s.Kind = ShapeKind::Sphere;
    s.Center = center;
    s.Radius = std::max(0.1f, radius);
    s.HollowInside = hollowInside;
    m_Shapes.push_back(s);
}

void WalkSurfaceField::AddCylindricalDrum(
    const Vector3& center,
    const Vector3& axis,
    float32 radius,
    bool hollowInside)
{
    SurfaceShape s{};
    s.Kind = ShapeKind::Cylinder;
    s.Center = center;
    s.AxisOrUp = axis.LengthSquared() > 1e-6f ? axis.Normalize() : Vector3(0.0f, 0.0f, 1.0f);
    s.Radius = std::max(0.1f, radius);
    s.HollowInside = hollowInside;
    m_Shapes.push_back(s);
}

void WalkSurfaceField::AddRoundedRoomBox(const Vector3& minP, const Vector3& maxP, float32 cornerRadius)
{
    SurfaceShape s{};
    s.Kind = ShapeKind::RoundedRoom;
    s.Center = minP;
    s.MaxP = maxP;
    s.Radius = std::max(0.01f, cornerRadius);
    m_Shapes.push_back(s);
}

WalkSurfaceSample WalkSurfaceField::Query(const Vector3& worldPos) const noexcept
{
    WalkSurfaceSample best{};
    float32 bestAbsAlt = std::numeric_limits<float32>::infinity();

    for (const SurfaceShape& s : m_Shapes)
    {
        WalkSurfaceSample candidate{};
        switch (s.Kind)
        {
        case ShapeKind::Plane:
        {
            candidate.Up = s.AxisOrUp;
            candidate.SignedAltitude = Vector3::Dot(worldPos - s.Center, s.AxisOrUp);
            candidate.Valid = true;
            break;
        }
        case ShapeKind::Sphere:
        {
            const Vector3 delta = worldPos - s.Center;
            const float32 dist = delta.Length();
            const Vector3 outward = dist > 1e-6f ? delta * (1.0f / dist) : Vector3(0.0f, 1.0f, 0.0f);
            candidate.Up = s.HollowInside ? outward * -1.0f : outward;
            candidate.SignedAltitude = s.HollowInside ? (s.Radius - dist) : (dist - s.Radius);
            candidate.Valid = true;
            break;
        }
        case ShapeKind::Cylinder:
        {
            const Vector3 rel = worldPos - s.Center;
            const Vector3 radial = rel - s.AxisOrUp * Vector3::Dot(rel, s.AxisOrUp);
            const float32 dist = radial.Length();
            const Vector3 outward = dist > 1e-6f ? radial * (1.0f / dist) : Vector3(0.0f, 1.0f, 0.0f);
            candidate.Up = s.HollowInside ? outward * -1.0f : outward;
            candidate.SignedAltitude = s.HollowInside ? (s.Radius - dist) : (dist - s.Radius);
            candidate.Valid = true;
            break;
        }
        case ShapeKind::RoundedRoom:
        {
            const Vector3 innerMin = s.Center + Vector3(s.Radius, s.Radius, s.Radius);
            const Vector3 innerMax = s.MaxP - Vector3(s.Radius, s.Radius, s.Radius);
            const Vector3 clamped(
                std::clamp(worldPos.x, innerMin.x, innerMax.x),
                std::clamp(worldPos.y, innerMin.y, innerMax.y),
                std::clamp(worldPos.z, innerMin.z, innerMax.z));
            const Vector3 inward = clamped - worldPos;
            const float32 len = inward.Length();
            if (len > 1e-6f)
            {
                candidate.Up = inward * (1.0f / len);
                candidate.SignedAltitude = s.Radius - len;
                candidate.Valid = true;
            }
            else
            {
                // Deep inside inner core: pick nearest face inward normal.
                const float32 dxMin = worldPos.x - s.Center.x;
                const float32 dxMax = s.MaxP.x - worldPos.x;
                const float32 dyMin = worldPos.y - s.Center.y;
                const float32 dyMax = s.MaxP.y - worldPos.y;
                const float32 dzMin = worldPos.z - s.Center.z;
                const float32 dzMax = s.MaxP.z - worldPos.z;
                const float32 minDist = std::min({dxMin, dxMax, dyMin, dyMax, dzMin, dzMax});
                if (minDist == dyMin)
                    candidate.Up = Vector3(0.0f, 1.0f, 0.0f);
                else if (minDist == dyMax)
                    candidate.Up = Vector3(0.0f, -1.0f, 0.0f);
                else if (minDist == dxMin)
                    candidate.Up = Vector3(1.0f, 0.0f, 0.0f);
                else if (minDist == dxMax)
                    candidate.Up = Vector3(-1.0f, 0.0f, 0.0f);
                else if (minDist == dzMin)
                    candidate.Up = Vector3(0.0f, 0.0f, 1.0f);
                else
                    candidate.Up = Vector3(0.0f, 0.0f, -1.0f);
                candidate.SignedAltitude = minDist;
                candidate.Valid = true;
            }
            break;
        }
        }

        if (candidate.Valid && std::abs(candidate.SignedAltitude) < bestAbsAlt)
        {
            bestAbsAlt = std::abs(candidate.SignedAltitude);
            best = candidate;
        }
    }

    return best;
}

void WalkSurfaceField::AlignWalkingBasis(
    const Vector3& desiredForward,
    const Vector3& localUp,
    Vector3& outRight,
    Vector3& outForward) noexcept
{
    const Vector3 up = localUp.LengthSquared() > 1e-6f ? localUp.Normalize() : Vector3(0.0f, 1.0f, 0.0f);
    Vector3 projected = desiredForward - up * Vector3::Dot(desiredForward, up);
    if (projected.LengthSquared() <= 1e-6f)
    {
        const Vector3 fallback = std::abs(up.y) < 0.9f ? Vector3(0.0f, 1.0f, 0.0f) : Vector3(1.0f, 0.0f, 0.0f);
        projected = Vector3::Cross(fallback, up);
    }
    outForward = projected.Normalize();
    outRight = Vector3::Cross(up, outForward).Normalize();
}

// ---------------------------------------------------------------------------
// HierarchicalPieceStreamer
// ---------------------------------------------------------------------------

HierarchicalPieceStreamer::HierarchicalPieceStreamer(const PieceStreamerConfig& config)
    : m_Config(config)
{
    m_Config.RootSizeMeters = std::max(1.0f, m_Config.RootSizeMeters);
    m_Config.FinestCubeMeters = std::clamp(m_Config.FinestCubeMeters, 1.0f, m_Config.RootSizeMeters);
    m_Config.SplitDistanceRatio = std::max(0.5f, m_Config.SplitDistanceRatio);
    m_Config.CollapseDistanceRatio = std::max(m_Config.SplitDistanceRatio, m_Config.CollapseDistanceRatio);

    m_Root = std::make_unique<Node>();
    m_Root->Key = PieceCubeKey{0u, m_Config.RootCenter, m_Config.RootSizeMeters};
}

void HierarchicalPieceStreamer::EnsureChildrenAllocated(Node& node)
{
    if (node.Children[0] != nullptr)
        return;
    const float32 childSize = node.Key.SizeMeters * 0.5f;
    const float32 offset = childSize * 0.5f;
    for (int i = 0; i < 8; ++i)
    {
        auto child = std::make_unique<Node>();
        const float32 sx = (i & 1) ? offset : -offset;
        const float32 sy = (i & 2) ? offset : -offset;
        const float32 sz = (i & 4) ? offset : -offset;
        child->Key = PieceCubeKey{
            node.Key.Level + 1u,
            node.Key.Center + Vector3(sx, sy, sz),
            childSize,
        };
        node.Children[i] = std::move(child);
    }
}

void HierarchicalPieceStreamer::UpdateNode(
    Node& node,
    const Vector3& cam,
    uint32& budget,
    const BuildCubeFn& buildFn)
{
    if (!node.Built)
    {
        if (budget > 0u)
        {
            --budget;
            node.Built = buildFn ? buildFn(node.Key) : true;
        }
        return;
    }

    const float32 dist = (cam - node.Key.Center).Length();
    const bool canSubdivide = (node.Key.SizeMeters * 0.5f) >= m_Config.FinestCubeMeters;
    const bool wantSplit = canSubdivide && dist <= node.Key.SizeMeters * m_Config.SplitDistanceRatio;
    const bool wantCollapse = dist > node.Key.SizeMeters * m_Config.CollapseDistanceRatio;

    if (!node.Split && wantSplit)
    {
        node.Split = true;
        node.ActiveChildren = false;
        EnsureChildrenAllocated(node);
    }
    else if (node.Split && wantCollapse)
    {
        node.Split = false;
        node.ActiveChildren = false;
        for (auto& child : node.Children)
            child.reset();
        return;
    }

    if (node.Split)
    {
        bool allChildrenReady = true;
        for (auto& child : node.Children)
        {
            UpdateNode(*child, cam, budget, buildFn);
            if (!child->Built)
                allChildrenReady = false;
        }
        // Only swap atomically once all 8 children are built so coverage never drops.
        if (allChildrenReady)
        {
            node.ActiveChildren = true;
        }
    }
}

void HierarchicalPieceStreamer::Update(
    const Vector3& cameraPos,
    uint32 maxBuildsPerFrame,
    const BuildCubeFn& buildFn)
{
    if (!m_Root)
        return;
    uint32 budget = maxBuildsPerFrame;
    UpdateNode(*m_Root, cameraPos, budget, buildFn);
}

void HierarchicalPieceStreamer::CollectStats(
    const Node& node,
    uint32& active,
    uint32& pending,
    bool& hole) const noexcept
{
    if (!node.Built)
    {
        hole = true;
        ++pending;
        return;
    }
    if (node.Split && node.ActiveChildren)
    {
        for (const auto& child : node.Children)
        {
            CollectStats(*child, active, pending, hole);
        }
        return;
    }
    ++active;
    if (node.Split && !node.ActiveChildren)
    {
        for (const auto& child : node.Children)
        {
            if (child && !child->Built)
                ++pending;
        }
    }
}

void HierarchicalPieceStreamer::CollectActive(const Node& node, std::vector<PieceCubeKey>& out) const
{
    if (!node.Built)
        return;
    if (node.Split && node.ActiveChildren)
    {
        for (const auto& child : node.Children)
            CollectActive(*child, out);
        return;
    }
    out.push_back(node.Key);
}

uint32 HierarchicalPieceStreamer::ActiveCubeCount() const noexcept
{
    uint32 active = 0u;
    uint32 pending = 0u;
    bool hole = false;
    if (m_Root)
        CollectStats(*m_Root, active, pending, hole);
    return active;
}

uint32 HierarchicalPieceStreamer::PendingChildCount() const noexcept
{
    uint32 active = 0u;
    uint32 pending = 0u;
    bool hole = false;
    if (m_Root)
        CollectStats(*m_Root, active, pending, hole);
    return pending;
}

bool HierarchicalPieceStreamer::HasCoverageHoles() const noexcept
{
    uint32 active = 0u;
    uint32 pending = 0u;
    bool hole = false;
    if (m_Root)
        CollectStats(*m_Root, active, pending, hole);
    return hole;
}

std::vector<PieceCubeKey> HierarchicalPieceStreamer::ActiveCubes() const
{
    std::vector<PieceCubeKey> out;
    if (m_Root)
        CollectActive(*m_Root, out);
    return out;
}

} // namespace GameEngine::Terrain
