#include "Ocean/LakeRenderFeature.h"

#include "Engine/Rendering/Pipeline/PipelineResourceNames.h"
#include "Engine/Rendering/Pipeline/RenderPipelineNodes.h"
#include "Engine/Rendering/Pipeline/ViewExposureHistory.h"
#include "Engine/Rendering/RenderServices.h"
#include "Engine/Rendering/TextureService.h"
#include "Logger/Logger.h"
#include "Ocean/LakeSimulationMath.h"
#include "Ocean/WaterRippleFeature.h"
#include "Rendering/Core/CommandList.h"
#include "Rendering/Core/Device.h"
#include "Rendering/Core/Pipeline/PipelineDescTranslator.h"
#include "Rendering/Materials/Shader/ShaderLayoutShape.h"
#include "Rendering/Passes/MsaaColorResolvePass.h"
#include "Rendering/ShaderCache/ShaderPackageIO.h"

#include <algorithm>
#include <cmath>
#include <cstring>

namespace GameEngine::Ocean
{
namespace
{
constexpr uint32_t kAtlasSize = 256u;
constexpr uint32_t kAtlasMipLevels = 9u;

void BuildWrapBoxMip(const std::vector<uint8_t>& src, uint32_t srcSize, std::vector<uint8_t>& dst)
{
    const uint32_t dstSize = std::max(1u, srcSize >> 1u);
    dst.resize(static_cast<size_t>(dstSize) * dstSize * 4u);
    for (uint32_t y = 0; y < dstSize; ++y)
    {
        const uint32_t sy0 = (y * 2u) % srcSize;
        const uint32_t sy1 = (y * 2u + 1u) % srcSize;
        for (uint32_t x = 0; x < dstSize; ++x)
        {
            const uint32_t sx0 = (x * 2u) % srcSize;
            const uint32_t sx1 = (x * 2u + 1u) % srcSize;
            const size_t i00 = (static_cast<size_t>(sy0) * srcSize + sx0) * 4u;
            const size_t i10 = (static_cast<size_t>(sy0) * srcSize + sx1) * 4u;
            const size_t i01 = (static_cast<size_t>(sy1) * srcSize + sx0) * 4u;
            const size_t i11 = (static_cast<size_t>(sy1) * srcSize + sx1) * 4u;
            const size_t out = (static_cast<size_t>(y) * dstSize + x) * 4u;
            for (size_t c = 0; c < 4u; ++c)
            {
                const uint32_t sum = static_cast<uint32_t>(src[i00 + c]) + src[i10 + c] +
                                     src[i01 + c] + src[i11 + c] + 2u;
                dst[out + c] = static_cast<uint8_t>(sum >> 2u);
            }
        }
    }
}

void FillLakeParamsGPU(const LakeSnapshot& snap,
                       const LakeLightingState& lighting,
                       bool planarAvailable,
                       const WaterRippleGpuBinding* rippleBinding,
                       LakeParamsGPU& out)
{
    const auto& s = snap.Surface;
    const float cosYaw = std::cos(snap.YawRadians);
    const float sinYaw = std::sin(snap.YawRadians);
    const float hx = std::max(0.25f, snap.ScaledHalfExtents.x);
    const float hz = std::max(0.25f, snap.ScaledHalfExtents.y);
    const uint32_t divs = std::clamp(s.GridDivisions, 16u, 192u);
    constexpr float kDegToRad = 3.14159265358979323846f / 180.0f;
    const float windRad = s.WindDirectionDegrees * kDegToRad;

    out.CenterYaw = {snap.Center.x, snap.Center.y, snap.Center.z, cosYaw};
    out.ExtentsSin = {hx, hz, sinYaw, std::clamp(s.EdgeFeather, 0.0f, 0.5f)};
    out.GridShapeWind = {static_cast<float>(divs),
                         s.Shape == Components::LakeShape::Rectangle ? 1.0f : 0.0f,
                         std::clamp(s.WindSpeed, 0.0f, 3.0f),
                         windRad};
    out.TimeClarity = {lighting.TimeSeconds,
                       std::clamp(s.Clarity, 0.1f, 4.0f),
                       std::clamp(s.SwellAmplitude, 0.0f, 3.0f),
                       std::clamp(s.RippleStrength, 0.0f, 2.5f)};
    out.AbsorptionRefr = {std::max(0.0f, s.Absorption.r),
                          std::max(0.0f, s.Absorption.g),
                          std::max(0.0f, s.Absorption.b),
                          std::clamp(s.RefractionStrength, 0.0f, 2.0f)};
    out.BasinTintPolar = {std::max(0.0f, s.BasinTint.r),
                          std::max(0.0f, s.BasinTint.g),
                          std::max(0.0f, s.BasinTint.b),
                          s.PolarizingFilter ? 1.0f : 0.0f};
    out.SkyReturnTintCaustics = {std::max(0.0f, s.SkyReturnTint.r),
                                 std::max(0.0f, s.SkyReturnTint.g),
                                 std::max(0.0f, s.SkyReturnTint.b),
                                 std::clamp(s.CausticsStrength, 0.0f, 3.0f)};
    out.ShoreReflect = {std::clamp(s.ShoreFoamWidth, 0.0f, 2.0f),
                        std::clamp(s.ShoreFoamStrength, 0.0f, 2.0f),
                        std::clamp(s.PlanarReflectionStrength, 0.0f, 2.0f),
                        planarAvailable ? 1.0f : 0.0f};
    out.GlitterMisc = {std::clamp(s.SunGlitterStrength, 0.0f, 3.0f),
                       static_cast<float>(kAtlasMipLevels - 1u),
                       0.0f,
                       0.0f};

    const float sunLen = std::max(1e-5f, lighting.SunDirToLight.Length());
    out.SunDir = {lighting.SunDirToLight.x / sunLen,
                  lighting.SunDirToLight.y / sunLen,
                  lighting.SunDirToLight.z / sunLen,
                  1.0f};
    out.SunColor = {std::max(0.0f, lighting.SunColor.x),
                    std::max(0.0f, lighting.SunColor.y),
                    std::max(0.0f, lighting.SunColor.z),
                    1.0f};
    out.SkyHorizon = {std::max(0.0f, lighting.SkyHorizon.x),
                      std::max(0.0f, lighting.SkyHorizon.y),
                      std::max(0.0f, lighting.SkyHorizon.z),
                      1.0f};
    out.SkyZenith = {std::max(0.0f, lighting.SkyZenith.x),
                     std::max(0.0f, lighting.SkyZenith.y),
                     std::max(0.0f, lighting.SkyZenith.z),
                     1.0f};
    out.WhirlpoolPose = {s.WhirlpoolOffsetXZ.x,
                         s.WhirlpoolOffsetXZ.y,
                         std::clamp(s.WhirlpoolRadius, 0.3f, 20.0f),
                         std::clamp(s.WhirlpoolDepth, 0.1f, 10.0f)};
    out.WhirlpoolCtrl = {s.WhirlpoolEnabled ? 1.0f : 0.0f,
                         std::clamp(s.WhirlpoolStrength, 0.0f, 2.0f),
                         0.0f,
                         0.0f};
    if (rippleBinding && rippleBinding->Texture.IsValid())
    {
        out.RippleBoundsXZ = rippleBinding->BoundsXZ;
        out.RippleParams = {rippleBinding->WaterParams.x, rippleBinding->WaterParams.y,
                            rippleBinding->WaterParams.z, 1.0f};
    }
    else
    {
        out.RippleBoundsXZ = {0.0f, 0.0f, 0.0f, 0.0f};
        out.RippleParams = {0.0f, 0.25f, 2.0f, 0.0f};
    }
}

} // namespace

void LakeRenderFeature::SyncLakes(Engine::Renderer::RenderServices& services, uint64_t worldId,
                                  std::span<const LakeSnapshot> lakes, const LakeLightingState& lighting)
{
    std::lock_guard lock(m_Mutex);
    m_Services = &services;
    if (lakes.empty())
    {
        m_Worlds.Erase(worldId);
        return;
    }
    auto& entry = m_Worlds.GetOrInsert(worldId);
    entry.Lakes.assign(lakes.begin(), lakes.end());
    entry.Lighting = lighting;
}

void LakeRenderFeature::ClearWorld(uint64_t worldId)
{
    std::lock_guard lock(m_Mutex);
    m_Worlds.Erase(worldId);
}

bool LakeRenderFeature::HasLakesInWorld(uint64_t worldId) const
{
    std::lock_guard lock(m_Mutex);
    const auto* entry = m_Worlds.Find(worldId);
    return entry && !entry->Lakes.empty();
}

bool LakeRenderFeature::IsPlanarReflectionView(::GameEngine::Rendering::ViewId viewId) const
{
    return m_PlanarReflection.IsReflectionView(viewId);
}

void LakeRenderFeature::OnDeviceRebuilt(Rendering::IDevice* /*device*/)
{
    m_PipelineDevice = nullptr;
    m_LakePipelineId = {};
    m_PipelineAttempted = false;
    m_PipelineReady = false;
    m_LastAtlasHandle = {};
    m_LastFallbackHandle = {};
    m_AtlasUploaded = false;
    m_FallbackUploaded = false;
    m_SceneGrab.OnDeviceRebuilt();
}

void LakeRenderFeature::EnsureAtlasMipData()
{
    if (!m_AtlasMips.empty())
        return;
    m_AtlasMips.resize(kAtlasMipLevels);
    m_AtlasMips[0] = GenerateLakeSurfaceAtlas(kAtlasSize);
    uint32_t size = kAtlasSize;
    for (uint32_t mip = 1; mip < kAtlasMipLevels; ++mip)
    {
        BuildWrapBoxMip(m_AtlasMips[mip - 1u], size, m_AtlasMips[mip]);
        size = std::max(1u, size >> 1u);
    }
}

bool LakeRenderFeature::EnsureRenderPipeline(Rendering::IDevice& device)
{
    using namespace Rendering;
    if (m_PipelineDevice != &device)
    {
        m_PipelineDevice = &device;
        m_LakePipelineId = {};
        m_PipelineAttempted = false;
        m_PipelineReady = false;
    }
    if (m_PipelineAttempted)
        return m_PipelineReady;
    m_PipelineAttempted = true;

    ShaderPackage pkg{};
    std::string err;
    if (!LoadShaderPkg("Shaders/lake_surface.shaderpkg", device.PreferredShaderSource(), pkg, &err))
    {
        Logger::Log::Warning("LakeRenderFeature: failed to load Shaders/lake_surface.shaderpkg: {}", err);
        return false;
    }
    const auto itVs = pkg.stageBytes.find("vs");
    const auto itFs = pkg.stageBytes.find("fs");
    if (itVs == pkg.stageBytes.end() || itVs->second.empty() ||
        itFs == pkg.stageBytes.end() || itFs->second.empty())
    {
        Logger::Log::Warning("LakeRenderFeature: incomplete stages in Shaders/lake_surface.shaderpkg");
        return false;
    }

    constexpr uint32_t kVertFrag = kShaderStageVertex | kShaderStageFragment;
    DescriptorSetLayoutDesc set0{};
    set0.bindings = {
        {0u, DescriptorType::CombinedImageSampler, 1u, kVertFrag},           // uSurfaceAtlas
        {1u, DescriptorType::CombinedImageSampler, 1u, kShaderStageFragment},// uSceneColor
        {2u, DescriptorType::CombinedImageSampler, 1u, kShaderStageFragment},// uSceneDepth
        {3u, DescriptorType::CombinedImageSampler, 1u, kShaderStageFragment},// uPlanarReflection
        {4u, DescriptorType::CombinedImageSampler, 1u, kShaderStageFragment},// uRippleMap
        {7u, DescriptorType::UniformBuffer, 1u, kVertFrag},                  // ViewParams
        {8u, DescriptorType::UniformBuffer, 1u, kVertFrag},                  // LakeParams
        {9u, DescriptorType::StorageBuffer, 1u, kShaderStageFragment},       // ExposureHistory
    };
    set0.bindings[0].imageFilterableFloat = true;
    set0.bindings[1].imageFilterableFloat = true;
    set0.bindings[2].imageFilterableFloat = true;
    set0.bindings[3].imageFilterableFloat = true;
    set0.bindings[4].imageFilterableFloat = true;
    set0.debugName = "LakeSurface.Set0";
    ApplyMetaImageShapeToLayout(pkg.meta, set0);

    m_LakeSet0Desc = {};
    m_LakeSet0Desc.layout = set0;
    m_LakeSet0Desc.transient = true;
    m_LakeSet0Desc.debugName = "LakeSurface.Set0.DS";

    PipelineDesc pipe{};
    pipe.type = PipelineType::Graphics;
    pipe.vertexShader = itVs->second;
    pipe.pixelShader = itFs->second;
    pipe.descriptorSetLayouts.push_back(set0);
    pipe.rasterizationSamples = 1u;
    pipe.EnableDepthTest(true, CompareOp::GreaterOrEqual);
    pipe.depthStencilState.depthWriteEnable = false;
    pipe.SetCullingMode(CullModeFlagBits::None);
    pipe.EnableBlending(true, BlendFactor::SrcAlpha, BlendFactor::OneMinusSrcAlpha);
    pipe.AddDynamicState(DynamicState::Viewport);
    pipe.AddDynamicState(DynamicState::Scissor);
    pipe.debugName = "LakeSurface_Pipe";

    m_LakePipelineId = PipelineDescTranslator::InternGraphics(device, pipe);
    m_PipelineReady = m_LakePipelineId.IsValid();
    return m_PipelineReady;
}

void LakeRenderFeature::DeclarePlanarReflectionForView(Engine::Renderer::Pipeline::ViewDeclare& d)
{
    if (d.View.purpose == ::GameEngine::Rendering::ViewPurpose::UtilityCapture ||
        m_PlanarReflection.IsReflectionView(d.View.id))
    {
        return;
    }

    float waterY = 0.0f;
    float scale = 0.5f;
    bool wantsPlanar = false;
    {
        std::lock_guard lock(m_Mutex);
        const auto* entry = m_Worlds.Find(d.View.worldId);
        if (!entry || entry->Lakes.empty())
            return;
        for (const auto& lake : entry->Lakes)
        {
            if (lake.Surface.PlanarReflections)
            {
                waterY = lake.Center.y;
                scale = lake.Surface.PlanarReflectionScale;
                wantsPlanar = true;
                break;
            }
        }
    }
    if (!wantsPlanar)
        return;

    auto& rs = d.Services;
    const auto* mainCam = rs.Views().FindCameraData(d.View.cameraId);
    if (!mainCam)
        return;

    m_PlanarReflection.EnsureCullViewProvider(
        rs.Views(),
        [this, &rs](const ::GameEngine::Rendering::ViewDesc& source,
                    const ::GameEngine::Rendering::CameraData& camera,
                    std::vector<Engine::Renderer::ViewRegistry::DerivedCullView>& out)
        {
            float lakeY = 0.0f;
            {
                std::lock_guard lock(m_Mutex);
                const auto* entry = m_Worlds.Find(source.worldId);
                if (!entry || entry->Lakes.empty())
                    return;
                bool any = false;
                for (const auto& l : entry->Lakes)
                {
                    if (l.Surface.PlanarReflections)
                    {
                        lakeY = l.Center.y;
                        any = true;
                        break;
                    }
                }
                if (!any)
                    return;
            }
            if (source.purpose != ::GameEngine::Rendering::ViewPurpose::UtilityCapture &&
                !m_PlanarReflection.IsReflectionView(source.id))
            {
                (void)rs;
                m_PlanarReflection.AppendMirrorCullView(source.id, camera, lakeY, out);
            }
        });

    m_PlanarReflection.DeclareForView(d, waterY, scale);
}

void LakeRenderFeature::RequestRenderPipelines(Rendering::IDevice& device,
                                               const Rendering::PipelineFormatKey& colorTargetsFormats,
                                               const Rendering::PipelineFormatKey* grabSourceFormats)
{
    if (grabSourceFormats)
        m_SceneGrab.RequestPipeline(device, *grabSourceFormats);
    if (EnsureRenderPipeline(device))
        device.RequestGraphicsPipeline(m_LakePipelineId, colorTargetsFormats);
}

bool LakeRenderFeature::DeclareSharedTexturesRG(Rendering::RenderGraph::RGFrame& frame,
                                                Rendering::IDevice& device,
                                                Rendering::RenderGraph::RGTexture& outAtlas,
                                                Rendering::RenderGraph::RGTexture& outFallback)
{
    using namespace Rendering;
    EnsureAtlasMipData();

    TextureDesc atlasDesc{};
    atlasDesc.width = kAtlasSize;
    atlasDesc.height = kAtlasSize;
    atlasDesc.depth = 1u;
    atlasDesc.mipLevels = kAtlasMipLevels;
    atlasDesc.arrayLayers = 1u;
    atlasDesc.sampleCount = 1u;
    atlasDesc.format = static_cast<uint32_t>(TextureFormat::RGBA8_UNORM);
    atlasDesc.usage = static_cast<uint32_t>(TextureUsage::TransferDst | TextureUsage::ShaderResource);
    atlasDesc.persistent = true;
    atlasDesc.debugName = "Lake.SurfaceAtlas";
    outAtlas = frame.ImportPersistentTexture("Lake.SurfaceAtlas", atlasDesc);
    if (!outAtlas.IsValid())
        return false;

    const TextureHandle physicalAtlas = frame.PhysicalTexture(outAtlas);
    if (!physicalAtlas.IsValid())
        return false;

    if (!m_AtlasUploaded || physicalAtlas != m_LastAtlasHandle)
    {
        const size_t rowAlign = std::max<size_t>(4u, device.GetCapabilities().textureCopyRowPitchAlignment);
        size_t totalBytes = 0u;
        struct MipCopy
        {
            uint32_t Mip = 0u;
            uint32_t Size = 0u;
            size_t Offset = 0u;
            size_t RowPitch = 0u;
        };
        std::vector<MipCopy> copies;
        copies.reserve(kAtlasMipLevels);
        uint32_t mipSize = kAtlasSize;
        for (uint32_t m = 0; m < kAtlasMipLevels; ++m)
        {
            const size_t srcRowBytes = static_cast<size_t>(mipSize) * 4u;
            const size_t rowPitch = ((srcRowBytes + rowAlign - 1u) / rowAlign) * rowAlign;
            totalBytes = ((totalBytes + 15u) / 16u) * 16u;
            copies.push_back({m, mipSize, totalBytes, rowPitch});
            totalBytes += rowPitch * static_cast<size_t>(mipSize);
            mipSize = std::max(1u, mipSize >> 1u);
        }

        const auto staging = frame.AllocUpload(totalBytes, std::max<uint64_t>(rowAlign, 16u));
        if (staging.Valid())
        {
            auto* dstBase = static_cast<uint8_t*>(staging.Ptr);
            for (const auto& mc : copies)
            {
                const size_t srcRowBytes = static_cast<size_t>(mc.Size) * 4u;
                const uint8_t* srcPtr = m_AtlasMips[mc.Mip].data();
                for (uint32_t y = 0; y < mc.Size; ++y)
                {
                    std::memcpy(dstBase + mc.Offset + static_cast<size_t>(y) * mc.RowPitch,
                                srcPtr + static_cast<size_t>(y) * srcRowBytes, srcRowBytes);
                }
            }
            const auto rgTex = outAtlas;
            frame.AddPass(
                "Lake.SurfaceAtlas.Upload", PassPhase::kDefault,
                [rgTex](RenderGraph::RGPassBuilder& p) {
                    p.Write(rgTex, RenderGraph::RGTextureWrite::CopyDst);
                },
                [staging, rgTex, copies](RenderGraph::RGContext& ctx) {
                    if (!ctx.Cmd)
                        return;
                    const auto tex = ctx.GetTexture(rgTex);
                    if (!tex.IsValid())
                        return;
                    for (const auto& mc : copies)
                    {
                        ctx.Cmd->CopyBufferToTextureSubresource(
                            staging.Buffer, tex, mc.Mip, 0u, mc.Size, mc.Size,
                            staging.Offset + mc.Offset, mc.RowPitch, 1u, 0u, 0u, 0u,
                            ResourceState::CopyDest);
                    }
                });
            frame.MarkPersistentTextureInitialized(outAtlas);
            m_LastAtlasHandle = physicalAtlas;
            m_AtlasUploaded = true;
        }
    }

    TextureDesc fbDesc{};
    fbDesc.width = 1u;
    fbDesc.height = 1u;
    fbDesc.depth = 1u;
    fbDesc.mipLevels = 1u;
    fbDesc.arrayLayers = 1u;
    fbDesc.sampleCount = 1u;
    fbDesc.format = static_cast<uint32_t>(TextureFormat::RGBA8_UNORM);
    fbDesc.usage = static_cast<uint32_t>(TextureUsage::TransferDst | TextureUsage::ShaderResource);
    fbDesc.persistent = true;
    fbDesc.debugName = "Lake.BlackFallback";
    outFallback = frame.ImportPersistentTexture("Lake.BlackFallback", fbDesc);
    if (!outFallback.IsValid())
        return false;
    const TextureHandle physicalFb = frame.PhysicalTexture(outFallback);
    if (!physicalFb.IsValid())
        return false;

    if (!m_FallbackUploaded || physicalFb != m_LastFallbackHandle)
    {
        const size_t rowAlign = std::max<size_t>(4u, device.GetCapabilities().textureCopyRowPitchAlignment);
        const auto staging = frame.AllocUpload(rowAlign, std::max<uint64_t>(rowAlign, 16u));
        if (staging.Valid())
        {
            std::memset(staging.Ptr, 0, rowAlign);
            const auto rgTex = outFallback;
            frame.AddPass(
                "Lake.BlackFallback.Upload", PassPhase::kDefault,
                [rgTex](RenderGraph::RGPassBuilder& p) {
                    p.Write(rgTex, RenderGraph::RGTextureWrite::CopyDst);
                },
                [staging, rgTex, rowAlign](RenderGraph::RGContext& ctx) {
                    if (!ctx.Cmd)
                        return;
                    const auto tex = ctx.GetTexture(rgTex);
                    if (!tex.IsValid())
                        return;
                    ctx.Cmd->CopyBufferToTextureSubresource(
                        staging.Buffer, tex, 0u, 0u, 1u, 1u, staging.Offset, rowAlign,
                        1u, 0u, 0u, 0u, ResourceState::CopyDest);
                });
            frame.MarkPersistentTextureInitialized(outFallback);
            m_LastFallbackHandle = physicalFb;
            m_FallbackUploaded = true;
        }
    }
    return true;
}

void LakeRenderFeature::DeclareLakesRenderRG(Engine::Renderer::Pipeline::ViewDeclare& d,
                                             Rendering::RenderGraph::RGTexture refractionSource,
                                             Rendering::RenderGraph::RGTexture sceneDepthRG)
{
    using namespace Rendering;
    auto* device = d.Services.GetDevice();
    if (!device || !d.ViewColor.IsValid())
        return;

    std::vector<LakeSnapshot> lakes;
    LakeLightingState lighting{};
    {
        std::lock_guard lock(m_Mutex);
        const auto* entry = m_Worlds.Find(d.View.worldId);
        if (!entry || entry->Lakes.empty())
            return;
        lakes = entry->Lakes;
        lighting = entry->Lighting;
    }

    const auto viewParams = d.ResolveBuffer(Engine::Renderer::Pipeline::Names::Res::ViewParams);
    const auto exposureHistory = Engine::Renderer::Pipeline::ResolveViewExposureHistory(d);
    if (!viewParams.IsValid() || !exposureHistory.IsValid())
        return;

    if (!EnsureRenderPipeline(*device))
        return;

    RenderGraph::RGTexture atlasRG{};
    RenderGraph::RGTexture fallbackRG{};
    if (!DeclareSharedTexturesRG(d.Frame, *device, atlasRG, fallbackRG))
        return;

    const auto grabRG = refractionSource.IsValid()
        ? m_SceneGrab.DeclareForView(d, refractionSource)
        : RenderGraph::RGTexture{};

    const auto* mirror = m_PlanarReflection.Find(d.View.id);
    const bool mirrorReady = mirror && mirror->IsReady(d.Frame.FrameIndex());
    const auto planarRG = mirrorReady
        ? m_PlanarReflection.ImportForSampling(d.Frame, d.View.id)
        : RenderGraph::RGTexture{};

    const RenderGraph::RGTexture sceneColorReadRG = grabRG.IsValid() ? grabRG : fallbackRG;
    const RenderGraph::RGTexture planarReadRG = planarRG.IsValid() ? planarRG : fallbackRG;
    const RenderGraph::RGTexture depthFallbackRG =
        sceneDepthRG.IsValid()
            ? sceneDepthRG
            : d.Frame.ImportExternalTexture("Lake.SceneDepthFallback",
                                            d.Services.GetAreaShadowFallbackTexture(),
                                            ResourceState::DepthSampled, TextureFormat::D32_FLOAT);

    const SamplerHandle linearRepeatSampler = d.Services.Textures().GetSampler(SamplerPreset::LinearRepeat);
    const SamplerHandle linearClampSampler = d.Services.Textures().GetSampler(SamplerPreset::LinearClamp);
    const SamplerHandle pointClampSampler = d.Services.Textures().GetSampler(SamplerPreset::PointClamp);
    if (!linearRepeatSampler.IsValid() || !linearClampSampler.IsValid() || !pointClampSampler.IsValid())
        return;

    auto* rippleFeature = d.Services.GetFeature<WaterRippleFeature>();

    struct DrawLakeItem
    {
        Rendering::BufferHandle Buffer{};
        uint64_t Offset = 0u;
        uint32_t VertexCount = 0u;
        RenderGraph::RGTexture RippleRG{};
    };
    std::vector<DrawLakeItem> drawItems;
    drawItems.reserve(lakes.size());
    for (const auto& snap : lakes)
    {
        const auto alloc = d.Frame.AllocUpload(sizeof(LakeParamsGPU), 256u);
        if (!alloc.Valid())
            continue;
        WaterRippleGpuBinding rippleBinding{};
        const bool hasRipple = rippleFeature &&
                               rippleFeature->DeclareActivePoolForWorldRG(d.Frame, d.View.worldId, snap.Center,
                                                                          rippleBinding) &&
                               rippleBinding.Texture.IsValid();
        const bool usePlanar = mirrorReady && snap.Surface.PlanarReflections && planarRG.IsValid();
        FillLakeParamsGPU(snap, lighting, usePlanar, hasRipple ? &rippleBinding : nullptr,
                          *static_cast<LakeParamsGPU*>(alloc.Ptr));
        const uint32_t divs = std::clamp(snap.Surface.GridDivisions, 16u, 192u);
        drawItems.push_back({alloc.Buffer, alloc.Offset, divs * divs * 6u, hasRipple ? rippleBinding.Texture : fallbackRG});
    }
    if (drawItems.empty())
        return;

    bool canResolveColor = false;
    bool collapseToResolve = false;
    if (d.ViewColor.IsValid() && d.ViewResolve.IsValid() && d.ViewResolve.Id != d.ViewColor.Id)
    {
        const auto& colorInfo = d.Frame.Graph().ResourceDesc(d.ViewColor.Id);
        const auto& resolveInfo = d.Frame.Graph().ResourceDesc(d.ViewResolve.Id);
        if (resolveInfo.SampleCount == 1u)
        {
            if (colorInfo.SampleCount > 1u)
            {
                canResolveColor = Rendering::Passes::CanResolveMsaaColor(
                    static_cast<TextureFormat>(colorInfo.Format), colorInfo.SampleCount,
                    static_cast<TextureFormat>(resolveInfo.Format), resolveInfo.SampleCount);
            }
            else if (d.ResolveFromPipeline)
            {
                collapseToResolve = true;
            }
        }
    }

    const RenderGraph::RGTexture colorTarget = collapseToResolve ? d.ViewResolve : d.ViewColor;
    const auto& colorDesc = d.Frame.Graph().ResourceDesc(colorTarget.Id);
    const uint32_t vpW = colorDesc.Width;
    const uint32_t vpH = colorDesc.Height;
    if (vpW == 0u || vpH == 0u)
        return;

    const bool hasDepth = d.ViewDepth.IsValid();
    const auto depthTarget = d.ViewDepth;
    const GraphicsPipelineId pipeId = m_LakePipelineId;
    const DescriptorSetDesc set0Desc = m_LakeSet0Desc;

    const auto lakePass = d.Frame.AddPass(
        d.PassName("LakeSurfaces").c_str(), PassPhase::kDefault,
        [&](RenderGraph::RGPassBuilder& p)
        {
            p.UsePipeline(pipeId);
            p.Read(atlasRG, RenderGraph::RGTextureRead::Sampled);
            p.Read(sceneColorReadRG, RenderGraph::RGTextureRead::Sampled);
            p.Read(depthFallbackRG, RenderGraph::RGTextureRead::Sampled);
            p.Read(planarReadRG, RenderGraph::RGTextureRead::Sampled);
            for (const auto& item : drawItems)
            {
                if (item.RippleRG.IsValid())
                    p.Read(item.RippleRG, RenderGraph::RGTextureRead::Sampled);
            }
            if (exposureHistory.Graph.IsValid())
                p.Read(exposureHistory.Graph, RenderGraph::RGBufferRead::Storage);
            p.AttachColor(0u, colorTarget,
                          {.Load = RenderGraph::RGLoadOp::Load, .Store = RenderGraph::RGStoreOp::Store});
            if (hasDepth)
            {
                p.AttachDepth(depthTarget,
                              {.Load = RenderGraph::RGLoadOp::Load, .Store = RenderGraph::RGStoreOp::None},
                              RenderGraph::RGDepthAccess::ReadOnly);
            }
        },
        [drawItems = std::move(drawItems),
         atlasRG,
         sceneColorReadRG,
         depthFallbackRG,
         planarReadRG,
         viewParams,
         exposureHistory,
         linearRepeatSampler,
         linearClampSampler,
         pointClampSampler,
         vpW,
         vpH,
         pipeId,
         set0Desc](RenderGraph::RGContext& ctx)
        {
            auto* dev = ctx.GetDevice();
            auto* cl = ctx.Cmd;
            if (!dev || !cl)
                return;
            const auto pipe = ctx.GetOrCreatePipelineVariant(pipeId);
            if (!pipe.IsValid())
                return;

            const auto atlasTex = ctx.GetTexture(atlasRG);
            const auto sceneColorTex = ctx.GetTexture(sceneColorReadRG);
            const auto sceneDepthTex = ctx.GetTexture(depthFallbackRG);
            const auto planarTex = ctx.GetTexture(planarReadRG);
            if (!atlasTex.IsValid() || !sceneColorTex.IsValid() ||
                !sceneDepthTex.IsValid() || !planarTex.IsValid())
            {
                return;
            }

            cl->SetPipeline(pipe);
            cl->SetViewport(0.0f, 0.0f, static_cast<float>(vpW), static_cast<float>(vpH));
            cl->SetScissor(0, 0, vpW, vpH);

            for (const auto& item : drawItems)
            {
                auto ds = dev->CreateDescriptorSet(set0Desc);
                if (!ds.IsValid())
                    continue;
                const auto rippleTex = ctx.GetTexture(item.RippleRG);
                if (!rippleTex.IsValid())
                    continue;
                dev->UpdateCombinedImageSamplerBinding(ds, 0u, atlasTex, linearRepeatSampler);
                dev->UpdateCombinedImageSamplerBinding(ds, 1u, sceneColorTex, linearClampSampler);
                dev->UpdateCombinedImageSamplerBinding(ds, 2u, sceneDepthTex, pointClampSampler);
                dev->UpdateCombinedImageSamplerBinding(ds, 3u, planarTex, linearClampSampler);
                dev->UpdateCombinedImageSamplerBinding(ds, 4u, rippleTex, linearClampSampler);
                dev->UpdateBufferBinding(ds, 7u, viewParams.Buffer, viewParams.Offset, viewParams.Size);
                dev->UpdateBufferBinding(ds, 8u, item.Buffer, item.Offset, sizeof(LakeParamsGPU));
                dev->UpdateStorageBufferBinding(ds, 9u, exposureHistory.Buffer,
                                                exposureHistory.Offset, exposureHistory.Size);
                cl->BindDescriptorSet(0u, ds, pipe);
                cl->Draw(item.VertexCount, 1u, 0u, 0u);
            }
        });

    if (canResolveColor && lakePass.IsValid())
    {
        const auto resolveView = Engine::Renderer::Pipeline::MsaaResolveViewBuffersFor(
            viewParams, exposureHistory, d.Services.GetDefaultPlaceholderBuffer());
        Rendering::Passes::AddMsaaColorResolvePassRG(
            d.Frame, d.ViewColor, d.ViewResolve, d.ViewBloomSampleDelta, resolveView,
            d.PassName("LakeColorResolve").c_str());
    }
}

} // namespace GameEngine::Ocean
