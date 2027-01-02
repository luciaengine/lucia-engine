// Adapted from Aureliengmz/Glowing-plankton, MIT, Copyright (c) 2027 Lumaris. See ../Licenses/LICENSE.txt.
#include "GlowingPlanktonRenderer.h"

#include "GlowingPlanktonShaders.inl"
#include "Logger/Logger.h"
#include "Rendering/Core/CommandList.h"
#include "Rendering/Core/DescriptorWriter.h"
#include "Rendering/Core/Pipeline/PipelineDescTranslator.h"

#include <algorithm>
#include <cmath>
#include <cstring>
#include <glm/glm.hpp>

namespace GameEngine::GlowingPlankton
{
namespace
{

using namespace Rendering;
using namespace Rendering::RenderGraph;

std::uint32_t CalcMipCount(std::uint32_t w, std::uint32_t h) noexcept
{
    const std::uint32_t m = std::max(w, h);
    std::uint32_t levels = 1u;
    std::uint32_t s = m;
    while (s > 1u)
    {
        s >>= 1u;
        ++levels;
    }
    return levels;
}

glm::mat4 BuildVulkanVP(const PlanktonCameraParams& cam) noexcept
{
    const float tf = std::max(cam.TanHalfFovY, 1e-4f);
    const float asp = std::max(cam.Aspect, 1e-4f);
    const float n = std::max(cam.NearPlane, 0.01f);
    const float f = std::max(cam.FarPlane, n + 1.0f);
    const float a = 1.0f / (tf * asp);
    const float b = 1.0f / tf; // Y-up NDC matching Lucia SetViewport on Metal and Vulkan
    const float zScale = f / (f - n);
    const float zOff = -(f * n) / (f - n);

    const glm::vec3 r(cam.Right.x, cam.Right.y, cam.Right.z);
    const glm::vec3 u(cam.Up.x, cam.Up.y, cam.Up.z);
    const glm::vec3 fwd(cam.Forward.x, cam.Forward.y, cam.Forward.z);
    const glm::vec3 p(cam.Pos.x, cam.Pos.y, cam.Pos.z);

    glm::mat4 m(0.0f);
    // Column-major: m[col][row]
    m[0][0] = a * r.x; m[1][0] = a * r.y; m[2][0] = a * r.z; m[3][0] = -a * glm::dot(r, p);
    m[0][1] = b * u.x; m[1][1] = b * u.y; m[2][1] = b * u.z; m[3][1] = -b * glm::dot(u, p);
    m[0][2] = zScale * fwd.x; m[1][2] = zScale * fwd.y; m[2][2] = zScale * fwd.z; m[3][2] = -zScale * glm::dot(fwd, p) + zOff;
    m[0][3] = fwd.x; m[1][3] = fwd.y; m[2][3] = fwd.z; m[3][3] = -glm::dot(fwd, p);
    return m;
}

void CopyVec4(float dst[4], float x, float y, float z, float w) noexcept
{
    dst[0] = x;
    dst[1] = y;
    dst[2] = z;
    dst[3] = w;
}

void PackSegs(const PlanktonStepOutput& step, float segA[40], float segP[40], float segG[12]) noexcept
{
    std::memset(segA, 0, sizeof(float) * 40u);
    std::memset(segP, 0, sizeof(float) * 40u);
    std::memset(segG, 0, sizeof(float) * 12u);
    const std::uint32_t count = std::min<std::uint32_t>(step.SegCount, static_cast<std::uint32_t>(kMaxSegs));
    for (std::uint32_t i = 0u; i < count; ++i)
    {
        const StrokeSegment& s = step.Segs[i];
        segA[i * 4u + 0u] = s.Ax;
        segA[i * 4u + 1u] = s.Az;
        segA[i * 4u + 2u] = s.Bx;
        segA[i * 4u + 3u] = s.Bz;
        segP[i * 4u + 0u] = s.Radius;
        segP[i * 4u + 1u] = s.Push;
        segP[i * 4u + 2u] = s.Vx;
        segP[i * 4u + 3u] = s.Vz;
        segG[i] = s.Glow;
    }
}

struct SpecUBO
{
    float Params[4];
};
struct FftUBO
{
    std::int32_t Params[4];
};
struct RlowUBO
{
    float W03[4];
    float W46[4];
};
struct RippleUBO
{
    float Params[4];
    float W03[4];
    float W46[4];
    float Fing[16];
    float FingP[16];
    float Imp[32];
};
struct AdvUBO
{
    float Params[4];
    float Seg[40];
    float SegP[40];
};
struct PlkUBO
{
    float Params[4];
    float Decay[4];
    float Seg[40];
    float SegP[40];
    float SegG[12];
    float Ring[16];
};
struct SimpleVec4UBO
{
    float Params[4];
};
struct RockUBO
{
    glm::mat4 VP;
    float CamMir[4];
    float Glow[4];
};
struct WaterUBO
{
    glm::mat4 VP;
    float CamTime[4];
    float RTan[4];
    float UAspect[4];
    float FL[4];
    float ResOpts[4];
    float Glow[4];
    float SkyRoll[4];
    float Roll[4];
    float Fish[12];
    float Bend[4];
};
struct StarUBO
{
    glm::mat4 VP;
    float CamPxs[4];
    float TimeResBri[4];
};
struct PartDrawUBO
{
    glm::mat4 VP;
    float CamPx[4];
    float LTW[4];
    float Res[4];
    float Glow[4];
};
struct DropUBO
{
    glm::mat4 VP;
    float CamPx[4];
    float Res[4];
    float Glow[4];
};

} // namespace

GlowingPlanktonRenderer::GlowingPlanktonRenderer(IDevice& device)
    : m_Device(device)
{
}

GlowingPlanktonRenderer::~GlowingPlanktonRenderer()
{
    DestroyAll();
}

void GlowingPlanktonRenderer::DestroyTex(GpuTex& tex)
{
    if (tex.Handle.IsValid())
    {
        m_Device.DestroyTexture(tex.Handle);
    }
    tex = {};
}

void GlowingPlanktonRenderer::DestroySimTextures()
{
    DestroyTex(m_Fa);
    DestroyTex(m_Fb);
    DestroyTex(m_Surf);
    DestroyTex(m_Rip[0]);
    DestroyTex(m_Rip[1]);
    DestroyTex(m_Rlow);
    DestroyTex(m_RipN);
    DestroyTex(m_Vel[0]);
    DestroyTex(m_Vel[1]);
    DestroyTex(m_Div);
    DestroyTex(m_Pr[0]);
    DestroyTex(m_Pr[1]);
    DestroyTex(m_Plk[0]);
    DestroyTex(m_Plk[1]);
    DestroyTex(m_Part[0]);
    DestroyTex(m_Part[1]);
    DestroyTex(m_Sky);
    m_SkyTime = -99.0f;
    m_SimNeedsClear = true;
}

void GlowingPlanktonRenderer::DestroyViewportTargets()
{
    DestroyTex(m_Hdr);
    DestroyTex(m_RayDist);
    DestroyTex(m_RockR);
    DestroyTex(m_RockDepth);
    DestroyTex(m_MirR);
    DestroyTex(m_MirDepth);
    for (auto& b : m_Bloom)
    {
        DestroyTex(b);
    }
    m_VpW = 0u;
    m_VpH = 0u;
}

void GlowingPlanktonRenderer::DestroyAll()
{
    DestroyViewportTargets();
    DestroySimTextures();

    DestroyTex(m_ShoreTex);
    DestroyTex(m_MilkyTex);
    DestroyTex(m_PebDTex);
    DestroyTex(m_PebNTex);
    for (auto& t : m_RockDTex) DestroyTex(t);
    for (auto& t : m_RockNTex) DestroyTex(t);
    m_RockDTex.clear();
    m_RockNTex.clear();
    DestroyTex(m_H0Tex);

    auto killBuf = [this](BufferHandle& h) {
        if (h.IsValid())
        {
            m_Device.DestroyBuffer(h);
            h = {};
        }
    };
    killBuf(m_TriIB);
    killBuf(m_RockVBO);
    killBuf(m_RockIBO);
    killBuf(m_StarVBO);
    for (auto& b : m_DropVBOs) killBuf(b);

    auto killSamp = [this](SamplerHandle& s) {
        if (s.IsValid())
        {
            m_Device.DestroySampler(s);
            s = {};
        }
    };
    killSamp(m_LinearClamp);
    killSamp(m_LinearRepeat);
    killSamp(m_LinearRepeatClampV);
    killSamp(m_PointClamp);
    killSamp(m_PointRepeat);

    m_StaticUploaded = false;
    m_H0Uploaded = false;
    m_Initialized = false;
}

void GlowingPlanktonRenderer::ResetFields()
{
    m_SimNeedsClear = true;
    m_SkyTime = -99.0f;
}

GlowingPlanktonRenderer::PassPipe GlowingPlanktonRenderer::BuildFullscreenPipe(
    const char* debugName,
    const std::uint8_t* fragSpv,
    std::size_t fragSize,
    std::uint32_t numSamplers,
    bool hasUbo,
    TextureFormat colorFmt,
    bool additive,
    bool mrtFloatDist)
{
    PassPipe out{};
    out.SetDesc.transient = true;
    for (std::uint32_t i = 0u; i < numSamplers; ++i)
    {
        DescriptorBinding b{};
        b.binding = i;
        b.type = DescriptorType::CombinedImageSampler;
        b.count = 1u;
        b.shaderStages = kShaderStageFragment;
        b.imageFilterableFloat = true;
        out.SetDesc.layout.bindings.push_back(b);
    }
    if (hasUbo)
    {
        DescriptorBinding b{};
        b.binding = numSamplers;
        b.type = DescriptorType::UniformBuffer;
        b.count = 1u;
        b.shaderStages = kShaderStageFragment;
        out.SetDesc.layout.bindings.push_back(b);
    }
    out.SetDesc.layout.debugName = debugName;

    PipelineDesc pipe{};
    pipe.type = PipelineType::Graphics;
    pipe.vertexShader.assign(std::begin(EmbeddedShaders::kFullscreenVertSpv),
                             std::end(EmbeddedShaders::kFullscreenVertSpv));
    pipe.pixelShader.assign(fragSpv, fragSpv + fragSize);
    pipe.rasterizationSamples = 1u;
    pipe.SetCullingMode(CullModeFlagBits::None);
    pipe.EnableDepthTest(false, CompareOp::Always);
    pipe.depthStencilState.depthWriteEnable = false;
    pipe.colorAttachmentFormats.push_back(static_cast<std::uint32_t>(colorFmt));
    if (mrtFloatDist)
    {
        pipe.colorAttachmentFormats.push_back(static_cast<std::uint32_t>(TextureFormat::R32_FLOAT));
        ColorBlendAttachmentState a0{};
        a0.blendEnable = false;
        a0.colorWriteMask = 0xFu;
        pipe.colorBlendState.attachments = {a0, a0};
    }
    else if (additive)
    {
        pipe.EnableBlending(true, BlendFactor::One, BlendFactor::One);
    }
    else
    {
        ColorBlendAttachmentState a0{};
        a0.blendEnable = false;
        a0.colorWriteMask = 0xFu;
        pipe.colorBlendState.attachments = {a0};
    }
    pipe.AddDynamicState(DynamicState::Viewport);
    pipe.AddDynamicState(DynamicState::Scissor);
    pipe.descriptorSetLayouts.push_back(out.SetDesc.layout);
    pipe.debugName = debugName;
    out.Pipeline = PipelineDescTranslator::InternGraphics(m_Device, pipe);
    return out;
}

bool GlowingPlanktonRenderer::CreatePipelines()
{
    const auto f16 = TextureFormat::R16G16B16A16_FLOAT;
    const auto f32 = TextureFormat::R32G32B32A32_FLOAT;

    m_PipeSpec = BuildFullscreenPipe("GP.Spec", EmbeddedShaders::kSpecFragSpv,
                                     sizeof(EmbeddedShaders::kSpecFragSpv), 1u, true, f32);
    m_PipeFft = BuildFullscreenPipe("GP.Fft", EmbeddedShaders::kFftFragSpv,
                                    sizeof(EmbeddedShaders::kFftFragSpv), 1u, true, f32);
    m_PipeResolve = BuildFullscreenPipe("GP.Resolve", EmbeddedShaders::kResolveFragSpv,
                                        sizeof(EmbeddedShaders::kResolveFragSpv), 1u, false, f16);
    m_PipeRlow = BuildFullscreenPipe("GP.Rlow", EmbeddedShaders::kRlowFragSpv,
                                     sizeof(EmbeddedShaders::kRlowFragSpv), 1u, true, f16);
    m_PipeRipple = BuildFullscreenPipe("GP.Ripple", EmbeddedShaders::kRippleFragSpv,
                                       sizeof(EmbeddedShaders::kRippleFragSpv), 5u, true, f16);
    m_PipeRipN = BuildFullscreenPipe("GP.RipN", EmbeddedShaders::kRipnFragSpv,
                                     sizeof(EmbeddedShaders::kRipnFragSpv), 1u, false, f16);
    m_PipeAdv = BuildFullscreenPipe("GP.Adv", EmbeddedShaders::kAdvFragSpv,
                                    sizeof(EmbeddedShaders::kAdvFragSpv), 2u, true, f16);
    m_PipeDiv = BuildFullscreenPipe("GP.Div", EmbeddedShaders::kDivFragSpv,
                                    sizeof(EmbeddedShaders::kDivFragSpv), 1u, false, f16);
    m_PipeJac = BuildFullscreenPipe("GP.Jac", EmbeddedShaders::kJacFragSpv,
                                    sizeof(EmbeddedShaders::kJacFragSpv), 2u, false, f16);
    m_PipeGrad = BuildFullscreenPipe("GP.Grad", EmbeddedShaders::kGradFragSpv,
                                     sizeof(EmbeddedShaders::kGradFragSpv), 2u, false, f16);
    m_PipePlk = BuildFullscreenPipe("GP.Plk", EmbeddedShaders::kPlkFragSpv,
                                    sizeof(EmbeddedShaders::kPlkFragSpv), 5u, true, f16);
    m_PipePart = BuildFullscreenPipe("GP.Part", EmbeddedShaders::kPartFragSpv,
                                     sizeof(EmbeddedShaders::kPartFragSpv), 3u, true, f32);
    m_PipeSkyBake = BuildFullscreenPipe("GP.SkyBake", EmbeddedShaders::kSkyBakeFragSpv,
                                        sizeof(EmbeddedShaders::kSkyBakeFragSpv), 1u, true, f16);
    m_PipeWater = BuildFullscreenPipe("GP.Water", EmbeddedShaders::kWaterFragSpv,
                                      sizeof(EmbeddedShaders::kWaterFragSpv), 9u, true, f16, false, true);
    m_PipeDown = BuildFullscreenPipe("GP.Down", EmbeddedShaders::kDownFragSpv,
                                     sizeof(EmbeddedShaders::kDownFragSpv), 1u, true, f16);
    m_PipeUp = BuildFullscreenPipe("GP.Up", EmbeddedShaders::kUpFragSpv,
                                   sizeof(EmbeddedShaders::kUpFragSpv), 1u, true, f16, true);

    // Scanned rocks pipeline
    {
        m_PipeRock = {};
        m_PipeRock.SetDesc.transient = true;
        m_PipeRock.SetDesc.layout.debugName = "GP.Rock";
        for (std::uint32_t i = 0u; i < 3u; ++i)
        {
            DescriptorBinding b{};
            b.binding = i;
            b.type = DescriptorType::CombinedImageSampler;
            b.count = 1u;
            b.shaderStages = kShaderStageFragment;
            b.imageFilterableFloat = true;
            m_PipeRock.SetDesc.layout.bindings.push_back(b);
        }
        DescriptorBinding ubo{};
        ubo.binding = 3u;
        ubo.type = DescriptorType::UniformBuffer;
        ubo.count = 1u;
        ubo.shaderStages = kShaderStageVertex | kShaderStageFragment;
        m_PipeRock.SetDesc.layout.bindings.push_back(ubo);

        PipelineDesc pipe{};
        pipe.type = PipelineType::Graphics;
        pipe.vertexShader.assign(std::begin(EmbeddedShaders::kRockVertSpv),
                                 std::end(EmbeddedShaders::kRockVertSpv));
        pipe.pixelShader.assign(std::begin(EmbeddedShaders::kRockFragSpv),
                                std::end(EmbeddedShaders::kRockFragSpv));
        pipe.vertexBindings = {{0u, static_cast<std::uint32_t>(sizeof(RockVertex)), 0u}};
        pipe.vertexAttributes = {
            {0u, 0u, Format::R32G32B32A32_FLOAT, 0u},
            {1u, 0u, Format::R32G32B32A32_FLOAT, 16u},
            {2u, 0u, Format::R32G32_FLOAT, 32u},
        };
        pipe.rasterizationSamples = 1u;
        pipe.SetCullingMode(CullModeFlagBits::None);
        pipe.EnableDepthTest(true, CompareOp::LessOrEqual);
        pipe.depthStencilState.depthWriteEnable = true;
        pipe.colorAttachmentFormats = {static_cast<std::uint32_t>(f16)};
        pipe.depthAttachmentFormat = static_cast<std::uint32_t>(TextureFormat::D32_FLOAT);
        ColorBlendAttachmentState a0{};
        a0.blendEnable = false;
        a0.colorWriteMask = 0xFu;
        pipe.colorBlendState.attachments = {a0};
        pipe.AddDynamicState(DynamicState::Viewport);
        pipe.AddDynamicState(DynamicState::Scissor);
        pipe.descriptorSetLayouts.push_back(m_PipeRock.SetDesc.layout);
        pipe.debugName = "GP.Rock";
        m_PipeRock.Pipeline = PipelineDescTranslator::InternGraphics(m_Device, pipe);
    }

    // Stars (instanced quad)
    {
        m_PipeStar = {};
        m_PipeStar.SetDesc.transient = true;
        m_PipeStar.SetDesc.layout.debugName = "GP.Star";
        m_PipeStar.SetDesc.layout.bindings = {
            {0u, DescriptorType::UniformBuffer, 1u, kShaderStageVertex},
        };
        PipelineDesc pipe{};
        pipe.type = PipelineType::Graphics;
        pipe.vertexShader.assign(std::begin(EmbeddedShaders::kStarVertSpv),
                                 std::end(EmbeddedShaders::kStarVertSpv));
        pipe.pixelShader.assign(std::begin(EmbeddedShaders::kStarFragSpv),
                                std::end(EmbeddedShaders::kStarFragSpv));
        pipe.vertexBindings = {{0u, static_cast<std::uint32_t>(sizeof(StarVertex)), 1u}};
        pipe.vertexAttributes = {
            {0u, 0u, Format::R32G32B32A32_FLOAT, 0u},
            {1u, 0u, Format::R32G32B32_FLOAT, 16u},
        };
        pipe.rasterizationSamples = 1u;
        pipe.SetCullingMode(CullModeFlagBits::None);
        pipe.EnableDepthTest(false, CompareOp::Always);
        pipe.depthStencilState.depthWriteEnable = false;
        pipe.colorAttachmentFormats = {static_cast<std::uint32_t>(f16)};
        pipe.EnableBlending(true, BlendFactor::One, BlendFactor::One);
        pipe.AddDynamicState(DynamicState::Viewport);
        pipe.AddDynamicState(DynamicState::Scissor);
        pipe.descriptorSetLayouts.push_back(m_PipeStar.SetDesc.layout);
        pipe.debugName = "GP.Star";
        m_PipeStar.Pipeline = PipelineDescTranslator::InternGraphics(m_Device, pipe);
    }

    // Spark particles (instanced quad, vertex-fetched from uPart)
    {
        m_PipePartD = {};
        m_PipePartD.SetDesc.transient = true;
        m_PipePartD.SetDesc.layout.debugName = "GP.PartD";
        for (std::uint32_t i = 0u; i < 4u; ++i)
        {
            DescriptorBinding b{};
            b.binding = i;
            b.type = DescriptorType::CombinedImageSampler;
            b.count = 1u;
            b.shaderStages = (i < 3u) ? kShaderStageVertex : kShaderStageFragment;
            b.imageFilterableFloat = true;
            m_PipePartD.SetDesc.layout.bindings.push_back(b);
        }
        m_PipePartD.SetDesc.layout.bindings.push_back(
            {4u, DescriptorType::UniformBuffer, 1u, kShaderStageVertex | kShaderStageFragment});

        PipelineDesc pipe{};
        pipe.type = PipelineType::Graphics;
        pipe.vertexShader.assign(std::begin(EmbeddedShaders::kPartDVertSpv),
                                 std::end(EmbeddedShaders::kPartDVertSpv));
        pipe.pixelShader.assign(std::begin(EmbeddedShaders::kPartDFragSpv),
                                std::end(EmbeddedShaders::kPartDFragSpv));
        pipe.rasterizationSamples = 1u;
        pipe.SetCullingMode(CullModeFlagBits::None);
        pipe.EnableDepthTest(false, CompareOp::Always);
        pipe.depthStencilState.depthWriteEnable = false;
        pipe.colorAttachmentFormats = {static_cast<std::uint32_t>(f16)};
        pipe.EnableBlending(true, BlendFactor::One, BlendFactor::One);
        pipe.AddDynamicState(DynamicState::Viewport);
        pipe.AddDynamicState(DynamicState::Scissor);
        pipe.descriptorSetLayouts.push_back(m_PipePartD.SetDesc.layout);
        pipe.debugName = "GP.PartD";
        m_PipePartD.Pipeline = PipelineDescTranslator::InternGraphics(m_Device, pipe);
    }

    // Splash drops (instanced quad)
    {
        m_PipeDrop = {};
        m_PipeDrop.SetDesc.transient = true;
        m_PipeDrop.SetDesc.layout.debugName = "GP.Drop";
        DescriptorBinding rockB{};
        rockB.binding = 0u;
        rockB.type = DescriptorType::CombinedImageSampler;
        rockB.count = 1u;
        rockB.shaderStages = kShaderStageFragment;
        rockB.imageFilterableFloat = true;
        m_PipeDrop.SetDesc.layout.bindings = {
            rockB,
            {1u, DescriptorType::UniformBuffer, 1u, kShaderStageVertex | kShaderStageFragment},
        };
        PipelineDesc pipe{};
        pipe.type = PipelineType::Graphics;
        pipe.vertexShader.assign(std::begin(EmbeddedShaders::kDropVertSpv),
                                 std::end(EmbeddedShaders::kDropVertSpv));
        pipe.pixelShader.assign(std::begin(EmbeddedShaders::kDropFragSpv),
                                std::end(EmbeddedShaders::kDropFragSpv));
        pipe.vertexBindings = {{0u, static_cast<std::uint32_t>(sizeof(SplashDrop)), 1u}};
        pipe.vertexAttributes = {
            {0u, 0u, Format::R32G32B32A32_FLOAT, 0u},
            {1u, 0u, Format::R32G32B32A32_FLOAT, 16u},
        };
        pipe.rasterizationSamples = 1u;
        pipe.SetCullingMode(CullModeFlagBits::None);
        pipe.EnableDepthTest(false, CompareOp::Always);
        pipe.depthStencilState.depthWriteEnable = false;
        pipe.colorAttachmentFormats = {static_cast<std::uint32_t>(f16)};
        pipe.EnableBlending(true, BlendFactor::One, BlendFactor::One);
        pipe.AddDynamicState(DynamicState::Viewport);
        pipe.AddDynamicState(DynamicState::Scissor);
        pipe.descriptorSetLayouts.push_back(m_PipeDrop.SetDesc.layout);
        pipe.debugName = "GP.Drop";
        m_PipeDrop.Pipeline = PipelineDescTranslator::InternGraphics(m_Device, pipe);
    }

    return m_PipeSpec.Valid() && m_PipeFft.Valid() && m_PipeResolve.Valid() &&
           m_PipeRlow.Valid() && m_PipeRipple.Valid() && m_PipeRipN.Valid() &&
           m_PipeAdv.Valid() && m_PipeDiv.Valid() && m_PipeJac.Valid() &&
           m_PipeGrad.Valid() && m_PipePlk.Valid() && m_PipePart.Valid() &&
           m_PipeSkyBake.Valid() && m_PipeWater.Valid() && m_PipeDown.Valid() &&
           m_PipeUp.Valid() && m_PipeRock.Valid() && m_PipeStar.Valid() &&
           m_PipePartD.Valid() && m_PipeDrop.Valid();
}

bool GlowingPlanktonRenderer::UploadStaticAssets()
{
    if (!m_AssetsLoaded)
    {
        std::string err;
        if (!LoadAssetBundle(m_Assets, &err))
        {
            Logger::Log::Error("[GlowingPlankton] Asset load failed: {}", err);
            return false;
        }
        m_H0Data = BuildInitialSpectrumH0(kSpectrumSize, kSpectrumLength);
        m_AssetsLoaded = true;
    }

    // Static fullscreen triangle index buffer
    const std::uint16_t triIdx[3] = {0u, 1u, 2u};
    BufferDesc triDesc{};
    triDesc.size = sizeof(triIdx);
    triDesc.usage = static_cast<std::uint32_t>(BufferUsage::Index);
    triDesc.memoryUsage = BufferMemoryUsage::Upload;
    triDesc.debugName = "GP.TriIB";
    m_TriIB = m_Device.CreateBuffer(triDesc);
    if (!m_TriIB.IsValid())
        return false;
    m_Device.UpdateBuffer(m_TriIB, 0u, sizeof(triIdx), triIdx);

    // Rock vertex & index buffers
    BufferDesc rockVDesc{};
    rockVDesc.size = m_Assets.RockVertices.size() * sizeof(RockVertex);
    rockVDesc.usage = static_cast<std::uint32_t>(BufferUsage::Vertex);
    rockVDesc.memoryUsage = BufferMemoryUsage::Upload;
    rockVDesc.debugName = "GP.RockVBO";
    m_RockVBO = m_Device.CreateBuffer(rockVDesc);
    if (!m_RockVBO.IsValid())
        return false;
    m_Device.UpdateBuffer(m_RockVBO, 0u, rockVDesc.size, m_Assets.RockVertices.data());

    BufferDesc rockIDesc{};
    rockIDesc.size = m_Assets.RockIndices.size() * sizeof(std::uint32_t);
    rockIDesc.usage = static_cast<std::uint32_t>(BufferUsage::Index);
    rockIDesc.memoryUsage = BufferMemoryUsage::Upload;
    rockIDesc.debugName = "GP.RockIBO";
    m_RockIBO = m_Device.CreateBuffer(rockIDesc);
    if (!m_RockIBO.IsValid())
        return false;
    m_Device.UpdateBuffer(m_RockIBO, 0u, rockIDesc.size, m_Assets.RockIndices.data());

    // Star instance buffer
    m_StarCount = static_cast<std::uint32_t>(m_Assets.Stars.size());
    BufferDesc starDesc{};
    starDesc.size = m_Assets.Stars.size() * sizeof(StarVertex);
    starDesc.usage = static_cast<std::uint32_t>(BufferUsage::Vertex);
    starDesc.memoryUsage = BufferMemoryUsage::Upload;
    starDesc.debugName = "GP.StarVBO";
    m_StarVBO = m_Device.CreateBuffer(starDesc);
    if (!m_StarVBO.IsValid())
        return false;
    m_Device.UpdateBuffer(m_StarVBO, 0u, starDesc.size, m_Assets.Stars.data());

    // Per-frame dynamic drop instance buffers
    for (std::size_t i = 0u; i < m_DropVBOs.size(); ++i)
    {
        BufferDesc dDesc{};
        dDesc.size = kMaxDrops * sizeof(SplashDrop);
        dDesc.usage = static_cast<std::uint32_t>(BufferUsage::Vertex);
        dDesc.memoryUsage = BufferMemoryUsage::Upload;
        dDesc.flags = BufferCreateFlags::FrameSlotted;
        dDesc.debugName = "GP.DropVBO";
        m_DropVBOs[i] = m_Device.CreateBuffer(dDesc);
        if (!m_DropVBOs[i].IsValid())
            return false;
    }

    auto makeGpuTex = [this](GpuTex& tex, std::uint32_t w, std::uint32_t h,
                             TextureFormat fmt, bool mip, const char* name) -> bool {
        tex.Width = w;
        tex.Height = h;
        tex.Format = fmt;
        tex.MipLevels = mip ? CalcMipCount(w, h) : 1u;
        tex.Initialized = false;
        tex.Depth = false;
        TextureDesc desc{};
        desc.width = w;
        desc.height = h;
        desc.depth = 1u;
        desc.arrayLayers = 1u;
        desc.mipLevels = tex.MipLevels;
        desc.sampleCount = 1u;
        desc.format = static_cast<std::uint32_t>(fmt);
        desc.usage = static_cast<std::uint32_t>(
            TextureUsage::RenderTarget | TextureUsage::ShaderResource |
            TextureUsage::TransferSrc | TextureUsage::TransferDst);
        desc.debugName = name;
        tex.Handle = m_Device.CreateTexture(desc);
        return tex.Handle.IsValid();
    };

    if (!makeGpuTex(m_ShoreTex, m_Assets.Shore.Width, m_Assets.Shore.Height, TextureFormat::RGBA8_UNORM, false, "GP.Shore") ||
        !makeGpuTex(m_MilkyTex, m_Assets.Milky.Width, m_Assets.Milky.Height, TextureFormat::RGBA8_UNORM, true, "GP.Milky") ||
        !makeGpuTex(m_PebDTex, m_Assets.PebDiffuse.Width, m_Assets.PebDiffuse.Height, TextureFormat::RGBA8_UNORM, true, "GP.PebD") ||
        !makeGpuTex(m_PebNTex, m_Assets.PebNormal.Width, m_Assets.PebNormal.Height, TextureFormat::RGBA8_UNORM, true, "GP.PebN") ||
        !makeGpuTex(m_H0Tex, kSpectrumSize, kSpectrumSize, TextureFormat::R32G32B32A32_FLOAT, false, "GP.H0"))
    {
        return false;
    }

    m_RockDTex.resize(m_Assets.RockParts.size());
    m_RockNTex.resize(m_Assets.RockParts.size());
    for (std::size_t i = 0u; i < m_Assets.RockParts.size(); ++i)
    {
        if (!makeGpuTex(m_RockDTex[i], m_Assets.RockDiffuse[i].Width, m_Assets.RockDiffuse[i].Height,
                        TextureFormat::RGBA8_UNORM, true, "GP.RockD") ||
            !makeGpuTex(m_RockNTex[i], m_Assets.RockNormal[i].Width, m_Assets.RockNormal[i].Height,
                        TextureFormat::RGBA8_UNORM, true, "GP.RockN"))
        {
            return false;
        }
    }

    m_StaticUploaded = false;
    m_H0Uploaded = false;
    return true;
}

bool GlowingPlanktonRenderer::CreateSimTextures(QualityTier tier)
{
    DestroySimTextures();
    m_ActiveTier = tier;
    const QualityConfig cfg = GetQualityConfig(tier);

    auto makeRT = [this](GpuTex& tex, std::uint32_t w, std::uint32_t h,
                         TextureFormat fmt, bool mip, const char* name) -> bool {
        tex.Width = w;
        tex.Height = h;
        tex.Format = fmt;
        tex.MipLevels = mip ? CalcMipCount(w, h) : 1u;
        tex.Initialized = false;
        tex.Depth = false;
        TextureDesc desc{};
        desc.width = w;
        desc.height = h;
        desc.depth = 1u;
        desc.arrayLayers = 1u;
        desc.mipLevels = tex.MipLevels;
        desc.sampleCount = 1u;
        desc.format = static_cast<std::uint32_t>(fmt);
        desc.usage = static_cast<std::uint32_t>(
            TextureUsage::RenderTarget | TextureUsage::ShaderResource |
            TextureUsage::TransferSrc | TextureUsage::TransferDst);
        desc.debugName = name;
        tex.Handle = m_Device.CreateTexture(desc);
        return tex.Handle.IsValid();
    };

    const auto f16 = TextureFormat::R16G16B16A16_FLOAT;
    const auto f32 = TextureFormat::R32G32B32A32_FLOAT;

    return makeRT(m_Fa, kSpectrumSize, kSpectrumSize, f32, false, "GP.Fa") &&
           makeRT(m_Fb, kSpectrumSize, kSpectrumSize, f32, false, "GP.Fb") &&
           makeRT(m_Surf, kSpectrumSize, kSpectrumSize, f16, true, "GP.Surf") &&
           makeRT(m_Rip[0], cfg.RipSize, cfg.RipSize, f16, true, "GP.Rip0") &&
           makeRT(m_Rip[1], cfg.RipSize, cfg.RipSize, f16, true, "GP.Rip1") &&
           makeRT(m_Rlow, cfg.RipSize / 4u, cfg.RipSize / 4u, f16, false, "GP.Rlow") &&
           makeRT(m_RipN, cfg.RipSize, cfg.RipSize, f16, false, "GP.RipN") &&
           makeRT(m_Vel[0], cfg.VelSize, cfg.VelSize, f16, false, "GP.Vel0") &&
           makeRT(m_Vel[1], cfg.VelSize, cfg.VelSize, f16, false, "GP.Vel1") &&
           makeRT(m_Div, cfg.VelSize, cfg.VelSize, f16, false, "GP.Div") &&
           makeRT(m_Pr[0], cfg.VelSize, cfg.VelSize, f16, false, "GP.Pr0") &&
           makeRT(m_Pr[1], cfg.VelSize, cfg.VelSize, f16, false, "GP.Pr1") &&
           makeRT(m_Plk[0], cfg.PlkSize, cfg.PlkSize, f16, true, "GP.Plk0") &&
           makeRT(m_Plk[1], cfg.PlkSize, cfg.PlkSize, f16, true, "GP.Plk1") &&
           makeRT(m_Part[0], cfg.PartSize, cfg.PartSize, f32, false, "GP.Part0") &&
           makeRT(m_Part[1], cfg.PartSize, cfg.PartSize, f32, false, "GP.Part1") &&
           makeRT(m_Sky, 1024u, 256u, f16, true, "GP.Sky");
}

bool GlowingPlanktonRenderer::EnsureViewportTargets(std::uint32_t width, std::uint32_t height)
{
    const std::uint32_t w = std::max(2u, width);
    const std::uint32_t h = std::max(2u, height);
    if (m_VpW == w && m_VpH == h && m_Hdr.Handle.IsValid())
        return true;

    DestroyViewportTargets();
    m_VpW = w;
    m_VpH = h;

    auto makeRT = [this](GpuTex& tex, std::uint32_t tw, std::uint32_t th,
                         TextureFormat fmt, bool depth, const char* name) -> bool {
        tex.Width = tw;
        tex.Height = th;
        tex.Format = fmt;
        tex.MipLevels = 1u;
        tex.Initialized = false;
        tex.Depth = depth;
        TextureDesc desc{};
        desc.width = tw;
        desc.height = th;
        desc.depth = 1u;
        desc.arrayLayers = 1u;
        desc.mipLevels = 1u;
        desc.sampleCount = 1u;
        desc.format = static_cast<std::uint32_t>(fmt);
        desc.usage = static_cast<std::uint32_t>(
            (depth ? TextureUsage::DepthStencil : TextureUsage::RenderTarget) |
            TextureUsage::ShaderResource | TextureUsage::TransferSrc | TextureUsage::TransferDst);
        desc.debugName = name;
        tex.Handle = m_Device.CreateTexture(desc);
        return tex.Handle.IsValid();
    };

    const auto f16 = TextureFormat::R16G16B16A16_FLOAT;
    if (!makeRT(m_Hdr, w, h, f16, false, "GP.Hdr") ||
        !makeRT(m_RayDist, w, h, TextureFormat::R32_FLOAT, false, "GP.RayDist") ||
        !makeRT(m_RockR, w, h, f16, false, "GP.RockR") ||
        !makeRT(m_RockDepth, w, h, TextureFormat::D32_FLOAT, true, "GP.RockDepth") ||
        !makeRT(m_MirR, std::max(2u, w >> 1u), std::max(2u, h >> 1u), f16, false, "GP.MirR") ||
        !makeRT(m_MirDepth, std::max(2u, w >> 1u), std::max(2u, h >> 1u), TextureFormat::D32_FLOAT, true, "GP.MirDepth"))
    {
        return false;
    }

    std::uint32_t bw = w;
    std::uint32_t bh = h;
    for (std::size_t i = 0u; i < m_Bloom.size(); ++i)
    {
        bw = std::max(2u, bw >> 1u);
        bh = std::max(2u, bh >> 1u);
        if (!makeRT(m_Bloom[i], bw, bh, f16, false, "GP.Bloom"))
            return false;
    }
    return true;
}

bool GlowingPlanktonRenderer::Initialize(QualityTier tier)
{
    if (m_Initialized)
    {
        if (tier != m_ActiveTier)
        {
            return CreateSimTextures(tier);
        }
        return true;
    }
    if (m_Failed)
        return false;

    m_LinearClamp = m_Device.CreateSampler(SamplerDesc::MaterialLinearClamp("GP.LinearClamp"));
    m_LinearRepeat = m_Device.CreateSampler(SamplerDesc::MaterialLinearRepeat("GP.LinearRepeat"));
    SamplerDesc repeatClampV = SamplerDesc::MaterialLinearRepeat("GP.LinearRepeatClampV");
    repeatClampV.addressModeV = SamplerDesc::MaterialLinearClamp().addressModeV;
    m_LinearRepeatClampV = m_Device.CreateSampler(repeatClampV);
    m_PointClamp = m_Device.CreateSampler(SamplerDesc::PointClamp("GP.PointClamp"));
    m_PointRepeat = m_Device.CreateSampler(SamplerDesc::PointRepeat("GP.PointRepeat"));

    if (!CreatePipelines() || !UploadStaticAssets() || !CreateSimTextures(tier))
    {
        Logger::Log::Error("[GlowingPlankton] Failed to initialize Vulkan pipelines or resources.");
        m_Failed = true;
        return false;
    }

    m_Initialized = true;
    return true;
}

RGTexture GlowingPlanktonRenderer::ImportTex(RGFrame& frame,
                                             const char* name,
                                             const GpuTex& tex,
                                             ResourceState initialState)
{
    return frame.ImportExternalTexture(name, tex.Handle, initialState, tex.Format, tex.MipLevels);
}

bool GlowingPlanktonRenderer::UploadInitialBytes(RGFrame& frame,
                                                 const char* passName,
                                                 GpuTex& tex,
                                                 const void* data,
                                                 std::size_t bytesPerPixel,
                                                 RGTexture& outRG)
{
    if (!tex.Handle.IsValid() || !data)
        return false;

    const std::uint32_t srcPitch = static_cast<std::uint32_t>(tex.Width * bytesPerPixel);
    const std::uint32_t rowPitch = (srcPitch + 255u) & ~255u;
    const std::size_t totalBytes = static_cast<std::size_t>(rowPitch) * tex.Height;
    const auto upload = frame.AllocUpload(totalBytes, 256u);
    if (!upload.Valid())
        return false;

    auto* dst = static_cast<std::uint8_t*>(upload.Ptr);
    const auto* src = static_cast<const std::uint8_t*>(data);
    if (rowPitch == srcPitch)
    {
        std::memcpy(dst, src, totalBytes);
    }
    else
    {
        for (std::uint32_t y = 0u; y < tex.Height; ++y)
        {
            std::memcpy(dst + static_cast<std::size_t>(y) * rowPitch,
                        src + static_cast<std::size_t>(y) * srcPitch,
                        srcPitch);
        }
    }

    outRG = ImportTex(frame, passName, tex, ResourceState::Undefined);
    if (!outRG.IsValid())
        return false;

    frame.AddPass(
        passName,
        PassPhase::kEarlySetup,
        [outRG](RGPassBuilder& p) {
            p.Write(outRG, RGTextureWrite::CopyDst);
            p.PreventCulling();
        },
        [outRG, upload, w = tex.Width, h = tex.Height, rowPitch](RGContext& ctx) {
            if (ctx.Cmd)
            {
                ctx.Cmd->CopyBufferToTextureSubresource(
                    upload.Buffer, ctx.GetTexture(outRG), 0u, 0u, w, h,
                    upload.Offset, rowPitch, 1u, 0u, 0u, 0u, ResourceState::CopyDest);
            }
        });
    tex.Initialized = true;
    return true;
}

void GlowingPlanktonRenderer::AddMipPass(RGFrame& frame,
                                         const char* passName,
                                         const GpuTex& tex,
                                         RGTexture rgTex)
{
    if (tex.MipLevels <= 1u || !rgTex.IsValid())
        return;
    for (std::uint32_t mip = 1u; mip < tex.MipLevels; ++mip)
    {
        frame.AddPass(
            passName,
            PassPhase::kEarlySetup,
            [rgTex, mip](RGPassBuilder& p) {
                p.Read(rgTex, RGTextureRead::Sampled, {mip - 1u, 1u, 0u, 1u});
                p.Write(rgTex, RGTextureWrite::CopyDst, {mip, 1u, 0u, 1u});
                p.PreventCulling();
            },
            [rgTex, mip](RGContext& ctx) {
                if (!ctx.Cmd)
                    return;
                ctx.Cmd->BlitImageMip(ctx.GetTexture(rgTex), mip - 1u, mip, 0u);
            });
    }
}

void GlowingPlanktonRenderer::AddFullscreenPass(RGFrame& frame,
                                                const char* passName,
                                                const PassPipe& pipe,
                                                std::uint32_t w,
                                                std::uint32_t h,
                                                const std::vector<RGTexture>& reads,
                                                const std::vector<std::pair<std::uint32_t, GpuTex*>>& sampledBindings,
                                                GpuTex& colorTarget,
                                                RGTexture colorRG,
                                                std::uint32_t uboBinding,
                                                const RGUploadRing::Alloc& ubo,
                                                std::size_t uboSize,
                                                bool additive,
                                                bool clearColor)
{
    RGAttachmentOps ops{};
    ops.Load = clearColor ? RGLoadOp::Clear : (additive ? RGLoadOp::Load : RGLoadOp::DontCare);
    ops.Store = RGStoreOp::Store;
    ops.Clear.Color = ColorLinear(0.0f, 0.0f, 0.0f, 0.0f);

    frame.AddPass(
        passName,
        PassPhase::kEarlySetup,
        [&reads, colorRG, ops, pId = pipe.Pipeline](RGPassBuilder& p) {
            for (const RGTexture r : reads)
            {
                if (r.IsValid())
                    p.Read(r, RGTextureRead::Sampled);
            }
            p.AttachColor(0u, colorRG, ops, {0u, 1u, 0u, 1u});
            p.UsePipeline(pId);
            p.PreventCulling();
        },
        [this, &pipe, w, h, sampledBindings, uboBinding, ubo, uboSize](RGContext& ctx) {
            if (!ctx.Cmd)
                return;
            const auto variant = ctx.GetOrCreatePipelineVariant(pipe.Pipeline);
            if (!variant.IsValid())
                return;
            auto& cmd = *ctx.Cmd;
            cmd.SetViewport(0.0f, 0.0f, static_cast<float>(w), static_cast<float>(h));
            cmd.SetScissor(0u, 0u, w, h);
            cmd.SetPipeline(variant);

            const DescriptorSetHandle ds = m_Device.CreateDescriptorSet(pipe.SetDesc);
            DescriptorWriter writer(&m_Device, ds);
            for (const auto& [slot, tex] : sampledBindings)
            {
                SamplerHandle samp = m_LinearClamp;
                if (tex == &m_H0Tex || tex == &m_Fa || tex == &m_Fb ||
                    tex == &m_Part[0] || tex == &m_Part[1])
                {
                    samp = m_PointRepeat;
                }
                else if (tex == &m_Surf || tex == &m_PebDTex || tex == &m_PebNTex)
                {
                    samp = m_LinearRepeat;
                }
                else if (tex == &m_MilkyTex || tex == &m_Sky)
                {
                    samp = m_LinearRepeatClampV;
                }
                writer.AddCombinedImageSampler(slot, tex->Handle, samp);
            }
            if (ubo.Valid() && uboSize > 0u)
            {
                writer.AddUniformBuffer(uboBinding, ubo.Buffer, ubo.Offset, uboSize);
            }
            writer.Flush();
            cmd.BindDescriptorSet(0u, ds, variant);
            cmd.SetIndexBuffer(m_TriIB, IndexType::Uint16);
            cmd.DrawIndexed(3u, 1u);
        });
    colorTarget.Initialized = true;
}

bool GlowingPlanktonRenderer::Render(RGFrame& frame,
                                     std::uint32_t width,
                                     std::uint32_t height,
                                     const PlanktonCameraParams& camera,
                                     const Components::GlowingPlankton& settings,
                                     const PlanktonStepOutput& step,
                                     PlanktonFrameOutput& out)
{
    if (!Initialize(settings.Quality) || !EnsureViewportTargets(width, height))
        return false;

    const QualityConfig cfg = GetQualityConfig(settings.Quality);
    const std::uint32_t frameSlot = m_Device.GetFrameIndex();

    // 1. Upload static images once into GPU memory + generate mip chains.
    RGTexture shoreRG{}, milkyRG{}, pebDRG{}, pebNRG{}, h0RG{};
    std::vector<RGTexture> rockDRGs(m_RockDTex.size()), rockNRGs(m_RockNTex.size());
    if (!m_StaticUploaded)
    {
        if (!UploadInitialBytes(frame, "GP.UploadShore", m_ShoreTex, m_Assets.Shore.Pixels.data(), 4u, shoreRG) ||
            !UploadInitialBytes(frame, "GP.UploadMilky", m_MilkyTex, m_Assets.Milky.Pixels.data(), 4u, milkyRG) ||
            !UploadInitialBytes(frame, "GP.UploadPebD", m_PebDTex, m_Assets.PebDiffuse.Pixels.data(), 4u, pebDRG) ||
            !UploadInitialBytes(frame, "GP.UploadPebN", m_PebNTex, m_Assets.PebNormal.Pixels.data(), 4u, pebNRG) ||
            !UploadInitialBytes(frame, "GP.UploadH0", m_H0Tex, m_H0Data.data(), 16u, h0RG))
        {
            return false;
        }
        AddMipPass(frame, "GP.MipMilky", m_MilkyTex, milkyRG);
        AddMipPass(frame, "GP.MipPebD", m_PebDTex, pebDRG);
        AddMipPass(frame, "GP.MipPebN", m_PebNTex, pebNRG);

        for (std::size_t i = 0u; i < m_RockDTex.size(); ++i)
        {
            if (!UploadInitialBytes(frame, "GP.UploadRockD", m_RockDTex[i], m_Assets.RockDiffuse[i].Pixels.data(), 4u, rockDRGs[i]) ||
                !UploadInitialBytes(frame, "GP.UploadRockN", m_RockNTex[i], m_Assets.RockNormal[i].Pixels.data(), 4u, rockNRGs[i]))
            {
                return false;
            }
            AddMipPass(frame, "GP.MipRockD", m_RockDTex[i], rockDRGs[i]);
            AddMipPass(frame, "GP.MipRockN", m_RockNTex[i], rockNRGs[i]);
        }
        m_StaticUploaded = true;
        m_H0Uploaded = true;
    }
    else
    {
        shoreRG = ImportTex(frame, "GP.Shore", m_ShoreTex, ResourceState::ShaderResource);
        milkyRG = ImportTex(frame, "GP.Milky", m_MilkyTex, ResourceState::ShaderResource);
        pebDRG = ImportTex(frame, "GP.PebD", m_PebDTex, ResourceState::ShaderResource);
        pebNRG = ImportTex(frame, "GP.PebN", m_PebNTex, ResourceState::ShaderResource);
        h0RG = ImportTex(frame, "GP.H0", m_H0Tex, ResourceState::ShaderResource);
        for (std::size_t i = 0u; i < m_RockDTex.size(); ++i)
        {
            rockDRGs[i] = ImportTex(frame, "GP.RockD", m_RockDTex[i], ResourceState::ShaderResource);
            rockNRGs[i] = ImportTex(frame, "GP.RockN", m_RockNTex[i], ResourceState::ShaderResource);
        }
    }

    // 2. Import (or clear) simulation textures
    auto importOrZero = [&](GpuTex& tex, const char* name, bool reserveOne = false) -> RGTexture {
        if (!tex.Initialized || m_SimNeedsClear)
        {
            RGTexture rg = ImportTex(frame, name, tex, ResourceState::Undefined);
            if (!rg.IsValid())
                return rg;
            const ColorLinear clearCol = reserveOne
                ? ColorLinear(0.0f, 0.0f, 1.0f, 0.0f)
                : ColorLinear(0.0f, 0.0f, 0.0f, 0.0f);
            frame.AddPass(
                name,
                PassPhase::kEarlySetup,
                [rg](RGPassBuilder& p) {
                    p.Write(rg, RGTextureWrite::CopyDst);
                    p.PreventCulling();
                },
                [rg, levels = tex.MipLevels, clearCol](RGContext& ctx) {
                    if (!ctx.Cmd)
                        return;
                    const TextureHandle handle = ctx.GetTexture(rg);
                    for (std::uint32_t mip = 0u; mip < levels; ++mip)
                    {
                        ctx.Cmd->ClearColorImageSubresource(handle, mip, 0u, clearCol);
                    }
                });
            tex.Initialized = true;
            return rg;
        }
        return ImportTex(frame, name, tex, ResourceState::ShaderResource);
    };

    RGTexture faRG = importOrZero(m_Fa, "GP.Fa");
    RGTexture fbRG = importOrZero(m_Fb, "GP.Fb");
    RGTexture surfRG = importOrZero(m_Surf, "GP.Surf");
    RGTexture rip0RG = importOrZero(m_Rip[0], "GP.Rip0");
    RGTexture rip1RG = importOrZero(m_Rip[1], "GP.Rip1");
    RGTexture rlowRG = importOrZero(m_Rlow, "GP.Rlow");
    RGTexture ripNRG = importOrZero(m_RipN, "GP.RipN");
    RGTexture vel0RG = importOrZero(m_Vel[0], "GP.Vel0");
    RGTexture vel1RG = importOrZero(m_Vel[1], "GP.Vel1");
    RGTexture divRG = importOrZero(m_Div, "GP.Div");
    RGTexture pr0RG = importOrZero(m_Pr[0], "GP.Pr0");
    RGTexture pr1RG = importOrZero(m_Pr[1], "GP.Pr1");
    RGTexture plk0RG = importOrZero(m_Plk[0], "GP.Plk0", true);
    RGTexture plk1RG = importOrZero(m_Plk[1], "GP.Plk1", true);
    RGTexture part0RG = importOrZero(m_Part[0], "GP.Part0");
    RGTexture part1RG = importOrZero(m_Part[1], "GP.Part1");
    RGTexture skyRG = importOrZero(m_Sky, "GP.Sky");
    m_SimNeedsClear = false;

    RGTexture ripRGs[2] = {rip0RG, rip1RG};
    RGTexture velRGs[2] = {vel0RG, vel1RG};
    RGTexture prRGs[2] = {pr0RG, pr1RG};
    RGTexture plkRGs[2] = {plk0RG, plk1RG};
    RGTexture partRGs[2] = {part0RG, part1RG};

    // 3. Swell spectrum + 16-pass Stockham FFT + resolve + mip chain
    {
        auto specUbo = frame.AllocUpload(sizeof(SpecUBO), 256u);
        auto* s = static_cast<SpecUBO*>(specUbo.Ptr);
        CopyVec4(s->Params, step.Time * 0.92f, kSpectrumLength, static_cast<float>(kSpectrumSize), settings.SwellScale);
        AddFullscreenPass(frame, "GP.Spec", m_PipeSpec, kSpectrumSize, kSpectrumSize,
                          {h0RG}, {{0u, &m_H0Tex}}, m_Fa, faRG, 1u, specUbo, sizeof(SpecUBO));

        GpuTex* aTex = &m_Fa;
        GpuTex* bTex = &m_Fb;
        RGTexture aRG = faRG;
        RGTexture bRG = fbRG;
        for (int horiz = 1; horiz >= 0; --horiz)
        {
            for (int stage = 0; stage < 8; ++stage)
            {
                auto fftUbo = frame.AllocUpload(sizeof(FftUBO), 256u);
                auto* f = static_cast<FftUBO*>(fftUbo.Ptr);
                f->Params[0] = 1 << stage;
                f->Params[1] = horiz;
                f->Params[2] = static_cast<std::int32_t>(kSpectrumSize / 2u);
                f->Params[3] = 0;
                AddFullscreenPass(frame, "GP.Fft", m_PipeFft, kSpectrumSize, kSpectrumSize,
                                  {aRG}, {{0u, aTex}}, *bTex, bRG, 1u, fftUbo, sizeof(FftUBO));
                std::swap(aTex, bTex);
                std::swap(aRG, bRG);
            }
        }

        AddFullscreenPass(frame, "GP.Resolve", m_PipeResolve, kSpectrumSize, kSpectrumSize,
                          {aRG}, {{0u, aTex}}, m_Surf, surfRG, 0u, {}, 0u);
        AddMipPass(frame, "GP.MipSurf", m_Surf, surfRG);
    }

    // 4. Interactive dispersive waves (60 Hz fixed substeps) + normal resolve
    for (const RippleSubstepData& sub : step.RippleSubsteps)
    {
        const int cur = m_RipIdx;
        const int nxt = 1 - m_RipIdx;
        AddMipPass(frame, "GP.MipRip", m_Rip[cur], ripRGs[cur]);

        auto rlowUbo = frame.AllocUpload(sizeof(RlowUBO), 256u);
        auto* rl = static_cast<RlowUBO*>(rlowUbo.Ptr);
        CopyVec4(rl->W03, cfg.DispersionWeights[0], cfg.DispersionWeights[1], cfg.DispersionWeights[2], cfg.DispersionWeights[3]);
        CopyVec4(rl->W46, cfg.DispersionWeights[4], cfg.DispersionWeights[5], cfg.DispersionWeights[6], 0.0f);
        AddFullscreenPass(frame, "GP.Rlow", m_PipeRlow, m_Rlow.Width, m_Rlow.Height,
                          {ripRGs[cur]}, {{0u, &m_Rip[cur]}}, m_Rlow, rlowRG, 1u, rlowUbo, sizeof(RlowUBO));

        auto ripUbo = frame.AllocUpload(sizeof(RippleUBO), 256u);
        auto* ru = static_cast<RippleUBO*>(ripUbo.Ptr);
        CopyVec4(ru->Params, 1.0f / 60.0f, kSpectrumLength, settings.HollowDepth, settings.WaveDamping);
        std::memcpy(ru->W03, rl->W03, sizeof(rl->W03));
        std::memcpy(ru->W46, rl->W46, sizeof(rl->W46));
        std::memcpy(ru->Fing, sub.Fing.data(), sizeof(ru->Fing));
        std::memcpy(ru->FingP, sub.FingP.data(), sizeof(ru->FingP));
        std::memcpy(ru->Imp, sub.Imp.data(), sizeof(ru->Imp));
        AddFullscreenPass(frame, "GP.Ripple", m_PipeRipple, m_Rip[nxt].Width, m_Rip[nxt].Height,
                          {ripRGs[cur], shoreRG, surfRG, velRGs[m_VelIdx], rlowRG},
                          {{0u, &m_Rip[cur]}, {1u, &m_ShoreTex}, {2u, &m_Surf}, {3u, &m_Vel[m_VelIdx]}, {4u, &m_Rlow}},
                          m_Rip[nxt], ripRGs[nxt], 5u, ripUbo, sizeof(RippleUBO));
        m_RipIdx = nxt;
    }
    AddFullscreenPass(frame, "GP.RipN", m_PipeRipN, m_RipN.Width, m_RipN.Height,
                      {ripRGs[m_RipIdx]}, {{0u, &m_Rip[m_RipIdx]}}, m_RipN, ripNRG, 0u, {}, 0u);

    // 5. 2D incompressible current solver with vorticity confinement
    float segA[40], segP[40], segG[12];
    PackSegs(step, segA, segP, segG);
    {
        const int curV = m_VelIdx;
        const int nxtV = 1 - m_VelIdx;
        auto advUbo = frame.AllocUpload(sizeof(AdvUBO), 256u);
        auto* au = static_cast<AdvUBO*>(advUbo.Ptr);
        CopyVec4(au->Params, step.Dt, step.Time, settings.VorticityStrength, static_cast<float>(step.SegCount));
        std::memcpy(au->Seg, segA, sizeof(segA));
        std::memcpy(au->SegP, segP, sizeof(segP));
        AddFullscreenPass(frame, "GP.Adv", m_PipeAdv, m_Vel[nxtV].Width, m_Vel[nxtV].Height,
                          {velRGs[curV], shoreRG}, {{0u, &m_Vel[curV]}, {1u, &m_ShoreTex}},
                          m_Vel[nxtV], velRGs[nxtV], 2u, advUbo, sizeof(AdvUBO));
        m_VelIdx = nxtV;

        AddFullscreenPass(frame, "GP.Div", m_PipeDiv, m_Div.Width, m_Div.Height,
                          {velRGs[m_VelIdx]}, {{0u, &m_Vel[m_VelIdx]}}, m_Div, divRG, 0u, {}, 0u);
        for (std::uint32_t it = 0u; it < cfg.JacobiIters; ++it)
        {
            const int curP = m_PrIdx;
            const int nxtP = 1 - m_PrIdx;
            AddFullscreenPass(frame, "GP.Jac", m_PipeJac, m_Pr[nxtP].Width, m_Pr[nxtP].Height,
                              {prRGs[curP], divRG}, {{0u, &m_Pr[curP]}, {1u, &m_Div}},
                              m_Pr[nxtP], prRGs[nxtP], 0u, {}, 0u);
            m_PrIdx = nxtP;
        }
        const int curV2 = m_VelIdx;
        const int nxtV2 = 1 - m_VelIdx;
        AddFullscreenPass(frame, "GP.Grad", m_PipeGrad, m_Vel[nxtV2].Width, m_Vel[nxtV2].Height,
                          {prRGs[m_PrIdx], velRGs[curV2]}, {{0u, &m_Pr[m_PrIdx]}, {1u, &m_Vel[curV2]}},
                          m_Vel[nxtV2], velRGs[nxtV2], 0u, {}, 0u);
        m_VelIdx = nxtV2;
    }

    // 6. Bioluminescent plankton field + mips + GPU spark simulation
    {
        const int curPlk = m_PlkIdx;
        const int nxtPlk = 1 - m_PlkIdx;
        auto plkUbo = frame.AllocUpload(sizeof(PlkUBO), 256u);
        auto* pu = static_cast<PlkUBO*>(plkUbo.Ptr);
        CopyVec4(pu->Params, step.Dt, step.Time, kSpectrumLength, static_cast<float>(step.SegCount));
        CopyVec4(pu->Decay, settings.FlashDuration, settings.AfterglowDuration, settings.ReserveRefillSeconds, settings.FilamentDensity);
        std::memcpy(pu->Seg, segA, sizeof(segA));
        std::memcpy(pu->SegP, segP, sizeof(segP));
        std::memcpy(pu->SegG, segG, sizeof(segG));
        std::memcpy(pu->Ring, step.Rings.data(), sizeof(pu->Ring));
        AddFullscreenPass(frame, "GP.Plk", m_PipePlk, m_Plk[nxtPlk].Width, m_Plk[nxtPlk].Height,
                          {plkRGs[curPlk], velRGs[m_VelIdx], ripNRG, shoreRG, surfRG},
                          {{0u, &m_Plk[curPlk]}, {1u, &m_Vel[m_VelIdx]}, {2u, &m_RipN}, {3u, &m_ShoreTex}, {4u, &m_Surf}},
                          m_Plk[nxtPlk], plkRGs[nxtPlk], 5u, plkUbo, sizeof(PlkUBO));
        m_PlkIdx = nxtPlk;
        AddMipPass(frame, "GP.MipPlk", m_Plk[m_PlkIdx], plkRGs[m_PlkIdx]);

        const int curPt = m_PartIdx;
        const int nxtPt = 1 - m_PartIdx;
        auto partUbo = frame.AllocUpload(sizeof(SimpleVec4UBO), 256u);
        auto* ptu = static_cast<SimpleVec4UBO*>(partUbo.Ptr);
        const float seed = std::fmod(step.Time * 3.173f + 0.137f, 1.0f);
        CopyVec4(ptu->Params, step.Dt, step.Time, seed, 0.0f);
        AddFullscreenPass(frame, "GP.Part", m_PipePart, m_Part[nxtPt].Width, m_Part[nxtPt].Height,
                          {partRGs[curPt], velRGs[m_VelIdx], plkRGs[m_PlkIdx]},
                          {{0u, &m_Part[curPt]}, {1u, &m_Vel[m_VelIdx]}, {2u, &m_Plk[m_PlkIdx]}},
                          m_Part[nxtPt], partRGs[nxtPt], 3u, partUbo, sizeof(SimpleVec4UBO));
        m_PartIdx = nxtPt;
    }

    // 7. Night sky equirectangular bake (re-baked every 4s)
    if (step.Time - m_SkyTime > 4.0f || step.Time < m_SkyTime || !m_Sky.Initialized)
    {
        m_SkyTime = step.Time;
        auto skyUbo = frame.AllocUpload(sizeof(SimpleVec4UBO), 256u);
        auto* su = static_cast<SimpleVec4UBO*>(skyUbo.Ptr);
        CopyVec4(su->Params, step.Time, settings.MilkyWayIntensity, settings.CoastalLampsIntensity, 0.0f);
        AddFullscreenPass(frame, "GP.SkyBake", m_PipeSkyBake, m_Sky.Width, m_Sky.Height,
                          {milkyRG}, {{0u, &m_MilkyTex}}, m_Sky, skyRG, 1u, skyUbo, sizeof(SimpleVec4UBO));
        AddMipPass(frame, "GP.MipSky", m_Sky, skyRG);
    }

    // 8. Viewport targets: rocks (+1 and mirrored -1), water MRT, stars, sparks, splash drops, bloom pyramid
    const glm::mat4 vp = BuildVulkanVP(camera);
    RGTexture hdrRG = ImportTex(frame, "GP.Hdr", m_Hdr, ResourceState::Undefined);
    RGTexture rayDistRG = ImportTex(frame, "GP.RayDist", m_RayDist, ResourceState::Undefined);
    RGTexture rockRRG = ImportTex(frame, "GP.RockR", m_RockR, ResourceState::Undefined);
    RGTexture rockDepthRG = ImportTex(frame, "GP.RockDepth", m_RockDepth, ResourceState::Undefined);
    RGTexture mirRRG = ImportTex(frame, "GP.MirR", m_MirR, ResourceState::Undefined);
    RGTexture mirDepthRG = ImportTex(frame, "GP.MirDepth", m_MirDepth, ResourceState::Undefined);

    auto addRockPass = [&](const char* name, GpuTex& col, RGTexture colRG, GpuTex& dep, RGTexture depRG, float mir) {
        auto ubo = frame.AllocUpload(sizeof(RockUBO), 256u);
        auto* ru = static_cast<RockUBO*>(ubo.Ptr);
        ru->VP = vp;
        CopyVec4(ru->CamMir, camera.Pos.x, camera.Pos.y, camera.Pos.z, mir);
        CopyVec4(ru->Glow, settings.GlowColorR, settings.GlowColorG, settings.GlowColorB, settings.GlowIntensity);
        RGAttachmentOps cOps{RGLoadOp::Clear, RGStoreOp::Store, {}};
        cOps.Clear.Color = ColorLinear(0.0f, 0.0f, 0.0f, 0.0f);
        RGAttachmentOps dOps{RGLoadOp::Clear, RGStoreOp::Store, {}};
        dOps.Clear.Depth = 1.0f;
        frame.AddPass(
            name,
            PassPhase::kEarlySetup,
            [this, colRG, depRG, cOps, dOps, plkCur = plkRGs[m_PlkIdx], &rockDRGs, &rockNRGs](RGPassBuilder& p) {
                p.Read(plkCur, RGTextureRead::Sampled);
                for (const auto r : rockDRGs) p.Read(r, RGTextureRead::Sampled);
                for (const auto r : rockNRGs) p.Read(r, RGTextureRead::Sampled);
                p.AttachColor(0u, colRG, cOps, {0u, 1u, 0u, 1u});
                p.AttachDepth(depRG, dOps);
                p.UsePipeline(m_PipeRock.Pipeline);
                p.PreventCulling();
            },
            [this, &col, ubo](RGContext& ctx) {
                if (!ctx.Cmd)
                    return;
                const auto variant = ctx.GetOrCreatePipelineVariant(m_PipeRock.Pipeline);
                if (!variant.IsValid())
                    return;
                auto& cmd = *ctx.Cmd;
                cmd.SetViewport(0.0f, 0.0f, static_cast<float>(col.Width), static_cast<float>(col.Height));
                cmd.SetScissor(0u, 0u, col.Width, col.Height);
                cmd.SetPipeline(variant);
                cmd.SetVertexBuffer(m_RockVBO, 0u);
                cmd.SetIndexBuffer(m_RockIBO, IndexType::Uint32);
                for (std::size_t i = 0u; i < m_Assets.RockParts.size(); ++i)
                {
                    const RockPart& part = m_Assets.RockParts[i];
                    const DescriptorSetHandle ds = m_Device.CreateDescriptorSet(m_PipeRock.SetDesc);
                    DescriptorWriter writer(&m_Device, ds);
                    writer.AddCombinedImageSampler(0u, m_RockDTex[i].Handle, m_LinearRepeat);
                    writer.AddCombinedImageSampler(1u, m_RockNTex[i].Handle, m_LinearRepeat);
                    writer.AddCombinedImageSampler(2u, m_Plk[m_PlkIdx].Handle, m_LinearClamp);
                    writer.AddUniformBuffer(3u, ubo.Buffer, ubo.Offset, sizeof(RockUBO));
                    writer.Flush();
                    cmd.BindDescriptorSet(0u, ds, variant);
                    cmd.DrawIndexed(part.IndexCount, 1u, part.StartIndex, 0, 0u);
                }
            });
        col.Initialized = true;
        dep.Initialized = true;
    };

    addRockPass("GP.Rocks", m_RockR, rockRRG, m_RockDepth, rockDepthRG, 1.0f);
    addRockPass("GP.RocksMirror", m_MirR, mirRRG, m_MirDepth, mirDepthRG, -1.0f);

    // Water ray-march pass (MRT: HDR color + ray distance)
    {
        auto wUbo = frame.AllocUpload(sizeof(WaterUBO), 256u);
        auto* wu = static_cast<WaterUBO*>(wUbo.Ptr);
        wu->VP = vp;
        CopyVec4(wu->CamTime, camera.Pos.x, camera.Pos.y, camera.Pos.z, step.Time);
        CopyVec4(wu->RTan, camera.Right.x, camera.Right.y, camera.Right.z, camera.TanHalfFovY);
        CopyVec4(wu->UAspect, camera.Up.x, camera.Up.y, camera.Up.z, camera.Aspect);
        CopyVec4(wu->FL, camera.Forward.x, camera.Forward.y, camera.Forward.z, kSpectrumLength);
        CopyVec4(wu->ResOpts, static_cast<float>(m_VpW), static_cast<float>(m_VpH),
                 settings.InteractiveWaveScale, settings.WaterAbsorption);
        CopyVec4(wu->Glow, settings.GlowColorR, settings.GlowColorG, settings.GlowColorB, settings.GlowIntensity);
        CopyVec4(wu->SkyRoll, settings.MilkyWayIntensity, settings.CoastalLampsIntensity,
                 settings.RollerStrength, static_cast<float>(std::clamp(settings.FishCount, 0, 3)));
        std::memcpy(wu->Roll, step.Rollers.data(), sizeof(wu->Roll));
        std::memcpy(wu->Fish, step.Fish.data(), sizeof(wu->Fish));
        CopyVec4(wu->Bend, step.FishBend[0], step.FishBend[1], step.FishBend[2], 0.0f);

        RGAttachmentOps cOps{RGLoadOp::DontCare, RGStoreOp::Store, {}};
        frame.AddPass(
            "GP.Water",
            PassPhase::kEarlySetup,
            [this, surfRG, ripNRG, plkCur = plkRGs[m_PlkIdx], skyRG, rockRRG, mirRRG, pebDRG, pebNRG, milkyRG, hdrRG, rayDistRG, cOps](RGPassBuilder& p) {
                p.Read(surfRG, RGTextureRead::Sampled);
                p.Read(ripNRG, RGTextureRead::Sampled);
                p.Read(plkCur, RGTextureRead::Sampled);
                p.Read(skyRG, RGTextureRead::Sampled);
                p.Read(rockRRG, RGTextureRead::Sampled);
                p.Read(mirRRG, RGTextureRead::Sampled);
                p.Read(pebDRG, RGTextureRead::Sampled);
                p.Read(pebNRG, RGTextureRead::Sampled);
                p.Read(milkyRG, RGTextureRead::Sampled);
                p.AttachColor(0u, hdrRG, cOps, {0u, 1u, 0u, 1u});
                p.AttachColor(1u, rayDistRG, cOps, {0u, 1u, 0u, 1u});
                p.UsePipeline(m_PipeWater.Pipeline);
                p.PreventCulling();
            },
            [this, wUbo](RGContext& ctx) {
                if (!ctx.Cmd)
                    return;
                const auto variant = ctx.GetOrCreatePipelineVariant(m_PipeWater.Pipeline);
                if (!variant.IsValid())
                    return;
                auto& cmd = *ctx.Cmd;
                cmd.SetViewport(0.0f, 0.0f, static_cast<float>(m_VpW), static_cast<float>(m_VpH));
                cmd.SetScissor(0u, 0u, m_VpW, m_VpH);
                cmd.SetPipeline(variant);
                const DescriptorSetHandle ds = m_Device.CreateDescriptorSet(m_PipeWater.SetDesc);
                DescriptorWriter writer(&m_Device, ds);
                writer.AddCombinedImageSampler(0u, m_Surf.Handle, m_LinearRepeat);
                writer.AddCombinedImageSampler(1u, m_RipN.Handle, m_LinearClamp);
                writer.AddCombinedImageSampler(2u, m_Plk[m_PlkIdx].Handle, m_LinearClamp);
                writer.AddCombinedImageSampler(3u, m_Sky.Handle, m_LinearRepeatClampV);
                writer.AddCombinedImageSampler(4u, m_RockR.Handle, m_PointClamp);
                writer.AddCombinedImageSampler(5u, m_MirR.Handle, m_LinearClamp);
                writer.AddCombinedImageSampler(6u, m_PebDTex.Handle, m_LinearRepeat);
                writer.AddCombinedImageSampler(7u, m_PebNTex.Handle, m_LinearRepeat);
                writer.AddCombinedImageSampler(8u, m_MilkyTex.Handle, m_LinearRepeatClampV);
                writer.AddUniformBuffer(9u, wUbo.Buffer, wUbo.Offset, sizeof(WaterUBO));
                writer.Flush();
                cmd.BindDescriptorSet(0u, ds, variant);
                cmd.SetIndexBuffer(m_TriIB, IndexType::Uint16);
                cmd.DrawIndexed(3u, 1u);
            });
    }

    // Stars (additive instanced quads)
    if (m_StarCount > 0u)
    {
        auto sUbo = frame.AllocUpload(sizeof(StarUBO), 256u);
        auto* su = static_cast<StarUBO*>(sUbo.Ptr);
        su->VP = vp;
        CopyVec4(su->CamPxs, camera.Pos.x, camera.Pos.y, camera.Pos.z,
                 std::max(0.75f, static_cast<float>(m_VpH) / 1500.0f));
        CopyVec4(su->TimeResBri, step.Time, static_cast<float>(m_VpW), static_cast<float>(m_VpH), settings.StarBrightness);
        RGAttachmentOps cOps{RGLoadOp::Load, RGStoreOp::Store, {}};
        frame.AddPass(
            "GP.Stars",
            PassPhase::kEarlySetup,
            [this, hdrRG, cOps](RGPassBuilder& p) {
                p.AttachColor(0u, hdrRG, cOps, {0u, 1u, 0u, 1u});
                p.UsePipeline(m_PipeStar.Pipeline);
                p.PreventCulling();
            },
            [this, sUbo](RGContext& ctx) {
                if (!ctx.Cmd)
                    return;
                const auto variant = ctx.GetOrCreatePipelineVariant(m_PipeStar.Pipeline);
                if (!variant.IsValid())
                    return;
                auto& cmd = *ctx.Cmd;
                cmd.SetViewport(0.0f, 0.0f, static_cast<float>(m_VpW), static_cast<float>(m_VpH));
                cmd.SetScissor(0u, 0u, m_VpW, m_VpH);
                cmd.SetPipeline(variant);
                const DescriptorSetHandle ds = m_Device.CreateDescriptorSet(m_PipeStar.SetDesc);
                DescriptorWriter writer(&m_Device, ds);
                writer.AddUniformBuffer(0u, sUbo.Buffer, sUbo.Offset, sizeof(StarUBO));
                writer.Flush();
                cmd.BindDescriptorSet(0u, ds, variant);
                cmd.SetVertexBuffer(m_StarVBO, 0u);
                cmd.Draw(6u, m_StarCount);
            });
    }

    // GPU plankton spark particles (additive instanced quads)
    {
        auto pUbo = frame.AllocUpload(sizeof(PartDrawUBO), 256u);
        auto* pu = static_cast<PartDrawUBO*>(pUbo.Ptr);
        pu->VP = vp;
        CopyVec4(pu->CamPx, camera.Pos.x, camera.Pos.y, camera.Pos.z,
                 static_cast<float>(m_VpH) / (2.0f * std::max(camera.TanHalfFovY, 1e-4f)));
        CopyVec4(pu->LTW, kSpectrumLength, step.Time, static_cast<float>(cfg.PartSize), settings.ParticleGain);
        CopyVec4(pu->Res, static_cast<float>(m_VpW), static_cast<float>(m_VpH), settings.InteractiveWaveScale, 0.0f);
        CopyVec4(pu->Glow, settings.GlowColorR, settings.GlowColorG, settings.GlowColorB, settings.GlowIntensity);

        RGAttachmentOps cOps{RGLoadOp::Load, RGStoreOp::Store, {}};
        const std::uint32_t partCount = cfg.PartSize * cfg.PartSize;
        frame.AddPass(
            "GP.Sparks",
            PassPhase::kEarlySetup,
            [this, ptCur = partRGs[m_PartIdx], ripNRG, surfRG, rockRRG, hdrRG, cOps](RGPassBuilder& p) {
                p.Read(ptCur, RGTextureRead::SampledVertex);
                p.Read(ripNRG, RGTextureRead::SampledVertex);
                p.Read(surfRG, RGTextureRead::SampledVertex);
                p.Read(rockRRG, RGTextureRead::Sampled);
                p.AttachColor(0u, hdrRG, cOps, {0u, 1u, 0u, 1u});
                p.UsePipeline(m_PipePartD.Pipeline);
                p.PreventCulling();
            },
            [this, pUbo, partCount](RGContext& ctx) {
                if (!ctx.Cmd)
                    return;
                const auto variant = ctx.GetOrCreatePipelineVariant(m_PipePartD.Pipeline);
                if (!variant.IsValid())
                    return;
                auto& cmd = *ctx.Cmd;
                cmd.SetViewport(0.0f, 0.0f, static_cast<float>(m_VpW), static_cast<float>(m_VpH));
                cmd.SetScissor(0u, 0u, m_VpW, m_VpH);
                cmd.SetPipeline(variant);
                const DescriptorSetHandle ds = m_Device.CreateDescriptorSet(m_PipePartD.SetDesc);
                DescriptorWriter writer(&m_Device, ds);
                writer.AddCombinedImageSampler(0u, m_Part[m_PartIdx].Handle, m_PointClamp);
                writer.AddCombinedImageSampler(1u, m_RipN.Handle, m_LinearClamp);
                writer.AddCombinedImageSampler(2u, m_Surf.Handle, m_LinearRepeat);
                writer.AddCombinedImageSampler(3u, m_RockR.Handle, m_PointClamp);
                writer.AddUniformBuffer(4u, pUbo.Buffer, pUbo.Offset, sizeof(PartDrawUBO));
                writer.Flush();
                cmd.BindDescriptorSet(0u, ds, variant);
                cmd.Draw(6u, partCount);
            });
    }

    // Ballistic splash drops (additive velocity-stretched instanced quads)
    if (!step.Drops.empty())
    {
        const std::uint32_t dropCount = static_cast<std::uint32_t>(std::min(step.Drops.size(), kMaxDrops));
        BufferHandle dropVBO = m_DropVBOs[frameSlot % m_DropVBOs.size()];
        m_Device.UpdateBuffer(dropVBO, 0u, dropCount * sizeof(SplashDrop), step.Drops.data());

        auto dUbo = frame.AllocUpload(sizeof(DropUBO), 256u);
        auto* du = static_cast<DropUBO*>(dUbo.Ptr);
        du->VP = vp;
        CopyVec4(du->CamPx, camera.Pos.x, camera.Pos.y, camera.Pos.z,
                 static_cast<float>(m_VpH) / (2.0f * std::max(camera.TanHalfFovY, 1e-4f)));
        CopyVec4(du->Res, static_cast<float>(m_VpW), static_cast<float>(m_VpH), settings.GlowIntensity, 0.0f);
        CopyVec4(du->Glow, settings.GlowColorR, settings.GlowColorG, settings.GlowColorB, 1.0f);

        RGAttachmentOps cOps{RGLoadOp::Load, RGStoreOp::Store, {}};
        frame.AddPass(
            "GP.Drops",
            PassPhase::kEarlySetup,
            [this, rockRRG, hdrRG, cOps](RGPassBuilder& p) {
                p.Read(rockRRG, RGTextureRead::Sampled);
                p.AttachColor(0u, hdrRG, cOps, {0u, 1u, 0u, 1u});
                p.UsePipeline(m_PipeDrop.Pipeline);
                p.PreventCulling();
            },
            [this, dropVBO, dropCount, dUbo](RGContext& ctx) {
                if (!ctx.Cmd)
                    return;
                const auto variant = ctx.GetOrCreatePipelineVariant(m_PipeDrop.Pipeline);
                if (!variant.IsValid())
                    return;
                auto& cmd = *ctx.Cmd;
                cmd.SetViewport(0.0f, 0.0f, static_cast<float>(m_VpW), static_cast<float>(m_VpH));
                cmd.SetScissor(0u, 0u, m_VpW, m_VpH);
                cmd.SetPipeline(variant);
                const DescriptorSetHandle ds = m_Device.CreateDescriptorSet(m_PipeDrop.SetDesc);
                DescriptorWriter writer(&m_Device, ds);
                writer.AddCombinedImageSampler(0u, m_RockR.Handle, m_PointClamp);
                writer.AddUniformBuffer(1u, dUbo.Buffer, dUbo.Offset, sizeof(DropUBO));
                writer.Flush();
                cmd.BindDescriptorSet(0u, ds, variant);
                cmd.SetVertexBuffer(dropVBO, 0u);
                cmd.Draw(6u, dropCount);
            });
    }

    // 6-level Karis downsample + additive tent upsample bloom pyramid
    std::array<RGTexture, 6> bloomRGs{};
    for (std::size_t i = 0u; i < m_Bloom.size(); ++i)
    {
        bloomRGs[i] = ImportTex(frame, "GP.Bloom", m_Bloom[i], ResourceState::Undefined);
    }
    GpuTex* srcTex = &m_Hdr;
    RGTexture srcRG = hdrRG;
    for (std::size_t i = 0u; i < m_Bloom.size(); ++i)
    {
        auto bUbo = frame.AllocUpload(sizeof(SimpleVec4UBO), 256u);
        auto* bu = static_cast<SimpleVec4UBO*>(bUbo.Ptr);
        CopyVec4(bu->Params, i == 0u ? 1.0f : 0.0f, 0.0f, 0.0f, 0.0f);
        AddFullscreenPass(frame, "GP.BloomDown", m_PipeDown, m_Bloom[i].Width, m_Bloom[i].Height,
                          {srcRG}, {{0u, srcTex}}, m_Bloom[i], bloomRGs[i], 1u, bUbo, sizeof(SimpleVec4UBO));
        srcTex = &m_Bloom[i];
        srcRG = bloomRGs[i];
    }
    for (std::size_t i = m_Bloom.size() - 1u; i > 0u; --i)
    {
        auto bUbo = frame.AllocUpload(sizeof(SimpleVec4UBO), 256u);
        auto* bu = static_cast<SimpleVec4UBO*>(bUbo.Ptr);
        CopyVec4(bu->Params, 0.85f, 0.0f, 0.0f, 0.0f);
        AddFullscreenPass(frame, "GP.BloomUp", m_PipeUp, m_Bloom[i - 1u].Width, m_Bloom[i - 1u].Height,
                          {bloomRGs[i]}, {{0u, &m_Bloom[i]}}, m_Bloom[i - 1u], bloomRGs[i - 1u],
                          1u, bUbo, sizeof(SimpleVec4UBO), true, false);
    }

    m_Hdr.Initialized = true;
    m_RayDist.Initialized = true;

    out.Hdr = m_Hdr.Handle;
    out.Bloom = m_Bloom[0].Handle;
    out.RayDist = m_RayDist.Handle;
    out.HdrRG = hdrRG;
    out.BloomRG = bloomRGs[0];
    out.RayDistRG = rayDistRG;
    out.Width = m_VpW;
    out.Height = m_VpH;
    return true;
}

} // namespace GameEngine::GlowingPlankton
