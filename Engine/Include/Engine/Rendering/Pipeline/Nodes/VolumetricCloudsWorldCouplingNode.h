#pragma once

// Adapted from felixpy/tailfin (MIT License, Copyright (c) 2026 Felix Yang).

#include "Engine/Rendering/Pipeline/PipelineResourceNames.h"
#include "Engine/Rendering/Pipeline/RenderPipelineNodes.h"
#include "Rendering/Core/Handle.h"
#include "Rendering/Core/Pipeline/PipelineIdentifiers.h"
#include "Rendering/Core/Pipeline/PipelineTypes.h"

#include <cstdint>
#include <string>
#include <unordered_map>

namespace GameEngine::Rendering
{
class IDevice;
} // namespace GameEngine::Rendering

namespace GameEngine::Engine::Renderer::Pipeline::Nodes
{

/// Per-view RenderGraph node running the volumetric clouds world-coupling compute passes:
/// 1) `volumetric_clouds_shadow.shaderpkg` -> 2D R16_FLOAT overhead cloud transmittance map,
///    registered bindlessly and published to `ShadowMapRenderFeature` for directional sun
///    shadow attenuation on terrain/world surfaces;
/// 2) `volumetric_clouds_panorama.shaderpkg` -> RGBA16F upper-hemisphere equirectangular cloud
///    panorama published to `SkyEnvironmentSource::SetCloudPanorama` before IBL capture.
class VolumetricCloudsWorldCouplingNode final : public IRenderPipelineNode
{
  public:
    const char* GetTypeName() const override { return "VolumetricCloudsWorldCoupling"; }

    bool Initialize(std::string nodeId, std::string nodeJson, std::string* outError) override;
    void RequestPipelinesAhead(const ViewPipelinesAhead& ahead) override;
    void DeclareForView(ViewDeclare& d) override;

  private:
    bool EnsurePipelines(Rendering::IDevice& device);

    struct ViewBindlessShadow
    {
        Rendering::TextureHandle Physical{};
        uint32_t BindlessIndex = 0u;
    };

    std::string m_Id;
    std::string m_CloudParamsRef = Names::Res::CloudParams;
    std::string m_NearFieldRef = "CloudNearField";
    std::string m_NearLightRef = "CloudNearLight";
    std::string m_FarFieldRef = "CloudFarField";
    std::string m_FarLightRef = "CloudFarLight";

    uint32_t m_ShadowResolution = 256u;
    float m_ShadowExtentMeters = 4000.0f;
    float m_ShadowStrength = 1.0f;
    uint32_t m_PanoramaWidth = 256u;
    uint32_t m_PanoramaHeight = 64u;

    Rendering::IDevice* m_PipelineDevice = nullptr;
    Rendering::ComputePipelineId m_ShadowPipelineId{};
    Rendering::ComputePipelineId m_PanoramaPipelineId{};
    Rendering::DescriptorSetLayoutDesc m_ShadowSet0Layout{};
    Rendering::DescriptorSetLayoutDesc m_PanoramaSet0Layout{};
    bool m_PipelinesAttempted = false;
    bool m_PipelinesReady = false;

    std::unordered_map<Rendering::ViewId, ViewBindlessShadow> m_ShadowBindlessByView;
};

} // namespace GameEngine::Engine::Renderer::Pipeline::Nodes
