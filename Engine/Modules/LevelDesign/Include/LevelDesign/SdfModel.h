#pragma once

#include "LevelDesign/PolyMesh.h"

#include <functional>
#include <memory>

namespace GameEngine::Mathematics { struct Quaternion; }

namespace GameEngine::LevelDesign
{

/// A bounded field with negative values inside the solid and positive values outside.
class SdfField
{
public:
    using Sampler = std::function<float32(const Mathematics::Vector3&)>;

    SdfField() = default;

    /// The sampler must be continuous and the bounds must contain its entire negative region.
    static SdfField Custom(Mathematics::AABB bounds, Sampler sample);
    static SdfField Sphere(const Mathematics::Vector3& center, float32 radius);
    static SdfField Box(const Mathematics::Vector3& center, const Mathematics::Vector3& halfExtents);
    static SdfField Capsule(const Mathematics::Vector3& start, const Mathematics::Vector3& end, float32 radius);
    /// A ring around local +Y. The major radius must exceed the tube radius.
    static SdfField Torus(const Mathematics::Vector3& center, float32 majorRadius, float32 tubeRadius);

    bool IsValid() const { return static_cast<bool>(m_Sample); }
    const Mathematics::AABB& Bounds() const { return m_Bounds; }
    float32 Sample(const Mathematics::Vector3& position) const;

    SdfField Union(const SdfField& other) const;
    SdfField Intersection(const SdfField& other) const;
    SdfField Difference(const SdfField& other) const;
    SdfField Translated(const Mathematics::Vector3& offset) const;
    SdfField Rotated(const Mathematics::Quaternion& rotation) const;
    SdfField Scaled(float32 scale) const;

private:
    enum class Operation { Union, Intersection, Difference };
    SdfField(Mathematics::AABB bounds, Sampler sample, uint32 evaluationCost);
    SdfField Combine(const SdfField& other, Operation operation) const;
    SdfField Transform(const Mathematics::AABB& bounds, Sampler sample) const;

    Mathematics::AABB m_Bounds = Mathematics::AABB::Empty();
    std::shared_ptr<const Sampler> m_Sample;
    uint32 m_EvaluationCost = 0;
};

enum class SdfMeshStatus : uint8
{
    Success,
    Empty,
    InvalidField,
    InvalidOptions,
    NonFiniteSample,
    BoundaryContact,
    DegenerateSurface,
    TriangleBudgetExceeded,
};

struct SdfMeshOptions
{
    /// Uniform cells across the longest dimension, before one cell of boundary padding per side.
    uint32 CellsAlongLongestAxis = 48;
    uint32 MaximumTriangles = 1'000'000;
};

struct SdfMeshResult
{
    SdfMeshStatus Status = SdfMeshStatus::InvalidField;
    PolyMesh Mesh{};
    /// Unit field-gradient normals in Mesh.Positions order, with oriented geometry as a fallback.
    std::vector<Mathematics::Vector3> Normals{};
};

/// Extracts an indexed, outward-wound, closed triangle mesh on success.
/// An under-resolved solid can be empty or lose small features. Failure returns no partial mesh.
SdfMeshResult ExtractSdfMesh(const SdfField& field, const SdfMeshOptions& options = {});

} // namespace GameEngine::LevelDesign
