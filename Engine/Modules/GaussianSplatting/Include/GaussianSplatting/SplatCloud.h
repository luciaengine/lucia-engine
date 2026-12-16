#pragma once

#include "Mathematics/Geometry.h"
#include "Mathematics/Matrix3x3.h"
#include "Mathematics/Quaternion.h"
#include "Mathematics/Vector3.h"
#include "Types/Types.h"

#include <array>
#include <span>
#include <string>
#include <vector>

namespace GameEngine::GaussianSplatting
{

struct SplatGaussian
{
    Mathematics::Vector3 Position{0.0f, 0.0f, 0.0f};
    Mathematics::Vector3 Scale{0.01f, 0.01f, 0.01f};
    Mathematics::Quaternion Rotation = Mathematics::Quaternion::Identity();
    float32 Opacity = 1.0f; // [0, 1] linear opacity
    Mathematics::Vector3 ShDc{0.0f, 0.0f, 0.0f};
    // Optional SH bands 1..3 (15 coeffs per RGB channel, planar: [0..14]=R, [15..29]=G, [30..44]=B).
    std::array<float32, 45> ShRest{};
};

struct SplatCloud
{
    std::vector<SplatGaussian> Splats;
    uint32 ShDegree = 0; // 0..3
    Mathematics::AABB Bounds = Mathematics::AABB::Empty();

    bool Empty() const { return Splats.empty(); }
    size_t Size() const { return Splats.size(); }

    void RecomputeBounds();

    /// Evaluates view-dependent spherical harmonics color in linear RGB [0, inf).
    Mathematics::Vector3 EvaluateColor(size_t index, const Mathematics::Vector3& viewDirFromCamera) const;

    /// Computes symmetric 3x3 world-space Gaussian covariance Sigma = R * S * S^T * R^T.
    Mathematics::Matrix3x3 ComputeCovariance3D(size_t index) const;
};

/// Loads standard 3DGS .ply (ASCII or binary little-endian: x,y,z, opacity, scale_0..2, rot_0..3, f_dc_0..2, f_rest_*).
SplatCloud LoadSplatCloudFromPly(std::span<const uint8> bytes, std::string* outError = nullptr);

/// Serializes a SplatCloud into compact quantized SOG ("SOG1") format.
std::vector<uint8> SaveSplatCloudToSog(const SplatCloud& cloud);

/// Loads a SplatCloud from compact quantized SOG ("SOG1") bytes.
SplatCloud LoadSplatCloudFromSog(std::span<const uint8> bytes, std::string* outError = nullptr);

} // namespace GameEngine::GaussianSplatting
