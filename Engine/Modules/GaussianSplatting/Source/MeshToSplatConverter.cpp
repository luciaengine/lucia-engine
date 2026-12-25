#include "GaussianSplatting/MeshToSplatConverter.h"

#include "Mathematics/Interpolation.h"

#include <glm/gtc/matrix_transform.hpp>

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <numbers>
#include <vector>

namespace GameEngine::GaussianSplatting
{
namespace
{

constexpr float32 kShC0 = 0.28209479177387814f;

// Deterministic SplitMix64 generator for cross-platform reproducible sampling.
struct DeterministicRng
{
    uint64 State = 0u;

    explicit DeterministicRng(uint64 seed) : State(seed) {}

    uint64 NextU64()
    {
        uint64 z = (State += 0x9E3779B97F4A7C15ULL);
        z = (z ^ (z >> 30u)) * 0xBF58476D1CE4E5B9ULL;
        z = (z ^ (z >> 27u)) * 0x94D049BB133111EBULL;
        return z ^ (z >> 31u);
    }

    float32 NextFloat01()
    {
        return static_cast<float32>(NextU64() >> 40u) * (1.0f / 16777216.0f);
    }
};

Mathematics::Quaternion RotationAligningYToNormal(const Mathematics::Vector3& normal)
{
    const Mathematics::Vector3 up = normal.NormalizeOr({0.0f, 1.0f, 0.0f});
    const Mathematics::Vector3 ref = (std::fabs(up.y) < 0.99f)
        ? Mathematics::Vector3{0.0f, 1.0f, 0.0f}
        : Mathematics::Vector3{1.0f, 0.0f, 0.0f};
    const Mathematics::Vector3 right = Mathematics::Vector3::Cross(ref, up).NormalizeOr({1.0f, 0.0f, 0.0f});
    const Mathematics::Vector3 forward = Mathematics::Vector3::Cross(up, right).NormalizeOr({0.0f, 0.0f, 1.0f});

    // Columns: X = right, Y = up (disc normal), Z = forward.
    glm::mat3 basis(1.0f);
    basis[0] = glm::vec3(right.x, right.y, right.z);
    basis[1] = glm::vec3(up.x, up.y, up.z);
    basis[2] = glm::vec3(forward.x, forward.y, forward.z);
    return Mathematics::Quaternion(glm::normalize(glm::quat_cast(basis)));
}

SplatSkinBinding BlendTriangleSkinning(const SplatSkinBinding& s0,
                                       const SplatSkinBinding& s1,
                                       const SplatSkinBinding& s2,
                                       float32 b0,
                                       float32 b1,
                                       float32 b2)
{
    struct BoneAccum
    {
        uint16 BoneIndex = 0u;
        float32 Weight = 0.0f;
    };
    std::array<BoneAccum, 12> accum{};
    size_t count = 0u;

    auto addBinding = [&](const SplatSkinBinding& binding, float32 bary)
    {
        if (bary <= 0.0f)
            return;
        for (size_t k = 0; k < 4u; ++k)
        {
            const float32 w = binding.BoneWeights[k] * bary;
            if (w <= 0.0f)
                continue;
            const uint16 bone = binding.BoneIndices[k];
            bool found = false;
            for (size_t a = 0; a < count; ++a)
            {
                if (accum[a].BoneIndex == bone)
                {
                    accum[a].Weight += w;
                    found = true;
                    break;
                }
            }
            if (!found && count < accum.size())
            {
                accum[count++] = BoneAccum{bone, w};
            }
        }
    };

    addBinding(s0, b0);
    addBinding(s1, b1);
    addBinding(s2, b2);

    std::sort(accum.begin(), accum.begin() + static_cast<std::ptrdiff_t>(count),
              [](const BoneAccum& lhs, const BoneAccum& rhs)
              {
                  if (lhs.Weight != rhs.Weight)
                      return lhs.Weight > rhs.Weight;
                  return lhs.BoneIndex < rhs.BoneIndex;
              });

    SplatSkinBinding out{};
    const size_t take = std::min<size_t>(count, 4u);
    for (size_t i = 0; i < take; ++i)
    {
        out.BoneIndices[i] = accum[i].BoneIndex;
        out.BoneWeights[i] = accum[i].Weight;
    }
    out.NormalizeWeights();
    return out;
}

void DecomposeAffine3x3(const glm::mat3& m,
                        Mathematics::Vector3& outScale,
                        Mathematics::Quaternion& outRotation)
{
    glm::vec3 c0 = m[0];
    glm::vec3 c1 = m[1];
    glm::vec3 c2 = m[2];
    const float32 sx = std::max(glm::length(c0), 1.0e-5f);
    const float32 sy = std::max(glm::length(c1), 1.0e-5f);
    const float32 sz = std::max(glm::length(c2), 1.0e-5f);
    c0 /= sx;
    c1 /= sy;
    c2 /= sz;
    if (glm::determinant(glm::mat3(c0, c1, c2)) < 0.0f)
    {
        c0 = -c0;
    }
    outScale = Mathematics::Vector3{sx, sy, sz};
    outRotation = Mathematics::Quaternion(glm::normalize(glm::quat_cast(glm::mat3(c0, c1, c2))));
}

glm::mat4 ResolveBoneSkinMatrix(uint32 boneIdx,
                                std::span<const Mathematics::Matrix4x4> boneWorldMatrices,
                                std::span<const Mathematics::Matrix4x4> inverseBindMatrices)
{
    if (boneIdx >= boneWorldMatrices.size())
        return glm::mat4(1.0f);
    const glm::mat4 world = boneWorldMatrices[boneIdx].GetGLM();
    if (boneIdx < inverseBindMatrices.size())
        return world * inverseBindMatrices[boneIdx].GetGLM();
    return world;
}

} // namespace

void SplatSkinBinding::NormalizeWeights()
{
    float32 sum = 0.0f;
    for (float32& w : BoneWeights)
    {
        if (w < 0.0f)
            w = 0.0f;
        sum += w;
    }
    if (sum > 1.0e-6f)
    {
        const float32 inv = 1.0f / sum;
        for (float32& w : BoneWeights)
            w *= inv;
    }
}

uint16 SplatSkinBinding::DominantBoneIndex() const
{
    size_t best = 0u;
    for (size_t i = 1u; i < 4u; ++i)
    {
        if (BoneWeights[i] > BoneWeights[best])
            best = i;
    }
    return BoneIndices[best];
}

Mathematics::Matrix4x4 SplatBoneTransform::ToMatrix() const
{
    glm::mat4 m(1.0f);
    m = glm::translate(m, glm::vec3(Position.x, Position.y, Position.z));
    m = m * glm::mat4_cast(Rotation.Normalized().GetGLM());
    m = glm::scale(m, glm::vec3(Scale.x, Scale.y, Scale.z));
    return Mathematics::Matrix4x4(m);
}

SplatBoneTransform SplatBoneTransform::FromMatrix(const Mathematics::Matrix4x4& matrix)
{
    SplatBoneTransform out;
    const glm::mat4& m = matrix.GetGLM();
    out.Position = Mathematics::Vector3{m[3][0], m[3][1], m[3][2]};
    DecomposeAffine3x3(glm::mat3(m), out.Scale, out.Rotation);
    return out;
}

SplatPoseEvaluator::SplatPoseEvaluator(SplatCloud restCloud,
                                       std::vector<SplatSkinBinding> skinning,
                                       std::vector<Mathematics::Matrix4x4> inverseBindMatrices)
{
    SetRestData(std::move(restCloud), std::move(skinning), std::move(inverseBindMatrices));
}

void SplatPoseEvaluator::SetRestData(SplatCloud restCloud,
                                     std::vector<SplatSkinBinding> skinning,
                                     std::vector<Mathematics::Matrix4x4> inverseBindMatrices)
{
    m_RestCloud = std::move(restCloud);
    m_Skinning = std::move(skinning);
    m_InverseBindMatrices = std::move(inverseBindMatrices);
    m_DominantBoneIndices.resize(m_RestCloud.Size(), 0u);
    for (size_t i = 0; i < m_RestCloud.Size() && i < m_Skinning.size(); ++i)
    {
        m_DominantBoneIndices[i] = static_cast<uint32>(m_Skinning[i].DominantBoneIndex());
    }
}

void SplatPoseEvaluator::SetInverseBindMatrices(
    std::span<const Mathematics::Matrix4x4> inverseBindMatrices)
{
    m_InverseBindMatrices.assign(inverseBindMatrices.begin(), inverseBindMatrices.end());
}

SplatCloud SplatPoseEvaluator::EvaluatePoseRigid(
    std::span<const Mathematics::Matrix4x4> boneWorldMatrices) const
{
    SplatCloud posed = m_RestCloud;
    if (posed.Empty() || boneWorldMatrices.empty())
        return posed;

    for (size_t i = 0; i < posed.Splats.size(); ++i)
    {
        const uint32 boneIdx = (i < m_DominantBoneIndices.size()) ? m_DominantBoneIndices[i] : 0u;
        const glm::mat4 skin = ResolveBoneSkinMatrix(boneIdx, boneWorldMatrices, m_InverseBindMatrices);
        const SplatGaussian& src = m_RestCloud.Splats[i];
        SplatGaussian& dst = posed.Splats[i];

        const glm::vec4 tp = skin * glm::vec4(src.Position.x, src.Position.y, src.Position.z, 1.0f);
        dst.Position = Mathematics::Vector3{tp.x, tp.y, tp.z};

        Mathematics::Vector3 boneScale{1.0f, 1.0f, 1.0f};
        Mathematics::Quaternion boneRot = Mathematics::Quaternion::Identity();
        DecomposeAffine3x3(glm::mat3(skin), boneScale, boneRot);
        dst.Rotation = (boneRot * src.Rotation).Normalized();
        dst.Scale = Mathematics::Vector3{
            src.Scale.x * boneScale.x,
            src.Scale.y * boneScale.y,
            src.Scale.z * boneScale.z};
    }

    posed.RecomputeBounds();
    return posed;
}

SplatCloud SplatPoseEvaluator::EvaluatePoseLinearBlend(
    std::span<const Mathematics::Matrix4x4> boneWorldMatrices) const
{
    SplatCloud posed = m_RestCloud;
    if (posed.Empty() || boneWorldMatrices.empty() || m_Skinning.empty())
        return posed;

    for (size_t i = 0; i < posed.Splats.size() && i < m_Skinning.size(); ++i)
    {
        const SplatSkinBinding& bind = m_Skinning[i];
        glm::mat4 blended(0.0f);
        float32 weightSum = 0.0f;

        for (size_t k = 0; k < 4u; ++k)
        {
            const float32 w = bind.BoneWeights[k];
            if (w <= 0.0f)
                continue;
            blended += w * ResolveBoneSkinMatrix(bind.BoneIndices[k], boneWorldMatrices, m_InverseBindMatrices);
            weightSum += w;
        }

        if (weightSum <= 1.0e-6f)
            continue;
        if (std::fabs(weightSum - 1.0f) > 1.0e-4f)
            blended *= (1.0f / weightSum);

        const SplatGaussian& src = m_RestCloud.Splats[i];
        SplatGaussian& dst = posed.Splats[i];

        const glm::vec4 tp = blended * glm::vec4(src.Position.x, src.Position.y, src.Position.z, 1.0f);
        dst.Position = Mathematics::Vector3{tp.x, tp.y, tp.z};

        Mathematics::Vector3 boneScale{1.0f, 1.0f, 1.0f};
        Mathematics::Quaternion boneRot = Mathematics::Quaternion::Identity();
        DecomposeAffine3x3(glm::mat3(blended), boneScale, boneRot);
        dst.Rotation = (boneRot * src.Rotation).Normalized();
        dst.Scale = Mathematics::Vector3{
            src.Scale.x * boneScale.x,
            src.Scale.y * boneScale.y,
            src.Scale.z * boneScale.z};
    }

    posed.RecomputeBounds();
    return posed;
}

SplatMeshConversionResult ConvertMeshToSplats(const SplatSourceMesh& mesh,
                                              const MeshToSplatConfig& config)
{
    SplatMeshConversionResult result;
    if (!mesh.Valid())
        return result;

    const uint32 triCount = static_cast<uint32>(mesh.Indices.size() / 3u);
    result.TriangleCount = triCount;

    std::vector<float32> cdf;
    cdf.reserve(triCount);
    float32 totalArea = 0.0f;

    for (uint32 t = 0u; t < triCount; ++t)
    {
        const uint32 i0 = mesh.Indices[t * 3u + 0u];
        const uint32 i1 = mesh.Indices[t * 3u + 1u];
        const uint32 i2 = mesh.Indices[t * 3u + 2u];
        float32 area = 0.0f;
        if (i0 < mesh.Positions.size() && i1 < mesh.Positions.size() && i2 < mesh.Positions.size())
        {
            const Mathematics::Vector3 e1 = mesh.Positions[i1] - mesh.Positions[i0];
            const Mathematics::Vector3 e2 = mesh.Positions[i2] - mesh.Positions[i0];
            area = 0.5f * Mathematics::Vector3::Cross(e1, e2).Length();
        }
        totalArea += area;
        cdf.push_back(totalArea);
    }

    result.TotalSurfaceArea = totalArea;
    if (totalArea <= 1.0e-8f)
        return result;

    uint32 sampleCount = config.TargetSplatCount;
    if (config.SplatsPerSquareMeter > 0.0f)
    {
        const float32 computed = std::round(totalArea * config.SplatsPerSquareMeter);
        sampleCount = static_cast<uint32>(std::max(computed, 1.0f));
    }
    sampleCount = std::min(sampleCount, config.MaxSplatCount);
    if (sampleCount == 0u)
        return result;

    const float32 areaPerSplat = totalArea / static_cast<float32>(sampleCount);
    const float32 baseRadius = std::max(
        config.CoverageScale * std::sqrt(areaPerSplat / std::numbers::pi_v<float32>),
        1.0e-4f);
    const float32 thickness = std::max(baseRadius * config.ThicknessRatio, 1.0e-4f);

    const bool hasNormals = !mesh.Normals.empty();
    const bool hasColors = !mesh.Colors.empty();
    const bool hasSkinning = !mesh.Skinning.empty() && config.ExportSkinningBindings;

    result.Cloud.ShDegree = 0u;
    result.Cloud.Splats.reserve(sampleCount);
    result.SourceTriangleIndices.reserve(sampleCount);
    if (hasSkinning)
    {
        result.SplatSkinning.reserve(sampleCount);
        result.DominantBoneIndices.reserve(sampleCount);
    }

    DeterministicRng rng(static_cast<uint64>(config.Seed));
    const float32 opacity = Math::Clamp01(config.DefaultOpacity);

    for (uint32 s = 0u; s < sampleCount; ++s)
    {
        // Stratified area-proportional CDF pick.
        const float32 u = (static_cast<float32>(s) + rng.NextFloat01()) / static_cast<float32>(sampleCount);
        const float32 targetArea = u * totalArea;
        auto it = std::lower_bound(cdf.begin(), cdf.end(), targetArea);
        uint32 triIdx = (it == cdf.end()) ? (triCount - 1u) : static_cast<uint32>(it - cdf.begin());

        const uint32 i0 = mesh.Indices[triIdx * 3u + 0u];
        const uint32 i1 = mesh.Indices[triIdx * 3u + 1u];
        const uint32 i2 = mesh.Indices[triIdx * 3u + 2u];
        if (i0 >= mesh.Positions.size() || i1 >= mesh.Positions.size() || i2 >= mesh.Positions.size())
            continue;

        const float32 su = std::sqrt(rng.NextFloat01());
        const float32 r2 = rng.NextFloat01();
        const float32 b0 = 1.0f - su;
        const float32 b1 = r2 * su;
        const float32 b2 = 1.0f - b0 - b1;

        const Mathematics::Vector3& p0 = mesh.Positions[i0];
        const Mathematics::Vector3& p1 = mesh.Positions[i1];
        const Mathematics::Vector3& p2 = mesh.Positions[i2];
        const Mathematics::Vector3 pos = p0 * b0 + p1 * b1 + p2 * b2;

        const Mathematics::Vector3 faceNormal =
            Mathematics::Vector3::Cross(p1 - p0, p2 - p0).NormalizeOr({0.0f, 1.0f, 0.0f});
        Mathematics::Vector3 normal = faceNormal;
        if (hasNormals)
        {
            const Mathematics::Vector3 interpNormal =
                mesh.Normals[i0] * b0 + mesh.Normals[i1] * b1 + mesh.Normals[i2] * b2;
            normal = interpNormal.NormalizeOr(faceNormal);
        }

        const Mathematics::Vector3 color = hasColors
            ? (mesh.Colors[i0] * b0 + mesh.Colors[i1] * b1 + mesh.Colors[i2] * b2)
            : config.DefaultColor;

        SplatGaussian splat{};
        splat.Position = pos;
        // Disc tangent axes are X and Z; normal thickness axis is Y.
        splat.Scale = Mathematics::Vector3{baseRadius, thickness, baseRadius};
        splat.Rotation = RotationAligningYToNormal(normal);
        splat.Opacity = opacity;
        splat.ShDc = Mathematics::Vector3{
            (std::max(color.x, 0.0f) - 0.5f) / kShC0,
            (std::max(color.y, 0.0f) - 0.5f) / kShC0,
            (std::max(color.z, 0.0f) - 0.5f) / kShC0};
        result.Cloud.Splats.push_back(splat);
        result.SourceTriangleIndices.push_back(triIdx);

        if (hasSkinning)
        {
            const SplatSkinBinding blended = BlendTriangleSkinning(
                mesh.Skinning[i0], mesh.Skinning[i1], mesh.Skinning[i2], b0, b1, b2);
            result.DominantBoneIndices.push_back(static_cast<uint32>(blended.DominantBoneIndex()));
            result.SplatSkinning.push_back(blended);
        }
    }

    result.Cloud.RecomputeBounds();
    return result;
}

SplatCloud EvaluateSplatPose(const SplatCloud& restCloud,
                             std::span<const SplatSkinBinding> skinning,
                             std::span<const Mathematics::Matrix4x4> boneSkinMatrices,
                             bool rigidDominantBoneOnly)
{
    std::vector<SplatSkinBinding> skinCopy(skinning.begin(), skinning.end());
    SplatPoseEvaluator evaluator(restCloud, std::move(skinCopy));
    if (rigidDominantBoneOnly)
        return evaluator.EvaluatePoseRigid(boneSkinMatrices);
    return evaluator.EvaluatePoseLinearBlend(boneSkinMatrices);
}

} // namespace GameEngine::GaussianSplatting
