#pragma once

#include "Mathematics/Vector3.h"
#include "Types/Types.h"

#include <vector>

namespace GameEngine
{
namespace Rendering
{

struct ParticleMediaParams
{
    Mathematics::Vector3 BoundsMin{-5.0f, -5.0f, -5.0f};
    Mathematics::Vector3 BoundsMax{ 5.0f,  5.0f,  5.0f};
    uint32 ResX = 24u;
    uint32 ResY = 24u;
    uint32 ResZ = 24u;
    float32 ExtinctionCoeff = 1.2f;
    float32 ScatteringAlbedo = 0.85f;
    float32 HenyeyGreensteinG = 0.45f;
    uint32 RaymarchSteps = 32u;
};

struct ParticleMediaRaymarchResult
{
    Mathematics::Vector3 InScatteredRadiance{0.0f, 0.0f, 0.0f};
    float32 Transmittance = 1.0f;
};

/// 3D world-space volumetric density & albedo voxel volume for GPU-particle media lighting
/// (Beer-Lambert extinction + Henyey-Greenstein phase function matching particle_media_raymarch.frag).
class ParticleMediaGrid
{
  public:
    explicit ParticleMediaGrid(const ParticleMediaParams& params = {});

    void Configure(const ParticleMediaParams& params);
    void Clear();

    /// Splats a spherical particle into nearby density + premultiplied-albedo voxels.
    void SplatParticle(const Mathematics::Vector3& worldPos,
                       float32 radiusMeters,
                       float32 density,
                       const Mathematics::Vector3& albedo,
                       float32 temperatureKelvin = 0.0f);

    /// Converts blackbody temperature in Kelvin [1000..12000] to linear RGB radiance tint.
    static Mathematics::Vector3 BlackbodyColorKelvin(float32 kelvin);

    float32 TotalDensity() const;
    float32 SampleDensity(const Mathematics::Vector3& worldPos) const;
    Mathematics::Vector3 SampleAlbedo(const Mathematics::Vector3& worldPos) const;

    /// Ray-marches view ray [0, maxDistance] through the grid with single-scattering directional lighting.
    ParticleMediaRaymarchResult RaymarchMedia(const Mathematics::Vector3& rayOrigin,
                                              const Mathematics::Vector3& rayDir,
                                              float32 maxDistance,
                                              const Mathematics::Vector3& dirToLight,
                                              const Mathematics::Vector3& lightRadiance) const;

    const ParticleMediaParams& Params() const { return m_Params; }
    const std::vector<float32>& DensityVoxels() const { return m_Density; }
    const std::vector<Mathematics::Vector3>& WeightedAlbedoVoxels() const { return m_WeightedAlbedo; }

  private:
    size_t VoxelIndex(uint32 x, uint32 y, uint32 z) const;

    ParticleMediaParams m_Params{};
    std::vector<float32> m_Density;
    std::vector<Mathematics::Vector3> m_WeightedAlbedo;
};

} // namespace Rendering
} // namespace GameEngine
