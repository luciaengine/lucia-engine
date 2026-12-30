#pragma once

#include "Mathematics/Quaternion.h"
#include "Mathematics/Vector3.h"
#include "Physics/PhysicsTypes.h"
#include "Types/Types.h"

#include <vector>

namespace GameEngine::Physics
{

enum class PlacementMode : uint8
{
    DropToRest = 0,
    SlideAgainstObstacles,
    SeparateOverlaps,
    SnapToSurface,
};

/// Oriented box obstacle/item used for deterministic edit-time physics placement.
struct PlacementBody
{
    uint64 EntityId = 0;
    Vector3 Position{};
    Quaternion Rotation = Quaternion::Identity();
    Vector3 HalfExtents{0.5f, 0.5f, 0.5f};
    bool IsStatic = false;
    bool IsSelected = false;
};

struct PlacementOptions
{
    PlacementMode Mode = PlacementMode::DropToRest;
    Vector3 Gravity{0.0f, -9.81f, 0.0f};
    Vector3 DesiredDelta{};
    Vector3 SnapDirection{0.0f, -1.0f, 0.0f};
    float32 MaxDistance = 100.0f;
    float32 SurfaceOffset = 0.0f;
    bool AlignToSurfaceNormal = true;
    int32 MaxIterations = 128;
    float32 TimeStep = 1.0f / 60.0f;
    float32 SkinWidth = 0.002f;
    float32 SeparationPadding = 0.001f;
};

struct PlacementDelta
{
    uint64 EntityId = 0;
    Vector3 InitialPosition{};
    Quaternion InitialRotation = Quaternion::Identity();
    Vector3 FinalPosition{};
    Quaternion FinalRotation = Quaternion::Identity();
    Vector3 ContactNormal{0.0f, 1.0f, 0.0f};
    bool Moved = false;
    bool HitSurface = false;
};

struct PlacementResult
{
    std::vector<PlacementDelta> Deltas;
    int32 IterationsUsed = 0;
    bool Converged = true;
};

/// Deterministic edit-time placement solver supporting drop-to-rest, slide-stop, overlap separation,
/// and surface snapping. Emits per-entity deltas so the editor records one undo step per gesture.
class PhysicsPlacementSolver
{
  public:
    static PlacementResult Solve(const std::vector<PlacementBody>& bodies,
                                 const PlacementOptions& options);

  private:
    static Vector3 ComputeWorldAabbHalfExtents(const PlacementBody& body);
    static bool OverlapAabb(const Vector3& posA,
                            const Vector3& halfA,
                            const Vector3& posB,
                            const Vector3& halfB,
                            Vector3& outMtv,
                            Vector3& outNormal);
    static bool SweepAabbAlongRay(const Vector3& origin,
                                  const Vector3& halfExtents,
                                  const Vector3& direction,
                                  float32 maxDistance,
                                  const std::vector<PlacementBody>& obstacles,
                                  size_t selfIndex,
                                  float32& outDistance,
                                  Vector3& outNormal);
    static Quaternion AlignUpToNormal(const Quaternion& baseRotation, const Vector3& normal);
};

} // namespace GameEngine::Physics
