#pragma once

#include "GaussianSplatting/SplatCloud.h"
#include "Mathematics/Matrix4x4.h"
#include "Mathematics/Quaternion.h"
#include "Mathematics/Vector3.h"
#include "Types/Types.h"

#include <array>
#include <span>
#include <vector>

namespace GameEngine::GaussianSplatting
{

struct SplatSkinBinding
{
    std::array<uint16, 4> BoneIndices{0u, 0u, 0u, 0u};
    std::array<float32, 4> BoneWeights{0.0f, 0.0f, 0.0f, 0.0f};

    /// Normalizes positive weights to sum to 1.0 (zeroes negative weights).
    void NormalizeWeights();

    /// Returns the bone index carrying the largest weight.
    uint16 DominantBoneIndex() const;
};

struct SplatSourceMesh
{
    std::vector<Mathematics::Vector3> Positions;
    std::vector<uint32> Indices; // Triangle list (size divisible by 3).
    /// Optional per-vertex normals (must match Positions.size() when non-empty).
    std::vector<Mathematics::Vector3> Normals;
    /// Optional per-vertex linear RGB colors (must match Positions.size() when non-empty).
    std::vector<Mathematics::Vector3> Colors;
    /// Optional per-vertex skinning weights (must match Positions.size() when non-empty).
    std::vector<SplatSkinBinding> Skinning;

    bool Valid() const
    {
        if (Positions.empty() || Indices.size() < 3u || (Indices.size() % 3u) != 0u)
            return false;
        if (!Normals.empty() && Normals.size() != Positions.size())
            return false;
        if (!Colors.empty() && Colors.size() != Positions.size())
            return false;
        if (!Skinning.empty() && Skinning.size() != Positions.size())
            return false;
        return true;
    }
};

struct MeshToSplatConfig
{
    /// Used when SplatsPerSquareMeter <= 0.
    uint32 TargetSplatCount = 4096u;
    /// When > 0, derives total splat count from mesh surface area * SplatsPerSquareMeter.
    float32 SplatsPerSquareMeter = 0.0f;
    uint32 MaxSplatCount = 262144u;
    /// Normal-axis thickness relative to tangent disc radius.
    float32 ThicknessRatio = 0.15f;
    /// Tangent radius multiplier relative to ideal equal-area disc radius.
    float32 CoverageScale = 1.25f;
    float32 DefaultOpacity = 0.98f;
    Mathematics::Vector3 DefaultColor{0.7f, 0.7f, 0.7f};
    uint32 Seed = 1337u;
    bool ExportSkinningBindings = true;
};

struct SplatMeshConversionResult
{
    SplatCloud Cloud;
    /// Parallel to Cloud.Splats when source mesh provided skinning bindings and export is enabled.
    std::vector<SplatSkinBinding> SplatSkinning;
    /// Parallel to Cloud.Splats: highest-weight bone index per splat.
    std::vector<uint32> DominantBoneIndices;
    /// Parallel to Cloud.Splats: triangle index that generated each splat.
    std::vector<uint32> SourceTriangleIndices;
    float32 TotalSurfaceArea = 0.0f;
    uint32 TriangleCount = 0u;
};

struct SplatBoneTransform
{
    Mathematics::Vector3 Position{0.0f, 0.0f, 0.0f};
    Mathematics::Quaternion Rotation = Mathematics::Quaternion::Identity();
    Mathematics::Vector3 Scale{1.0f, 1.0f, 1.0f};

    Mathematics::Matrix4x4 ToMatrix() const;
    static SplatBoneTransform FromMatrix(const Mathematics::Matrix4x4& matrix);
};

/// Runtime skeletal evaluator applying rigid or linear-blend bone transforms to a converted SplatCloud.
class SplatPoseEvaluator
{
  public:
    SplatPoseEvaluator() = default;
    SplatPoseEvaluator(SplatCloud restCloud,
                       std::vector<SplatSkinBinding> skinning,
                       std::vector<Mathematics::Matrix4x4> inverseBindMatrices = {});

    void SetRestData(SplatCloud restCloud,
                     std::vector<SplatSkinBinding> skinning,
                     std::vector<Mathematics::Matrix4x4> inverseBindMatrices = {});

    void SetInverseBindMatrices(std::span<const Mathematics::Matrix4x4> inverseBindMatrices);

    const SplatCloud& GetRestCloud() const { return m_RestCloud; }
    const std::vector<SplatSkinBinding>& GetSkinning() const { return m_Skinning; }
    const std::vector<uint32>& GetDominantBoneIndices() const { return m_DominantBoneIndices; }

    /// Fast per-splat rigid transform driven by each splat's dominant bone.
    SplatCloud EvaluatePoseRigid(std::span<const Mathematics::Matrix4x4> boneWorldMatrices) const;

    /// Smooth up-to-4-bone linear blend skinning pose evaluation.
    SplatCloud EvaluatePoseLinearBlend(std::span<const Mathematics::Matrix4x4> boneWorldMatrices) const;

  private:
    SplatCloud m_RestCloud;
    std::vector<SplatSkinBinding> m_Skinning;
    std::vector<uint32> m_DominantBoneIndices;
    std::vector<Mathematics::Matrix4x4> m_InverseBindMatrices;
};

/// Converts a triangle mesh into a SplatCloud using deterministic area-proportional surface sampling.
SplatMeshConversionResult ConvertMeshToSplats(const SplatSourceMesh& mesh,
                                              const MeshToSplatConfig& config = {});

/// Stateless helper applying pre-multiplied skinning matrices (world * inverseBind) to a rest SplatCloud.
SplatCloud EvaluateSplatPose(const SplatCloud& restCloud,
                             std::span<const SplatSkinBinding> skinning,
                             std::span<const Mathematics::Matrix4x4> boneSkinMatrices,
                             bool rigidDominantBoneOnly = true);

} // namespace GameEngine::GaussianSplatting
