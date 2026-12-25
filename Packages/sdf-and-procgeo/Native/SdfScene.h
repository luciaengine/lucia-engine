#pragma once

#include "Mathematics/Quaternion.h"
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
    MaterialTag = 9
};

const char* SdfOpcodeLabel(SdfOpcode opcode);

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
    //   Sphere:      [radius]
    //   Box:         [halfX, halfY, halfZ]
    //   Capsule:     [halfHeight, radius] (vertical along local Y)
    //   Torus:       [majorRadius, minorRadius] (ring in local XZ plane)
    //   SmoothUnion: [blendRadiusK]
    //   Transform:   [translation.x, translation.y, translation.z, uniformScale]
    //   MaterialTag: [materialId] (also stored in MaterialId)
    float Params[4] = {0.0f, 0.0f, 0.0f, 1.0f};
    // Inverse rotation quaternion (w, x, y, z) for Transform records.
    float InvQuat[4] = {1.0f, 0.0f, 0.0f, 0.0f};
};

struct SdfProgram
{
    std::vector<SdfRecord> Records;

    bool IsEmpty() const { return Records.empty(); }
    bool IsValid() const;
    void Finalize();
};

class SdfSceneBuilder
{
public:
    SdfSceneBuilder& Sphere(float radius, std::uint16_t materialId = 0);
    SdfSceneBuilder& Box(const Mathematics::Vector3& halfExtents, std::uint16_t materialId = 0);
    SdfSceneBuilder& Capsule(float halfHeight, float radius, std::uint16_t materialId = 0);
    SdfSceneBuilder& Torus(float majorRadius, float minorRadius, std::uint16_t materialId = 0);

    // Begin scoped nodes (must be balanced with End()).
    SdfSceneBuilder& BeginUnion();
    SdfSceneBuilder& BeginSubtract();
    SdfSceneBuilder& BeginIntersect();
    SdfSceneBuilder& BeginSmoothUnion(float blendRadiusK);
    SdfSceneBuilder& BeginTransform(const Mathematics::Vector3& translation,
                                    const Mathematics::Quaternion& rotation = Mathematics::Quaternion::Identity(),
                                    float uniformScale = 1.0f);
    SdfSceneBuilder& BeginMaterialTag(std::uint16_t materialId);
    SdfSceneBuilder& End();

    SdfProgram Build();

private:
    SdfSceneBuilder& BeginScope(SdfRecord record);

    SdfProgram m_Program;
    std::vector<std::uint32_t> m_OpenScopes;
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

inline constexpr std::uint32_t kMaxSdfEvalDepth = 32;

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

// Builds a showcase multi-material CSG scene demonstrating all opcodes.
SdfProgram BuildShowcaseSdfScene(float smoothBlendK = 0.25f, float uniformScale = 1.0f);

} // namespace GameEngine::SdfAndProcgeo
