#pragma once

#include "Mathematics/Vector2.h"
#include "Mathematics/Vector3.h"

#include <array>
#include <cstddef>
#include <cstdint>
#include <glm/glm.hpp>
#include <string>
#include <vector>

namespace GameEngine::Engine::Renderer
{

/// Dimensionality of a Radiance Cascades hierarchy.
/// In 2D, probe spacing doubles and angular ray count quadruples per cascade.
/// In 3D, probe spacing doubles and angular ray count octuples per cascade.
enum class RadianceCascadeDimension : uint8_t
{
    Dim2D = 2,
    Dim3D = 3,
};

/// Upper bounds protecting GPU atlas allocation and CPU reference math from overflow.
inline constexpr uint32_t kRadianceCascadesMaxLevels = 8u;
inline constexpr uint32_t kRadianceCascadesMinBaseRays2D = 4u;
inline constexpr uint32_t kRadianceCascadesMinBaseRays3D = 8u;
inline constexpr float kRadianceCascadesDefaultClamp = 16.0f;

/// Configuration for building a geometric Radiance Cascades hierarchy.
struct RadianceCascadesConfig
{
    RadianceCascadeDimension Dimension = RadianceCascadeDimension::Dim2D;
    uint32_t CascadeCount = 4u;
    uint32_t GridWidth = 64u;
    uint32_t GridHeight = 64u;
    uint32_t GridDepth = 1u;
    uint32_t BaseRayCount = 4u;          // 4 for 2D (quadruples per cascade), 8 for 3D (octuples per cascade)
    float BaseProbeSpacing = 1.0f;       // Spatial spacing of cascade 0 probes (pixels or world units)
    float BaseIntervalLength = 2.0f;     // Interval length Delta_0 covered by cascade 0
    float IntervalBranching = 4.0f;      // Geometric interval growth factor b (b=4 gives constant penumbra arc in 2D)
    float OverlapFraction = 0.0f;        // Optional conservative trace extension fraction >= 0
    float RayBias = 0.001f;              // Minimum ray offset avoiding self-intersection
    float RadianceClamp = kRadianceCascadesDefaultClamp;
    float GiIntensity = 1.0f;
    float DepthThickness = 0.35f;
    uint32_t RaySteps = 16u;
    bool UseBilinearFix = false;         // Trace directly toward upper neighbor probe positions when merging
    Mathematics::Vector3 SkyRadiance{0.10f, 0.14f, 0.24f};
};

/// Per-cascade geometry, angular resolution, and contiguous interval bounds.
struct RadianceCascadeInterval
{
    uint32_t CascadeIndex = 0u;
    uint32_t GridWidth = 0u;
    uint32_t GridHeight = 0u;
    uint32_t GridDepth = 0u;
    uint32_t RayCount = 0u;
    uint32_t RaySide2D = 0u;             // sqrt(RayCount) for 2D atlas packing
    float ProbeSpacing = 0.0f;
    float TStart = 0.0f;                 // Contiguous logical interval start (TStart[c+1] == TEnd[c])
    float TEnd = 0.0f;                   // Contiguous logical interval end
    float TraceTStart = 0.0f;            // Conservative trace start with optional overlap
    float TraceTEnd = 0.0f;              // Conservative trace end with optional overlap
    float AngularStepRadians = 0.0f;     // 2*pi / RayCount (2D) or sqrt(4*pi / RayCount) (3D)
    float SolidAngle = 0.0f;             // 2*pi / RayCount (2D) or 4*pi / RayCount (3D)
};

/// Uniform buffer layout matching std140 RadianceCascadesParamsBlock in GLSL shaders (224 bytes).
struct alignas(16) RadianceCascadesParamsGPU
{
    glm::mat4 ViewProj{1.0f};
    glm::mat4 InvViewProj{1.0f};
    glm::vec4 CameraPosAndBaseSpacing{0.0f}; // xyz = cameraPos, w = baseProbeSpacing
    glm::vec4 SkyRadianceAndMaxDist{0.0f};   // xyz = skyRadiance, w = maxTraceDistance
    glm::vec4 IntervalParams{0.0f};          // x = baseIntervalLength, y = intervalBranching, z = overlap, w = rayBias
    glm::uvec4 ScreenAndCascades{0u};        // xy = screenSize, z = cascadeCount, w = baseRayCount
    glm::vec4 TraceFlags{0.0f};              // x = raySteps, y = depthThickness, z = useDepth, w = is3D
    glm::vec4 ColorParams{0.0f};             // x = radianceClamp, y = giIntensity, z = frameIndex, w = pad
};
static_assert(sizeof(RadianceCascadesParamsGPU) == 224u,
              "RadianceCascadesParamsGPU must stay 224 bytes for GLSL std140 parity");

/// Per-dispatch push constants matching GLSL PushConstants block byte-for-byte (48 bytes).
struct RadianceCascadesPushConstantsGPU
{
    uint32_t CascadeIndex = 0u;
    uint32_t CascadeCount = 0u;
    uint32_t ProbeGridX = 0u;
    uint32_t ProbeGridY = 0u;
    uint32_t RaysPerProbe = 0u;
    uint32_t UpperProbeGridX = 0u;
    uint32_t UpperProbeGridY = 0u;
    uint32_t UpperRaysPerProbe = 0u;     // 0 selects cascade-0 angular resolve/upsample mode
    float TStart = 0.0f;
    float TEnd = 0.0f;
    float ProbeSpacing = 1.0f;
    uint32_t AtlasWidth = 0u;
};
static_assert(sizeof(RadianceCascadesPushConstantsGPU) == 48u,
              "RadianceCascadesPushConstantsGPU must stay 48 bytes for GLSL push_constant parity");

/// Radiance interval sample storing accumulated radiance and remaining transmittance in [0, 1].
/// Transmittance == 1 indicates an open miss; Transmittance == 0 indicates full occlusion.
struct RadianceIntervalSample
{
    Mathematics::Vector3 Radiance{0.0f, 0.0f, 0.0f};
    float Transmittance = 1.0f;
};

/// Clamped bilinear interpolation neighborhood (4 probes, weights summing to 1).
struct BilinearProbeWeights2D
{
    std::array<uint32_t, 4> ProbeX{};
    std::array<uint32_t, 4> ProbeY{};
    std::array<float, 4> Weights{};
};

/// Clamped trilinear interpolation neighborhood (8 probes, weights summing to 1).
struct TrilinearProbeWeights3D
{
    std::array<uint32_t, 8> ProbeX{};
    std::array<uint32_t, 8> ProbeY{};
    std::array<uint32_t, 8> ProbeZ{};
    std::array<float, 8> Weights{};
};

/// Analytic 2D circle occluder/emitter for CPU reference validation.
struct AnalyticCircleOccluder2D
{
    Mathematics::Vector2 Center{};
    float Radius = 1.0f;
    Mathematics::Vector3 Emission{0.0f, 0.0f, 0.0f};
    float Opacity = 1.0f;                // 1 = opaque, < 1 = semi-transparent
};

/// Analytic 2D scene containing uniform sky radiance and circle occluders.
struct AnalyticScene2D
{
    Mathematics::Vector3 SkyRadiance{0.0f, 0.0f, 0.0f};
    std::vector<AnalyticCircleOccluder2D> Occluders;
};

/// Analytic 3D sphere occluder/emitter for CPU reference validation.
struct AnalyticSphereOccluder3D
{
    Mathematics::Vector3 Center{};
    float Radius = 1.0f;
    Mathematics::Vector3 Emission{0.0f, 0.0f, 0.0f};
    float Opacity = 1.0f;
};

/// Analytic 3D scene containing uniform sky radiance and sphere occluders.
struct AnalyticScene3D
{
    Mathematics::Vector3 SkyRadiance{0.0f, 0.0f, 0.0f};
    std::vector<AnalyticSphereOccluder3D> Occluders;
};

/// Per-cascade storage for the 2D CPU reference solver.
struct RadianceCascadeLevel2D
{
    RadianceCascadeInterval Interval{};
    std::vector<RadianceIntervalSample> Samples; // Index: (y * GridWidth + x) * RayCount + rayIdx
};

/// Complete solved 2D cascade hierarchy returned by SolveRadianceCascades2D.
struct RadianceCascadeGrid2D
{
    RadianceCascadesConfig Config{};
    std::vector<RadianceCascadeLevel2D> Levels;  // Levels[0] holds fully merged radiance field
};

/// Diagnostics reported by the CPU reference solver.
struct RadianceCascadesDiagnostics
{
    uint32_t CascadeCount = 0u;
    uint32_t TotalSamples = 0u;
    uint32_t NonFiniteSanitized = 0u;
    float MaxRadiance = 0.0f;
    float TotalCoveredDistance = 0.0f;
};

/// Returns angular branching factor per cascade: 4 for 2D, 8 for 3D.
uint32_t GetCascadeAngularBranching(RadianceCascadeDimension dimension);

/// Validates configuration parameters and returns a clear error string on failure.
bool ValidateRadianceCascadesConfig(const RadianceCascadesConfig& config, std::string* outError = nullptr);

/// Computes a contiguous geometric cascade interval schedule with optional conservative trace overlap.
std::vector<RadianceCascadeInterval> BuildCascadeSchedule(const RadianceCascadesConfig& config);

/// Computes constant-size 2D atlas dimensions shared by all cascades.
bool ComputeCascadeAtlasDimensions2D(uint32_t screenWidth, uint32_t screenHeight, uint32_t cascadeCount,
                                     float baseProbeSpacing, uint32_t& outAtlasWidth, uint32_t& outAtlasHeight);

/// Fills GPU std140 uniform parameters from a configuration and view matrices.
RadianceCascadesParamsGPU BuildRadianceCascadesGpuParams(const RadianceCascadesConfig& config,
                                                         uint32_t screenWidth, uint32_t screenHeight,
                                                         const glm::mat4& viewProj, const glm::mat4& invViewProj,
                                                         const Mathematics::Vector3& cameraPos, bool useDepth,
                                                         uint32_t frameIndex);

/// Fills per-cascade push constants for trace, merge, or cascade-0 resolve dispatches.
RadianceCascadesPushConstantsGPU BuildCascadePushConstants(const RadianceCascadeInterval& current,
                                                           const RadianceCascadeInterval* upper,
                                                           uint32_t cascadeCount, uint32_t atlasWidth);

/// Replaces NaN/Inf components, clamps radiance to [0, radianceClamp], and clamps transmittance to [0, 1].
RadianceIntervalSample SanitizeRadianceInterval(const RadianceIntervalSample& sample, float radianceClamp,
                                                uint32_t* outSanitizedCount = nullptr);

/// Merges a near interval with a far interval using front-to-back radiance/transmittance compositing:
///   L = L_near + T_near * L_far,   T = T_near * T_far
RadianceIntervalSample MergeRadianceInterval(const RadianceIntervalSample& nearSample,
                                             const RadianceIntervalSample& farSample,
                                             float radianceClamp = kRadianceCascadesDefaultClamp,
                                             uint32_t* outSanitizedCount = nullptr);

/// Computes unit 2D probe ray direction at the stratified midpoint of sector rayIndex.
/// Because RayCount quadruples per cascade, children 4*i+{0,1,2,3} nest symmetrically inside parent i.
Mathematics::Vector2 ComputeProbeDirection2D(uint32_t rayIndex, uint32_t rayCount);

/// Computes unit 3D probe ray direction using hierarchical equal-solid-angle subdivision.
/// Because RayCount octuples per cascade (4x azimuth * 2x cos-theta), children 8*i+{0..7} partition parent i.
Mathematics::Vector3 ComputeProbeDirection3D(uint32_t rayIndex, uint32_t rayCount, uint32_t baseRayCount = 8u);

/// Computes clamped 2D bilinear probe indices and normalized weights summing to 1.
BilinearProbeWeights2D ComputeBilinearWeights2D(const Mathematics::Vector2& localCoord, uint32_t gridWidth,
                                                uint32_t gridHeight);

/// Computes clamped 3D trilinear probe indices and normalized weights summing to 1.
TrilinearProbeWeights3D ComputeTrilinearWeights3D(const Mathematics::Vector3& localCoord, uint32_t gridWidth,
                                                  uint32_t gridHeight, uint32_t gridDepth);

/// Traces a single 2D interval [tStart, tEnd] analytically against circle occluders.
RadianceIntervalSample TraceAnalyticInterval2D(const AnalyticScene2D& scene, const Mathematics::Vector2& origin,
                                               const Mathematics::Vector2& direction, float tStart, float tEnd,
                                               bool resolveSkyOnMiss, float radianceClamp = kRadianceCascadesDefaultClamp);

/// Traces a single 3D interval [tStart, tEnd] analytically against sphere occluders.
RadianceIntervalSample TraceAnalyticInterval3D(const AnalyticScene3D& scene, const Mathematics::Vector3& origin,
                                               const Mathematics::Vector3& direction, float tStart, float tEnd,
                                               bool resolveSkyOnMiss, float radianceClamp = kRadianceCascadesDefaultClamp);

/// Executes the full CPU reference 2D Radiance Cascades trace and coarse-to-fine bilinear merge.
RadianceCascadeGrid2D SolveRadianceCascades2D(const RadianceCascadesConfig& config, const AnalyticScene2D& scene,
                                              RadianceCascadesDiagnostics* outDiagnostics = nullptr);

/// Bilinearly interpolates cascade 0 at position and averages all angular directions into irradiance.
Mathematics::Vector3 SampleRadianceField2D(const RadianceCascadeGrid2D& grid, const Mathematics::Vector2& position);

/// Computes ground-truth 2D average incoming radiance by brute-force analytic ray sampling.
Mathematics::Vector3 IntegrateBruteForce2D(const AnalyticScene2D& scene, const Mathematics::Vector2& position,
                                           uint32_t rayCount, float maxDistance,
                                           float radianceClamp = kRadianceCascadesDefaultClamp);

} // namespace GameEngine::Engine::Renderer
