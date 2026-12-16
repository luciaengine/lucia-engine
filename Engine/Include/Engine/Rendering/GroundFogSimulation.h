#pragma once

#include "Mathematics/Matrix4x4.h"
#include "Mathematics/Vector2.h"
#include "Mathematics/Vector3.h"
#include "Mathematics/Vector4.h"
#include "Rendering/Core/Device.h"
#include "Rendering/Core/RenderGraph/RGFrame.h"
#include "Types/Types.h"

#include <cstddef>
#include <cstdint>
#include <span>

namespace GameEngine::Engine::Renderer
{

enum class GroundFogForceType : uint32
{
    Wake = 0u,
    Obstacle = 1u,
    Emitter = 2u,
};

/// Single wake impulse, solid obstacle, or fog emitter matching ground_fog_sim.comp (48 bytes).
struct alignas(16) GroundFogForceGPU
{
    Mathematics::Vector4 posRadius{};    // x = worldX, y = worldZ, z = radius, w = falloffPower
    Mathematics::Vector4 velStrength{};  // xy = velocityXZ, z = strength, w = radialPush
    Mathematics::Vector4 flagsAndPad{};  // x = bits(GroundFogForceType)
};
static_assert(sizeof(GroundFogForceGPU) == 48, "GroundFogForceGPU must be 48 bytes");

/// Simulation uniform/storage block matching ground_fog_sim.comp (80 bytes).
struct alignas(16) GroundFogSimParamsGPU
{
    Mathematics::Vector4 gridOriginCellRes{}; // xy = minXZ, z = cellSize, w = gridRes
    Mathematics::Vector4 simTimings{};        // x = dt, y = gravity, z = damping, w = baseHeight
    Mathematics::Vector4 windAndRestore{};    // xy = ambientWindXZ, z = restorationRate, w = spongeCells
    Mathematics::Vector4 scrollAndCounts{};   // xy = prevScrollCells, z = forceCount, w = maxSpeed
    Mathematics::Vector4 extra{};             // x = maxHeight
};
static_assert(sizeof(GroundFogSimParamsGPU) == 80, "GroundFogSimParamsGPU must be 80 bytes");

/// Ray-march parameter block matching ground_fog_march.comp (144 bytes).
struct alignas(16) GroundFogMarchParamsGPU
{
    Mathematics::Matrix4x4 invViewProj = Mathematics::Matrix4x4::Identity();
    Mathematics::Vector4 camPosAndGroundY{};   // xyz = camWorldPos, w = groundBaseY
    Mathematics::Vector4 gridOriginCellRes{};  // xy = minXZ, z = cellSize, w = gridRes
    Mathematics::Vector4 sunDirAndPhaseG{};    // xyz = sunDir, w = HG g
    Mathematics::Vector4 fogColorAndExt{};     // rgb = ambientColor, w = extinction
    Mathematics::Vector4 sunColorAndMaxDist{}; // rgb = sunColor, w = maxDist
};
static_assert(sizeof(GroundFogMarchParamsGPU) == 144, "GroundFogMarchParamsGPU must be 144 bytes");

/// Spatial bilateral filter parameters matching ground_fog_filter.comp (16 bytes).
struct alignas(16) GroundFogFilterParamsGPU
{
    Mathematics::Vector4 params{0.02f, 1.0f, 0.0f, 0.0f}; // x = depthSigma, y = spatialSigma
};
static_assert(sizeof(GroundFogFilterParamsGPU) == 16, "GroundFogFilterParamsGPU must be 16 bytes");

/// Snapped world-space grid window and scroll delta across camera motion.
struct GroundFogWindow
{
    Mathematics::Vector2 minXZ{};
    Mathematics::Vector2 scrollCells{};
};

GroundFogWindow ComputeGroundFogWindow(
    const Mathematics::Vector2& focusXZ,
    float cellSize,
    uint32 gridRes,
    const Mathematics::Vector2& prevMinXZ,
    bool hasPrevWindow);

GroundFogForceGPU MakeGroundFogWake(const Mathematics::Vector2& posXZ, float radius,
                                    const Mathematics::Vector2& velXZ, float strength,
                                    float radialPush = 0.0f);
GroundFogForceGPU MakeGroundFogObstacle(const Mathematics::Vector2& posXZ, float radius);
GroundFogForceGPU MakeGroundFogEmitter(const Mathematics::Vector2& posXZ, float radius, float rate);

/// RenderGraph pass suite driving interactive 2D shallow ground fog simulation, ray marching, and filtering.
class GroundFogSimulationPass final
{
public:
    ~GroundFogSimulationPass();

    bool Initialize(Rendering::IDevice& device);
    void Shutdown();
    bool IsInitialized() const { return m_Initialized; }

    bool DeclareStep(Rendering::RenderGraph::RGFrame& frame,
                     Rendering::RenderGraph::RGBuffer prevGrid,
                     Rendering::RenderGraph::RGBuffer nextGrid,
                     std::span<const GroundFogForceGPU> forces,
                     const GroundFogSimParamsGPU& params);

    bool DeclareMarch(Rendering::RenderGraph::RGFrame& frame,
                      Rendering::RenderGraph::RGBuffer fogGrid,
                      Rendering::RenderGraph::RGTexture depthTex,
                      const GroundFogMarchParamsGPU& params,
                      uint32 outWidth,
                      uint32 outHeight,
                      Rendering::RenderGraph::RGTexture outFog);

    bool DeclareFilter(Rendering::RenderGraph::RGFrame& frame,
                       Rendering::RenderGraph::RGTexture rawFogTex,
                       Rendering::RenderGraph::RGTexture depthTex,
                       const GroundFogFilterParamsGPU& params,
                       uint32 outWidth,
                       uint32 outHeight,
                       Rendering::RenderGraph::RGTexture outFilteredFog);

private:
    Rendering::IDevice* m_Device = nullptr;
    Rendering::SamplerHandle m_LinearSampler{};
    Rendering::DescriptorSetLayoutDesc m_SimLayout{};
    Rendering::DescriptorSetLayoutDesc m_MarchLayout{};
    Rendering::DescriptorSetLayoutDesc m_FilterLayout{};
    Rendering::ComputePipelineId m_SimPipe{};
    Rendering::ComputePipelineId m_MarchPipe{};
    Rendering::ComputePipelineId m_FilterPipe{};
    bool m_Initialized = false;
};

} // namespace GameEngine::Engine::Renderer
