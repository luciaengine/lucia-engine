#include "IntertidalRenderFeature.h"

#include "IntertidalCamera.h"
#include "IntertidalWaves.h"

#include "Engine/Rendering/DrawCommand.h"
#include "Engine/Rendering/RenderOrigin.h"
#include "Engine/Rendering/RenderServices.h"
#include "Engine/Rendering/ViewExposureScale.h"
#include "Logger/Logger.h"
#include "Mathematics/Matrix4x4.h"
#include "Mathematics/Vector4.h"
#include "Rendering/Core/CommandList.h"
#include "Rendering/Core/Pipeline/PipelineDescTranslator.h"
#include "Rendering/Core/RenderGraph/RGFrame.h"
#include "Types/StringId.h"

#if defined(GE_INTERTIDAL_HAS_SCENE_SHADERS) && GE_INTERTIDAL_HAS_SCENE_SHADERS
#include "IntertidalSceneShaders.inl"
#endif

#include <algorithm>
#include <array>
#include <cmath>
#include <cstring>
#include <string>

namespace GameEngine::Intertidal
{
namespace
{

constexpr std::uint32_t kClipmapGridN = 64u;
constexpr std::uint32_t kClipmapLevels = 10u;
constexpr std::int32_t kClipmapInnerHoleHalf = 14;
constexpr std::size_t kMaxOceanPockets = 4u;

struct IntertidalSceneUBO
{
    Mathematics::Matrix4x4 ViewProjRel;
    Mathematics::Vector4 EyeRelScale;
    Mathematics::Vector4 CamForwardTanX;
    Mathematics::Vector4 CamRightTanY;
    Mathematics::Vector4 CamUpExposure;
    Mathematics::Vector4 PostOceanParams;
};
static_assert(sizeof(IntertidalSceneUBO) == 144u,
              "IntertidalSceneUBO must match intertidal_scene_composite.frag (144 bytes)");

struct IntertidalOceanUBO
{
    Mathematics::Matrix4x4 ViewProjRel;
    Mathematics::Matrix4x4 InvViewProjRel;
    Mathematics::Vector4 EyeRelTime;
    Mathematics::Vector4 EyeWorldScale;
    Mathematics::Vector4 EntityOriginHorizon;
    Mathematics::Vector4 EntityInvRotQuat;
    Mathematics::Vector4 GridParams;
    Mathematics::Vector4 ViewportDepth;
    Mathematics::Vector4 ScatterRipples;
    Mathematics::Vector4 AbsorbRefl;
    Mathematics::Vector4 FoamTintCover;
    Mathematics::Vector4 PaleTintPockets;
    Mathematics::Vector4 SunDirPad;
    Mathematics::Vector4 SunColorPad;
    Mathematics::Vector4 SkyLightPad;
    Mathematics::Vector4 SunInWaterPad;
    Mathematics::Vector4 DuskGlowPad;
    Mathematics::Vector4 Swell;
    std::array<Mathematics::Vector4, 8> Surges{};
    std::array<Mathematics::Vector4, 12> ChopWaves{};
    std::array<Mathematics::Vector4, 12> ChopState{};
    std::array<Mathematics::Vector4, 4> PocketPosScale{};
    std::array<Mathematics::Vector4, 4> PocketInvRot{};
    std::array<Mathematics::Vector4, 4> PocketParams{};
    std::array<Mathematics::Vector4, 16> InteractorPosRad{};
    std::array<Mathematics::Vector4, 16> InteractorVel{};
};
static_assert(sizeof(IntertidalOceanUBO) == 1600u,
              "IntertidalOceanUBO must match intertidal_ocean_surface.{vert,frag} std140 layout");

struct IntertidalUnderwaterUBO
{
    Mathematics::Matrix4x4 InvViewProjRel;
    Mathematics::Vector4 EyeRelTime;
    Mathematics::Vector4 EyeWorldScale;
    Mathematics::Vector4 EntityOriginFog;
    Mathematics::Vector4 EntityInvRotQuat;
    Mathematics::Vector4 ViewportExposure;
    Mathematics::Vector4 ScatterClarity;
    Mathematics::Vector4 AbsorbFog;
    Mathematics::Vector4 SunDirPad;
    Mathematics::Vector4 SunColorPad;
    Mathematics::Vector4 SkyLightPad;
    Mathematics::Vector4 SunInWaterPad;
    Mathematics::Vector4 DuskGlowPad;
    Mathematics::Vector4 Swell;
    std::array<Mathematics::Vector4, 8> Surges{};
    std::array<Mathematics::Vector4, 12> ChopWaves{};
    std::array<Mathematics::Vector4, 12> ChopState{};
};
static_assert(sizeof(IntertidalUnderwaterUBO) == 784u,
              "IntertidalUnderwaterUBO must match intertidal_ocean_underwater.frag std140 layout");

struct OceanLookAndLight
{
    Mathematics::Vector4 ScatterRipples{};
    Mathematics::Vector4 AbsorbRefl{};
    Mathematics::Vector4 FoamTintCover{};
    Mathematics::Vector4 PaleTintBubble{};
    Mathematics::Vector3 SunDirYUp{};
    Mathematics::Vector3 SunColor{};
    Mathematics::Vector3 SkyLight{};
    Mathematics::Vector3 SunInWater{};
    Mathematics::Vector3 DuskGlow{};
};

OceanLookAndLight ResolveOceanLookAndLight(const IntertidalSettings& settings,
                                           const Mathematics::Quaternion& entityRot) noexcept
{
    const auto lookBlock = BuildLookBlock(settings);
    const auto lightBlock = BuildLightBlock(settings);

    OceanLookAndLight out{};
    out.ScatterRipples = {lookBlock[0], lookBlock[1], lookBlock[2], lookBlock[3]};
    out.AbsorbRefl = {lookBlock[4], lookBlock[5], lookBlock[6], lookBlock[7]};
    out.FoamTintCover = {lookBlock[8], lookBlock[9], lookBlock[10], lookBlock[11]};
    out.PaleTintBubble = {lookBlock[12], lookBlock[13], lookBlock[14], lookBlock[15]};

    const Mathematics::Vector3 sunZUp{lightBlock[0], lightBlock[1], lightBlock[2]};
    const Mathematics::Vector3 sunLocalYUp{sunZUp.x, sunZUp.z, sunZUp.y};
    out.SunDirYUp = entityRot.Rotate(sunLocalYUp).NormalizeOr({0.0f, 0.78f, 0.62f});
    out.SunColor = {std::max(0.0f, lightBlock[4]), std::max(0.0f, lightBlock[5]), std::max(0.0f, lightBlock[6])};
    out.SkyLight = {std::max(0.0f, lightBlock[8]), std::max(0.0f, lightBlock[9]), std::max(0.0f, lightBlock[10])};
    out.SunInWater = {std::max(0.0f, lightBlock[12]), std::max(0.0f, lightBlock[13]), std::max(0.0f, lightBlock[14])};
    out.DuskGlow = {std::max(0.0f, lightBlock[16]), std::max(0.0f, lightBlock[17]), std::max(0.0f, lightBlock[18])};
    return out;
}

bool UploadTextureBytes(Rendering::RenderGraph::RGFrame& frame,
                        const char* passName,
                        Rendering::TextureHandle handle,
                        const char* importName,
                        const std::uint8_t* data,
                        std::uint32_t width,
                        std::uint32_t height,
                        std::uint32_t bytesPerPixel,
                        bool initialized,
                        Rendering::RenderGraph::RGTexture& outRgTex)
{
    if (!handle.IsValid() || !data || width == 0u || height == 0u || bytesPerPixel == 0u)
        return false;

    const std::uint32_t srcPitch = width * bytesPerPixel;
    const std::uint32_t rowPitch = (srcPitch + 255u) & ~255u;
    const std::size_t totalBytes = static_cast<std::size_t>(rowPitch) * height;
    const auto upload = frame.AllocUpload(totalBytes, 256u);
    if (!upload.Valid())
        return false;

    auto* dst = static_cast<std::uint8_t*>(upload.Ptr);
    if (rowPitch == srcPitch)
    {
        std::memcpy(dst, data, totalBytes);
    }
    else
    {
        for (std::uint32_t y = 0; y < height; ++y)
        {
            std::memcpy(dst + static_cast<std::size_t>(y) * rowPitch,
                        data + static_cast<std::size_t>(y) * srcPitch,
                        srcPitch);
        }
    }

    outRgTex = frame.ImportExternalTexture(
        importName, handle,
        initialized ? Rendering::ResourceState::ShaderResource : Rendering::ResourceState::Undefined);
    if (!outRgTex.IsValid())
        return false;

    frame.AddPass(
        passName,
        Rendering::PassPhase::kEarlySetup,
        [outRgTex](Rendering::RenderGraph::RGPassBuilder& p) {
            p.Write(outRgTex, Rendering::RenderGraph::RGTextureWrite::CopyDst);
        },
        [outRgTex, upload, width, height, rowPitch](Rendering::RenderGraph::RGContext& ctx) {
            if (!ctx.Cmd)
                return;
            ctx.Cmd->CopyBufferToTextureSubresource(
                upload.Buffer, ctx.GetTexture(outRgTex), 0u, 0u, width, height,
                upload.Offset, rowPitch, 1u, 0u, 0u, 0u, Rendering::ResourceState::CopyDest);
        });
    return true;
}

Rendering::ShaderMeta BuildUboAndDepthMeta(const char* uboName)
{
    Rendering::ShaderMeta meta{};
    Rendering::DescriptorSetMeta set0Meta{};
    set0Meta.Set = 0u;
    {
        Rendering::DescriptorBindingMeta uboMeta{};
        uboMeta.Binding = 0u;
        uboMeta.Name = uboName;
        uboMeta.Type = Rendering::ShaderMetaBindingType::kUniformBuffer;
        uboMeta.Count = 1u;
        uboMeta.StagesMask = Rendering::ShaderMetaStage::kVertex | Rendering::ShaderMetaStage::kFragment;
        set0Meta.Bindings.push_back(std::move(uboMeta));
    }
    {
        Rendering::DescriptorBindingMeta depthMeta{};
        depthMeta.Binding = 1u;
        depthMeta.Name = "ge_sceneDepthTex";
        depthMeta.Type = Rendering::ShaderMetaBindingType::kCombinedImageSampler;
        depthMeta.Count = 1u;
        depthMeta.StagesMask = Rendering::ShaderMetaStage::kFragment;
        depthMeta.Image = Rendering::DescriptorBindingMeta::ImageInfo{.Dim = 2u, .Filtered = true};
        set0Meta.Bindings.push_back(std::move(depthMeta));
    }
    Rendering::FinalizeSetLayout(set0Meta);
    meta.Sets.push_back(std::move(set0Meta));
    return meta;
}

} // namespace

IntertidalRenderFeature::IntertidalRenderFeature(Engine::Renderer::RenderServices& services)
    : m_ForwardSubscription(services.RegisterForwardEmit(
          [this](Engine::Renderer::ForwardEmitContext& ctx) { EmitDraws(ctx); },
          {.WritesDepth = false, .RequiresFrame = true}))
{
}

IntertidalRenderFeature::~IntertidalRenderFeature()
{
    ReleaseGpuState();
}

void IntertidalRenderFeature::SetActiveEntities(std::uint64_t worldId,
                                                std::vector<IntertidalSceneEntity> entities)
{
    std::lock_guard<std::mutex> lock(m_EntitiesMutex);
    if (entities.empty())
        m_EntitiesByWorld.erase(worldId);
    else
        m_EntitiesByWorld[worldId] = std::move(entities);
    m_HasActiveEntities.store(!m_EntitiesByWorld.empty(), std::memory_order_relaxed);
}

void IntertidalRenderFeature::ClearEntities(std::uint64_t worldId)
{
    std::lock_guard<std::mutex> lock(m_EntitiesMutex);
    m_EntitiesByWorld.erase(worldId);
    m_HasActiveEntities.store(!m_EntitiesByWorld.empty(), std::memory_order_relaxed);
}

void IntertidalRenderFeature::ClearAllEntities()
{
    std::lock_guard<std::mutex> lock(m_EntitiesMutex);
    m_EntitiesByWorld.clear();
    m_HasActiveEntities.store(false, std::memory_order_relaxed);
}

void IntertidalRenderFeature::DestroyEntityViewTextures(EntityViewTextures& slot)
{
    if (m_Device)
    {
        if (slot.HdrTex.IsValid())
            m_Device->DestroyTexture(slot.HdrTex);
        if (slot.DepthTex.IsValid())
            m_Device->DestroyTexture(slot.DepthTex);
        for (auto& imported : slot.ImportedSlots)
        {
            if (imported.HdrTex.IsValid())
                m_Device->DestroyTexture(imported.HdrTex);
            if (imported.DepthTex.IsValid())
                m_Device->DestroyTexture(imported.DepthTex);
        }
    }
    slot = {};
}

void IntertidalRenderFeature::OnViewReleased(Rendering::ViewId viewId)
{
    std::vector<IntertidalSceneEntity> allEntities;
    {
        std::lock_guard<std::mutex> lock(m_EntitiesMutex);
        for (const auto& [worldId, list] : m_EntitiesByWorld)
            allEntities.insert(allEntities.end(), list.begin(), list.end());
    }

    const std::uint64_t viewKey = static_cast<std::uint64_t>(viewId);
    {
        std::lock_guard<std::mutex> lock(m_TexturesMutex);
        m_ViewCaches.erase(viewId);
        for (const auto& entry : allEntities)
        {
            const std::uint64_t texKey = MakeTextureKey(entry.EntityKey, viewId);
            auto it = m_EntityViewTextures.find(texKey);
            if (it != m_EntityViewTextures.end())
            {
                DestroyEntityViewTextures(it->second);
                m_EntityViewTextures.erase(it);
            }
        }
    }

    for (const auto& entry : allEntities)
    {
        if (entry.Session && entry.SessionMutex)
        {
            std::lock_guard<std::mutex> sLock(*entry.SessionMutex);
            entry.Session->ReleaseViewRenderer(viewKey);
        }
    }
}

void IntertidalRenderFeature::ReleaseGpuState()
{
    {
        std::lock_guard<std::mutex> lock(m_TexturesMutex);
        for (auto& [key, slot] : m_EntityViewTextures)
            DestroyEntityViewTextures(slot);
        m_EntityViewTextures.clear();
        m_ViewCaches.clear();
    }
    if (m_Device)
    {
        if (m_TriangleIndices.IsValid())
            m_Device->DestroyBuffer(m_TriangleIndices);
        if (m_OceanIndices.IsValid())
            m_Device->DestroyBuffer(m_OceanIndices);
        if (m_LinearSampler.IsValid())
            m_Device->DestroySampler(m_LinearSampler);
        if (m_PointSampler.IsValid())
            m_Device->DestroySampler(m_PointSampler);
    }
    m_TriangleIndices = {};
    m_OceanIndices = {};
    m_OceanIndexCount = 0u;
    m_LinearSampler = {};
    m_PointSampler = {};
    m_PipelineId = {};
    m_PostOceanPipelineId = {};
    m_ShaderMeta = {};
    m_OceanPipelineId = {};
    m_OceanShaderMeta = {};
    m_UnderwaterPipelineId = {};
    m_UnderwaterShaderMeta = {};
    m_Initialized = false;
    m_InitFailed = false;
    m_ZeroCopyUnsupported = false;
    m_Device = nullptr;
}

void IntertidalRenderFeature::OnDeviceRebuilt(Rendering::IDevice* device)
{
    // The rebuild already freed every GPU handle; forget them without calling Destroy*.
    {
        std::lock_guard<std::mutex> lock(m_TexturesMutex);
        m_EntityViewTextures.clear();
        m_ViewCaches.clear();
    }
    m_TriangleIndices = {};
    m_OceanIndices = {};
    m_OceanIndexCount = 0u;
    m_LinearSampler = {};
    m_PointSampler = {};
    m_PipelineId = {};
    m_PostOceanPipelineId = {};
    m_ShaderMeta = {};
    m_OceanPipelineId = {};
    m_OceanShaderMeta = {};
    m_UnderwaterPipelineId = {};
    m_UnderwaterShaderMeta = {};
    m_Initialized = false;
    m_InitFailed = false;
    m_ZeroCopyUnsupported = false;
    m_Device = device;
}

bool IntertidalRenderFeature::Initialize(Rendering::IDevice* device)
{
    if (m_Initialized)
        return true;
    if (m_InitFailed || !device)
        return false;

#if !(defined(GE_INTERTIDAL_HAS_SCENE_SHADERS) && GE_INTERTIDAL_HAS_SCENE_SHADERS)
    m_InitFailed = true;
    Logger::Log::Warning("[Intertidal] 3D scene composite shaders were not compiled (glslc missing).");
    return false;
#else
    if (device->PreferredShaderSource() != Rendering::ShaderSourceKind::SpirV)
    {
        m_InitFailed = true;
        return false;
    }

    m_Device = device;

    // 1. Intertidal 3D pocket composite pipeline.
    Rendering::DescriptorSetLayoutDesc set0{};
    set0.debugName = "IntertidalScene.Set0";
    set0.bindings = {
        {0u, Rendering::DescriptorType::UniformBuffer, 1u, Rendering::kShaderStageFragment},
        {1u, Rendering::DescriptorType::CombinedImageSampler, 1u, Rendering::kShaderStageFragment},
        {2u, Rendering::DescriptorType::CombinedImageSampler, 1u, Rendering::kShaderStageFragment},
        {3u, Rendering::DescriptorType::CombinedImageSampler, 1u, Rendering::kShaderStageFragment},
    };
    set0.bindings[1].imageFilterableFloat = true;
    set0.bindings[2].imageFilterableFloat = true;
    set0.bindings[3].imageFilterableFloat = true;

    std::vector<std::uint8_t> vsBytes(
        std::begin(EmbeddedShaders::kIntertidalSceneCompositeVertSpv),
        std::end(EmbeddedShaders::kIntertidalSceneCompositeVertSpv));
    std::vector<std::uint8_t> fsBytes(
        std::begin(EmbeddedShaders::kIntertidalSceneCompositeFragSpv),
        std::end(EmbeddedShaders::kIntertidalSceneCompositeFragSpv));

    Rendering::PipelineDesc pipe{};
    pipe.type = Rendering::PipelineType::Graphics;
    pipe.vertexShader = std::move(vsBytes);
    pipe.pixelShader = std::move(fsBytes);
    pipe.rasterizationSamples = 1;
    pipe.SetCullingMode(Rendering::CullModeFlagBits::None);
    pipe.EnableDepthTest(true, Rendering::CompareOp::GreaterOrEqual);
    pipe.depthStencilState.depthWriteEnable = true;
    pipe.EnableBlending(true, Rendering::BlendFactor::SrcAlpha, Rendering::BlendFactor::OneMinusSrcAlpha);
    pipe.AddDynamicState(Rendering::DynamicState::Viewport);
    pipe.AddDynamicState(Rendering::DynamicState::Scissor);
    pipe.descriptorSetLayouts.push_back(set0);
    pipe.debugName = "IntertidalSceneComposite";

    m_PipelineId = Rendering::PipelineDescTranslator::InternGraphics(*device, pipe);
    if (!m_PipelineId.IsValid())
    {
        m_InitFailed = true;
        Logger::Log::Warning("[Intertidal] Failed to intern IntertidalSceneComposite graphics pipeline.");
        return false;
    }

    // Post-Ocean overlay variant: no hardware depth test/write; shader discards against pre-ocean ge_sceneDepthTex.
    Rendering::PipelineDesc postOceanPipe = pipe;
    postOceanPipe.EnableDepthTest(false, Rendering::CompareOp::Always);
    postOceanPipe.depthStencilState.depthWriteEnable = false;
    postOceanPipe.debugName = "IntertidalSceneCompositePostOcean";
    m_PostOceanPipelineId = Rendering::PipelineDescTranslator::InternGraphics(*device, postOceanPipe);
    if (!m_PostOceanPipelineId.IsValid())
        Logger::Log::Warning("[Intertidal] Failed to intern IntertidalSceneCompositePostOcean pipeline.");

    m_ShaderMeta = {};
    Rendering::DescriptorSetMeta set0Meta{};
    set0Meta.Set = 0u;
    {
        Rendering::DescriptorBindingMeta uboMeta{};
        uboMeta.Binding = 0u;
        uboMeta.Name = "IntertidalSceneUBO";
        uboMeta.Type = Rendering::ShaderMetaBindingType::kUniformBuffer;
        uboMeta.Count = 1u;
        uboMeta.StagesMask = Rendering::ShaderMetaStage::kFragment;
        set0Meta.Bindings.push_back(std::move(uboMeta));
    }
    {
        Rendering::DescriptorBindingMeta hdrMeta{};
        hdrMeta.Binding = 1u;
        hdrMeta.Name = "uIntertidalHdr";
        hdrMeta.Type = Rendering::ShaderMetaBindingType::kCombinedImageSampler;
        hdrMeta.Count = 1u;
        hdrMeta.StagesMask = Rendering::ShaderMetaStage::kFragment;
        hdrMeta.Image = Rendering::DescriptorBindingMeta::ImageInfo{.Dim = 2u, .Filtered = true};
        set0Meta.Bindings.push_back(std::move(hdrMeta));
    }
    {
        Rendering::DescriptorBindingMeta depthMeta{};
        depthMeta.Binding = 2u;
        depthMeta.Name = "uIntertidalDepth";
        depthMeta.Type = Rendering::ShaderMetaBindingType::kCombinedImageSampler;
        depthMeta.Count = 1u;
        depthMeta.StagesMask = Rendering::ShaderMetaStage::kFragment;
        depthMeta.Image = Rendering::DescriptorBindingMeta::ImageInfo{.Dim = 2u, .Filtered = true};
        set0Meta.Bindings.push_back(std::move(depthMeta));
    }
    {
        Rendering::DescriptorBindingMeta sceneDepthMeta{};
        sceneDepthMeta.Binding = 3u;
        sceneDepthMeta.Name = "ge_sceneDepthTex";
        sceneDepthMeta.Type = Rendering::ShaderMetaBindingType::kCombinedImageSampler;
        sceneDepthMeta.Count = 1u;
        sceneDepthMeta.StagesMask = Rendering::ShaderMetaStage::kFragment;
        sceneDepthMeta.Image = Rendering::DescriptorBindingMeta::ImageInfo{.Dim = 2u, .Filtered = true};
        set0Meta.Bindings.push_back(std::move(sceneDepthMeta));
    }
    Rendering::FinalizeSetLayout(set0Meta);
    m_ShaderMeta.Sets.push_back(std::move(set0Meta));

    // 2. Native radial-ring infinite ocean surface pipeline (WholeOcean mode).
    Rendering::DescriptorSetLayoutDesc oceanSet0{};
    oceanSet0.debugName = "IntertidalOcean.Set0";
    oceanSet0.bindings = {
        {0u, Rendering::DescriptorType::UniformBuffer, 1u,
         Rendering::kShaderStageVertex | Rendering::kShaderStageFragment},
        {1u, Rendering::DescriptorType::CombinedImageSampler, 1u, Rendering::kShaderStageFragment},
    };
    oceanSet0.bindings[1].imageFilterableFloat = true;

    Rendering::PipelineDesc oceanPipe{};
    oceanPipe.type = Rendering::PipelineType::Graphics;
    oceanPipe.vertexShader.assign(
        std::begin(EmbeddedShaders::kIntertidalOceanSurfaceVertSpv),
        std::end(EmbeddedShaders::kIntertidalOceanSurfaceVertSpv));
    oceanPipe.pixelShader.assign(
        std::begin(EmbeddedShaders::kIntertidalOceanSurfaceFragSpv),
        std::end(EmbeddedShaders::kIntertidalOceanSurfaceFragSpv));
    oceanPipe.rasterizationSamples = 1;
    oceanPipe.SetCullingMode(Rendering::CullModeFlagBits::None);
    oceanPipe.EnableDepthTest(true, Rendering::CompareOp::GreaterOrEqual);
    oceanPipe.depthStencilState.depthWriteEnable = false;
    oceanPipe.EnableBlending(true, Rendering::BlendFactor::SrcAlpha, Rendering::BlendFactor::OneMinusSrcAlpha);
    oceanPipe.AddDynamicState(Rendering::DynamicState::Viewport);
    oceanPipe.AddDynamicState(Rendering::DynamicState::Scissor);
    oceanPipe.descriptorSetLayouts.push_back(oceanSet0);
    oceanPipe.debugName = "IntertidalOceanSurface";

    m_OceanPipelineId = Rendering::PipelineDescTranslator::InternGraphics(*device, oceanPipe);
    if (!m_OceanPipelineId.IsValid())
        Logger::Log::Warning("[Intertidal] Failed to intern IntertidalOceanSurface pipeline.");
    else
        m_OceanShaderMeta = BuildUboAndDepthMeta("IntertidalOceanUBO");

    // 3. Native fullscreen underwater volume, caustics, and Snell's window pipeline.
    Rendering::PipelineDesc uwPipe{};
    uwPipe.type = Rendering::PipelineType::Graphics;
    uwPipe.vertexShader.assign(
        std::begin(EmbeddedShaders::kIntertidalOceanUnderwaterVertSpv),
        std::end(EmbeddedShaders::kIntertidalOceanUnderwaterVertSpv));
    uwPipe.pixelShader.assign(
        std::begin(EmbeddedShaders::kIntertidalOceanUnderwaterFragSpv),
        std::end(EmbeddedShaders::kIntertidalOceanUnderwaterFragSpv));
    uwPipe.rasterizationSamples = 1;
    uwPipe.SetCullingMode(Rendering::CullModeFlagBits::None);
    uwPipe.EnableDepthTest(false, Rendering::CompareOp::Always);
    uwPipe.depthStencilState.depthWriteEnable = false;
    uwPipe.EnableBlending(true, Rendering::BlendFactor::SrcAlpha, Rendering::BlendFactor::OneMinusSrcAlpha);
    uwPipe.AddDynamicState(Rendering::DynamicState::Viewport);
    uwPipe.AddDynamicState(Rendering::DynamicState::Scissor);
    uwPipe.descriptorSetLayouts.push_back(oceanSet0);
    uwPipe.debugName = "IntertidalOceanUnderwater";

    m_UnderwaterPipelineId = Rendering::PipelineDescTranslator::InternGraphics(*device, uwPipe);
    if (!m_UnderwaterPipelineId.IsValid())
        Logger::Log::Warning("[Intertidal] Failed to intern IntertidalOceanUnderwater pipeline.");
    else
        m_UnderwaterShaderMeta = BuildUboAndDepthMeta("IntertidalUnderwaterUBO");

    // Static fullscreen triangle index buffer.
    const std::uint16_t indices[3] = {0u, 1u, 2u};
    Rendering::BufferDesc ibDesc{};
    ibDesc.size = sizeof(indices);
    ibDesc.usage = static_cast<std::uint32_t>(Rendering::BufferUsage::Index);
    ibDesc.memoryUsage = Rendering::BufferMemoryUsage::Upload;
    ibDesc.debugName = "IntertidalScene.TriIB";
    m_TriangleIndices = device->CreateBuffer(ibDesc);
    if (!m_TriangleIndices.IsValid())
    {
        m_InitFailed = true;
        return false;
    }
    device->UpdateBuffer(m_TriangleIndices, 0u, sizeof(indices), indices);

    // Static 10-level world-snapped nested Cartesian clipmap index buffer (far-to-near painter order).
    {
        const std::uint32_t stride = kClipmapGridN + 1u;
        const std::uint32_t vertsPerLevel = stride * stride;
        const std::int32_t halfN = static_cast<std::int32_t>(kClipmapGridN / 2u);
        std::vector<std::uint32_t> oceanIdx;
        oceanIdx.reserve(static_cast<std::size_t>(kClipmapLevels) * kClipmapGridN * kClipmapGridN * 6u);
        for (std::uint32_t L = kClipmapLevels; L-- > 0u; )
        {
            const std::uint32_t baseV = L * vertsPerLevel;
            for (std::int32_t ring = halfN - 1; ring >= 0; --ring)
            {
                if (L > 0u && ring < kClipmapInnerHoleHalf)
                    continue;
                for (std::uint32_t qz = 0u; qz < kClipmapGridN; ++qz)
                {
                    const std::int32_t cz = static_cast<std::int32_t>(qz) - halfN;
                    const std::int32_t absZ = (cz >= 0) ? cz : (-cz - 1);
                    for (std::uint32_t qx = 0u; qx < kClipmapGridN; ++qx)
                    {
                        const std::int32_t cx = static_cast<std::int32_t>(qx) - halfN;
                        const std::int32_t absX = (cx >= 0) ? cx : (-cx - 1);
                        if (std::max(absX, absZ) != ring)
                            continue;
                        const std::uint32_t i0 = baseV + qz * stride + qx;
                        const std::uint32_t i1 = i0 + 1u;
                        const std::uint32_t i2 = i0 + stride;
                        const std::uint32_t i3 = i2 + 1u;
                        oceanIdx.push_back(i0);
                        oceanIdx.push_back(i2);
                        oceanIdx.push_back(i1);
                        oceanIdx.push_back(i1);
                        oceanIdx.push_back(i2);
                        oceanIdx.push_back(i3);
                    }
                }
            }
        }
        Rendering::BufferDesc oceanIbDesc{};
        oceanIbDesc.size = oceanIdx.size() * sizeof(std::uint32_t);
        oceanIbDesc.usage = static_cast<std::uint32_t>(Rendering::BufferUsage::Index);
        oceanIbDesc.memoryUsage = Rendering::BufferMemoryUsage::Upload;
        oceanIbDesc.debugName = "IntertidalOcean.ClipmapIB";
        m_OceanIndices = device->CreateBuffer(oceanIbDesc);
        if (m_OceanIndices.IsValid())
        {
            device->UpdateBuffer(m_OceanIndices, 0u, oceanIbDesc.size, oceanIdx.data());
            m_OceanIndexCount = static_cast<std::uint32_t>(oceanIdx.size());
        }
    }

    m_LinearSampler = device->CreateSampler(
        Rendering::SamplerDesc::MaterialLinearClamp("IntertidalScene.LinearClamp"));
    m_PointSampler = device->CreateSampler(
        Rendering::SamplerDesc::PointClamp("IntertidalScene.PointClamp"));
    if (!m_LinearSampler.IsValid() || !m_PointSampler.IsValid())
    {
        m_InitFailed = true;
        return false;
    }

    m_Initialized = true;
    return true;
#endif
}

bool IntertidalRenderFeature::EnsureEntityViewTextures(std::uint64_t entityKey,
                                                       Rendering::ViewId viewId,
                                                       std::uint32_t width,
                                                       std::uint32_t height,
                                                       EntityViewTextures& outSlot)
{
    if (!m_Device || width == 0u || height == 0u)
        return false;

    const std::uint64_t texKey = MakeTextureKey(entityKey, viewId);
    auto& slot = m_EntityViewTextures[texKey];
    if (!slot.HdrTex.IsValid() || !slot.DepthTex.IsValid() || slot.Width != width || slot.Height != height)
    {
        DestroyEntityViewTextures(slot);

        Rendering::TextureDesc hdrDesc{};
        hdrDesc.width = width;
        hdrDesc.height = height;
        hdrDesc.depth = 1u;
        hdrDesc.mipLevels = 1u;
        hdrDesc.arrayLayers = 1u;
        hdrDesc.sampleCount = 1u;
        hdrDesc.format = static_cast<std::uint32_t>(Rendering::TextureFormat::R16G16B16A16_FLOAT);
        hdrDesc.usage = static_cast<std::uint32_t>(
            Rendering::TextureUsage::ShaderResource | Rendering::TextureUsage::TransferDst);
        hdrDesc.debugName = "IntertidalScene.Hdr";
        slot.HdrTex = m_Device->CreateTexture(hdrDesc);

        Rendering::TextureDesc depthDesc = hdrDesc;
        depthDesc.format = static_cast<std::uint32_t>(Rendering::TextureFormat::R32_FLOAT);
        depthDesc.debugName = "IntertidalScene.Depth";
        slot.DepthTex = m_Device->CreateTexture(depthDesc);

        if (!slot.HdrTex.IsValid() || !slot.DepthTex.IsValid())
        {
            DestroyEntityViewTextures(slot);
            return false;
        }
        slot.Width = width;
        slot.Height = height;
        slot.Initialized = false;
    }

    outSlot = slot;
    slot.Initialized = true;
    return true;
}

void IntertidalRenderFeature::EmitDraws(Engine::Renderer::ForwardEmitContext& context)
{
    if (!context.Services || !context.Frame ||
        context.Purpose != Engine::Renderer::ForwardEmitPurpose::World)
    {
        return;
    }

    auto& services = *context.Services;
    const auto* view = services.Views().FindViewDesc(context.ViewId);
    if (!view || (view->purpose != Rendering::ViewPurpose::EditorScene &&
                  view->purpose != Rendering::ViewPurpose::Game))
    {
        return;
    }

    const auto* camera = services.Views().FindCameraData(view->cameraId);
    if (!camera)
        return;

    std::vector<IntertidalSceneEntity> entities;
    {
        std::lock_guard<std::mutex> lock(m_EntitiesMutex);
        if (view->worldId == 0u)
        {
            for (const auto& [worldId, list] : m_EntitiesByWorld)
                entities.insert(entities.end(), list.begin(), list.end());
        }
        else
        {
            if (auto it = m_EntitiesByWorld.find(view->worldId); it != m_EntitiesByWorld.end())
                entities = it->second;
            if (auto it = m_EntitiesByWorld.find(0u); it != m_EntitiesByWorld.end())
                entities.insert(entities.end(), it->second.begin(), it->second.end());
        }
    }
    if (entities.empty())
        return;

    if (!m_Initialized && !Initialize(context.Device))
        return;

    const std::uint32_t vpHeight = services.Views().GetViewWorldViewportHeight(context.ViewId);
    const float baseH = static_cast<float>(vpHeight > 0u ? vpHeight : 720u);
    const float camAspect = (camera->proj[1][1] != 0.0f && camera->proj[0][0] != 0.0f)
                                ? std::abs(camera->proj[1][1] / camera->proj[0][0])
                                : 1.7777f;
    const std::uint32_t vpW = std::max(64u, static_cast<std::uint32_t>(std::lround(baseH * camAspect)));
    const std::uint32_t vpH = std::max(64u, static_cast<std::uint32_t>(std::lround(baseH)));
    const Rendering::CameraData resolvedCam =
        services.Views().ResolveJitteredCameraData(context.ViewId, context.FrameIndex, vpW, vpH);
    const Mathematics::Matrix4x4 activeViewProjRel = resolvedCam.viewProjRel;
    const Mathematics::Matrix4x4 activeInvViewProjRel = Mathematics::Inverse(activeViewProjRel);

    auto& cache = m_ViewCaches[context.ViewId];
    cache.Bindings.clear();
    cache.Bindings.reserve(entities.size());

    const float displayScale =
        Engine::Renderer::ResolveDisplayReferredScale(services, *view, context.TargetPreExposed);

    // Find primary standalone WholeOcean entity (yield to Lucia's OceanSurface when present)
    // and whether any WholeOcean entity exists (to distinguish secondary auto-pockets).
    const IntertidalSceneEntity* primaryOcean = nullptr;
    bool hasWholeOcean = false;
    for (const auto& entry : entities)
    {
        if (entry.Mode == IntertidalMode::WholeOcean)
        {
            hasWholeOcean = true;
            if (!primaryOcean && !entry.HasSceneOcean)
                primaryOcean = &entry;
        }
    }

    // Frustum- and distance-cull pockets up front so distant secondary auto-pockets fall back
    // seamlessly to open-ocean surf rings without stalling the frame.
    struct VisiblePocket
    {
        const IntertidalSceneEntity* Entry = nullptr;
        IntertidalSceneCameraMapping Mapping{};
    };
    const Mathematics::WorldPosition pocketEyeWp = Engine::Renderer::CameraEye(*camera);
    std::vector<VisiblePocket> visiblePockets;
    visiblePockets.reserve(entities.size());
    for (const auto& entry : entities)
    {
        if (!entry.Session || !entry.SessionMutex)
            continue;

        IntertidalSceneCameraMapping mapping{};
        if (!MapLuciaCameraToIntertidal(*camera, entry.Position, entry.Rotation, entry.Scale, mapping))
            continue;

        const Mathematics::Vector3 toPocket{
            entry.Position.x - static_cast<float>(pocketEyeWp.X),
            entry.Position.y - static_cast<float>(pocketEyeWp.Y),
            entry.Position.z - static_cast<float>(pocketEyeWp.Z),
        };
        const float boundR = 1.65f * mapping.UniformScale;
        const float depth = toPocket.x * mapping.CamForwardW.x +
                            toPocket.y * mapping.CamForwardW.y +
                            toPocket.z * mapping.CamForwardW.z;
        const bool isSecondaryAutoPocket = hasWholeOcean && entry.Mode == IntertidalMode::SceneIntersection;
        const float maxSurfaceDist = isSecondaryAutoPocket ? 20.0f : 220.0f;
        if (depth + boundR < 0.05f || depth - boundR > maxSurfaceDist)
            continue;

        const float rightDist = std::abs(toPocket.x * mapping.CamRightW.x +
                                         toPocket.y * mapping.CamRightW.y +
                                         toPocket.z * mapping.CamRightW.z);
        const float upDist = std::abs(toPocket.x * mapping.CamUpW.x +
                                      toPocket.y * mapping.CamUpW.y +
                                      toPocket.z * mapping.CamUpW.z);
        const float secX = std::sqrt(1.0f + mapping.TanHalfFovX * mapping.TanHalfFovX);
        const float secY = std::sqrt(1.0f + mapping.TanHalfFovY * mapping.TanHalfFovY);
        if (rightDist > std::max(depth, 0.0f) * mapping.TanHalfFovX + boundR * secX ||
            upDist > std::max(depth, 0.0f) * mapping.TanHalfFovY + boundR * secY)
        {
            continue;
        }
        visiblePockets.push_back({&entry, mapping});
    }

    Mathematics::Matrix4x4 invViewProjRel{};
    IntertidalSceneCameraMapping oceanCamMap{};
    bool hasOceanCamMap = false;
    float viewportW = baseH * 1.7777f;
    float viewportH = baseH;

    if (primaryOcean)
    {
        hasOceanCamMap = MapLuciaCameraToIntertidal(
            *camera, primaryOcean->EntityOriginWorld, primaryOcean->Rotation, primaryOcean->Scale, oceanCamMap);
        if (hasOceanCamMap)
        {
            invViewProjRel = activeInvViewProjRel;
            viewportW = std::max(64.0f, baseH * oceanCamMap.Aspect);
            viewportH = std::max(64.0f, baseH);
        }
    }

    // 1. Emit native GPU infinite ocean radial-ring surface FIRST (multi-pocket cutouts feather into 3D pockets).
    if (primaryOcean && hasOceanCamMap && m_OceanPipelineId.IsValid() && m_OceanIndices.IsValid() &&
        m_OceanIndexCount > 0u)
    {
        const auto uboAlloc = context.Frame->AllocUpload(sizeof(IntertidalOceanUBO), 256u);
        if (uboAlloc.Valid())
        {
            const Mathematics::WorldPosition eyeWp = Engine::Renderer::CameraEye(*camera);
            const Mathematics::Quaternion invRot = primaryOcean->Rotation.Normalized().Conjugated();
            const IntertidalWaveState waveState = BuildWaveState(
                primaryOcean->SimTime,
                std::max(0.0f, primaryOcean->Settings.MotionWaves),
                primaryOcean->Settings.EmissionAmount,
                0.0f, 0.0f);

            const OceanLookAndLight lookLight =
                ResolveOceanLookAndLight(primaryOcean->Settings, primaryOcean->Rotation);

            auto* ubo = static_cast<IntertidalOceanUBO*>(uboAlloc.Ptr);
            *ubo = {};
            ubo->ViewProjRel = activeViewProjRel;
            ubo->InvViewProjRel = invViewProjRel;
            ubo->EyeRelTime = {oceanCamMap.EyeRel.x, oceanCamMap.EyeRel.y, oceanCamMap.EyeRel.z,
                               primaryOcean->SimTime};
            ubo->EyeWorldScale = {static_cast<float>(eyeWp.X), static_cast<float>(eyeWp.Y),
                                  static_cast<float>(eyeWp.Z), oceanCamMap.UniformScale};
            ubo->EntityOriginHorizon = {primaryOcean->EntityOriginWorld.x,
                                        primaryOcean->EntityOriginWorld.y,
                                        primaryOcean->EntityOriginWorld.z,
                                        std::max(100.0f, primaryOcean->OceanHorizonMeters)};
            ubo->EntityInvRotQuat = {invRot.GetGLM().x, invRot.GetGLM().y, invRot.GetGLM().z, invRot.GetGLM().w};
            ubo->GridParams = {static_cast<float>(kClipmapGridN), static_cast<float>(kClipmapLevels),
                               std::max(0.0f, primaryOcean->OpenSeaWaveHeight),
                               displayScale * 1.02f};
            ubo->ViewportDepth = {viewportW, viewportH,
                                  primaryOcean->SeabedDepth * oceanCamMap.UniformScale,
                                  std::max(0.2f, primaryOcean->Settings.WaterClarity)};
            ubo->ScatterRipples = lookLight.ScatterRipples;
            ubo->AbsorbRefl = lookLight.AbsorbRefl;
            ubo->FoamTintCover = lookLight.FoamTintCover;
            ubo->SunDirPad = {lookLight.SunDirYUp.x, lookLight.SunDirYUp.y, lookLight.SunDirYUp.z, 0.0f};
            ubo->SunColorPad = {lookLight.SunColor.x, lookLight.SunColor.y, lookLight.SunColor.z, 0.0f};
            ubo->SkyLightPad = {lookLight.SkyLight.x, lookLight.SkyLight.y, lookLight.SkyLight.z, 0.0f};
            ubo->SunInWaterPad = {lookLight.SunInWater.x, lookLight.SunInWater.y, lookLight.SunInWater.z, 0.0f};
            ubo->DuskGlowPad = {lookLight.DuskGlow.x, lookLight.DuskGlow.y, lookLight.DuskGlow.z, 0.0f};
            ubo->Swell = {waveState.Swell[0], waveState.Swell[1], waveState.Swell[2], waveState.Swell[3]};
            for (std::size_t i = 0u; i < 8u; ++i)
            {
                ubo->Surges[i] = {waveState.Surges[i][0], waveState.Surges[i][1],
                                  waveState.Surges[i][2], waveState.Surges[i][3]};
            }
            for (std::size_t i = 0u; i < 12u; ++i)
            {
                ubo->ChopWaves[i] = {waveState.ChopWaves[i][0], waveState.ChopWaves[i][1],
                                     waveState.ChopWaves[i][2], waveState.ChopWaves[i][3]};
                ubo->ChopState[i] = {waveState.ChopState[i][0], waveState.ChopState[i][1],
                                     waveState.ChopState[i][2], waveState.ChopState[i][3]};
            }

            std::size_t pocketCount = 0u;
            for (const auto& vp : visiblePockets)
            {
                const auto& entry = *vp.Entry;
                if (pocketCount >= kMaxOceanPockets)
                    break;
                if (entry.Mode == IntertidalMode::BasaltCove)
                    continue;
                const float sc = std::max(0.01f, (std::abs(entry.Scale.x) + std::abs(entry.Scale.y) +
                                                  std::abs(entry.Scale.z)) / 3.0f);
                const Mathematics::Quaternion pInvRot = entry.Rotation.Normalized().Conjugated();
                ubo->PocketPosScale[pocketCount] = {entry.Position.x, entry.Position.y, entry.Position.z, sc};
                ubo->PocketInvRot[pocketCount] = {pInvRot.GetGLM().x, pInvRot.GetGLM().y, pInvRot.GetGLM().z, pInvRot.GetGLM().w};
                ubo->PocketParams[pocketCount] = {std::max(0.02f, entry.BoundaryFeather), 0.06f, 2.016f, 1.0f};
                ++pocketCount;
            }
            ubo->PaleTintPockets = {lookLight.PaleTintBubble.x, lookLight.PaleTintBubble.y,
                                    lookLight.PaleTintBubble.z, static_cast<float>(pocketCount)};

            const std::size_t interactorCount =
                std::min<std::size_t>(16u, primaryOcean->OceanInteractors.size());
            for (std::size_t i = 0u; i < interactorCount; ++i)
            {
                const auto& obj = primaryOcean->OceanInteractors[i];
                ubo->InteractorPosRad[i] = {obj.PositionW.x, obj.PositionW.y, obj.PositionW.z,
                                            std::max(0.0f, obj.Radius)};
                ubo->InteractorVel[i] = {obj.VelocityW.x, obj.VelocityW.y, obj.VelocityW.z,
                                         obj.Radius > 0.05f ? 1.0f : 0.0f};
            }

            cache.OceanBinding.Buffers = {{
                {HashStringId("IntertidalOceanUBO"), uboAlloc.Buffer, uboAlloc.Offset, sizeof(IntertidalOceanUBO)},
            }};

            Engine::Renderer::DrawCommand oceanCmd{};
            oceanCmd.InternedPipeline = m_OceanPipelineId;
            oceanCmd.PipelineMeta = &m_OceanShaderMeta;
            oceanCmd.Geometry.AltGeom.IB = m_OceanIndices;
            oceanCmd.Geometry.AltGeom.IndexType = Rendering::IndexType::Uint32;
            oceanCmd.IndexCount = m_OceanIndexCount;
            oceanCmd.InstanceCount = 1u;
            oceanCmd.Bindings.Buffers = cache.OceanBinding.Buffers;
            services.EmitForwardCommand(context.ViewId, oceanCmd, Engine::Renderer::ForwardDrawDepth::ColourPass);
            services.NotifyUnversionedMotion(context.ViewId);
        }
    }

    // 2. Emit each active 3D Intertidal pocket composite draw.
    std::vector<std::uint8_t> hdrBytes;
    std::vector<std::uint8_t> depthBytes;
    std::size_t pocketIdx = 0u;

    for (const auto& vp : visiblePockets)
    {
        const auto& entry = *vp.Entry;
        const auto& mapping = vp.Mapping;
        if (entry.RenderedFlag)
            entry.RenderedFlag->store(true, std::memory_order_relaxed);

        const std::string hdrRgName = "Intertidal.SceneHdr." + std::to_string(pocketIdx);
        const std::string depthRgName = "Intertidal.SceneDepth." + std::to_string(pocketIdx);
        const std::string hdrUploadName = "Intertidal.SceneHdrUpload." + std::to_string(pocketIdx);
        const std::string depthUploadName = "Intertidal.SceneDepthUpload." + std::to_string(pocketIdx);
        ++pocketIdx;

        const float scale = (entry.ResolutionScale > 0.0f) ? entry.ResolutionScale : 0.75f;
        const std::uint32_t maxDim = (scale >= 1.0f) ? 1280u : ((scale <= 0.56f) ? 896u : 1152u);
        float rH = std::max(64.0f, baseH * scale);
        float rW = rH * mapping.Aspect;
        if (rW > static_cast<float>(maxDim))
        {
            rW = static_cast<float>(maxDim);
            rH = std::max(64.0f, rW / mapping.Aspect);
        }
        if (rH > static_cast<float>(maxDim))
        {
            rH = static_cast<float>(maxDim);
            rW = std::max(64.0f, rH * mapping.Aspect);
        }
        const std::uint32_t renderW = std::max(64u, static_cast<std::uint32_t>(std::lround(rW)));
        const std::uint32_t renderH = std::max(64u, static_cast<std::uint32_t>(std::lround(rH)));

        Rendering::TextureHandle boundHdrTex{};
        Rendering::TextureHandle boundDepthTex{};
        Rendering::RenderGraph::RGTexture hdrRG{};
        Rendering::RenderGraph::RGTexture depthRG{};
        bool usedZeroCopy = false;

#if defined(__APPLE__) && defined(GE_INTERTIDAL_HAS_WGPU)
        if (m_Device && !m_ZeroCopyUnsupported)
        {
            GpuNativeMetalTextureInfo hdrInfo{};
            GpuNativeMetalTextureInfo depthInfo{};
            bool gpuRendered = false;
            {
                std::lock_guard<std::mutex> sLock(*entry.SessionMutex);
                if (entry.Session->IsReady())
                {
                    gpuRendered = entry.Session->RenderViewGpuOnly(
                        static_cast<std::uint64_t>(context.ViewId), mapping.Camera,
                        renderW, renderH, hdrInfo, depthInfo);
                }
            }
            if (gpuRendered && hdrInfo.NativeTexture && depthInfo.NativeTexture)
            {
                std::lock_guard<std::mutex> lock(m_TexturesMutex);
                auto& texSlot = m_EntityViewTextures[MakeTextureKey(entry.EntityKey, context.ViewId)];
                if (texSlot.ImportedW != hdrInfo.Width || texSlot.ImportedH != hdrInfo.Height)
                {
                    for (auto& imported : texSlot.ImportedSlots)
                    {
                        if (imported.HdrTex.IsValid())
                            m_Device->DestroyTexture(imported.HdrTex);
                        if (imported.DepthTex.IsValid())
                            m_Device->DestroyTexture(imported.DepthTex);
                        imported = {};
                    }
                    texSlot.ImportedW = hdrInfo.Width;
                    texSlot.ImportedH = hdrInfo.Height;
                }

                ImportedRingSlot* matched = nullptr;
                ImportedRingSlot* empty = nullptr;
                for (auto& imported : texSlot.ImportedSlots)
                {
                    if (imported.HdrTex.IsValid() && imported.DepthTex.IsValid() &&
                        imported.HdrPtr == hdrInfo.NativeTexture &&
                        imported.DepthPtr == depthInfo.NativeTexture)
                    {
                        matched = &imported;
                        break;
                    }
                    if (!empty && !imported.HdrTex.IsValid() && !imported.DepthTex.IsValid())
                        empty = &imported;
                }

                if (!matched)
                {
                    ImportedRingSlot& target = empty ? *empty : texSlot.ImportedSlots[0];
                    if (target.HdrTex.IsValid())
                        m_Device->DestroyTexture(target.HdrTex);
                    if (target.DepthTex.IsValid())
                        m_Device->DestroyTexture(target.DepthTex);
                    target = {};

                    Rendering::IDevice::ExternalNativeTextureDesc hdrDesc{};
                    hdrDesc.NativeDevice = hdrInfo.NativeDevice;
                    hdrDesc.NativeTexture = hdrInfo.NativeTexture;
                    hdrDesc.Width = hdrInfo.Width;
                    hdrDesc.Height = hdrInfo.Height;
                    hdrDesc.Format = Rendering::TextureFormat::R16G16B16A16_FLOAT;
                    hdrDesc.Usage = Rendering::TextureUsage::ShaderResource;
                    hdrDesc.DebugName = "Intertidal.SceneHdr.External";

                    Rendering::IDevice::ExternalNativeTextureDesc depthDesc{};
                    depthDesc.NativeDevice = depthInfo.NativeDevice;
                    depthDesc.NativeTexture = depthInfo.NativeTexture;
                    depthDesc.Width = depthInfo.Width;
                    depthDesc.Height = depthInfo.Height;
                    depthDesc.Format = Rendering::TextureFormat::R32_FLOAT;
                    depthDesc.Usage = Rendering::TextureUsage::ShaderResource;
                    depthDesc.DebugName = "Intertidal.SceneDepth.External";

                    target.HdrTex = m_Device->ImportExternalNativeTexture(hdrDesc);
                    target.DepthTex = m_Device->ImportExternalNativeTexture(depthDesc);
                    if (target.HdrTex.IsValid() && target.DepthTex.IsValid())
                    {
                        target.HdrPtr = hdrInfo.NativeTexture;
                        target.DepthPtr = depthInfo.NativeTexture;
                        matched = &target;
                    }
                    else
                    {
                        if (target.HdrTex.IsValid())
                            m_Device->DestroyTexture(target.HdrTex);
                        if (target.DepthTex.IsValid())
                            m_Device->DestroyTexture(target.DepthTex);
                        target = {};
                        m_ZeroCopyUnsupported = true;
                    }
                }

                if (matched && matched->HdrTex.IsValid() && matched->DepthTex.IsValid())
                {
                    if (hdrInfo.NativeQueue != nullptr)
                    {
                        if (!m_Device->SynchronizeExternalNativeQueue(hdrInfo.NativeQueue))
                        {
                            std::lock_guard<std::mutex> sLock(*entry.SessionMutex);
                            entry.Session->WaitForGpu();
                        }
                    }
                    hdrRG = context.Frame->ImportExternalTexture(
                        hdrRgName.c_str(), matched->HdrTex,
                        Rendering::ResourceState::ShaderResource);
                    depthRG = context.Frame->ImportExternalTexture(
                        depthRgName.c_str(), matched->DepthTex,
                        Rendering::ResourceState::ShaderResource);
                    boundHdrTex = matched->HdrTex;
                    boundDepthTex = matched->DepthTex;
                    usedZeroCopy = true;
                }
            }
        }
#endif

        if (!usedZeroCopy)
        {
            bool rendered = false;
            {
                std::lock_guard<std::mutex> sLock(*entry.SessionMutex);
                if (entry.Session->IsReady())
                {
                    rendered = entry.Session->RenderViewHdrAndDepth(
                        static_cast<std::uint64_t>(context.ViewId), mapping.Camera,
                        renderW, renderH, hdrBytes, depthBytes);
                }
            }
            if (!rendered || hdrBytes.empty() || depthBytes.empty())
                continue;

            EntityViewTextures texSlot{};
            {
                std::lock_guard<std::mutex> lock(m_TexturesMutex);
                if (!EnsureEntityViewTextures(entry.EntityKey, context.ViewId, renderW, renderH, texSlot))
                    continue;
            }

            if (!UploadTextureBytes(*context.Frame, hdrUploadName.c_str(), texSlot.HdrTex,
                                    hdrRgName.c_str(), hdrBytes.data(), renderW, renderH, 8u,
                                    texSlot.Initialized, hdrRG) ||
                !UploadTextureBytes(*context.Frame, depthUploadName.c_str(), texSlot.DepthTex,
                                    depthRgName.c_str(), depthBytes.data(), renderW, renderH, 4u,
                                    texSlot.Initialized, depthRG))
            {
                continue;
            }
            boundHdrTex = texSlot.HdrTex;
            boundDepthTex = texSlot.DepthTex;
        }

        const auto uboAlloc = context.Frame->AllocUpload(sizeof(IntertidalSceneUBO), 256u);
        if (!uboAlloc.Valid())
            continue;

        const float exposure = displayScale * (entry.ViewMode == IntertidalViewMode::Beauty ? 1.02f : 1.0f);

        const bool usePostOceanOverlay = entry.HasSceneOcean && m_PostOceanPipelineId.IsValid();
        const float pocketVpW = std::max(64.0f, baseH * mapping.Aspect);
        const float pocketVpH = std::max(64.0f, baseH);

        const float renderTanHalfFovX =
            mapping.TanHalfFovY * (static_cast<float>(renderW) / static_cast<float>(renderH));

        auto* ubo = static_cast<IntertidalSceneUBO*>(uboAlloc.Ptr);
        ubo->ViewProjRel = activeViewProjRel;
        ubo->EyeRelScale = Mathematics::Vector4{
            mapping.EyeRel.x, mapping.EyeRel.y, mapping.EyeRel.z, mapping.UniformScale};
        ubo->CamForwardTanX = Mathematics::Vector4{
            mapping.CamForwardW.x, mapping.CamForwardW.y, mapping.CamForwardW.z, renderTanHalfFovX};
        ubo->CamRightTanY = Mathematics::Vector4{
            mapping.CamRightW.x, mapping.CamRightW.y, mapping.CamRightW.z, mapping.TanHalfFovY};
        ubo->CamUpExposure = Mathematics::Vector4{
            mapping.CamUpW.x, mapping.CamUpW.y, mapping.CamUpW.z, exposure};
        ubo->PostOceanParams = Mathematics::Vector4{
            usePostOceanOverlay ? 1.0f : 0.0f, pocketVpW, pocketVpH, 0.0f};

        auto& storage = cache.Bindings.emplace_back();
        storage.Buffers = {{
            {HashStringId("IntertidalSceneUBO"), uboAlloc.Buffer, uboAlloc.Offset, sizeof(IntertidalSceneUBO)},
        }};
        storage.Textures = {{
            {HashStringId("uIntertidalHdr"), boundHdrTex, m_LinearSampler},
            {HashStringId("uIntertidalDepth"), boundDepthTex, m_PointSampler},
        }};

        Engine::Renderer::DrawCommand cmd{};
        cmd.InternedPipeline = usePostOceanOverlay ? m_PostOceanPipelineId : m_PipelineId;
        cmd.PipelineMeta = &m_ShaderMeta;
        cmd.Geometry.AltGeom.IB = m_TriangleIndices;
        cmd.Geometry.AltGeom.IndexType = Rendering::IndexType::Uint16;
        cmd.IndexCount = 3u;
        cmd.InstanceCount = 1u;
        cmd.Bindings.Buffers = storage.Buffers;
        cmd.Bindings.Textures = storage.Textures;

        services.EmitForwardSampledRead(*context.Frame, context.ViewId, hdrRG);
        services.EmitForwardSampledRead(*context.Frame, context.ViewId, depthRG);
        if (usePostOceanOverlay)
            services.EmitLateForwardCommand(context.ViewId, cmd);
        else
            services.EmitForwardCommand(context.ViewId, cmd, Engine::Renderer::ForwardDrawDepth::ColourPass);
        services.NotifyUnversionedMotion(context.ViewId);
    }

    // 3. Emit fullscreen underwater absorption, caustics, Snell's window, and waterline split.
    if (primaryOcean && primaryOcean->EnableUnderwater && hasOceanCamMap &&
        m_UnderwaterPipelineId.IsValid() && m_TriangleIndices.IsValid())
    {
        const Mathematics::WorldPosition eyeWp = Engine::Renderer::CameraEye(*camera);
        const float maxWaveBand = (0.28f + 0.14f * std::max(0.0f, primaryOcean->OpenSeaWaveHeight)) *
                                  oceanCamMap.UniformScale;
        if (static_cast<float>(eyeWp.Y) <= primaryOcean->EntityOriginWorld.y + maxWaveBand + 0.35f)
        {
            const auto uboAlloc = context.Frame->AllocUpload(sizeof(IntertidalUnderwaterUBO), 256u);
            if (uboAlloc.Valid())
            {
                const Mathematics::Quaternion invRot = primaryOcean->Rotation.Normalized().Conjugated();
                const IntertidalWaveState waveState = BuildWaveState(
                    primaryOcean->SimTime,
                    std::max(0.0f, primaryOcean->Settings.MotionWaves),
                    primaryOcean->Settings.EmissionAmount,
                    0.0f, 0.0f);
                const OceanLookAndLight lookLight =
                    ResolveOceanLookAndLight(primaryOcean->Settings, primaryOcean->Rotation);

                auto* ubo = static_cast<IntertidalUnderwaterUBO*>(uboAlloc.Ptr);
                *ubo = {};
                ubo->InvViewProjRel = invViewProjRel;
                ubo->EyeRelTime = {oceanCamMap.EyeRel.x, oceanCamMap.EyeRel.y, oceanCamMap.EyeRel.z,
                                   primaryOcean->SimTime};
                ubo->EyeWorldScale = {static_cast<float>(eyeWp.X), static_cast<float>(eyeWp.Y),
                                      static_cast<float>(eyeWp.Z), oceanCamMap.UniformScale};
                ubo->EntityOriginFog = {primaryOcean->EntityOriginWorld.x,
                                        primaryOcean->EntityOriginWorld.y,
                                        primaryOcean->EntityOriginWorld.z,
                                        std::max(0.005f, primaryOcean->UnderwaterFogDensity)};
                ubo->EntityInvRotQuat = {invRot.GetGLM().x, invRot.GetGLM().y, invRot.GetGLM().z, invRot.GetGLM().w};
                ubo->ViewportExposure = {viewportW, viewportH, displayScale * 1.02f,
                                         std::max(0.0f, primaryOcean->OpenSeaWaveHeight)};
                ubo->ScatterClarity = {lookLight.ScatterRipples.x, lookLight.ScatterRipples.y,
                                       lookLight.ScatterRipples.z,
                                       std::max(0.25f, primaryOcean->Settings.WaterClarity)};
                ubo->AbsorbFog = {lookLight.AbsorbRefl.x, lookLight.AbsorbRefl.y, lookLight.AbsorbRefl.z,
                                  std::max(0.005f, primaryOcean->UnderwaterFogDensity)};
                ubo->SunDirPad = {lookLight.SunDirYUp.x, lookLight.SunDirYUp.y, lookLight.SunDirYUp.z, 0.0f};
                ubo->SunColorPad = {lookLight.SunColor.x, lookLight.SunColor.y, lookLight.SunColor.z, 0.0f};
                ubo->SkyLightPad = {lookLight.SkyLight.x, lookLight.SkyLight.y, lookLight.SkyLight.z, 0.0f};
                ubo->SunInWaterPad = {lookLight.SunInWater.x, lookLight.SunInWater.y, lookLight.SunInWater.z, 0.0f};
                ubo->DuskGlowPad = {lookLight.DuskGlow.x, lookLight.DuskGlow.y, lookLight.DuskGlow.z, 0.0f};
                ubo->Swell = {waveState.Swell[0], waveState.Swell[1], waveState.Swell[2], waveState.Swell[3]};
                for (std::size_t i = 0u; i < 8u; ++i)
                {
                    ubo->Surges[i] = {waveState.Surges[i][0], waveState.Surges[i][1],
                                      waveState.Surges[i][2], waveState.Surges[i][3]};
                }
                for (std::size_t i = 0u; i < 12u; ++i)
                {
                    ubo->ChopWaves[i] = {waveState.ChopWaves[i][0], waveState.ChopWaves[i][1],
                                         waveState.ChopWaves[i][2], waveState.ChopWaves[i][3]};
                    ubo->ChopState[i] = {waveState.ChopState[i][0], waveState.ChopState[i][1],
                                         waveState.ChopState[i][2], waveState.ChopState[i][3]};
                }

                cache.UnderwaterBinding.Buffers = {{
                    {HashStringId("IntertidalUnderwaterUBO"), uboAlloc.Buffer, uboAlloc.Offset,
                     sizeof(IntertidalUnderwaterUBO)},
                }};

                Engine::Renderer::DrawCommand uwCmd{};
                uwCmd.InternedPipeline = m_UnderwaterPipelineId;
                uwCmd.PipelineMeta = &m_UnderwaterShaderMeta;
                uwCmd.Geometry.AltGeom.IB = m_TriangleIndices;
                uwCmd.Geometry.AltGeom.IndexType = Rendering::IndexType::Uint16;
                uwCmd.IndexCount = 3u;
                uwCmd.InstanceCount = 1u;
                uwCmd.Bindings.Buffers = cache.UnderwaterBinding.Buffers;
                services.EmitForwardCommand(context.ViewId, uwCmd, Engine::Renderer::ForwardDrawDepth::ColourPass);
                services.NotifyUnversionedMotion(context.ViewId);
            }
        }
    }
}

} // namespace GameEngine::Intertidal
