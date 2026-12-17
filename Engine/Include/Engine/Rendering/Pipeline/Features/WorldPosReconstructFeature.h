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

namespace GameEngine::Rendering
{
struct ShaderMeta;
}

namespace GameEngine::Engine::Renderer
{

/// Inputs required to reconstruct world-space G-buffer slices from forward depth & color.
struct WorldPosReconstructInputs
{
    Rendering::RenderGraph::RGTexture Depth{};
    Rendering::RenderGraph::RGTexture SceneColor{};
    Rendering::RenderGraph::RGTexture ViewNormalRoughness{};
    Rendering::RenderGraph::RGTexture SpecularWeight{};
    Mathematics::Matrix4x4 InvViewProj = Mathematics::Matrix4x4::Identity();
    Mathematics::Matrix4x4 InvView = Mathematics::Matrix4x4::Identity();
    Mathematics::Vector3 CameraPosRel{0.0f, 0.0f, 0.0f};
    uint32_t Width = 0u;
    uint32_t Height = 0u;
    bool WriteWorldPosDepth = true;
};

/// Shared 160-byte std140 UBO matching GLSL WorldPosDepthUnprojData in Includes/world_pos_depth.glsl.
struct WorldPosDepthUnprojGPU
{
    Mathematics::Matrix4x4 InvViewProj = Mathematics::Matrix4x4::Identity();
    Mathematics::Matrix4x4 PrevInvViewProj = Mathematics::Matrix4x4::Identity();
    Mathematics::Vector4 CameraPosAndFlags{0.0f, 0.0f, 0.0f, 0.0f};
    Mathematics::Vector4 PrevCameraPosAndFlags{0.0f, 0.0f, 0.0f, 0.0f};
};
static_assert(sizeof(WorldPosDepthUnprojGPU) == 160,
              "WorldPosDepthUnprojGPU must stay 160 bytes for GLSL std140 parity");

/// Reconstructed single-sample RGBA16F G-buffer textures for next-gen lighting passes.
struct WorldPosReconstructOutputs
{
    Rendering::RenderGraph::RGTexture WorldPosDepth{};
    Rendering::RenderGraph::RGTexture WorldNormalRoughness{};
    Rendering::RenderGraph::RGTexture AlbedoMetallic{};
};

/// Reconstructs world-space position/normal/albedo G-buffer slices and composites added
/// lighting onto Forward+ color while preserving sky/background pixels (`wd.w <= 0`).
class WorldPosReconstructFeature final : public IRenderFeature
{
  public:
    WorldPosReconstructFeature();
    ~WorldPosReconstructFeature() override;

    void OnDeviceRebuilt(Rendering::IDevice* device) override;
    void RequestPipelinesAhead(Rendering::IDevice& device);

    WorldPosReconstructOutputs DeclareReconstructPasses(
        Rendering::RenderGraph::RGFrame& frame,
        Rendering::IDevice& device,
        const WorldPosReconstructInputs& inputs,
        Rendering::RenderGraph::RGTexture explicitWorldPosOut = {},
        Rendering::RenderGraph::RGTexture explicitNormalOut = {},
        Rendering::RenderGraph::RGTexture explicitAlbedoOut = {});

    Rendering::RenderGraph::RGTexture DeclareCompositePass(
        Rendering::RenderGraph::RGFrame& frame,
        Rendering::IDevice& device,
        Rendering::RenderGraph::RGTexture baseColor,
        Rendering::RenderGraph::RGTexture addedRadiance,
        Rendering::RenderGraph::RGTexture worldPosDepth,
        uint32_t width,
        uint32_t height,
        float baseWeight = 1.0f,
        float addWeight = 1.0f,
        Rendering::RenderGraph::RGTexture explicitOutput = {},
        bool isDepthMask = false);

    bool IsReady() const { return m_ShadersReady; }

  private:
    enum Program : size_t
    {
        Reconstruct = 0,
        Composite = 1,
        ProgramCount = 2,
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
    Rendering::SamplerHandle m_PointSampler{};
};

} // namespace GameEngine::Engine::Renderer
