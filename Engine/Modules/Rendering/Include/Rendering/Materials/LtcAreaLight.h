#pragma once

#include "Mathematics/Matrix3x3.h"
#include "Mathematics/Vector2.h"
#include "Mathematics/Vector3.h"
#include "Mathematics/Vector4.h"
#include "Types/Color.h"

#include <cstdint>
#include <span>
#include <vector>

namespace GameEngine::Rendering
{

/// Default resolution (width and height) of the baked/generated LTC lookup tables.
inline constexpr std::uint32_t kLtcLutSize = 64u;

/// Maximum number of vertices accepted for an input convex polygonal area light.
inline constexpr std::size_t kLtcMaxPolygonVertices = 8u;

/// Maximum number of vertices produced after clipping a convex polygon against the horizon plane z = 0.
inline constexpr std::size_t kLtcMaxClippedVertices = 16u;

/// Reference white luminance anchor in nits (BT.2408), matching LightPhotometry.h and surface_io.glsl.
inline constexpr float kLtcReferenceWhiteNits = 203.0f;

/// Physical intensity interpretation for rectangular and polygonal area lights.
enum class AreaLightIntensityUnit : std::uint32_t
{
    Radiance = 0u, ///< Direct scene-linear radiance (full white hemisphere with Intensity 1 gives diffuse albedo).
    Candela  = 1u, ///< Luminous intensity in candela, converted via intensity / area / kLtcReferenceWhiteNits.
    Lumen    = 2u  ///< Luminous flux in lumens, converted to Lambertian surface radiance scaled by kLtcReferenceWhiteNits.
};

/// Result of sampling the GGX specular LTC lookup tables at a given roughness and NdotV.
struct LtcSample
{
    Mathematics::Matrix3x3 InverseMatrix = Mathematics::Matrix3x3::Identity(); ///< M^-1 mapping shading space to cosine space.
    float Norm = 1.0f;        ///< Directional albedo integral of GGX for F0 = 1.
    float Fresnel = 0.0f;     ///< Directional Schlick grazing term integral (1 - VdotH)^5.
    float DiffuseNorm = 1.0f; ///< Directional albedo integral of the Lambertian cosine lobe.
};

/// Deterministic 2D RGBA32F lookup tables for isotropic GGX specular LTC evaluation.
/// MatrixData stores packed inverse matrix entries (m00, m02, m20, m22) with m11 = 1.
/// MagFresnelData stores (norm, fresnel, diffuseNorm, ggxAlpha).
class LtcLutTable
{
public:
    LtcLutTable() = default;
    LtcLutTable(std::uint32_t resolution,
                std::vector<Mathematics::Vector4> matrixData,
                std::vector<Mathematics::Vector4> magFresnelData);

    /// Resolution along both roughness (U) and sqrt(1 - NdotV) (V) axes.
    std::uint32_t GetResolution() const { return m_Resolution; }

    /// Whether both tables hold valid resolution * resolution entries.
    bool IsValid() const
    {
        const std::size_t expected = static_cast<std::size_t>(m_Resolution) * static_cast<std::size_t>(m_Resolution);
        return m_Resolution > 0u && m_MatrixData.size() == expected && m_MagFresnelData.size() == expected;
    }

    /// Raw packed inverse matrix entries (m00, m02, m20, m22) suitable for RGBA32F upload.
    std::span<const Mathematics::Vector4> GetMatrixData() const { return m_MatrixData; }

    /// Raw packed magnitude/Fresnel entries (norm, fresnel, diffuseNorm, ggxAlpha) suitable for RGBA32F upload.
    std::span<const Mathematics::Vector4> GetMagFresnelData() const { return m_MagFresnelData; }

    /// Bilinearly samples the LTC tables for perceptual roughness in [0, 1] and NdotV in [0, 1].
    LtcSample Sample(float roughness, float nDotV) const;

private:
    std::uint32_t m_Resolution = 0u;
    std::vector<Mathematics::Vector4> m_MatrixData;
    std::vector<Mathematics::Vector4> m_MagFresnelData;
};

/// Computes texture UV coordinates matching LtcLutTable's texel-center parameterization.
Mathematics::Vector2 ComputeLtcLutCoords(float roughness, float nDotV, std::uint32_t resolution = kLtcLutSize);

/// Unpacks (m00, m02, m20, m22) with m11 = 1 into a 3x3 inverse LTC matrix.
Mathematics::Matrix3x3 UnpackLtcInverseMatrix(const Mathematics::Vector4& packed);

/// Generates a deterministic clean-room LTC lookup table using GGX VNDF moment matching.
LtcLutTable GenerateLtcLutTable(std::uint32_t resolution = kLtcLutSize);

/// Returns the process-wide lazily initialized kLtcLutSize LTC lookup table (thread-safe).
const LtcLutTable& GetSharedLtcLutTable();

/// Builds a right-handed tangent-space shading basis (outTangent1, outTangent2, normal)
/// where viewDirection lies in the (outTangent1, normal) half-plane with dot(viewDirection, outTangent1) >= 0.
void BuildLtcShadingBasis(const Mathematics::Vector3& normal,
                          const Mathematics::Vector3& viewDirection,
                          Mathematics::Vector3& outTangent1,
                          Mathematics::Vector3& outTangent2);

/// Clips a convex polygon in shading local space (z >= 0 above horizon) against the plane z = 0
/// using Sutherland-Hodgman clipping. Returns the number of output vertices written to outClipped.
std::size_t ClipPolygonAboveHorizon(std::span<const Mathematics::Vector3> polygon,
                                    std::span<Mathematics::Vector3, kLtcMaxClippedVertices> outClipped);

/// Evaluates the exact Baum/Heitz solid-angle vector edge integral for a polygon already clipped to z >= 0.
/// Returns the normalized cosine-weighted form factor in [0, 1].
float IntegrateClippedPolygon(std::span<const Mathematics::Vector3> clippedPolygon, bool twoSided);

/// Transforms a convex polygon (up to kLtcMaxPolygonVertices) by inverseMatrix, clips against z = 0,
/// and returns its normalized irradiance form factor in [0, 1].
float EvaluatePolygonFormFactor(std::span<const Mathematics::Vector3> localPolygon,
                                const Mathematics::Matrix3x3& inverseMatrix,
                                bool twoSided);

/// Converts authored area-light intensity to scene-linear uniform radiance for the given surface area.
float ResolveAreaLightRadiance(float intensity,
                               AreaLightIntensityUnit unit,
                               float surfaceArea,
                               bool twoSided);

/// Description of a rectangular area light in world space.
struct RectAreaLightDesc
{
    Mathematics::Vector3 Center;
    Mathematics::Vector3 Normal = Mathematics::Vector3(0.0f, -1.0f, 0.0f);
    Mathematics::Vector3 Right = Mathematics::Vector3(1.0f, 0.0f, 0.0f);
    float Width = 1.0f;
    float Height = 1.0f;
    ColorLinear Color = ColorLinear(1.0f, 1.0f, 1.0f, 1.0f);
    float Intensity = 1.0f;
    AreaLightIntensityUnit IntensityUnit = AreaLightIntensityUnit::Radiance;
    bool TwoSided = false;
};

/// Material inputs used for analytic LTC rectangular area light shading.
struct LtcSurfaceParams
{
    ColorLinear DiffuseAlbedo = ColorLinear(0.5f, 0.5f, 0.5f, 1.0f);
    ColorLinear SpecularF0 = ColorLinear(0.04f, 0.04f, 0.04f, 1.0f);
    float Roughness = 0.5f;
};

/// Diffuse and specular radiance contributions from an LTC area light evaluation.
struct LtcAreaLightResult
{
    ColorLinear Diffuse = ColorLinear(0.0f, 0.0f, 0.0f, 1.0f);
    ColorLinear Specular = ColorLinear(0.0f, 0.0f, 0.0f, 1.0f);
    float DiffuseFormFactor = 0.0f;
    float SpecularFormFactor = 0.0f;
};

/// Evaluates diffuse and GGX specular radiance from a rectangular area light using LTC.
LtcAreaLightResult EvaluateRectAreaLight(const RectAreaLightDesc& light,
                                         const LtcSurfaceParams& surface,
                                         const Mathematics::Vector3& shadingPosition,
                                         const Mathematics::Vector3& shadingNormal,
                                         const Mathematics::Vector3& viewDirection,
                                         const LtcLutTable& lut = GetSharedLtcLutTable());

/// Parameters controlling per-light depth-validated temporal visibility filtering.
struct AreaLightVisibilityFilterParams
{
    float BlendFactor = 0.1f;     ///< Current-frame blend weight in [0, 1] when history is valid.
    float VarianceGamma = 1.25f;  ///< Standard deviation multiplier for neighborhood variance clamping.
    float DepthThreshold = 0.05f; ///< Relative linear depth difference threshold for disocclusion rejection.
};

/// Temporally filters a noisy per-light visibility sample against depth-validated history,
/// clamping the history value to the neighborhood mean +/- varianceGamma * stdDev.
/// Always returns a finite value in [0, 1].
float FilterAreaLightVisibility(float currentVisibility,
                                float historyVisibility,
                                std::span<const float> neighborhoodSamples,
                                float currentDepth,
                                float historyDepth,
                                bool historyValid,
                                const AreaLightVisibilityFilterParams& params = {});

} // namespace GameEngine::Rendering
