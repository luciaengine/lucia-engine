// SPDX-License-Identifier: MIT

#include "VolumetricFog/EpipolarLightShaftsRuntime.h"

#include <algorithm>
#include <cmath>

namespace GameEngine::VolumetricFog
{
namespace
{

std::uint32_t DivideRoundUp(std::uint32_t value, std::uint32_t divisor) noexcept
{
    if (value == 0u || divisor == 0u)
        return 1u;
    return (value + divisor - 1u) / divisor;
}

std::uint32_t NextPowerOfTwo(std::uint32_t value) noexcept
{
    if (value <= 1u)
        return 1u;
    std::uint32_t pow2 = 1u;
    while (pow2 < value && pow2 < (1u << 30u))
        pow2 <<= 1u;
    return pow2;
}

float ComputeSafeCosViewLight(const Mathematics::Vector3& lightDir, const Mathematics::Vector3& viewForward) noexcept
{
    const float lLenSq = lightDir.LengthSquared();
    const float vLenSq = viewForward.LengthSquared();
    if (!std::isfinite(lLenSq) || !std::isfinite(vLenSq) || lLenSq <= 1.0e-12f || vLenSq <= 1.0e-12f)
        return 1.0f;
    const Mathematics::Vector3 lUnit = lightDir / std::sqrt(lLenSq);
    const Mathematics::Vector3 vUnit = viewForward / std::sqrt(vLenSq);
    return std::clamp(Mathematics::Vector3::Dot(lUnit, vUnit), -1.0f, 1.0f);
}

} // namespace

std::uint32_t EpipolarLightShaftsRuntime::ComputeTreeLevelCount(std::uint32_t samplesPerSlice) noexcept
{
    std::uint32_t size = NextPowerOfTwo(std::max(1u, samplesPerSlice));
    std::uint32_t levels = 1u;
    while (size > 1u)
    {
        size >>= 1u;
        ++levels;
    }
    return levels;
}

std::uint32_t EpipolarLightShaftsRuntime::ComputeTotalPyramidNodes(std::uint32_t samplesPerSlice) noexcept
{
    const std::uint32_t leafCount = NextPowerOfTwo(std::max(1u, samplesPerSlice));
    return (leafCount * 2u) - 1u;
}

EpipolarFrameParams EpipolarLightShaftsRuntime::BuildFrameParams(
    const EpipolarLightShaftConfig& config,
    const Mathematics::Matrix4x4& viewProjection,
    const Mathematics::Vector3& viewForward) const
{
    const EpipolarLightShaftConfig safeConfig = SanitizeConfig(config);
    const EpipolarLightProjection projection = ProjectDirectionalLightToScreen(safeConfig.lightDirection, viewProjection);
    const float cosViewLight = ComputeSafeCosViewLight(safeConfig.lightDirection, viewForward);
    return BuildFrameParams(safeConfig, projection, cosViewLight);
}

EpipolarFrameParams EpipolarLightShaftsRuntime::BuildFrameParams(
    const EpipolarLightShaftConfig& config,
    const EpipolarLightProjection& projection,
    float cosViewLight) const
{
    EpipolarFrameParams out{};
    out.config = SanitizeConfig(config);
    out.projection = projection;

    const float safeCos = std::isfinite(cosViewLight) ? std::clamp(cosViewLight, -1.0f, 1.0f) : 1.0f;
    out.phaseValue = EvaluateHenyeyGreenstein(safeCos, out.config.anisotropy);
    out.treeLevelCount = ComputeTreeLevelCount(out.config.maxSamplesPerSlice);
    out.totalPyramidNodes = ComputeTotalPyramidNodes(out.config.maxSamplesPerSlice);

    out.active = out.projection.valid
        && out.config.lightIntensity > 0.0f
        && out.config.scatteringStrength > 0.0f
        && out.config.screenWidth > 0u
        && out.config.screenHeight > 0u;

    EpipolarGpuParams& gpu = out.gpuParams;
    gpu.lightScreen = Mathematics::Vector4(
        std::isfinite(out.projection.lightUv.x) ? out.projection.lightUv.x : 0.5f,
        std::isfinite(out.projection.lightUv.y) ? out.projection.lightUv.y : 0.5f,
        out.projection.behindSign >= 0.0f ? 1.0f : -1.0f,
        out.projection.lightOnScreen ? 1.0f : 0.0f);
    gpu.lightColorInt = Mathematics::Vector4(
        out.config.lightColor.x,
        out.config.lightColor.y,
        out.config.lightColor.z,
        out.config.lightIntensity);
    gpu.shaftParams = Mathematics::Vector4(
        out.config.maxRayDistance,
        out.config.extinction,
        out.config.scatteringStrength,
        out.config.anisotropy);
    gpu.filterParams = Mathematics::Vector4(
        out.config.shadowBias,
        out.config.depthBreakThreshold,
        out.config.bilateralSigmaDepth,
        out.phaseValue);
    gpu.dims = {
        out.config.sliceCount,
        out.config.maxSamplesPerSlice,
        out.config.screenWidth,
        out.config.screenHeight,
    };
    gpu.treeParams = { 0u, 0u, 0u, NextPowerOfTwo(std::max(1u, out.config.maxSamplesPerSlice)) };
    gpu.dispatch = {
        static_cast<std::uint32_t>(EpipolarDispatchStage::BuildSlices),
        std::min(out.config.skipTreeMinLevel, out.treeLevelCount > 0u ? out.treeLevelCount - 1u : 0u),
        out.treeLevelCount,
        out.config.enableMinMaxSkipTree ? 1u : 0u,
    };

    return out;
}

EpipolarDispatchGroups EpipolarLightShaftsRuntime::ComputeDispatchGroups(
    const EpipolarLightShaftConfig& config,
    EpipolarDispatchStage stage,
    std::uint32_t levelOutputSize) noexcept
{
    const EpipolarLightShaftConfig safeConfig = SanitizeConfig(config);
    EpipolarDispatchGroups groups{};

    switch (stage)
    {
    case EpipolarDispatchStage::BuildSlices:
    case EpipolarDispatchStage::RaymarchSlices:
        groups.x = DivideRoundUp(safeConfig.sliceCount, kEpipolarWorkgroupSizeX);
        groups.y = 1u;
        groups.z = 1u;
        break;
    case EpipolarDispatchStage::ReducePyramidLevel:
    {
        const std::uint32_t nodesPerSlice = levelOutputSize > 0u
            ? levelOutputSize
            : NextPowerOfTwo(std::max(1u, safeConfig.maxSamplesPerSlice));
        groups.x = DivideRoundUp(nodesPerSlice, kEpipolarWorkgroupSizeX);
        groups.y = std::max(1u, safeConfig.sliceCount);
        groups.z = 1u;
        break;
    }
    case EpipolarDispatchStage::BilateralUpsample:
        groups.x = DivideRoundUp(safeConfig.screenWidth, kEpipolarWorkgroupSizeX);
        groups.y = std::max(1u, safeConfig.screenHeight);
        groups.z = 1u;
        break;
    }

    return groups;
}

} // namespace GameEngine::VolumetricFog
