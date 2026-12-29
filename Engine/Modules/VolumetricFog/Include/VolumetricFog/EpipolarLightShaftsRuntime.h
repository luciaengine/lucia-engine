// SPDX-License-Identifier: MIT

#pragma once

#include "VolumetricFog/EpipolarLightShafts.h"

#include "Mathematics/Matrix4x4.h"
#include "Mathematics/Vector3.h"
#include "Mathematics/Vector4.h"

#include <array>
#include <cstdint>
#include <type_traits>

namespace GameEngine::VolumetricFog
{

// Matches layout(local_size_x = 64, local_size_y = 1, local_size_z = 1) in epipolar_light_shafts.comp.
inline constexpr std::uint32_t kEpipolarWorkgroupSizeX = 64u;

// Compute dispatch stage values matching uParams.uDispatch.x in epipolar_light_shafts.comp.
enum class EpipolarDispatchStage : std::uint32_t
{
    BuildSlices        = 0u,
    ReducePyramidLevel = 1u,
    RaymarchSlices     = 2u,
    BilateralUpsample  = 3u,
};

struct EpipolarDispatchGroups
{
    std::uint32_t x = 1u;
    std::uint32_t y = 1u;
    std::uint32_t z = 1u;
};

// Exact std140 mirror of EpipolarParams UBO in Shaders/epipolar_light_shafts.comp (112 bytes).
struct alignas(16) EpipolarGpuParams
{
    Mathematics::Vector4 lightScreen{};   // xy = lightUv, z = behindSign (+1/-1), w = lightOnScreen (0/1)
    Mathematics::Vector4 lightColorInt{}; // rgb = lightColor, w = lightIntensity
    Mathematics::Vector4 shaftParams{};   // x = maxRayDistance, y = extinction, z = scatteringStrength, w = anisotropy
    Mathematics::Vector4 filterParams{};  // x = shadowBias, y = depthBreakThreshold, z = bilateralSigmaDepth, w = phaseValue
    std::array<std::uint32_t, 4> dims{};       // x = sliceCount, y = samplesPerSlice, z = screenWidth, w = screenHeight
    std::array<std::uint32_t, 4> treeParams{}; // x = levelIndex, y = levelInputOffset, z = levelOutputOffset, w = levelOutputSize
    std::array<std::uint32_t, 4> dispatch{};   // x = stage, y = skipTreeMinLevel, z = treeLevelCount, w = enableSkipTree
};

static_assert(std::is_standard_layout_v<EpipolarGpuParams>);
static_assert(sizeof(EpipolarGpuParams) == 112u);

// Prepared per-frame GPU dispatch parameters produced by EpipolarLightShaftsRuntime.
#if defined(_MSC_VER)
#pragma warning(push)
#pragma warning(disable : 4324) // EpipolarGpuParams is 16-byte aligned for std140 GPU upload
#endif
struct EpipolarFrameParams
{
    EpipolarLightShaftConfig config{};
    EpipolarLightProjection projection{};
    EpipolarGpuParams gpuParams{};
    std::uint32_t treeLevelCount = 0u;
    std::uint32_t totalPyramidNodes = 0u;
    float phaseValue = 0.0f;
    bool active = false;
};
#if defined(_MSC_VER)
#pragma warning(pop)
#endif

// Runtime parameter and dispatch builder wrapping EpipolarLightShafts for render-graph execution.
class EpipolarLightShaftsRuntime
{
public:
    static constexpr const char* GetShaderPackageName() noexcept { return "epipolar_light_shafts"; }

    // Builds sanitized per-frame GPU parameters by projecting config.lightDirection with viewProjection.
    [[nodiscard]] EpipolarFrameParams BuildFrameParams(
        const EpipolarLightShaftConfig& config,
        const Mathematics::Matrix4x4& viewProjection,
        const Mathematics::Vector3& viewForward = Mathematics::Vector3(0.0f, 0.0f, 1.0f)) const;

    // Builds sanitized per-frame GPU parameters from a precomputed light projection and view-light cosine.
    [[nodiscard]] EpipolarFrameParams BuildFrameParams(
        const EpipolarLightShaftConfig& config,
        const EpipolarLightProjection& projection,
        float cosViewLight = 1.0f) const;

    // Computes compute-shader workgroup dispatch counts for the requested epipolar stage.
    [[nodiscard]] static EpipolarDispatchGroups ComputeDispatchGroups(
        const EpipolarLightShaftConfig& config,
        EpipolarDispatchStage stage,
        std::uint32_t levelOutputSize = 0u) noexcept;

    // Returns the number of levels in the power-of-two 1D min/max shadow pyramid for a slice.
    [[nodiscard]] static std::uint32_t ComputeTreeLevelCount(std::uint32_t samplesPerSlice) noexcept;

    // Returns the total node count across all levels of a single slice's min/max shadow pyramid.
    [[nodiscard]] static std::uint32_t ComputeTotalPyramidNodes(std::uint32_t samplesPerSlice) noexcept;
};

} // namespace GameEngine::VolumetricFog
