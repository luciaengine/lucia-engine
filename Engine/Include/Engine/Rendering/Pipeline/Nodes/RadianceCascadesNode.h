#pragma once

#include "Engine/Rendering/Pipeline/RenderPipelineNodes.h"
#include "Engine/Rendering/RadianceCascades.h"
#include "Rendering/Core/Device.h"
#include "Rendering/Core/Pipeline/PipelineIdentifiers.h"
#include "Rendering/Materials/Shader/ShaderMeta.h"

#include <array>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <string>

namespace GameEngine::Engine::Renderer::Pipeline::Nodes
{

/// Screen-space Radiance Cascades global illumination node.
/// Traces geometric interval cascades into a constant-size RGBA16F atlas, merges coarse-to-fine
/// using bilinear probe interpolation and angular child averaging, then resolves cascade 0 into
/// full-resolution indirect irradiance. Gracefully passes through when disabled or when shader
/// packages are unavailable.
class RadianceCascadesNode final : public IRenderPipelineNode
{
  public:
    const char* GetTypeName() const override { return "RadianceCascades"; }

    bool Initialize(std::string nodeId, std::string nodeJson, std::string* outError) override;
    void Declare(RenderPipelineInstance& instance, const PipelineDeclareContext& ctx) override;
    void DeclareForView(ViewDeclare& d) override;
    void RequestPipelinesAhead(const ViewPipelinesAhead& ahead) override;

    const RadianceCascadesConfig& GetConfig() const { return m_Config; }
    bool IsEnabled() const { return m_Enabled; }
    bool AreShadersReady() const { return m_ShadersReady; }

  private:
    enum Program : size_t
    {
        Trace = 0,
        Merge = 1,
        ProgramCount = 2,
    };

    struct ComputeProgram
    {
        GameEngine::Rendering::ComputePipelineId Pipeline{};
        std::unique_ptr<GameEngine::Rendering::ShaderMeta> Meta;
        GameEngine::Rendering::DescriptorSetLayoutDesc Set0Layout{};
    };

    void ResetCachedResources();
    bool EnsureShaders(GameEngine::Rendering::IDevice* device);

    std::string m_Id;
    std::string m_DepthKey;
    std::string m_WorldPosKey = "View.WorldPosDepth";
    std::string m_WorldNormalKey = "View.WorldNormalRoughness";
    std::string m_SceneColorKey = "HDRSceneColor";
    std::string m_OutputKey = "IndirectGI";
    RadianceCascadesConfig m_Config{};
    bool m_Enabled = true;

    GameEngine::Rendering::IDevice* m_Device = nullptr;
    bool m_LoadAttempted = false;
    bool m_ShadersReady = false;
    std::array<ComputeProgram, ProgramCount> m_Programs{};
    GameEngine::Rendering::SamplerHandle m_PointSampler{};
};

} // namespace GameEngine::Engine::Renderer::Pipeline::Nodes
