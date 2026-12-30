#include "Engine/Rendering/Pipeline/Nodes/RainStreaksNode.h"

#include "Engine/Rendering/IEnvironmentSource.h"
#include "Engine/Rendering/ImageBasedLightingFeature.h"
#include "Engine/Rendering/Pipeline/RenderPipeline.h"
#include "Engine/Rendering/Pipeline/ViewExposureHistory.h"
#include "Engine/Rendering/PostProcessSettings.h"
#include "Engine/Rendering/RenderServices.h"
#include "Engine/Rendering/RainWaterGrid.h"
#include "Engine/Rendering/SnowFieldFeature.h"
#include "Engine/Rendering/TextureService.h"
#include "Engine/Rendering/WeatherContactField.h"
#include "Logger/Logger.h"
#include "Mathematics/Interpolation.h"
#include "Mathematics/MatrixOps.h"
#include "Rendering/Camera/CameraTypes.h"
#include "Rendering/Core/CommandList.h"
#include "Rendering/Core/Device.h"
#include "Rendering/Core/Pipeline/PipelineDescTranslator.h"
#include "Rendering/Core/RenderGraph/RGFrame.h"
#include "Rendering/ShaderCache/ShaderPackageIO.h"

#include <algorithm>
#include <cmath>
#include <cstring>
#include <nlohmann/json.hpp>

namespace GameEngine::Engine::Renderer::Pipeline::Nodes
{
using namespace ::GameEngine::Rendering;

namespace
{
bool HasBlowingSnow(const WeatherWindGPU* weather, bool wind)
{
    if (!weather || weather->Snow.Cover.x * weather->Snow.Optics.w <= 0.012f)
        return false;
    const auto& releases = weather->Snow.Releases;
    return wind || std::any_of(releases.begin(), releases.end(), [](const auto& event) { return event.w > 0; });
}

struct RainStreakPushConstants
{
    float shaderAnimationTime = 0.0f;
    float frameDeltaTime = 1.0f / 60.0f;
    float rainIntensity = 0.0f;
    float rainSpeed = 14.0f;
    float fallHeight = 18.0f;
    float groundHeight = 0.0f;
    float dropDiameter = 0.0025f;
    float shutterSeconds = 0.016f;
    float opacity = 0.75f;
    float fadeDistance = 24.0f;
    int32_t cellMinX = 0;
    int32_t cellMinZ = 0;
    int32_t cellCountX = 25;
    int32_t cellCountZ = 25;
    float waterDropSize = 1.0f;
    float fallingRainSizeOffset = 0.0f;
    float dofFocusDistance = 10.0f;
    float dofApertureMeters = 0.0f;
    float dofMaxRadiusPx = 0.0f;
    float dofEnabled = 0.0f;
    float waterRippleSpeed = -1.0f;
    LensSnow::LandingTimes lensLandings{};
    float lensLifetime = LensSnow::Lifetime;
};
static_assert(sizeof(RainStreakPushConstants) == 96, "RainStreakPushConstants must match rain_streak_params.glsl");

struct WeatherParticlePushConstants
{
    uint32_t particleCount = 0u;
    uint32_t mode = 0u;
    float opacity = 0.85f;
    float dropScale = 1.0f;
    float shutterSeconds = 0.016f;
    float fadeDistance = 28.0f;
    float dofFocusDistance = 10.0f;
    float dofApertureMeters = 0.0f;
    float dofMaxRadiusPx = 0.0f;
    float dofEnabled = 0.0f;
    float pad0 = 0.0f;
    float pad1 = 0.0f;
    float pad2 = 0.0f;
    float pad3 = 0.0f;
    float pad4 = 0.0f;
    float pad5 = 0.0f;
};
static_assert(sizeof(WeatherParticlePushConstants) == 64, "WeatherParticlePushConstants must match weather_particles.vert");

struct SnowPowderPushConstants
{
    Mathematics::Vector4 gridCornerAge{};
    Mathematics::Vector4 gridSizeSteps{};
    Mathematics::Vector4 wind{};
};
static_assert(sizeof(SnowPowderPushConstants) == 48, "SnowPowderPushConstants must match snow_powder_cloud.frag");

bool HasNearCrystals(const WeatherWindGPU* weather)
{
    if (!weather)
        return false;
    const float depth = weather->Snow.Cover.x * weather->Snow.Optics.w;
    const float gain = weather->Snow.Cover.z * 0.55f + weather->Snow.Optics.y * 0.45f;
    return depth > 0.01f && gain > 0.01f;
}
} // namespace

bool RainStreaksNode::Initialize(std::string nodeId, std::string nodeJson, std::string* outError)
{
    m_Id = std::move(nodeId);
    m_InputRef = Names::Res::SceneColor;
    m_OutputRef = Names::View::Resolve;
    m_DepthRef = Names::View::DepthResolved;
    m_ViewParamsRef = Names::Res::ViewParams;
    m_LightBufferRef = Names::Res::LightBuffer;

    if (!nodeJson.empty())
    {
        try
        {
            const auto j = nlohmann::json::parse(nodeJson);
            if (j.is_object())
            {
                if (j.contains("input") && j["input"].is_string())
                    m_InputRef = j["input"].get<std::string>();
                if (j.contains("output") && j["output"].is_string())
                    m_OutputRef = j["output"].get<std::string>();
                if (j.contains("depth") && j["depth"].is_string())
                    m_DepthRef = j["depth"].get<std::string>();
                if (j.contains("viewParams") && j["viewParams"].is_string())
                    m_ViewParamsRef = j["viewParams"].get<std::string>();
                if (j.contains("lightBuffer") && j["lightBuffer"].is_string())
                    m_LightBufferRef = j["lightBuffer"].get<std::string>();
            }
        }
        catch (const std::exception& ex)
        {
            if (outError)
                *outError = std::string("RainStreaks node JSON parse failed: ") + ex.what();
            return false;
        }
    }
    return true;
}

void RainStreaksNode::Declare(RenderPipelineInstance& /*instance*/, const PipelineDeclareContext& ctx)
{
    m_DeltaTimeSeconds = ctx.DeltaTimeSeconds;
}

bool RainStreaksNode::EnsurePipeline(IDevice& device)
{
    if (m_PipelineDevice != &device)
    {
        m_PipelineDevice = &device;
        m_PipelineId = {};
        m_PipelineAttempted = false;
        m_PipelineReady = false;
        m_ParticlePipelineId = {};
        m_ParticlePipelineAttempted = false;
        m_ParticlePipelineReady = false;
        m_CrystalPipelineId = {};
        m_CrystalPipelineAttempted = false;
        m_CrystalPipelineReady = false;
        m_PowderPipelineId = {};
        m_PowderPipelineAttempted = false;
        m_PowderPipelineReady = false;
    }
    if (m_PipelineAttempted)
        return m_PipelineReady;
    m_PipelineAttempted = true;

    ShaderPackage pkg{};
    std::string err;
    if (!LoadShaderPkg("Shaders/rain_streaks.shaderpkg", device.PreferredShaderSource(), pkg, &err))
    {
        Logger::Log::Warning("RainStreaksNode: failed to load Shaders/rain_streaks.shaderpkg: {}", err);
        return false;
    }
    auto itVs = pkg.stageBytes.find("vs");
    auto itFs = pkg.stageBytes.find("fs");
    if (itVs == pkg.stageBytes.end() || itVs->second.empty() ||
        itFs == pkg.stageBytes.end() || itFs->second.empty())
        return false;

    constexpr uint32_t kVertFrag = kShaderStageVertex | kShaderStageFragment;
    m_Set0Layout = {};
    m_Set0Layout.bindings = {
        {0u, DescriptorType::CombinedImageSampler, 1u, kVertFrag},              // uSceneColor
        {1u, DescriptorType::CombinedImageSampler, 1u, kShaderStageFragment},   // uDepth
        {2u, DescriptorType::UniformBuffer, 1u, kVertFrag},                     // ViewParams
        {3u, DescriptorType::UniformBuffer, 1u, kVertFrag},                     // RainLights
        {4u, DescriptorType::StorageBuffer, 1u, kShaderStageFragment},          // LightBuffer
        {5u, DescriptorType::CombinedImageSampler, 1u, kShaderStageFragment},   // ge_irradianceCube
        {6u, DescriptorType::UniformBuffer, 1u, kShaderStageFragment},          // EnvData
        {7u, DescriptorType::StorageBuffer, 1u, kShaderStageFragment},          // ExposureHistory
        {8u, DescriptorType::StorageBuffer, 1u, kShaderStageVertex},            // RainWaterContacts
    };
    m_Set0Layout.bindings[8].storageReadOnly = true;
    m_Set0Layout.bindings[4].storageReadOnly = true;
    m_Set0Layout.bindings[7].storageReadOnly = true;
    m_Set0Layout.bindings[5].imageDim = 4; // samplerCube
    m_Set0Layout.bindings[0].imageFilterableFloat = true;
    m_Set0Layout.bindings[1].imageFilterableFloat = true;
    m_Set0Layout.bindings[5].imageFilterableFloat = true;
    m_Set0Layout.debugName = "RainStreaks.Set0";

    m_Set0Desc = {};
    m_Set0Desc.layout = m_Set0Layout;
    m_Set0Desc.transient = true;
    m_Set0Desc.debugName = "RainStreaks.Set0.DS";

    PipelineDesc pipe{};
    pipe.type = PipelineType::Graphics;
    pipe.vertexShader = itVs->second;
    pipe.pixelShader = itFs->second;
    pipe.descriptorSetLayouts.push_back(m_Set0Layout);
    pipe.rasterizationSamples = 1;
    pipe.EnableDepthTest(false);
    pipe.SetCullingMode(CullModeFlagBits::None);
    // Resolved drops and melting lens crystals replace a fraction of the background. Snow and
    // splashes output zero coverage and remain additive. Keep scene alpha.
    pipe.EnableBlending(true, BlendFactor::One, BlendFactor::OneMinusSrcAlpha);
    pipe.colorBlendState.attachments[0].srcAlphaBlendFactor = BlendFactor::Zero;
    pipe.colorBlendState.attachments[0].dstAlphaBlendFactor = BlendFactor::One;
    pipe.AddDynamicState(DynamicState::Viewport);
    pipe.AddDynamicState(DynamicState::Scissor);
    pipe.debugName = "RainStreaks_Pipe";

    m_PipelineId = PipelineDescTranslator::InternGraphics(device, pipe);
    m_PipelineReady = m_PipelineId.IsValid();
    return m_PipelineReady;
}

bool RainStreaksNode::EnsureParticlePipeline(IDevice& device)
{
    if (m_PipelineDevice != &device)
    {
        m_PipelineDevice = &device;
        m_PipelineId = {};
        m_PipelineAttempted = false;
        m_PipelineReady = false;
        m_ParticlePipelineId = {};
        m_ParticlePipelineAttempted = false;
        m_ParticlePipelineReady = false;
        m_CrystalPipelineId = {};
        m_CrystalPipelineAttempted = false;
        m_CrystalPipelineReady = false;
        m_PowderPipelineId = {};
        m_PowderPipelineAttempted = false;
        m_PowderPipelineReady = false;
    }
    if (m_ParticlePipelineAttempted)
        return m_ParticlePipelineReady;
    m_ParticlePipelineAttempted = true;

    ShaderPackage pkg{};
    std::string err;
    if (!LoadShaderPkg("Shaders/weather_particles.shaderpkg", device.PreferredShaderSource(), pkg, &err))
    {
        Logger::Log::Warning("RainStreaksNode: failed to load Shaders/weather_particles.shaderpkg: {}", err);
        return false;
    }
    auto itVs = pkg.stageBytes.find("vs");
    auto itFs = pkg.stageBytes.find("fs");
    if (itVs == pkg.stageBytes.end() || itVs->second.empty() ||
        itFs == pkg.stageBytes.end() || itFs->second.empty())
        return false;

    constexpr uint32_t kVertFrag = kShaderStageVertex | kShaderStageFragment;
    m_ParticleSet0Layout = {};
    m_ParticleSet0Layout.bindings = {
        {0u, DescriptorType::CombinedImageSampler, 1u, kVertFrag},              // uSceneColor
        {1u, DescriptorType::CombinedImageSampler, 1u, kShaderStageFragment},   // uDepth
        {2u, DescriptorType::UniformBuffer, 1u, kVertFrag},                     // ViewParams
        {3u, DescriptorType::UniformBuffer, 1u, kShaderStageFragment},          // RainLights
        {4u, DescriptorType::StorageBuffer, 1u, kShaderStageVertex},            // WeatherParticlesSSBO
        {5u, DescriptorType::CombinedImageSampler, 1u, kShaderStageFragment},   // ge_irradianceCube
        {6u, DescriptorType::UniformBuffer, 1u, kShaderStageFragment},          // EnvData
        {7u, DescriptorType::StorageBuffer, 1u, kShaderStageFragment},          // ExposureHistory
    };
    m_ParticleSet0Layout.bindings[4].storageReadOnly = true;
    m_ParticleSet0Layout.bindings[7].storageReadOnly = true;
    m_ParticleSet0Layout.bindings[5].imageDim = 4;
    m_ParticleSet0Layout.bindings[0].imageFilterableFloat = true;
    m_ParticleSet0Layout.bindings[1].imageFilterableFloat = true;
    m_ParticleSet0Layout.bindings[5].imageFilterableFloat = true;
    m_ParticleSet0Layout.debugName = "WeatherParticles.Set0";

    m_ParticleSet0Desc = {};
    m_ParticleSet0Desc.layout = m_ParticleSet0Layout;
    m_ParticleSet0Desc.transient = true;
    m_ParticleSet0Desc.debugName = "WeatherParticles.Set0.DS";

    PipelineDesc pipe{};
    pipe.type = PipelineType::Graphics;
    pipe.vertexShader = itVs->second;
    pipe.pixelShader = itFs->second;
    pipe.descriptorSetLayouts.push_back(m_ParticleSet0Layout);
    pipe.rasterizationSamples = 1;
    pipe.EnableDepthTest(false);
    pipe.SetCullingMode(CullModeFlagBits::None);
    pipe.EnableBlending(true, BlendFactor::One, BlendFactor::One);
    pipe.AddDynamicState(DynamicState::Viewport);
    pipe.AddDynamicState(DynamicState::Scissor);
    pipe.debugName = "WeatherParticles_Pipe";

    m_ParticlePipelineId = PipelineDescTranslator::InternGraphics(device, pipe);
    m_ParticlePipelineReady = m_ParticlePipelineId.IsValid();
    return m_ParticlePipelineReady;
}

bool RainStreaksNode::EnsureCrystalPipeline(IDevice& device)
{
    if (m_CrystalPipelineAttempted)
        return m_CrystalPipelineReady;
    m_CrystalPipelineAttempted = true;

    ShaderPackage pkg{};
    std::string err;
    if (!LoadShaderPkg("Shaders/snow_crystals.shaderpkg", device.PreferredShaderSource(), pkg, &err))
    {
        Logger::Log::Warning("RainStreaksNode: failed to load Shaders/snow_crystals.shaderpkg: {}", err);
        return false;
    }
    auto itVs = pkg.stageBytes.find("vs");
    auto itFs = pkg.stageBytes.find("fs");
    if (itVs == pkg.stageBytes.end() || itVs->second.empty() ||
        itFs == pkg.stageBytes.end() || itFs->second.empty())
        return false;

    constexpr uint32_t kVertFrag = kShaderStageVertex | kShaderStageFragment;
    m_CrystalSet0Layout = {};
    m_CrystalSet0Layout.bindings = {
        {1u, DescriptorType::CombinedImageSampler, 1u, kShaderStageFragment}, // uDepth
        {2u, DescriptorType::UniformBuffer, 1u, kVertFrag},                   // ViewParams
        {3u, DescriptorType::UniformBuffer, 1u, kVertFrag},                   // RainLights
        {5u, DescriptorType::CombinedImageSampler, 1u, kShaderStageFragment}, // ge_irradianceCube
        {6u, DescriptorType::UniformBuffer, 1u, kShaderStageFragment},        // EnvData
        {7u, DescriptorType::StorageBuffer, 1u, kShaderStageFragment},        // ExposureHistory
    };
    m_CrystalSet0Layout.bindings[5].storageReadOnly = true;
    m_CrystalSet0Layout.bindings[3].imageDim = 4; // samplerCube
    m_CrystalSet0Layout.bindings[0].imageFilterableFloat = true;
    m_CrystalSet0Layout.bindings[3].imageFilterableFloat = true;
    m_CrystalSet0Layout.debugName = "SnowCrystals.Set0";

    m_CrystalSet0Desc = {};
    m_CrystalSet0Desc.layout = m_CrystalSet0Layout;
    m_CrystalSet0Desc.transient = true;
    m_CrystalSet0Desc.debugName = "SnowCrystals.Set0.DS";

    PipelineDesc pipe{};
    pipe.type = PipelineType::Graphics;
    pipe.vertexShader = itVs->second;
    pipe.pixelShader = itFs->second;
    pipe.descriptorSetLayouts.push_back(m_CrystalSet0Layout);
    pipe.rasterizationSamples = 1;
    pipe.EnableDepthTest(false);
    pipe.SetCullingMode(CullModeFlagBits::None);
    pipe.EnableBlending(true, BlendFactor::One, BlendFactor::One);
    pipe.colorBlendState.attachments[0].srcAlphaBlendFactor = BlendFactor::Zero;
    pipe.colorBlendState.attachments[0].dstAlphaBlendFactor = BlendFactor::One;
    pipe.AddDynamicState(DynamicState::Viewport);
    pipe.AddDynamicState(DynamicState::Scissor);
    pipe.debugName = "SnowCrystals_Pipe";

    m_CrystalPipelineId = PipelineDescTranslator::InternGraphics(device, pipe);
    m_CrystalPipelineReady = m_CrystalPipelineId.IsValid();
    return m_CrystalPipelineReady;
}

bool RainStreaksNode::EnsurePowderPipeline(IDevice& device)
{
    if (m_PowderPipelineAttempted)
        return m_PowderPipelineReady;
    m_PowderPipelineAttempted = true;

    ShaderPackage pkg{};
    std::string err;
    if (!LoadShaderPkg("Shaders/snow_powder_cloud.shaderpkg", device.PreferredShaderSource(), pkg, &err))
    {
        Logger::Log::Warning("RainStreaksNode: failed to load Shaders/snow_powder_cloud.shaderpkg: {}", err);
        return false;
    }
    auto itVs = pkg.stageBytes.find("vs");
    auto itFs = pkg.stageBytes.find("fs");
    if (itVs == pkg.stageBytes.end() || itVs->second.empty() ||
        itFs == pkg.stageBytes.end() || itFs->second.empty())
        return false;

    m_PowderSet0Layout = {};
    m_PowderSet0Layout.bindings = {
        {0u, DescriptorType::CombinedImageSampler, 1u, kShaderStageFragment}, // uPowderVolume (3D)
        {1u, DescriptorType::CombinedImageSampler, 1u, kShaderStageFragment}, // uPowderBillows (3D)
        {2u, DescriptorType::CombinedImageSampler, 1u, kShaderStageFragment}, // uDepth (2D)
        {3u, DescriptorType::UniformBuffer, 1u, kShaderStageFragment},        // ViewParams
        {4u, DescriptorType::UniformBuffer, 1u, kShaderStageFragment},        // RainLights
        {5u, DescriptorType::CombinedImageSampler, 1u, kShaderStageFragment}, // ge_irradianceCube
        {6u, DescriptorType::UniformBuffer, 1u, kShaderStageFragment},        // EnvData
        {7u, DescriptorType::StorageBuffer, 1u, kShaderStageFragment},        // ExposureHistory
    };
    m_PowderSet0Layout.bindings[0].imageDim = 3;
    m_PowderSet0Layout.bindings[1].imageDim = 3;
    m_PowderSet0Layout.bindings[5].imageDim = 4;
    m_PowderSet0Layout.bindings[0].imageFilterableFloat = true;
    m_PowderSet0Layout.bindings[1].imageFilterableFloat = true;
    m_PowderSet0Layout.bindings[2].imageFilterableFloat = true;
    m_PowderSet0Layout.bindings[5].imageFilterableFloat = true;
    m_PowderSet0Layout.bindings[7].storageReadOnly = true;
    m_PowderSet0Layout.debugName = "SnowPowderCloud.Set0";

    m_PowderSet0Desc = {};
    m_PowderSet0Desc.layout = m_PowderSet0Layout;
    m_PowderSet0Desc.transient = true;
    m_PowderSet0Desc.debugName = "SnowPowderCloud.Set0.DS";

    PipelineDesc pipe{};
    pipe.type = PipelineType::Graphics;
    pipe.vertexShader = itVs->second;
    pipe.pixelShader = itFs->second;
    pipe.descriptorSetLayouts.push_back(m_PowderSet0Layout);
    pipe.rasterizationSamples = 1;
    pipe.EnableDepthTest(false);
    pipe.SetCullingMode(CullModeFlagBits::None);
    pipe.EnableBlending(true, BlendFactor::One, BlendFactor::OneMinusSrcAlpha);
    pipe.colorBlendState.attachments[0].srcAlphaBlendFactor = BlendFactor::Zero;
    pipe.colorBlendState.attachments[0].dstAlphaBlendFactor = BlendFactor::One;
    pipe.AddDynamicState(DynamicState::Viewport);
    pipe.AddDynamicState(DynamicState::Scissor);
    pipe.debugName = "SnowPowderCloud_Pipe";

    m_PowderPipelineId = PipelineDescTranslator::InternGraphics(device, pipe);
    m_PowderPipelineReady = m_PowderPipelineId.IsValid();
    return m_PowderPipelineReady;
}

void RainStreaksNode::RequestPipelinesAhead(const ViewPipelinesAhead& ahead)
{
    IDevice* device = ahead.Services.GetDevice();
    if (!device || ahead.View.worldPaused)
        return;
    const PostProcessSettings& pp =
        ahead.Services.GetEffectivePostProcessSettings(ahead.View.id, ahead.View.worldId);
    const auto* wc = ahead.Services.GetFeature<WeatherContactFeature>();
    const bool hasWeatherContacts = wc && wc->HasWorldData(ahead.View.worldId);
    const float streakRainIntensity = (pp.RainSettingsActive != 0) ? Math::Clamp01(pp.RainIntensity) : 0.0f;
    const auto* weather = ahead.Services.FindWorldWeatherWind(ahead.View.worldId);
    const bool drawSnow = weather && weather->Snow.Cover.y > 0.0f;
    const bool blowing = HasBlowingSnow(weather, ahead.Services.HasActiveWeatherWind(ahead.View.worldId));
    const bool kicked = weather && (weather->Snow.Kicks[0].x > 0 || weather->Snow.Kicks[1].x > 0);
    const bool drawCrystals = HasNearCrystals(weather);
    const auto* snowFeature = ahead.Services.GetFeature<SnowFieldFeature>();
    const bool drawPowder = snowFeature && snowFeature->IsPowderBusy(ahead.View.worldId);
    const bool drawStreaks = kicked || drawSnow || blowing || streakRainIntensity > 0.0f;
    if (!drawStreaks && !hasWeatherContacts && !drawCrystals && !drawPowder)
        return;
    if (const std::optional<PipelineFormatKey> key = ahead.SingleColorTargetKey(m_OutputRef))
    {
        if (drawStreaks && EnsurePipeline(*device))
            device->RequestGraphicsPipeline(m_PipelineId, *key);
        if (hasWeatherContacts && EnsureParticlePipeline(*device))
            device->RequestGraphicsPipeline(m_ParticlePipelineId, *key);
        if (drawCrystals && EnsureCrystalPipeline(*device))
            device->RequestGraphicsPipeline(m_CrystalPipelineId, *key);
        if (drawPowder && EnsurePowderPipeline(*device))
            device->RequestGraphicsPipeline(m_PowderPipelineId, *key);
    }
}

void RainStreaksNode::DeclareForView(ViewDeclare& d)
{
    auto& rs = d.Services;
    IDevice* device = rs.GetDevice();
    const RenderGraph::RGTexture inputTex = d.ResolveTexture(m_InputRef);
    const PostProcessSettings& pp = rs.GetEffectivePostProcessSettings(d.View.id, d.View.worldId);

    const CameraData* camera = rs.Views().FindCameraData(d.View.cameraId);
    WeatherContactFrameBuffers wcBuffers{};
    if (auto* wc = rs.GetFeature<WeatherContactFeature>(); wc && wc->HasWorldData(d.View.worldId))
    {
        // The streak pass owns rain impacts. Omit the independent random
        // depth splashes while retaining contact wetness and ledge drips.
        const auto depthTex = pp.RainSettingsActive ? RenderGraph::RGTexture{} : d.ResolveTexture(m_DepthRef);
        if (device && camera)
        {
            const Mathematics::Vector3 focus{camera->cameraPos.x, camera->cameraPos.y, camera->cameraPos.z};
            float rainIntensity = 0.0f;
            if (pp.RainSettingsActive != 0)
                rainIntensity = Math::Clamp01(pp.RainIntensity);
            else if (const auto* ww = rs.FindWorldWeatherWind(d.View.worldId); ww && ww->Climate.w > 0.5f)
                rainIntensity = Math::Clamp01(ww->Climate.x);
            const float dt = (m_DeltaTimeSeconds > 0.0001f && m_DeltaTimeSeconds < 0.25f)
                                 ? m_DeltaTimeSeconds
                                 : (1.0f / 60.0f);
            wc->DeclareFrame(d.Frame, *device, d.View.worldId, static_cast<uint32_t>(d.View.id), focus,
                             Mathematics::Inverse(camera->viewProj), depthTex, {}, rainIntensity, dt, &wcBuffers);
        }
    }

    auto passthrough = [&]()
    {
        if (inputTex.IsValid() && !m_OutputRef.empty() && m_OutputRef != m_InputRef)
            d.PublishTexture(m_OutputRef, inputTex);
    };

    const float streakRainIntensity = (pp.RainSettingsActive != 0) ? Math::Clamp01(pp.RainIntensity) : 0.0f;
    const auto* weather = rs.FindWorldWeatherWind(d.View.worldId);
    const float flakeLayers = weather ? weather->Snow.Cover.y : 0.0f;
    const uint32_t snowVertices = flakeLayers > 0.0f ? 36u * static_cast<uint32_t>(std::ceil(flakeLayers)) : 0u;
    const bool blowing = HasBlowingSnow(weather, rs.HasActiveWeatherWind(d.View.worldId));
    const bool kicked = weather && (weather->Snow.Kicks[0].x > 0 || weather->Snow.Kicks[1].x > 0);
    const float now = rs.GetShaderAnimationTimeSeconds();
    const auto key = static_cast<uint32_t>(d.View.id);
    auto* lens = m_LensSnow.Find(key);
    const float forwardY = camera ? camera->viewRel.GetGLM()[1][2] : 0.0f;
    if (!lens && snowVertices > 0 && forwardY > 0.42f)
        lens = &m_LensSnow.GetOrInsert(key);
    const bool drawLens = lens && lens->Advance(now, forwardY, flakeLayers);
    if (lens && !drawLens && snowVertices == 0)
        m_LensSnow.Erase(key);
    const bool drawStreaks = kicked || drawLens || snowVertices > 0 || blowing || streakRainIntensity > 0.0f;
    const bool drawParticles = (wcBuffers.hasDrips || wcBuffers.hasSplashes);
    const bool drawCrystals = HasNearCrystals(weather);
    SnowPowderRenderResources powderRes{};
    Mathematics::Vector3 powderWind{};
    if (device && camera && weather && weather->Snow.Cover.x * weather->Snow.Optics.w > 0.005f)
    {
        if (auto* snowFeature = rs.GetFeature<SnowFieldFeature>())
        {
            const uint32_t windCount = std::min<uint32_t>(
                static_cast<uint32_t>(std::max(0.0f, weather->Count[0])), kMaxWeatherWindVolumes);
            float bestSpeed = 0.0f;
            for (uint32_t wi = 0u; wi < windCount; ++wi)
            {
                const float vx = weather->Volumes[wi].VelocityWeight[0];
                const float vy = weather->Volumes[wi].VelocityWeight[1];
                const float vz = weather->Volumes[wi].VelocityWeight[2];
                const float spd = std::hypot(vx, vz);
                if (spd > bestSpeed)
                {
                    bestSpeed = spd;
                    powderWind = {vx, vy, vz};
                }
            }
            const auto lights = rs.GetWorldLights(d.View.worldId);
            Mathematics::Vector3 toSun{0.0f, 1.0f, 0.0f};
            for (const auto& light : lights)
            {
                if (light.type == Components::LightType::Directional && light.castsLight)
                {
                    toSun = {-light.directionWS[0], -light.directionWS[1], -light.directionWS[2]};
                    break;
                }
            }
            const float dtPowder = (m_DeltaTimeSeconds > 0.0001f && m_DeltaTimeSeconds < 0.25f)
                                       ? m_DeltaTimeSeconds
                                       : (1.0f / 60.0f);
            const Mathematics::Vector3 focus{camera->cameraPos.x, camera->cameraPos.y, camera->cameraPos.z};
            powderRes = snowFeature->DeclarePowderResources(
                d.Frame, rs, d.View.worldId, weather->Snow, focus, powderWind, toSun, 0.0f, dtPowder);
        }
    }
    const bool drawPowder = powderRes.Valid;
    if (!device || !inputTex.IsValid() || (!drawStreaks && !drawParticles && !drawCrystals && !drawPowder))
    {
        passthrough();
        return;
    }
    const bool streaksReady = drawStreaks && EnsurePipeline(*device);
    const bool particlesReady = drawParticles && EnsureParticlePipeline(*device);
    const bool crystalsReady = drawCrystals && EnsureCrystalPipeline(*device);
    const bool powderReady = drawPowder && EnsurePowderPipeline(*device);
    if (!streaksReady && !particlesReady && !crystalsReady && !powderReady)
    {
        passthrough();
        return;
    }

    const PipelineBufferBindingRG viewParams = d.ResolveBuffer(m_ViewParamsRef);
    const PipelineBufferBindingRG lightBuffer = d.ResolveBuffer(m_LightBufferRef);
    const RenderGraph::RGTexture depthTex = d.ResolveTexture(m_DepthRef);
    auto* ibl = rs.GetFeature<ImageBasedLightingFeature>();
    if (!ibl || !ibl->IsInitialized())
    {
        ibl = &rs.EnsureFeature<ImageBasedLightingFeature>();
        if (!ibl->IsInitialized())
            ibl->Initialize(device);
    }
    if (!viewParams.IsValid() || !lightBuffer.IsValid() || !depthTex.IsValid() || !camera ||
        !ibl || !ibl->IsInitialized())
    {
        passthrough();
        return;
    }

    const BufferHandle envDataBuf = ibl->UploadEnvData(device, d.View.worldId);
    const TextureHandle irradianceCube = ibl->GetIrradianceCube();
    const PipelineBufferBindingRG exposure = ResolveViewExposureHistory(d);
    if (!envDataBuf.IsValid() || !irradianceCube.IsValid() || !exposure.IsValid())
    {
        passthrough();
        return;
    }

    auto rainLightsUpload = d.Frame.AllocUpload<ForwardLightUBO>();
    if (!rainLightsUpload.Ptr)
    {
        passthrough();
        return;
    }
    {
        const auto lights = rs.GetWorldLights(d.View.worldId);
        ForwardLightUBO ubo{};
        ubo.uLightVP[0] = ubo.uLightVP[5] = ubo.uLightVP[10] = ubo.uLightVP[15] = 1.0f;
        PackForwardLightDirectionals(lights, ubo);
        for (const auto& light : lights)
        {
            if (light.type != Components::LightType::Ambient || !light.castsLight)
                continue;
            for (size_t i = 0; i < 3; ++i)
                ubo.uAmbient[i] += light.color[i] * light.intensity;
        }
        ubo.uAmbient[3] = 1.0f;
        ubo.uTimeParams[0] = rs.GetShaderAnimationTimeSeconds();
        ubo.uTimeParams[1] = rs.GetScrollAnimationTimeSeconds();
        rs.PackViewMaterialGlobals(d.View.id, d.View.worldId, ubo);
        std::memcpy(rainLightsUpload.Ptr, &ubo, sizeof(ubo));
    }

    RenderGraph::RGTexture outputTex = d.ResolveTexture(m_OutputRef);
    if (!outputTex.IsValid())
    {
        passthrough();
        return;
    }
    if (outputTex.Id != inputTex.Id)
    {
        d.Frame.AddPass(
            "RainStreaks.Copy", PassPhase::kPostProcess,
            [&](RenderGraph::RGPassBuilder& p)
            {
                p.Read(inputTex, RenderGraph::RGTextureRead::CopySrc);
                p.Write(outputTex, RenderGraph::RGTextureWrite::CopyDst);
            },
            [inputTex, outputTex](RenderGraph::RGContext& ctx)
            {
                if (ctx.Cmd)
                    ctx.Cmd->CopyTexture(ctx.GetTexture(inputTex), ctx.GetTexture(outputTex));
            });
    }

    auto water = d.ResolveBuffer(RainWaterGrid::Binding);
    const bool waterContacts = water.IsValid() && streakRainIntensity > 0.0f;
    if (!waterContacts)
    {
        // Keep the vertex binding valid even on views without water.
        const auto empty = d.Frame.AllocUpload<RainWaterGrid::Contact>();
        if (!empty.Valid())
            return;
        *empty.Ptr = {};
        water = {empty.Buffer, empty.Offset, sizeof(*empty.Ptr), {}};
    }
    const float dt = (m_DeltaTimeSeconds > 0.0001f && m_DeltaTimeSeconds < 0.25f)
                         ? m_DeltaTimeSeconds
                         : (1.0f / 60.0f);
    RainStreakPushConstants pc{};
    pc.shaderAnimationTime = now;
    if (drawLens)
        pc.lensLandings = lens->Landings;
    pc.frameDeltaTime = dt;
    pc.rainIntensity = streakRainIntensity;
    pc.rainSpeed = 0.95f;
    pc.fallHeight = 20.0f;
    pc.groundHeight = static_cast<float>(camera->Eye.Y) - 6.0f;
    pc.dropDiameter = 0.0022f;
    pc.shutterSeconds = 0.024f;
    pc.opacity = 0.72f;
    pc.fadeDistance = 28.0f;
    pc.cellMinX = RainWaterGrid::FirstCell(camera->Eye.X);
    pc.cellMinZ = RainWaterGrid::FirstCell(camera->Eye.Z);
    pc.cellCountX = RainWaterGrid::Side;
    pc.cellCountZ = RainWaterGrid::Side;
    if (waterContacts)
        pc.waterRippleSpeed = std::clamp(pp.WaterRippleSpeed, 0.0f, 4.0f);
    pc.waterDropSize = pp.WaterDropSize;
    pc.fallingRainSizeOffset = pp.FallingRainSizeOffset;
    if (pp.IsDofActive())
    {
        pc.dofFocusDistance = std::max(pp.DofFocusDistance, 0.1f);
        pc.dofApertureMeters = (std::max(pp.DofFocalLengthMm, 1.0f) * 0.001f) / std::max(pp.DofAperture, 0.5f);
        pc.dofMaxRadiusPx = std::clamp(pp.DofMaxRadius, 0.0f, 64.0f);
        pc.dofEnabled = 1.0f;
    }
    else if (pp.IsFastBlurActive())
    {
        pc.dofFocusDistance = std::max(pp.FastBlurFocusDistance, 0.1f);
        pc.dofMaxRadiusPx = std::clamp(pp.FastBlurMaxRadius, 0.0f, 64.0f);
        pc.dofApertureMeters = std::clamp(pc.dofMaxRadiusPx * 0.0025f / std::max(pp.FastBlurFocusRange, 0.5f), 0.005f, 0.15f);
        pc.dofEnabled = 1.0f;
    }
    else
    {
        pc.dofEnabled = 0.0f;
    }

    const SamplerHandle linearClamp = rs.Textures().GetSampler(SamplerPreset::LinearClamp);
    const SamplerHandle pointClamp = rs.Textures().GetSampler(SamplerPreset::PointClamp);
    const SamplerHandle cubeSampler = ibl->GetCubeSampler();
    const uint32_t instanceCount = static_cast<uint32_t>(pc.cellCountX * pc.cellCountZ);

    const std::string passName = m_Id.empty() ? "RainStreaks" : m_Id;
    if (streaksReady)
    {
        d.Frame.AddPass(
            passName.c_str(), PassPhase::kPostProcess,
            [&](RenderGraph::RGPassBuilder& p)
            {
                p.UsePipeline(m_PipelineId);
                RenderGraph::RGAttachmentOps colorOps{};
                colorOps.Load = RenderGraph::RGLoadOp::Load;
                colorOps.Store = RenderGraph::RGStoreOp::Store;
                p.AttachColor(0, outputTex, colorOps);
                p.Read(inputTex, RenderGraph::RGTextureRead::Sampled);
                p.Read(depthTex, RenderGraph::RGTextureRead::Sampled);
                if (viewParams.Graph.IsValid())
                    p.Read(viewParams.Graph, RenderGraph::RGBufferRead::Uniform);
                if (lightBuffer.Graph.IsValid())
                    p.Read(lightBuffer.Graph, RenderGraph::RGBufferRead::Storage);
                if (exposure.Graph.IsValid())
                    p.Read(exposure.Graph, RenderGraph::RGBufferRead::Storage);
            },
            [this, inputTex, depthTex, viewParams, lightBuffer, rainLightsUpload, envDataBuf, irradianceCube,
             exposure, water, linearClamp, pointClamp, cubeSampler, pc, instanceCount, snowVertices, blowing, kicked, drawLens,
             vpW = d.RenderWidth, vpH = d.RenderHeight](RenderGraph::RGContext& ctx)
            {
                CommandList* cl = ctx.Cmd;
                IDevice* dev = ctx.GetDevice();
                if (!cl || !dev)
                    return;
                PipelineHandle pipe = ctx.GetOrCreatePipelineVariant(m_PipelineId);
                if (!pipe.IsValid())
                    return;

                DescriptorSetHandle ds = dev->CreateDescriptorSet(m_Set0Desc);
                dev->UpdateCombinedImageSamplerBinding(ds, 0u, ctx.GetTexture(inputTex), linearClamp);
                dev->UpdateCombinedImageSamplerBinding(ds, 1u, ctx.GetTexture(depthTex), pointClamp);
                dev->UpdateBufferBinding(ds, 2u, viewParams.Buffer, viewParams.Offset, viewParams.Size);
                dev->UpdateBufferBinding(ds, 3u, rainLightsUpload.Buffer, rainLightsUpload.Offset, sizeof(ForwardLightUBO));
                dev->UpdateStorageBufferBinding(ds, 4u, lightBuffer.Buffer, lightBuffer.Offset, lightBuffer.Size);
                dev->UpdateCombinedImageSamplerBinding(ds, 5u, irradianceCube, cubeSampler);
                dev->UpdateBufferBinding(ds, 6u, envDataBuf, 0u, ImageBasedLightingFeature::kEnvDataBytes);
                dev->UpdateStorageBufferBinding(ds, 7u, exposure.Buffer, exposure.Offset, exposure.Size);

                dev->UpdateStorageBufferBinding(ds, 8u, water.Buffer, water.Offset, water.Size);
                cl->SetPipeline(pipe);
                cl->SetViewport(0.0f, 0.0f, static_cast<float>(vpW), static_cast<float>(vpH));
                cl->SetScissor(0, 0, static_cast<int32_t>(vpW), static_cast<int32_t>(vpH));
                cl->BindDescriptorSet(0u, ds, pipe);
                if (pc.rainIntensity > 0.0f)
                {
                    cl->SetPushConstants(pc);
                    // Four drops and one splash per cell. Each downpour group adds
                    // five fine drops and a splash for the first of those drops.
                    constexpr uint32_t baseQuads = 5u;
                    constexpr uint32_t groupQuads = 6u;
                    const float density = Math::Clamp01((pc.rainIntensity - 0.60f) / 0.34f);
                    const auto groups = static_cast<uint32_t>(std::ceil(density * 6.0f));
                    const uint32_t rings = pc.waterRippleSpeed > 0.0f ? 1u : 0u;
                    cl->Draw(6u * (baseQuads + groupQuads * groups + rings), instanceCount);
                }
                if (blowing)
                {
                    auto powder = pc;
                    powder.rainIntensity = -2.0f;
                    cl->SetPushConstants(powder);
                    cl->Draw(36u, instanceCount);
                    // Layer #10: airborne ground-hugging spindrift grains & low drifting veils.
                    auto grains = pc;
                    grains.rainIntensity = -5.0f;
                    cl->SetPushConstants(grains);
                    cl->Draw(36u, 128u);
                    auto veils = pc;
                    veils.rainIntensity = -6.0f;
                    cl->SetPushConstants(veils);
                    cl->Draw(6u, 64u);
                }
                if (kicked)
                {
                    auto powder = pc;
                    powder.rainIntensity = -3.0f;
                    cl->SetPushConstants(powder);
                    cl->Draw(36u, 24u);
                }
                if (snowVertices > 0)
                {
                    auto flakes = pc;
                    flakes.rainIntensity = -1.0f;
                    cl->SetPushConstants(flakes);
                    cl->Draw(snowVertices, instanceCount);
                }
                if (drawLens)
                {
                    auto lensFlakes = pc;
                    lensFlakes.rainIntensity = -4.0f;
                    cl->SetPushConstants(lensFlakes);
                    cl->Draw(12u, 1u);
                }
            });
    }

    if (particlesReady)
    {
        const float dropScale = std::clamp(pp.WaterDropSize + pp.FallingRainSizeOffset, 0.25f, 2.0f);
        d.Frame.AddPass(
            (passName + ".WeatherParticles").c_str(), PassPhase::kPostProcess,
            [&](RenderGraph::RGPassBuilder& p)
            {
                p.UsePipeline(m_ParticlePipelineId);
                RenderGraph::RGAttachmentOps colorOps{};
                colorOps.Load = RenderGraph::RGLoadOp::Load;
                colorOps.Store = RenderGraph::RGStoreOp::Store;
                p.AttachColor(0, outputTex, colorOps);
                p.Read(inputTex, RenderGraph::RGTextureRead::Sampled);
                p.Read(depthTex, RenderGraph::RGTextureRead::Sampled);
                if (viewParams.Graph.IsValid())
                    p.Read(viewParams.Graph, RenderGraph::RGBufferRead::Uniform);
                if (wcBuffers.hasDrips && wcBuffers.drips.IsValid())
                    p.Read(wcBuffers.drips, RenderGraph::RGBufferRead::Storage);
                if (wcBuffers.hasSplashes && wcBuffers.splashes.IsValid())
                    p.Read(wcBuffers.splashes, RenderGraph::RGBufferRead::Storage);
                if (exposure.Graph.IsValid())
                    p.Read(exposure.Graph, RenderGraph::RGBufferRead::Storage);
            },
            [this, inputTex, depthTex, viewParams, rainLightsUpload, envDataBuf, irradianceCube,
             exposure, linearClamp, pointClamp, cubeSampler, wcBuffers, dropScale, pc,
             vpW = d.RenderWidth, vpH = d.RenderHeight](RenderGraph::RGContext& ctx)
            {
                CommandList* cl = ctx.Cmd;
                IDevice* dev = ctx.GetDevice();
                if (!cl || !dev)
                    return;
                PipelineHandle pipe = ctx.GetOrCreatePipelineVariant(m_ParticlePipelineId);
                if (!pipe.IsValid())
                    return;

                auto bindAndDraw = [&](RenderGraph::RGBuffer bufRG, uint32_t count, uint32_t mode)
                {
                    const BufferHandle buf = ctx.GetBuffer(bufRG);
                    if (!buf.IsValid() || count == 0u)
                        return;
                    DescriptorSetHandle ds = dev->CreateDescriptorSet(m_ParticleSet0Desc);
                    dev->UpdateCombinedImageSamplerBinding(ds, 0u, ctx.GetTexture(inputTex), linearClamp);
                    dev->UpdateCombinedImageSamplerBinding(ds, 1u, ctx.GetTexture(depthTex), pointClamp);
                    dev->UpdateBufferBinding(ds, 2u, viewParams.Buffer, viewParams.Offset, viewParams.Size);
                    dev->UpdateBufferBinding(ds, 3u, rainLightsUpload.Buffer, rainLightsUpload.Offset, sizeof(ForwardLightUBO));
                    dev->UpdateStorageBufferBinding(ds, 4u, buf, 0u, 0u);
                    dev->UpdateCombinedImageSamplerBinding(ds, 5u, irradianceCube, cubeSampler);
                    dev->UpdateBufferBinding(ds, 6u, envDataBuf, 0u, ImageBasedLightingFeature::kEnvDataBytes);
                    dev->UpdateStorageBufferBinding(ds, 7u, exposure.Buffer, exposure.Offset, exposure.Size);

                    WeatherParticlePushConstants ppc{};
                    ppc.particleCount = count;
                    ppc.mode = mode;
                    ppc.opacity = (mode == 0u) ? 0.92f : 0.80f;
                    ppc.dropScale = dropScale;
                    ppc.shutterSeconds = 0.016f;
                    ppc.fadeDistance = 28.0f;
                    ppc.dofFocusDistance = pc.dofFocusDistance;
                    ppc.dofApertureMeters = pc.dofApertureMeters;
                    ppc.dofMaxRadiusPx = pc.dofMaxRadiusPx;
                    ppc.dofEnabled = pc.dofEnabled;

                    cl->BindDescriptorSet(0u, ds, pipe);
                    cl->SetPushConstants(ppc);
                    cl->Draw(6u, count);
                };

                cl->SetPipeline(pipe);
                cl->SetViewport(0.0f, 0.0f, static_cast<float>(vpW), static_cast<float>(vpH));
                cl->SetScissor(0, 0, static_cast<int32_t>(vpW), static_cast<int32_t>(vpH));
                if (wcBuffers.hasDrips)
                    bindAndDraw(wcBuffers.drips, wcBuffers.maxDrips, 0u);
                if (wcBuffers.hasSplashes)
                    bindAndDraw(wcBuffers.splashes, wcBuffers.maxSplashes, 1u);
            });
    }

    if (powderReady)
    {
        const SamplerHandle linearRepeat = rs.Textures().GetSampler(SamplerPreset::LinearRepeat);
        d.Frame.AddPass(
            (passName + ".SnowPowderCloud").c_str(), PassPhase::kPostProcess,
            [&](RenderGraph::RGPassBuilder& p)
            {
                p.UsePipeline(m_PowderPipelineId);
                RenderGraph::RGAttachmentOps colorOps{};
                colorOps.Load = RenderGraph::RGLoadOp::Load;
                colorOps.Store = RenderGraph::RGStoreOp::Store;
                p.AttachColor(0, outputTex, colorOps);
                p.Read(powderRes.VolumeTex, RenderGraph::RGTextureRead::Sampled);
                p.Read(powderRes.BillowsTex, RenderGraph::RGTextureRead::Sampled);
                p.Read(depthTex, RenderGraph::RGTextureRead::Sampled);
                if (viewParams.Graph.IsValid())
                    p.Read(viewParams.Graph, RenderGraph::RGBufferRead::Uniform);
                if (exposure.Graph.IsValid())
                    p.Read(exposure.Graph, RenderGraph::RGBufferRead::Storage);
            },
            [this, powderRes, depthTex, viewParams, rainLightsUpload, envDataBuf, irradianceCube,
             exposure, linearClamp, linearRepeat, pointClamp, cubeSampler, powderWind,
             vpW = d.RenderWidth, vpH = d.RenderHeight](RenderGraph::RGContext& ctx)
            {
                CommandList* cl = ctx.Cmd;
                IDevice* dev = ctx.GetDevice();
                if (!cl || !dev)
                    return;
                PipelineHandle pipe = ctx.GetOrCreatePipelineVariant(m_PowderPipelineId);
                if (!pipe.IsValid())
                    return;

                DescriptorSetHandle ds = dev->CreateDescriptorSet(m_PowderSet0Desc);
                dev->UpdateCombinedImageSamplerBinding(ds, 0u, ctx.GetTexture(powderRes.VolumeTex), linearClamp);
                dev->UpdateCombinedImageSamplerBinding(ds, 1u, ctx.GetTexture(powderRes.BillowsTex), linearRepeat);
                dev->UpdateCombinedImageSamplerBinding(ds, 2u, ctx.GetTexture(depthTex), pointClamp);
                dev->UpdateBufferBinding(ds, 3u, viewParams.Buffer, viewParams.Offset, viewParams.Size);
                dev->UpdateBufferBinding(ds, 4u, rainLightsUpload.Buffer, rainLightsUpload.Offset, sizeof(ForwardLightUBO));
                dev->UpdateCombinedImageSamplerBinding(ds, 5u, irradianceCube, cubeSampler);
                dev->UpdateBufferBinding(ds, 6u, envDataBuf, 0u, ImageBasedLightingFeature::kEnvDataBytes);
                dev->UpdateStorageBufferBinding(ds, 7u, exposure.Buffer, exposure.Offset, exposure.Size);

                SnowPowderPushConstants ppc{};
                ppc.gridCornerAge = {powderRes.GridCorner.x, powderRes.GridCorner.y,
                                     powderRes.GridCorner.z, powderRes.AgeSeconds};
                ppc.gridSizeSteps = {powderRes.GridSize.x, powderRes.GridSize.y,
                                     powderRes.GridSize.z, 32.0f};
                ppc.wind = {powderWind.x, powderWind.y, powderWind.z, 0.85f};

                cl->SetPipeline(pipe);
                cl->SetViewport(0.0f, 0.0f, static_cast<float>(vpW), static_cast<float>(vpH));
                cl->SetScissor(0, 0, static_cast<int32_t>(vpW), static_cast<int32_t>(vpH));
                cl->BindDescriptorSet(0u, ds, pipe);
                cl->SetPushConstants(ppc);
                cl->Draw(3u, 1u);
            });
    }

    if (crystalsReady)
    {
        d.Frame.AddPass(
            (passName + ".SnowCrystals").c_str(), PassPhase::kPostProcess,
            [&](RenderGraph::RGPassBuilder& p)
            {
                p.UsePipeline(m_CrystalPipelineId);
                RenderGraph::RGAttachmentOps colorOps{};
                colorOps.Load = RenderGraph::RGLoadOp::Load;
                colorOps.Store = RenderGraph::RGStoreOp::Store;
                p.AttachColor(0, outputTex, colorOps);
                p.Read(depthTex, RenderGraph::RGTextureRead::Sampled);
                if (viewParams.Graph.IsValid())
                    p.Read(viewParams.Graph, RenderGraph::RGBufferRead::Uniform);
                if (exposure.Graph.IsValid())
                    p.Read(exposure.Graph, RenderGraph::RGBufferRead::Storage);
            },
            [this, depthTex, viewParams, rainLightsUpload, envDataBuf, irradianceCube,
             exposure, pointClamp, cubeSampler, pc,
             vpW = d.RenderWidth, vpH = d.RenderHeight](RenderGraph::RGContext& ctx)
            {
                CommandList* cl = ctx.Cmd;
                IDevice* dev = ctx.GetDevice();
                if (!cl || !dev)
                    return;
                PipelineHandle pipe = ctx.GetOrCreatePipelineVariant(m_CrystalPipelineId);
                if (!pipe.IsValid())
                    return;

                DescriptorSetHandle ds = dev->CreateDescriptorSet(m_CrystalSet0Desc);
                dev->UpdateCombinedImageSamplerBinding(ds, 1u, ctx.GetTexture(depthTex), pointClamp);
                dev->UpdateBufferBinding(ds, 2u, viewParams.Buffer, viewParams.Offset, viewParams.Size);
                dev->UpdateBufferBinding(ds, 3u, rainLightsUpload.Buffer, rainLightsUpload.Offset, sizeof(ForwardLightUBO));
                dev->UpdateCombinedImageSamplerBinding(ds, 5u, irradianceCube, cubeSampler);
                dev->UpdateBufferBinding(ds, 6u, envDataBuf, 0u, ImageBasedLightingFeature::kEnvDataBytes);
                dev->UpdateStorageBufferBinding(ds, 7u, exposure.Buffer, exposure.Offset, exposure.Size);

                cl->SetPipeline(pipe);
                cl->SetViewport(0.0f, 0.0f, static_cast<float>(vpW), static_cast<float>(vpH));
                cl->SetScissor(0, 0, static_cast<int32_t>(vpW), static_cast<int32_t>(vpH));
                cl->BindDescriptorSet(0u, ds, pipe);
                cl->SetPushConstants(pc);
                cl->Draw(72u, 576u);
            });
    }
}

} // namespace GameEngine::Engine::Renderer::Pipeline::Nodes
