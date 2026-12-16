#pragma once

#include "Engine/Rendering/IRenderFeature.h"
#include "Mathematics/Matrix4x4.h"
#include "Mathematics/Vector3.h"
#include "Mathematics/Vector4.h"
#include "Rendering/Core/Device.h"
#include "Rendering/Core/Pipeline/PipelineIdentifiers.h"
#include "Rendering/Core/RenderGraph/RGFrame.h"

#include <array>
#include <cstdint>
#include <memory>
#include <span>

namespace GameEngine::Rendering
{
struct ShaderMeta;
}

namespace GameEngine::Engine::Renderer
{

/// Local point or spot light entry consumed by froxel volumetric injection (48 bytes).
struct alignas(16) VolumetricFroxelLightGPU
{
    Mathematics::Vector4 PositionAndRange{0.0f, 0.0f, 0.0f, 10.0f};
    Mathematics::Vector4 ColorAndIntensity{1.0f, 1.0f, 1.0f, 1.0f};
    Mathematics::Vector4 DirectionAndCone{0.0f, -1.0f, 0.0f, -1.0f}; // w < -0.5 = point light
};
static_assert(sizeof(VolumetricFroxelLightGPU) == 48u, "VolumetricFroxelLightGPU must match std430");

struct VolumetricFroxelSettings
{
    uint32_t GridWidth = 160u;
    uint32_t GridHeight = 90u;
    uint32_t GridDepth = 64u;
    float NearPlane = 0.1f;
    float FarPlane = 200.0f;
    float BaseDensity = 0.015f;
    float BaseHeight = 0.0f;
    float HeightFalloff = 0.08f;
    float Anisotropy = 0.55f;
    float AerialPerspectiveDensity = 0.002f;
    Mathematics::Vector3 ScatterAlbedo{0.85f, 0.90f, 1.00f};
    Mathematics::Vector3 SunDirection{0.4f, 0.85f, 0.3f};
    Mathematics::Vector3 SunColor{1.0f, 0.96f, 0.90f};
    float SunIntensity = 2.0f;
};

struct VolumetricFroxelInputs
{
    Rendering::RenderGraph::RGTexture SceneColor{};
    Rendering::RenderGraph::RGTexture Depth{};
    Mathematics::Matrix4x4 InvViewProj{};
    Mathematics::Vector3 CameraPos{};
    Mathematics::Vector3 CameraForward{0.0f, 0.0f, -1.0f};
    uint32_t Width = 0u;
    uint32_t Height = 0u;
    std::span<const VolumetricFroxelLightGPU> Lights{};
    VolumetricFroxelSettings Settings{};
};

struct VolumetricFroxelOutputs
{
    Rendering::RenderGraph::RGTexture OutputColor{};
    Rendering::RenderGraph::RGTexture IntegratedGrid{};
};

/// 3-pass GPU froxel volumetric lighting + Beer-Lambert raymarch + aerial perspective composite.
class VolumetricFroxelLightingFeature final : public IRenderFeature
{
  public:
    VolumetricFroxelLightingFeature();
    ~VolumetricFroxelLightingFeature() override;

    void OnDeviceRebuilt(Rendering::IDevice* device) override;
    void RequestPipelinesAhead(Rendering::IDevice& device);

    VolumetricFroxelOutputs DeclarePasses(
        Rendering::RenderGraph::RGFrame& frame,
        Rendering::IDevice& device,
        const VolumetricFroxelInputs& inputs,
        Rendering::RenderGraph::RGTexture explicitOutput = {});

    bool IsReady() const { return m_ShadersReady; }

  private:
    enum Program : size_t
    {
        Inject = 0,
        Scatter = 1,
        Apply = 2,
        ProgramCount = 3,
    };

    struct ComputeProgram
    {
        Rendering::ComputePipelineId Pipeline{};
        std::unique_ptr<Rendering::ShaderMeta> Meta;
        Rendering::DescriptorSetLayoutDesc Set0Layout{};
    };

    bool EnsureResources(Rendering::IDevice& device);
    void ResetCachedResources();

    Rendering::IDevice* m_Device = nullptr;
    bool m_LoadAttempted = false;
    bool m_ShadersReady = false;
    std::array<ComputeProgram, ProgramCount> m_Programs{};
    Rendering::SamplerHandle m_LinearSampler{};
    Rendering::SamplerHandle m_PointSampler{};
};

} // namespace GameEngine::Engine::Renderer
