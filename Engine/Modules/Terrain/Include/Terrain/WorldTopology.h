#pragma once

#include "Mathematics/Vector3.h"
#include "Types/Types.h"

#include <cstdint>
#include <functional>
#include <memory>
#include <vector>

namespace GameEngine::Terrain
{

// ---------------------------------------------------------------------------
// 1. Curved-world vertex/gravity projection
// ---------------------------------------------------------------------------

enum class WorldCurveKind : uint8
{
    Flat = 0,
    SmallPlanet,
    RingWorld,
};

struct CurvedWorldConfig
{
    WorldCurveKind Kind = WorldCurveKind::Flat;
    float32 RadiusMeters = 1000.0f;
};

/// Projects flat +Y world coordinates onto a curved planet or ring-world arc
/// centered under the camera so terrain streaming and physics stay flat.
class CurvedWorldProjection
{
public:
    explicit CurvedWorldProjection(const CurvedWorldConfig& config = {});

    const CurvedWorldConfig& Config() const noexcept { return m_Config; }

    Mathematics::Vector3 BendPoint(
        const Mathematics::Vector3& flatPos,
        const Mathematics::Vector3& cameraFlatPos) const noexcept;

    Mathematics::Vector3 UnbendPoint(
        const Mathematics::Vector3& curvedPos,
        const Mathematics::Vector3& cameraFlatPos) const noexcept;

    Mathematics::Vector3 EffectiveGravity(
        const Mathematics::Vector3& flatPos,
        const Mathematics::Vector3& cameraFlatPos,
        float32 gravityMagnitude = 9.81f) const noexcept;

private:
    CurvedWorldConfig m_Config{};
};

// ---------------------------------------------------------------------------
// 2. Arbitrary-up walk surface field
// ---------------------------------------------------------------------------

struct WalkSurfaceSample
{
    Mathematics::Vector3 Up{0.0f, 1.0f, 0.0f};
    float32 SignedAltitude = 0.0f;
    bool Valid = false;
};

/// Computes local up vectors for planets, hollow asteroids, cylindrical drums,
/// and rounded six-sided interior rooms without gimbal lock.
class WalkSurfaceField
{
public:
    void AddPlanarSurface(float32 surfaceY, const Mathematics::Vector3& up = Mathematics::Vector3(0.0f, 1.0f, 0.0f));
    void AddSphericalMoon(const Mathematics::Vector3& center, float32 radius, bool hollowInside = false);
    void AddCylindricalDrum(
        const Mathematics::Vector3& center,
        const Mathematics::Vector3& axis,
        float32 radius,
        bool hollowInside = true);
    void AddRoundedRoomBox(
        const Mathematics::Vector3& minP,
        const Mathematics::Vector3& maxP,
        float32 cornerRadius);

    WalkSurfaceSample Query(const Mathematics::Vector3& worldPos) const noexcept;

    static void AlignWalkingBasis(
        const Mathematics::Vector3& desiredForward,
        const Mathematics::Vector3& localUp,
        Mathematics::Vector3& outRight,
        Mathematics::Vector3& outForward) noexcept;

private:
    enum class ShapeKind : uint8
    {
        Plane = 0,
        Sphere,
        Cylinder,
        RoundedRoom,
    };

    struct SurfaceShape
    {
        ShapeKind Kind = ShapeKind::Plane;
        Mathematics::Vector3 Center{};
        Mathematics::Vector3 AxisOrUp{0.0f, 1.0f, 0.0f};
        Mathematics::Vector3 MaxP{};
        float32 Radius = 1.0f;
        bool HollowInside = false;
    };

    std::vector<SurfaceShape> m_Shapes;
};

// ---------------------------------------------------------------------------
// 3. Hole-free hierarchical octree piece streamer
// ---------------------------------------------------------------------------

struct PieceCubeKey
{
    uint32 Level = 0u;
    Mathematics::Vector3 Center{};
    float32 SizeMeters = 0.0f;
};

struct PieceStreamerConfig
{
    Mathematics::Vector3 RootCenter{};
    float32 RootSizeMeters = 4096.0f;
    float32 FinestCubeMeters = 128.0f;
    float32 SplitDistanceRatio = 2.0f;
    float32 CollapseDistanceRatio = 2.4f;
};

/// Streams km-scale non-terrain megastructures via octree subdivision while
/// keeping coarse parent nodes active until all 8 children finish building.
class HierarchicalPieceStreamer
{
public:
    using BuildCubeFn = std::function<bool(const PieceCubeKey& cube)>;

    explicit HierarchicalPieceStreamer(const PieceStreamerConfig& config = {});

    /// Advance subdivision, budgeted child builds, and collapse transitions.
    void Update(const Mathematics::Vector3& cameraPos, uint32 maxBuildsPerFrame, const BuildCubeFn& buildFn);

    uint32 ActiveCubeCount() const noexcept;
    uint32 PendingChildCount() const noexcept;
    /// True only if the root itself is unbuilt or any split dropped coverage.
    bool HasCoverageHoles() const noexcept;
    std::vector<PieceCubeKey> ActiveCubes() const;

private:
    struct Node
    {
        PieceCubeKey Key{};
        bool Built = false;
        bool Split = false;
        bool ActiveChildren = false;
        std::unique_ptr<Node> Children[8]{};
    };

    void EnsureChildrenAllocated(Node& node);
    void UpdateNode(Node& node, const Mathematics::Vector3& cam, uint32& budget, const BuildCubeFn& buildFn);
    void CollectStats(const Node& node, uint32& active, uint32& pending, bool& hole) const noexcept;
    void CollectActive(const Node& node, std::vector<PieceCubeKey>& out) const;

    PieceStreamerConfig m_Config{};
    std::unique_ptr<Node> m_Root;
};

} // namespace GameEngine::Terrain
