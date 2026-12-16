#pragma once

// Adapted from felixpy/tailfin (MIT License, Copyright (c) 2026 Felix Yang).

#include "Engine/Rendering/Pipeline/PipelineResourceNames.h"
#include "Engine/Rendering/Pipeline/RenderPipelineNodes.h"
#include "Mathematics/Vector3.h"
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

/// Uploads Tailfin's procedural noise & weather textures once per device and
/// maintains/bakes the two-cascade 3D cloud field and optical-path light caches
/// (`CloudNearField`, `CloudNearLight`, `CloudFarField`, `CloudFarLight`) on demand.
class VolumetricCloudsVolumeNode final : public IRenderPipelineNode
{
  public:
    ~VolumetricCloudsVolumeNode() override;

    const char* GetTypeName() const override { return "VolumetricCloudsVolume"; }

    bool Initialize(std::string nodeId, std::string nodeJson, std::string* outError) override;
    void RequestPipelinesAhead(const ViewPipelinesAhead& ahead) override;
    void DeclareForView(ViewDeclare& d) override;

  private:
    bool EnsurePipelines(Rendering::IDevice& device);
    bool EnsureStaticTextures(Rendering::IDevice& device);
    void ReleaseStaticTextures();

    struct ViewCascadeDirtyState
    {
        bool Initialized = false;
        float LastCoverage = -1.0f;
        float LastCloudBase = -1.0f;
        float LastCloudTop = -1.0f;
        float LastCloudScale = -1.0f;
        float LastOvercastMix = -1.0f;
        float LastStormDarkening = -1.0f;
        float LastSigmaProduct = -1.0f;
        Mathematics::Vector3 LastSunDir{0.0f, 0.0f, 0.0f};
        float LastNearX = 0.0f;
        float LastNearZ = 0.0f;
        float LastFarX = 0.0f;
        float LastFarZ = 0.0f;
    };

    std::string m_Id;
    std::string m_CloudParamsRef = Names::Res::CloudParams;
    std::string m_ShapeNoiseRef = "CloudShapeNoise";
    std::string m_DetailNoiseRef = "CloudDetailNoise";
    std::string m_WeatherMapRef = "CloudWeatherMap";
    std::string m_BlueNoiseRef = "CloudBlueNoise";
    std::string m_NearFieldRef = "CloudNearField";
    std::string m_NearLightRef = "CloudNearLight";
    std::string m_FarFieldRef = "CloudFarField";
    std::string m_FarLightRef = "CloudFarLight";

    Rendering::IDevice* m_PipelineDevice = nullptr;
    Rendering::ComputePipelineId m_FieldBakePipelineId{};
    Rendering::ComputePipelineId m_LightBakePipelineId{};
    Rendering::DescriptorSetLayoutDesc m_FieldBakeSet0Layout{};
    Rendering::DescriptorSetLayoutDesc m_LightBakeSet0Layout{};
    bool m_PipelinesAttempted = false;
    bool m_PipelinesReady = false;

    Rendering::IDevice* m_StaticDevice = nullptr;
    Rendering::TextureHandle m_ShapeNoiseTex{};
    Rendering::TextureHandle m_DetailNoiseTex{};
    Rendering::TextureHandle m_WeatherMapTex{};
    Rendering::TextureHandle m_BlueNoiseTex{};

    std::unordered_map<Rendering::ViewId, ViewCascadeDirtyState> m_DirtyByView;
};

} // namespace GameEngine::Engine::Renderer::Pipeline::Nodes
