#pragma once

#include "Mathematics/Quaternion.h"
#include "Mathematics/Vector2.h"
#include "Mathematics/Vector3.h"
#include "SdfAndProcgeoTypes.h"

#include <cstdint>
#include <vector>

namespace GameEngine::SdfAndProcgeo
{

enum class SdfOpcode : std::uint8_t
{
    Sphere = 0,
    Box = 1,
    Capsule = 2,
    Torus = 3,
    Union = 4,
    Subtract = 5,
    Intersect = 6,
    SmoothUnion = 7,
    Transform = 8,
    MaterialTag = 9,
    RoundedBox = 10,
    Cylinder = 11,
    SmoothSubtract = 12,
    SmoothIntersect = 13,
    ChamferUnion = 14,
    ChamferSubtract = 15,
    ChamferIntersect = 16,
    Bend = 17,
    Twist = 18,
    GridRepeat = 19,
    PolarRepeat = 20,
    Extrude = 21,
    Revolve = 22,
    Sweep = 23
};

enum class SdfBrushMode : std::uint8_t
{
    Add = 0,
    Subtract = 1,
    SmoothAdd = 2,
    SmoothSubtract = 3
};

const char* SdfOpcodeLabel(SdfOpcode opcode);
const char* SdfBrushModeLabel(SdfBrushMode mode);

// Flat depth-first CSG/SDF bytecode record consumed by the non-recursive stack evaluator.
struct SdfRecord
{
    SdfOpcode Opcode = SdfOpcode::Sphere;
    std::uint8_t Flags = 0;
    std::uint16_t MaterialId = 0;
    // Exclusive end index of this record's child subtree inside the flat program array.
    // Populated automatically by SdfSceneBuilder or SdfProgram::Finalize().
    std::uint32_t EndIndex = 0;
    // Opcode-specific parameters:
    //   Sphere:           [radius]
    //   Box:              [halfX, halfY, halfZ]
    //   RoundedBox:       [halfX, halfY, halfZ, cornerRadius]
    //   Capsule:          [halfHeight, radius] (vertical along local Y)
    //   Cylinder:         [halfHeight, radius, bevelRadius] (vertical along local Y)
    //   Torus:            [majorRadius, minorRadius] (ring in local XZ plane)
    //   Smooth*:          [blendRadiusK]
    //   Chamfer*:         [chamferSize]
    //   Transform:        [translation.x, translation.y, translation.z, uniformScale]
    //   MaterialTag:      [materialId] (also stored in MaterialId)
    //   Bend:             [curvaturePerMeter] (bends along X into +Y in the XY plane)
    //   Twist:            [radiansPerMeter] (twists around local Y)
    //   GridRepeat:       [periodX, periodY, periodZ, 0]; InvQuat[0..2] hold half repeat counts (0 = infinite)
    //   PolarRepeat:      [sectorCount] (angular folding around local Y in the XZ plane)
    //   Extrude:          [halfDepth, bevelRadius, profileIndex] (XY profile extruded along Z)
    //   Revolve:          [radialOffset, bevelRadius, profileIndex] (2D profile revolved around Y)
    //   Sweep:            [radius, closedFlag, pathIndex, profileIndexOrNeg1] (3D polyline sweep)
    float Params[4] = {0.0f, 0.0f, 0.0f, 1.0f};
    // Inverse rotation quaternion (w, x, y, z) for Transform records, or auxiliary repeat limits.
    float InvQuat[4] = {1.0f, 0.0f, 0.0f, 0.0f};
};

struct SdfProgram
{
    std::vector<SdfRecord> Records;
    std::vector<std::vector<Mathematics::Vector2>> Profiles;
    std::vector<std::vector<Mathematics::Vector3>> SweepPaths;

    bool IsEmpty() const { return Records.empty(); }
    bool IsValid() const;
    void Finalize();
};

class SdfSceneBuilder
{
public:
    SdfSceneBuilder& Sphere(float radius, std::uint16_t materialId = 0);
    SdfSceneBuilder& Box(const Mathematics::Vector3& halfExtents, std::uint16_t materialId = 0);
    SdfSceneBuilder& RoundedBox(const Mathematics::Vector3& halfExtents,
                                float cornerRadius,
                                std::uint16_t materialId = 0);
    SdfSceneBuilder& Capsule(float halfHeight, float radius, std::uint16_t materialId = 0);
    SdfSceneBuilder& Cylinder(float halfHeight,
                              float radius,
                              float bevelRadius = 0.0f,
                              std::uint16_t materialId = 0);
    SdfSceneBuilder& Torus(float majorRadius, float minorRadius, std::uint16_t materialId = 0);

    // 2D-to-3D generators referencing polygon profiles or 3D polyline paths stored on SdfProgram.
    SdfSceneBuilder& Extrude(const std::vector<Mathematics::Vector2>& profile,
                             float halfDepth,
                             float bevelRadius = 0.0f,
                             std::uint16_t materialId = 0);
    SdfSceneBuilder& Revolve(const std::vector<Mathematics::Vector2>& profile,
                             float radialOffset = 0.0f,
                             float bevelRadius = 0.0f,
                             std::uint16_t materialId = 0);
    SdfSceneBuilder& Sweep(const std::vector<Mathematics::Vector3>& pathPoints,
                           float radius,
                           bool closed = false,
                           std::uint16_t materialId = 0);

    // Begin scoped nodes (must be balanced with End()).
    SdfSceneBuilder& BeginUnion();
    SdfSceneBuilder& BeginSubtract();
    SdfSceneBuilder& BeginIntersect();
    SdfSceneBuilder& BeginSmoothUnion(float blendRadiusK);
    SdfSceneBuilder& BeginSmoothSubtract(float blendRadiusK);
    SdfSceneBuilder& BeginSmoothIntersect(float blendRadiusK);
    SdfSceneBuilder& BeginChamferUnion(float chamferSize);
    SdfSceneBuilder& BeginChamferSubtract(float chamferSize);
    SdfSceneBuilder& BeginChamferIntersect(float chamferSize);
    SdfSceneBuilder& BeginTransform(const Mathematics::Vector3& translation,
                                    const Mathematics::Quaternion& rotation = Mathematics::Quaternion::Identity(),
                                    float uniformScale = 1.0f);
    SdfSceneBuilder& BeginMaterialTag(std::uint16_t materialId);
    SdfSceneBuilder& BeginBend(float curvaturePerMeter);
    SdfSceneBuilder& BeginTwist(float radiansPerMeter);
    SdfSceneBuilder& BeginGridRepeat(const Mathematics::Vector3& period,
                                     const Mathematics::Vector3& halfRepeatCount = Mathematics::Vector3(0.0f, 0.0f, 0.0f));
    SdfSceneBuilder& BeginPolarRepeat(std::uint32_t sectorCount);
    SdfSceneBuilder& End();

    SdfProgram Build();

private:
    SdfSceneBuilder& BeginScope(SdfRecord record);

    SdfProgram m_Program;
    std::vector<std::uint32_t> m_OpenScopes;
};

struct SdfSculptBrush
{
    SdfBrushMode Mode = SdfBrushMode::SmoothAdd;
    Mathematics::Vector3 Center = Mathematics::Vector3(0.0f, 0.0f, 0.0f);
    float Radius = 0.25f;
    float BlendRadius = 0.1f;
    float Strength = 1.0f;
    std::uint16_t MaterialId = 0;
};

struct SdfEvalResult
{
    float Distance = 1.0e6f;
    std::uint16_t MaterialId = 0;
};

struct SdfTraceSettings
{
    std::uint32_t MaxSteps = 128;
    float MaxDistance = 64.0f;
    float HitEpsilon = 1.0e-3f;
    float NormalEpsilon = 1.0e-3f;
    float SmoothBlendK = 0.25f;
    float Scale = 1.0f;

    void Sanitize();
    bool operator==(const SdfTraceSettings& other) const = default;
};

struct SdfRayHit
{
    bool Hit = false;
    float Distance = 0.0f;
    Mathematics::Vector3 Position = Mathematics::Vector3(0.0f, 0.0f, 0.0f);
    Mathematics::Vector3 Normal = Mathematics::Vector3(0.0f, 1.0f, 0.0f);
    std::uint16_t MaterialId = 0;
    std::uint32_t Steps = 0;
};

inline constexpr std::uint32_t kMaxSdfEvalDepth = 64;

// Fixed-stack non-recursive evaluator over a finalized flat depth-first SDF program.
SdfEvalResult EvaluateSdfProgram(const SdfProgram& program, const Mathematics::Vector3& point);

// Central finite-difference normal estimation.
Mathematics::Vector3 EstimateSdfNormal(const SdfProgram& program,
                                       const Mathematics::Vector3& point,
                                       float epsilon = 1.0e-3f);

// Non-recursive sphere-tracing raymarcher.
SdfRayHit SphereTraceSdf(const SdfProgram& program,
                         const Mathematics::Vector3& rayOrigin,
                         const Mathematics::Vector3& rayDirection,
                         const SdfTraceSettings& settings = {});

// Applies an additive, subtractive, or smooth sculpting brush onto an existing SDF program.
// Appends directly when the root CSG node matches the brush opcode and blend radius to keep depth flat.
SdfProgram ApplySdfSculptBrush(const SdfProgram& baseProgram, const SdfSculptBrush& brush);

// Builds a showcase multi-material CSG scene demonstrating all opcodes.
SdfProgram BuildShowcaseSdfScene(float smoothBlendK = 0.25f, float uniformScale = 1.0f);

} // namespace GameEngine::SdfAndProcgeo
