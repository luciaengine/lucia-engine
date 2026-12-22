// Adapted from SardineFish/raindrop-fx (MIT License, Copyright (c) 2021 SardineFish).
#include "Engine/Rendering/Pipeline/Nodes/CameraRainNode.h"

#include "Engine/Rendering/Pipeline/RenderPipeline.h"
#include "Engine/Rendering/PostProcessSettings.h"
#include "Engine/Rendering/RenderServices.h"
#include "Engine/Rendering/TextureService.h"
#include "Logger/Logger.h"
#include "Mathematics/Interpolation.h"
#include "Rendering/Camera/CameraOptics.h"
#include "Rendering/Camera/CameraTypes.h"
#include "Rendering/Core/CommandList.h"
#include "Rendering/Core/Device.h"
#include "Rendering/Core/Pipeline/PipelineDescTranslator.h"
#include "Rendering/Core/RenderGraph/RGFrame.h"
#include "Rendering/ShaderCache/ShaderPackageIO.h"
#include "Types/Fnv1a.h"

#include <algorithm>
#include <cmath>
#include <cstring>
#include <nlohmann/json.hpp>

namespace GameEngine::Engine::Renderer::Pipeline::Nodes
{
using namespace ::GameEngine::Rendering;

namespace
{
constexpr uint32_t kMaxGpuLensDrops = 1024u;

struct CameraRainFieldPC
{
    float aspect = 16.0f / 9.0f;
    uint32_t dropCount = 0u;
    float splashBias = 0.0f;
    float cocRadius = 0.0f;
    float defocus = 0.0f;
    float apertureBlades = 7.0f;
    float apertureRoundness = 1.0f;
    float apertureRotRad = 0.0f;
    float anamorphicSqueeze = 1.0f;
    float catsEyeStrength = 0.0f;
    float wideCornerStretch = 0.0f;
    float pad1 = 0.0f;
};
static_assert(sizeof(CameraRainFieldPC) == 48, "CameraRainFieldPC must match camera_rain_field.vert");

struct CameraRainWipePC
{
    float dt = 1.0f / 60.0f;
    float intensity = 0.0f;
    float pitchUp = 0.0f;
    float pad1 = 0.0f;
};
static_assert(sizeof(CameraRainWipePC) == 16, "CameraRainWipePC must match camera_rain_wipe.frag");

struct CameraRainCompositePC
{
    float time = 0.0f;
    float intensity = 0.0f;
    float refraction = 2.0f;
    float motionSpeed = 0.0f;
    float gravityDirX = 0.0f;
    float gravityDirY = 1.0f;
    float pitchUp = 0.0f;
    float opticalScale = 1.0f;
    float lensDefocus = 0.0f;
    float opacityRetention = 1.0f;
    float microSprayVis = 1.0f;
    float veilHaze = 0.0f;
    float apertureBlades = 7.0f;
    float apertureRoundness = 1.0f;
    float apertureRotRad = 0.0f;
    float anamorphicSqueeze = 1.0f;
};
static_assert(sizeof(CameraRainCompositePC) == 64, "CameraRainCompositePC must match camera_rain_composite.frag");
} // namespace

bool CameraRainNode::Initialize(std::string nodeId, std::string nodeJson, std::string* outError)
{
    m_Id = std::move(nodeId);
    m_InputRef = "LDRSmaa";
    m_OutputRef = "LDRAfterCameraRain";
    m_Refraction = 2.0f;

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
                if (j.contains("refraction") && j["refraction"].is_number())
                    m_Refraction = j["refraction"].get<float>();
            }
        }
        catch (const std::exception& ex)
        {
            if (outError)
                *outError = std::string("CameraRain node JSON parse failed: ") + ex.what();
            return false;
        }
    }
    return true;
}

void CameraRainNode::Declare(RenderPipelineInstance& /*instance*/, const PipelineDeclareContext& ctx)
{
    m_DeltaTimeSeconds = ctx.DeltaTimeSeconds;
}

bool CameraRainNode::EnsurePipelines(IDevice& device)
{
    if (m_PipelineDevice != &device)
    {
        m_PipelineDevice = &device;
        m_FieldPipelineId = {};
        m_WipePipelineId = {};
        m_CompositePipelineId = {};
        m_PipelinesAttempted = false;
        m_PipelinesReady = false;
    }
    if (m_PipelinesAttempted)
        return m_PipelinesReady;
    m_PipelinesAttempted = true;

    ShaderPackage fieldPkg{};
    ShaderPackage wipePkg{};
    ShaderPackage compPkg{};
    std::string err;
    if (!LoadShaderPkg("Shaders/camera_rain_field.shaderpkg", device.PreferredShaderSource(), fieldPkg, &err))
    {
        Logger::Log::Warning("CameraRainNode: failed to load Shaders/camera_rain_field.shaderpkg: {}", err);
        return false;
    }
    if (!LoadShaderPkg("Shaders/camera_rain_wipe.shaderpkg", device.PreferredShaderSource(), wipePkg, &err))
    {
        Logger::Log::Warning("CameraRainNode: failed to load Shaders/camera_rain_wipe.shaderpkg: {}", err);
        return false;
    }
    if (!LoadShaderPkg("Shaders/camera_rain_composite.shaderpkg", device.PreferredShaderSource(), compPkg, &err))
    {
        Logger::Log::Warning("CameraRainNode: failed to load Shaders/camera_rain_composite.shaderpkg: {}", err);
        return false;
    }
    const auto fVs = fieldPkg.stageBytes.find("vs");
    const auto fFs = fieldPkg.stageBytes.find("fs");
    const auto wVs = wipePkg.stageBytes.find("vs");
    const auto wFs = wipePkg.stageBytes.find("fs");
    const auto cVs = compPkg.stageBytes.find("vs");
    const auto cFs = compPkg.stageBytes.find("fs");
    if (fVs == fieldPkg.stageBytes.end() || fVs->second.empty() ||
        fFs == fieldPkg.stageBytes.end() || fFs->second.empty() ||
        wVs == wipePkg.stageBytes.end() || wVs->second.empty() ||
        wFs == wipePkg.stageBytes.end() || wFs->second.empty() ||
        cVs == compPkg.stageBytes.end() || cVs->second.empty() ||
        cFs == compPkg.stageBytes.end() || cFs->second.empty())
    {
        return false;
    }

    m_FieldSet0Layout = {};
    m_FieldSet0Layout.bindings = {
        {0u, DescriptorType::StorageBuffer, 1u, kShaderStageVertex},
    };
    m_FieldSet0Layout.bindings[0].storageReadOnly = true;
    m_FieldSet0Layout.debugName = "CameraRainField.Set0";

    m_FieldSet0Desc = {};
    m_FieldSet0Desc.layout = m_FieldSet0Layout;
    m_FieldSet0Desc.transient = true;
    m_FieldSet0Desc.debugName = "CameraRainField.Set0.DS";

    PipelineDesc fieldPipe{};
    fieldPipe.type = PipelineType::Graphics;
    fieldPipe.vertexShader = fVs->second;
    fieldPipe.pixelShader = fFs->second;
    fieldPipe.descriptorSetLayouts.push_back(m_FieldSet0Layout);
    fieldPipe.rasterizationSamples = 1;
    fieldPipe.EnableDepthTest(false);
    fieldPipe.SetCullingMode(CullModeFlagBits::None);
    fieldPipe.EnableBlending(true, BlendFactor::One, BlendFactor::One);
    fieldPipe.AddDynamicState(DynamicState::Viewport);
    fieldPipe.AddDynamicState(DynamicState::Scissor);
    fieldPipe.debugName = "CameraRainField_Pipe";
    m_FieldPipelineId = PipelineDescTranslator::InternGraphics(device, fieldPipe);

    m_WipeSet0Layout = {};
    m_WipeSet0Layout.bindings = {
        {0u, DescriptorType::CombinedImageSampler, 1u, kShaderStageFragment},
    };
    m_WipeSet0Layout.bindings[0].imageFilterableFloat = true;
    m_WipeSet0Layout.debugName = "CameraRainWipe.Set0";

    m_WipeSet0Desc = {};
    m_WipeSet0Desc.layout = m_WipeSet0Layout;
    m_WipeSet0Desc.transient = true;
    m_WipeSet0Desc.debugName = "CameraRainWipe.Set0.DS";

    PipelineDesc wipePipe{};
    wipePipe.type = PipelineType::Graphics;
    wipePipe.vertexShader = wVs->second;
    wipePipe.pixelShader = wFs->second;
    wipePipe.descriptorSetLayouts.push_back(m_WipeSet0Layout);
    wipePipe.rasterizationSamples = 1;
    wipePipe.EnableDepthTest(false);
    wipePipe.SetCullingMode(CullModeFlagBits::None);
    wipePipe.EnableBlending(true, BlendFactor::SrcAlpha, BlendFactor::OneMinusSrcAlpha);
    wipePipe.AddDynamicState(DynamicState::Viewport);
    wipePipe.AddDynamicState(DynamicState::Scissor);
    wipePipe.debugName = "CameraRainWipe_Pipe";
    m_WipePipelineId = PipelineDescTranslator::InternGraphics(device, wipePipe);

    m_CompositeSet0Layout = {};
    m_CompositeSet0Layout.bindings = {
        {0u, DescriptorType::CombinedImageSampler, 1u, kShaderStageFragment},
        {1u, DescriptorType::CombinedImageSampler, 1u, kShaderStageFragment},
        {2u, DescriptorType::CombinedImageSampler, 1u, kShaderStageFragment},
    };
    m_CompositeSet0Layout.bindings[0].imageFilterableFloat = true;
    m_CompositeSet0Layout.bindings[1].imageFilterableFloat = true;
    m_CompositeSet0Layout.bindings[2].imageFilterableFloat = true;
    m_CompositeSet0Layout.debugName = "CameraRainComposite.Set0";

    m_CompositeSet0Desc = {};
    m_CompositeSet0Desc.layout = m_CompositeSet0Layout;
    m_CompositeSet0Desc.transient = true;
    m_CompositeSet0Desc.debugName = "CameraRainComposite.Set0.DS";

    PipelineDesc compPipe{};
    compPipe.type = PipelineType::Graphics;
    compPipe.vertexShader = cVs->second;
    compPipe.pixelShader = cFs->second;
    compPipe.descriptorSetLayouts.push_back(m_CompositeSet0Layout);
    compPipe.rasterizationSamples = 1;
    compPipe.EnableDepthTest(false);
    compPipe.SetCullingMode(CullModeFlagBits::None);
    compPipe.AddDynamicState(DynamicState::Viewport);
    compPipe.AddDynamicState(DynamicState::Scissor);
    compPipe.debugName = "CameraRainComposite_Pipe";
    m_CompositePipelineId = PipelineDescTranslator::InternGraphics(device, compPipe);

    m_PipelinesReady = m_FieldPipelineId.IsValid() && m_WipePipelineId.IsValid() && m_CompositePipelineId.IsValid();
    return m_PipelinesReady;
}

void CameraRainNode::RequestPipelinesAhead(const ViewPipelinesAhead& ahead)
{
    IDevice* device = ahead.Services.GetDevice();
    if (!device || ahead.View.worldPaused)
        return;
    const PostProcessSettings& pp =
        ahead.Services.GetEffectivePostProcessSettings(ahead.View.id, ahead.View.worldId);
    if (pp.RainSettingsActive == 0 || pp.LensRainIntensity <= 0.001f)
        return;
    if (!EnsurePipelines(*device))
        return;
    if (const std::optional<PipelineFormatKey> outKey = ahead.SingleColorTargetKey(m_OutputRef))
        device->RequestGraphicsPipeline(m_CompositePipelineId, *outKey);
    PipelineFormatKey fieldKey{};
    fieldKey.ColorFormats[0] = TextureFormat::R16G16B16A16_FLOAT;
    fieldKey.ColorCount = 1u;
    fieldKey.RasterizationSamples = 1u;
    device->RequestGraphicsPipeline(m_FieldPipelineId, fieldKey);
    PipelineFormatKey wipeKey{};
    wipeKey.ColorFormats[0] = TextureFormat::R8_UNORM;
    wipeKey.ColorCount = 1u;
    wipeKey.RasterizationSamples = 1u;
    device->RequestGraphicsPipeline(m_WipePipelineId, wipeKey);
}

void CameraRainNode::DeclareForView(ViewDeclare& d)
{
    auto& rs = d.Services;
    IDevice* device = rs.GetDevice();
    const RenderGraph::RGTexture inputTex = d.ResolveTexture(m_InputRef);
    const PostProcessSettings& pp = rs.GetEffectivePostProcessSettings(d.View.id, d.View.worldId);

    auto passthrough = [&]()
    {
        if (inputTex.IsValid() && !m_OutputRef.empty() && m_OutputRef != m_InputRef)
            d.PublishTexture(m_OutputRef, inputTex);
    };

    const float intensity = (pp.RainSettingsActive != 0) ? Math::Clamp01(pp.LensRainIntensity) : 0.0f;
    if (!device || !inputTex.IsValid() || intensity <= 0.001f)
    {
        if (auto* existing = m_Views.Find(static_cast<uint32_t>(d.View.id)))
        {
            existing->Sim.Reset();
            existing->WipeInitialized = false;
            existing->HasPrevCamera = false;
            existing->HasPrevVel = false;
        }
        passthrough();
        return;
    }
    if (!EnsurePipelines(*device))
    {
        passthrough();
        return;
    }

    RenderGraph::RGTexture outputTex = d.ResolveTexture(m_OutputRef);
    if (!outputTex.IsValid())
    {
        passthrough();
        return;
    }

    const float dt = (m_DeltaTimeSeconds > 0.0001f && m_DeltaTimeSeconds < 0.25f)
                         ? m_DeltaTimeSeconds
                         : (1.0f / 60.0f);
    const uint32_t vpW = std::max(d.RenderWidth, 1u);
    const uint32_t vpH = std::max(d.RenderHeight, 1u);
    const float aspect = static_cast<float>(vpW) / static_cast<float>(vpH);

    const uint32_t viewKey = static_cast<uint32_t>(d.View.id);
    ViewState& state = m_Views.GetOrInsert(viewKey);
    if (!state.Seeded)
    {
        state.Seeded = true;
        state.WipeTextureName = "CameraRainWipe.V" + std::to_string(viewKey);
        state.Sim.Seed(static_cast<uint32_t>(Hashing::Fnv1a64Value(Hashing::kFnv1a64OffsetBasis, viewKey + 1u)));
    }

    const CameraData* camera = rs.Views().FindCameraData(d.View.cameraId);
    const LensDistortionParams* camLens = rs.Views().FindCameraLensDistortion(d.View.cameraId);

    CameraLensRainOptics lensOptics{};
    float apertureBlades = 7.0f;
    float apertureRoundness = 1.0f;
    float effRoundness = 1.0f;
    float apertureRotRad = 0.0f;
    float anamorphicSqueeze = 1.0f;
    float fisheyeStrength = 0.0f;
    float fisheyeScaleComp = 1.0f;
    if (pp.LensRainScaleWithCamera != 0)
    {
        float effectiveFocalMm = pp.DofFocalLengthMm;
        if (camLens && camLens->FisheyeEnabled && camLens->FisheyeStrength > 1.0e-4f)
        {
            fisheyeStrength = Math::Clamp01(camLens->FisheyeStrength);
            if (camera)
            {
                const float p11 = std::abs(camera->proj[1][1]);
                if (p11 > 1.0e-4f)
                {
                    const float tanHalfFovY = 1.0f / p11;
                    // Derive true fisheye effective focal length from the widened render projection.
                    effectiveFocalMm = std::max(0.5f * pp.DofSensorHeightMm / tanHalfFovY, 1.0f);

                    // Compensate center magnification introduced by LensDistortion fisheye warp so
                    // drops stay sharp and proportional while retaining a subtle bulbous dome bulge.
                    const float rRef = camLens->FisheyeCircular
                        ? std::min(1.0f, aspect)
                        : std::sqrt(aspect * aspect + 1.0f);
                    const float alphaRef = std::atan(tanHalfFovY * rRef);
                    float gMax = alphaRef;
                    switch (camLens->FisheyeModel)
                    {
                    case FisheyeProjection::Equisolid:     gMax = 2.0f * std::sin(0.5f * alphaRef); break;
                    case FisheyeProjection::Stereographic: gMax = 2.0f * std::tan(0.5f * alphaRef); break;
                    case FisheyeProjection::Orthographic:  gMax = std::sin(alphaRef); break;
                    case FisheyeProjection::Equidistant:
                    default:                               gMax = alphaRef; break;
                    }
                    const float fishSlope = gMax / std::max(rRef * tanHalfFovY, 1.0e-4f);
                    const float centerSampleRate = Math::Lerp(1.0f, fishSlope, fisheyeStrength);
                    const float centerMag = 1.0f / std::max(centerSampleRate, 0.25f);
                    fisheyeScaleComp = 1.0f / std::clamp(std::sqrt(centerMag), 1.0f, 1.75f);
                }
            }
        }
        lensOptics = ComputeCameraLensRainOptics(
            effectiveFocalMm, pp.DofSensorHeightMm, pp.DofAperture, pp.DofFocusDistance);
        // Fisheye compresses corners rather than stretching them rectilinearly.
        lensOptics.WideCornerStretch *= (1.0f - fisheyeStrength);
        lensOptics.OpticalScale *= fisheyeScaleComp;
        apertureBlades = static_cast<float>(std::clamp(pp.DofApertureBladeCount, 3, 12));
        apertureRoundness = Math::Clamp01(pp.DofApertureRoundness);
        const float stoppedDown = Math::Clamp01((pp.DofAperture - 3.5f) / 7.5f);
        const float wideOpen = Math::Clamp01((3.2f - pp.DofAperture) / 1.8f);
        const float stoppedRound = std::min(apertureRoundness, std::lerp(1.0f, 0.42f, stoppedDown));
        effRoundness = Math::Clamp01(std::lerp(stoppedRound, 1.0f, wideOpen));
        apertureRotRad = pp.DofApertureRotation * (3.14159265f / 180.0f);
        anamorphicSqueeze = std::clamp(pp.DofAnamorphicSqueeze, 1.0f, 4.0f);
    }
    const float opticalScale = lensOptics.OpticalScale;
    const float userDropScale = std::clamp(pp.WaterDropSize, 0.25f, 2.0f);
    CameraLensMotionInput motion{};
    motion.AspectRatio = aspect;
    motion.Intensity = intensity;
    motion.DropSizeScale = userDropScale;
    motion.OpticalScale = opticalScale;
    motion.FisheyeStrength = fisheyeStrength;
    float motionSpeed = 0.0f;

    if (camera)
    {
        // glm::lookAtLH stores right, up, forward (+Z) as the first three rows of viewRel.
        const auto& m = camera->viewRel.GetGLM();
        const Mathematics::Vector3 camRight =
            Mathematics::Vector3(m[0][0], m[1][0], m[2][0]).NormalizeOrZero();
        const Mathematics::Vector3 camUp =
            Mathematics::Vector3(m[0][1], m[1][1], m[2][1]).NormalizeOrZero();
        const Mathematics::Vector3 camForward =
            Mathematics::Vector3(m[0][2], m[1][2], m[2][2]).NormalizeOrZero();

        // Project world down (0, -1, 0) onto camera (right, -up); +Y is screen downward.
        motion.GravityScreen = {-camRight.y, camUp.y};
        motion.PitchUp = camForward.y;

        if (state.HasPrevCamera)
        {
            const Mathematics::Vector3 eyeDelta =
                static_cast<Mathematics::Vector3>(camera->Eye.ExactOffsetFrom(state.PrevEye));
            const float dist = eyeDelta.Length();
            if (dist < 20.0f)
            {
                const Mathematics::Vector3 velWS = eyeDelta / dt;
                motion.ForwardSpeed = Mathematics::Vector3::Dot(velWS, camForward);
                Mathematics::Vector2 latVel{
                    Mathematics::Vector3::Dot(velWS, camRight),
                    -Mathematics::Vector3::Dot(velWS, camUp),
                };
                // Add real inertial acceleration slosh on sudden starts, stops, and strafes.
                if (state.HasPrevVel)
                {
                    const Mathematics::Vector3 accelWS = (velWS - state.PrevVelWS) / dt;
                    const float accelRight = std::clamp(Mathematics::Vector3::Dot(accelWS, camRight), -40.0f, 40.0f);
                    const float accelDown = std::clamp(-Mathematics::Vector3::Dot(accelWS, camUp), -40.0f, 40.0f);
                    latVel.x += accelRight * 0.22f;
                    latVel.y += accelDown * 0.22f;
                }
                motion.LateralVel = latVel;
                motionSpeed = velWS.Length();
                state.PrevVelWS = velWS;
                state.HasPrevVel = true;
            }
            else
            {
                state.PrevVelWS = {0.0f, 0.0f, 0.0f};
                state.HasPrevVel = false;
            }

            const Mathematics::Vector3 dFwd = camForward - state.PrevForward;
            if (dFwd.LengthSquared() < 1.5f)
            {
                const Mathematics::Vector2 angVel{
                    -Mathematics::Vector3::Dot(dFwd, camRight) / dt,
                    Mathematics::Vector3::Dot(dFwd, camUp) / dt,
                };
                const Mathematics::Vector2 angAccel{
                    (angVel.x - state.PrevAngVel.x) / dt,
                    (angVel.y - state.PrevAngVel.y) / dt,
                };
                motion.RotationalKick = {
                    std::clamp(angVel.x * 0.95f + angAccel.x * 0.055f, -12.0f, 12.0f),
                    std::clamp(angVel.y * 0.95f + angAccel.y * 0.055f, -12.0f, 12.0f),
                };
                state.PrevAngVel = angVel;
            }
            else
            {
                state.PrevAngVel = {0.0f, 0.0f};
            }

            const Mathematics::Vector3 dUp = camUp - state.PrevUp;
            if (dUp.LengthSquared() < 1.5f)
                motion.RollRate = std::clamp(Mathematics::Vector3::Dot(dUp, camRight) / dt, -8.0f, 8.0f);
        }
        state.PrevEye = camera->Eye;
        state.PrevForward = camForward;
        state.PrevRight = camRight;
        state.PrevUp = camUp;
        state.HasPrevCamera = true;

        if (const auto* ww = rs.FindWorldWeatherWind(d.View.worldId); ww && ww->Count[0] >= 1.0f)
        {
            const Mathematics::Vector3 windWS{
                ww->Volumes[0].VelocityWeight[0],
                ww->Volumes[0].VelocityWeight[1],
                ww->Volumes[0].VelocityWeight[2],
            };
            motion.WorldWindScreen = {
                Mathematics::Vector3::Dot(windWS, camRight),
                -Mathematics::Vector3::Dot(windWS, camUp),
            };
        }

        if (anamorphicSqueeze > 1.01f)
        {
            const float invSqueeze = 1.0f / anamorphicSqueeze;
            motion.LateralVel.x *= invSqueeze;
            motion.RotationalKick.x *= invSqueeze;
            motion.WorldWindScreen.x *= invSqueeze;
        }
    }

    state.Sim.StepCameraLens(dt, motion);
    state.Sim.PackGpuLensDrops(state.PackedDrops, kMaxGpuLensDrops);
    const uint32_t dropCount = static_cast<uint32_t>(state.PackedDrops.size());

    const float gravLen = std::sqrt(motion.GravityScreen.x * motion.GravityScreen.x +
                                    motion.GravityScreen.y * motion.GravityScreen.y);
    const float gravDirX = (gravLen > 0.05f) ? (motion.GravityScreen.x / gravLen) : 0.0f;
    const float gravDirY = (gravLen > 0.05f) ? (motion.GravityScreen.y / gravLen) : 1.0f;

    const uint32_t fieldW = std::max(vpW / 2u, 1u);
    const uint32_t fieldH = std::max(vpH / 2u, 1u);
    TextureDesc fieldDesc{};
    fieldDesc.width = fieldW;
    fieldDesc.height = fieldH;
    fieldDesc.depth = 1u;
    fieldDesc.mipLevels = 1u;
    fieldDesc.arrayLayers = 1u;
    fieldDesc.sampleCount = 1u;
    fieldDesc.format = static_cast<uint32_t>(TextureFormat::R16G16B16A16_FLOAT);
    fieldDesc.usage = static_cast<uint32_t>(TextureUsage::RenderTarget | TextureUsage::ShaderResource);
    fieldDesc.debugName = "CameraRainField";
    const RenderGraph::RGTexture fieldTex = d.Frame.CreateTexture("CameraRainField", fieldDesc);

    const bool wipeResized = (state.WipeWidth != fieldW || state.WipeHeight != fieldH);
    if (wipeResized)
    {
        state.WipeWidth = fieldW;
        state.WipeHeight = fieldH;
        state.WipeInitialized = false;
    }
    TextureDesc wipeDesc{};
    wipeDesc.width = fieldW;
    wipeDesc.height = fieldH;
    wipeDesc.depth = 1u;
    wipeDesc.mipLevels = 1u;
    wipeDesc.arrayLayers = 1u;
    wipeDesc.sampleCount = 1u;
    wipeDesc.format = static_cast<uint32_t>(TextureFormat::R8_UNORM);
    wipeDesc.usage = static_cast<uint32_t>(TextureUsage::RenderTarget | TextureUsage::ShaderResource);
    wipeDesc.persistent = true;
    wipeDesc.debugName = state.WipeTextureName.c_str();
    bool wipeFresh = false;
    const RenderGraph::RGTexture wipeTex =
        d.Frame.ImportPersistentTexture(state.WipeTextureName.c_str(), wipeDesc, &wipeFresh);
    if (!wipeTex.IsValid())
    {
        passthrough();
        return;
    }
    const bool clearWipe = wipeFresh || !state.WipeInitialized;

    const uint32_t allocCount = std::max(dropCount, 1u);
    auto dropUpload = d.Frame.AllocUpload(size_t(allocCount) * sizeof(GpuLensRaindrop), 16u);
    if (!dropUpload.Valid())
    {
        passthrough();
        return;
    }
    if (dropCount > 0u)
        std::memcpy(dropUpload.Ptr, state.PackedDrops.data(), size_t(dropCount) * sizeof(GpuLensRaindrop));
    else
        *static_cast<GpuLensRaindrop*>(dropUpload.Ptr) = GpuLensRaindrop{};

    const std::string baseName = m_Id.empty() ? "CameraRain" : m_Id;
    const float splashBias = Math::Clamp01((motion.PitchUp - 0.08f) / 0.72f);
    const CameraRainFieldPC fieldPc{
        aspect,
        dropCount,
        splashBias,
        lensOptics.CocRadius,
        lensOptics.Defocus,
        apertureBlades,
        effRoundness,
        apertureRotRad,
        anamorphicSqueeze,
        lensOptics.CatsEyeStrength,
        lensOptics.WideCornerStretch,
        0.0f,
    };
    d.Frame.AddPass(
        (baseName + ".Field").c_str(), PassPhase::kPostProcess,
        [&](RenderGraph::RGPassBuilder& p)
        {
            p.UsePipeline(m_FieldPipelineId);
            RenderGraph::RGAttachmentOps ops{};
            ops.Load = RenderGraph::RGLoadOp::Clear;
            ops.Store = RenderGraph::RGStoreOp::Store;
            ops.Clear.Color = ColorLinear{0.0f, 0.0f, 0.0f, 0.0f};
            p.AttachColor(0, fieldTex, ops);
        },
        [this, dropUpload, fieldPc, fieldW, fieldH](RenderGraph::RGContext& ctx)
        {
            CommandList* cl = ctx.Cmd;
            IDevice* dev = ctx.GetDevice();
            if (!cl || !dev || fieldPc.dropCount == 0u)
                return;
            PipelineHandle pipe = ctx.GetOrCreatePipelineVariant(m_FieldPipelineId);
            if (!pipe.IsValid())
                return;
            DescriptorSetHandle ds = dev->CreateDescriptorSet(m_FieldSet0Desc);
            dev->UpdateStorageBufferBinding(ds, 0u, dropUpload.Buffer, dropUpload.Offset,
                                            size_t(fieldPc.dropCount) * sizeof(GpuLensRaindrop));
            cl->SetPipeline(pipe);
            cl->SetViewport(0.0f, 0.0f, static_cast<float>(fieldW), static_cast<float>(fieldH));
            cl->SetScissor(0, 0, static_cast<int32_t>(fieldW), static_cast<int32_t>(fieldH));
            cl->BindDescriptorSet(0u, ds, pipe);
            cl->SetPushConstants(fieldPc);
            cl->Draw(6u, fieldPc.dropCount);
        });

    const SamplerHandle linearClamp = rs.Textures().GetSampler(SamplerPreset::LinearClamp);
    const CameraRainWipePC wipePc{dt, intensity, motion.PitchUp, 0.0f};
    d.Frame.AddPass(
        (baseName + ".Wipe").c_str(), PassPhase::kPostProcess,
        [&](RenderGraph::RGPassBuilder& p)
        {
            p.UsePipeline(m_WipePipelineId);
            RenderGraph::RGAttachmentOps ops{};
            ops.Load = clearWipe ? RenderGraph::RGLoadOp::Clear : RenderGraph::RGLoadOp::Load;
            ops.Store = RenderGraph::RGStoreOp::Store;
            ops.Clear.Color = ColorLinear{1.0f, 1.0f, 1.0f, 1.0f};
            p.AttachColor(0, wipeTex, ops);
            p.Read(fieldTex, RenderGraph::RGTextureRead::Sampled);
        },
        [this, fieldTex, linearClamp, wipePc, fieldW, fieldH](RenderGraph::RGContext& ctx)
        {
            CommandList* cl = ctx.Cmd;
            IDevice* dev = ctx.GetDevice();
            if (!cl || !dev)
                return;
            PipelineHandle pipe = ctx.GetOrCreatePipelineVariant(m_WipePipelineId);
            if (!pipe.IsValid())
                return;
            DescriptorSetHandle ds = dev->CreateDescriptorSet(m_WipeSet0Desc);
            dev->UpdateCombinedImageSamplerBinding(ds, 0u, ctx.GetTexture(fieldTex), linearClamp);
            cl->SetPipeline(pipe);
            cl->SetViewport(0.0f, 0.0f, static_cast<float>(fieldW), static_cast<float>(fieldH));
            cl->SetScissor(0, 0, static_cast<int32_t>(fieldW), static_cast<int32_t>(fieldH));
            cl->BindDescriptorSet(0u, ds, pipe);
            cl->SetPushConstants(wipePc);
            cl->Draw(3u, 1u);
        });
    if (clearWipe)
    {
        d.Frame.MarkPersistentTextureInitialized(wipeTex);
        state.WipeInitialized = true;
    }

    const CameraRainCompositePC compPc{
        rs.GetShaderAnimationTimeSeconds(),
        intensity,
        m_Refraction,
        motionSpeed,
        gravDirX,
        gravDirY,
        motion.PitchUp,
        lensOptics.OpticalScale * userDropScale,
        lensOptics.Defocus,
        lensOptics.OpacityRetention,
        lensOptics.MicroSprayVisibility,
        lensOptics.VeilHaze,
        apertureBlades,
        effRoundness,
        apertureRotRad,
        anamorphicSqueeze,
    };
    d.Frame.AddPass(
        (baseName + ".Composite").c_str(), PassPhase::kPostProcess,
        [&](RenderGraph::RGPassBuilder& p)
        {
            p.UsePipeline(m_CompositePipelineId);
            RenderGraph::RGAttachmentOps ops{};
            ops.Load = RenderGraph::RGLoadOp::DontCare;
            ops.Store = RenderGraph::RGStoreOp::Store;
            p.AttachColor(0, outputTex, ops);
            p.Read(inputTex, RenderGraph::RGTextureRead::Sampled);
            p.Read(fieldTex, RenderGraph::RGTextureRead::Sampled);
            p.Read(wipeTex, RenderGraph::RGTextureRead::Sampled);
        },
        [this, inputTex, fieldTex, wipeTex, linearClamp, compPc, vpW, vpH](RenderGraph::RGContext& ctx)
        {
            CommandList* cl = ctx.Cmd;
            IDevice* dev = ctx.GetDevice();
            if (!cl || !dev)
                return;
            PipelineHandle pipe = ctx.GetOrCreatePipelineVariant(m_CompositePipelineId);
            if (!pipe.IsValid())
                return;
            DescriptorSetHandle ds = dev->CreateDescriptorSet(m_CompositeSet0Desc);
            dev->UpdateCombinedImageSamplerBinding(ds, 0u, ctx.GetTexture(inputTex), linearClamp);
            dev->UpdateCombinedImageSamplerBinding(ds, 1u, ctx.GetTexture(fieldTex), linearClamp);
            dev->UpdateCombinedImageSamplerBinding(ds, 2u, ctx.GetTexture(wipeTex), linearClamp);
            cl->SetPipeline(pipe);
            cl->SetViewport(0.0f, 0.0f, static_cast<float>(vpW), static_cast<float>(vpH));
            cl->SetScissor(0, 0, static_cast<int32_t>(vpW), static_cast<int32_t>(vpH));
            cl->BindDescriptorSet(0u, ds, pipe);
            cl->SetPushConstants(compPc);
            cl->Draw(3u, 1u);
        });
}

} // namespace GameEngine::Engine::Renderer::Pipeline::Nodes
