#pragma once

#include "Mathematics/Vector2.h"
#include "Physics/PhysicsTypes.h"

#include <vector>

namespace GameEngine::Physics
{
using Mathematics::Vector2;

class PhysicsWorld;

/// Indexed triangle mesh with per-vertex attributes for arbitrary-mesh slicing and fracture.
struct FractureTriangleMesh
{
    std::vector<Vector3> Positions;
    std::vector<Vector3> Normals;
    std::vector<Vector2> UVs;
    std::vector<uint32> Indices;
};

/// Result of slicing a closed triangle mesh against an infinite plane.
struct MeshSliceResult
{
    FractureTriangleMesh Positive;
    FractureTriangleMesh Negative;
    float32 CutArea = 0.0f;
    bool DidSlice = false;
};

/// Configuration for deterministic 3D Voronoi fracture of an arbitrary closed triangle mesh.
struct VoronoiMeshFractureDesc
{
    uint32 CellCount = 8u;
    uint32 Seed = 1u;
    float32 InteriorUvScale = 1.0f;
    float32 MinCellVolume = 1.0e-5f;
    float32 BondAreaThreshold = 1.0e-4f;
};

/// Single fractured polyhedral shard mesh in local shard space (centered at centroid).
struct FracturePieceMesh
{
    std::vector<Vector3> vertices;
    std::vector<uint32> indices;
    Vector3 centroid{};
    Vector3 halfExtents{};
    float32 volume = 0.0f;
};

/// Structural bond connecting two adjacent shards across a shared fracture face.
struct FractureConnectivityEdge
{
    uint32 pieceA = 0u;
    uint32 pieceB = 0u;
    float32 contactArea = 0.0f;
    float32 maxStrain = 0.0f;
    bool broken = false;
};

/// Pre-fractured geometry asset holding convex shards, bond connectivity, and optional anchor flags.
struct GeometryCollectionAsset
{
    std::vector<FracturePieceMesh> pieces;
    std::vector<FractureConnectivityEdge> edges;
    std::vector<uint8> anchoredFlags;
    float32 density = 2400.0f;
    float32 baseDamageThreshold = 50.0f;

    float32 TotalVolume() const;
};

/// Configuration for deterministic 3D Voronoi clipping of an axis-aligned box.
struct VoronoiFractureDesc
{
    Vector3 boundsMin{-0.5f, -0.5f, -0.5f};
    Vector3 boundsMax{0.5f, 0.5f, 0.5f};
    uint32 seedCount = 8u;
    uint32 randomSeed = 1337u;
    float32 density = 2400.0f;
    float32 baseDamageThreshold = 50.0f;
    float32 bondStrengthPerArea = 200.0f;
    bool anchorBottomPieces = false;
    float32 anchorBandHeight = 0.08f;
};

/// Builds a volume-conserving Voronoi box fracture asset with exact shared contact-area bonds.
GeometryCollectionAsset BuildVoronoiBoxCollection(const VoronoiFractureDesc& desc);

/// Computes the signed tetrahedral volume of a closed triangle mesh (positive for outward CCW winding).
float32 ComputeSignedMeshVolume(const FractureTriangleMesh& mesh);

/// Returns true when the triangle mesh is closed and watertight (balanced directed edges after welding).
bool IsMeshClosedWatertight(const FractureTriangleMesh& mesh, float32 epsilon = 1.0e-4f);

/// Slices a closed triangle mesh by a plane, capping both halves with opposite-facing triangulated interior faces.
MeshSliceResult SliceClosedMeshByPlane(
    const FractureTriangleMesh& mesh,
    const Vector3& planePoint,
    const Vector3& planeNormal,
    float32 interiorUvScale = 1.0f);

/// Builds a volume-conserving Voronoi fracture collection from an arbitrary closed triangle mesh.
GeometryCollectionAsset BuildVoronoiMeshCollection(
    const FractureTriangleMesh& sourceMesh,
    const VoronoiMeshFractureDesc& desc);

enum class FracturePieceState : uint8
{
    Anchored = 0,
    IntactCluster = 1,
    DetachedDynamic = 2,
};

struct FracturePieceRuntime
{
    uint32 pieceIndex = 0u;
    uint32 clusterId = 0u;
    FracturePieceState state = FracturePieceState::IntactCluster;
    float32 accumulatedStrain = 0.0f;
    float32 damageThreshold = 50.0f;
    float32 mass = 1.0f;
    bool anchored = false;
    ShapeHandle shape{};
    BodyHandle body{};
};

/// Runtime structural connectivity solver and PhysicsWorld dynamic debris spawner.
class GeometryCollectionInstance
{
public:
    GeometryCollectionInstance() = default;
    ~GeometryCollectionInstance();

    GeometryCollectionInstance(const GeometryCollectionInstance&) = delete;
    GeometryCollectionInstance& operator=(const GeometryCollectionInstance&) = delete;

    void Initialize(
        const GeometryCollectionAsset& asset,
        const Transform& worldTransform,
        PhysicsWorld* world = nullptr);
    void Shutdown();
    /// Clears the world pointer when the backing PhysicsWorld has already been destroyed.
    void DetachWorld() noexcept { m_World = nullptr; }

    /// Applies spherical radial strain and breaks overstressed structural bonds.
    /// Returns the number of pieces that detached into dynamic bodies during this call.
    uint32 ApplyRadialStrain(
        const Vector3& worldOrigin,
        float32 radius,
        float32 peakStrain,
        float32 radialImpulse = 0.0f);

    /// Applies localized strain directly to one shard and propagates structural detachment.
    uint32 ApplyImpactStrain(
        uint32 pieceIndex,
        float32 impactStrain,
        const Vector3& impactImpulse);

    /// Populates world transforms for every shard (anchored/intact follow root transform; detached read Jolt).
    void SyncTransformsFromPhysics(std::vector<Transform>& outPieceWorldTransforms) const;

    const std::vector<FracturePieceRuntime>& GetRuntimePieces() const { return m_Pieces; }
    const std::vector<FractureConnectivityEdge>& GetConnectivityEdges() const { return m_Edges; }
    uint32 GetDetachedPieceCount() const;
    uint32 GetIntactPieceCount() const;
    bool HasAnchoredSupport() const { return m_HasAnchors; }

private:
    uint32 EvaluateClusterConnectivity(const Vector3& impulseOrigin, float32 impulseMagnitude, bool radialMode, const Vector3& directImpulse);
    void SpawnDynamicBodyForPiece(uint32 pieceIdx, const Vector3& impulseVelocity);
    Vector3 ComputePieceWorldPosition(uint32 pieceIdx) const;

    PhysicsWorld* m_World = nullptr;
    Transform m_WorldTransform{};
    std::vector<FracturePieceMesh> m_Meshes;
    std::vector<FractureConnectivityEdge> m_Edges;
    std::vector<FracturePieceRuntime> m_Pieces;
    bool m_HasAnchors = false;
};

} // namespace GameEngine::Physics
