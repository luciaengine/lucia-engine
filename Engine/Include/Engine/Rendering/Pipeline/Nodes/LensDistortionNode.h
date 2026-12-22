#pragma once

#include "Engine/Rendering/Pipeline/RenderPipelineNodes.h"
#include "Rendering/Camera/CameraOptics.h"
#include "Rendering/Core/Device.h"
#include "Rendering/Core/Pipeline/PipelineIdentifiers.h"

#include <string>

namespace GameEngine::Engine::Renderer::Pipeline::Nodes
{

// Per-view OpenCV Brown-Conrady optical lens distortion and fisheye post-process pass.
// Loads Shaders/lens_distortion.shaderpkg across Vulkan, Metal, and WebGPU
// and stitches through at zero cost whenever distortion and fisheye are disabled.
class LensDistortionNode final : public IRenderPipelineNode
{
  public:
    ~LensDistortionNode() override;
    const char* GetTypeName() const override { return "LensDistortion"; }
    bool IsViewColorPostEffect() const override { return true; }

    bool Initialize(std::string nodeId, std::string nodeJson, std::string* outError) override;
    void Declare(RenderPipelineInstance& instance, const PipelineDeclareContext& ctx) override;
    void DeclareForView(ViewDeclare& d) override;
    void RequestPipelinesAhead(const ViewPipelinesAhead& ahead) override;

    void SetOverrideParams(const Rendering::LensDistortionParams& params) { m_Params = params; }
    const Rendering::LensDistortionParams& GetParams() const { return m_Params; }
    bool HasLoadedPipeline() const { return m_Pipeline.IsValid(); }

  private:
    void EnsureResources(Rendering::IDevice* device);

    std::string m_Id;
    std::string m_InputKey = "LDRPost";
    std::string m_OutputKey = "View.Resolve";
    Rendering::LensDistortionParams m_Params{};
    float m_DefaultTanHalfFovY = 0.57735027f; // tan(30 deg) for 60 deg VFOV
    bool m_LoadAttempted = false;
    Rendering::IDevice* m_Device = nullptr;
    Rendering::GraphicsPipelineId m_Pipeline{};
    Rendering::DescriptorSetDesc m_Set0{.debugName = "LensDistortion.Set0", .transient = true};
    Rendering::SamplerHandle m_Sampler{};
};

} // namespace GameEngine::Engine::Renderer::Pipeline::Nodes
