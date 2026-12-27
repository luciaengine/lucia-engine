#include "Engine/Rendering/Pipeline/Nodes/NeuralLookNode.h"

#include "Engine/Rendering/Pipeline/Nodes/PipelineNodeUtils.h"
#include "Engine/Rendering/Pipeline/RenderPipeline.h"
#include "Engine/Rendering/Pipeline/ViewExposureHistory.h"
#include "Engine/Rendering/PostProcessSettings.h"
#include "Engine/Rendering/RenderServices.h"
#include "Engine/Rendering/TextureService.h"

#include "Logger/Logger.h"
#include "Mathematics/Interpolation.h"
#include "Mathematics/MatrixOps.h"
#include "Rendering/Core/NamedDescriptorWriter.h"
#include "Rendering/Materials/MaterialHelper.h"
#include "Rendering/ShaderCache/ShaderPackageIO.h"
#include "Types/Fnv1a.h"

#include <nlohmann/json.hpp>

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <cstdlib>
#include <cstring>
#include <fstream>
#include <vector>

namespace GameEngine::Engine::Renderer::Pipeline::Nodes
{
using namespace ::GameEngine::Rendering;

namespace
{
constexpr size_t kWeightHalfCount = 2592u; // 9*16*16 + 16 + 16*16 + 16
constexpr size_t kWeightBytes = kWeightHalfCount * sizeof(uint16_t);
constexpr size_t kL1BiasOffset = 2304u;
constexpr size_t kL2WeightOffset = 2320u;
constexpr size_t kL2BiasOffset = 2576u;

struct alignas(16) NeuralLookContextParamsUBO
{
    uint32_t FullWidth, FullHeight, CtxWidth, CtxHeight;
    float ManualExposure, UseAutoExposure, HasNormalRoughness, Padding;
};
static_assert(sizeof(NeuralLookContextParamsUBO) == 32);

struct alignas(16) NeuralLookParamsUBO
{
    uint32_t Width, Height, TilesX, HasNormalRoughness;
    float Intensity, ToneIntensity, StructureIntensity, HaloGuard;
    float SkinProtection, ManualExposure, UseAutoExposure, HasContext;
    float ViewDirX, ViewDirY, ViewDirZ, HasInvViewProj;
    float InvViewProj[16];
};
static_assert(sizeof(NeuralLookParamsUBO) == 128);

uint16_t FloatToHalf(float value)
{
    uint32_t bits = 0;
    std::memcpy(&bits, &value, sizeof(bits));
    const uint32_t sign = (bits >> 16) & 0x8000u;
    const int32_t exp = static_cast<int32_t>((bits >> 23) & 0xFFu) - 127;
    uint32_t mant = bits & 0x007FFFFFu;
    if (exp > 15)
        return static_cast<uint16_t>(sign | 0x7BFFu);
    if (exp < -14)
    {
        if (exp < -24)
            return static_cast<uint16_t>(sign);
        mant |= 0x00800000u;
        const uint32_t shift = static_cast<uint32_t>(-14 - exp + 13);
        return static_cast<uint16_t>(sign | (mant >> shift));
    }
    const uint32_t hExp = static_cast<uint32_t>(exp + 15) << 10;
    const uint32_t hMant = (mant + 0x00001000u) >> 13;
    return static_cast<uint16_t>(sign | hExp | (hMant & 0x03FFu));
}

// The two-layer network uses 2,592 half-precision weights. GE_NEURAL_LOOK_WEIGHTS can supply
// a binary weight file in the same layout.
std::vector<uint16_t> BuildDefaultWeights()
{
    std::vector<float> w(kWeightHalfCount, 0.0f);
    auto setL1 = [&](uint32_t tap, uint32_t inCh, uint32_t outCh, float v)
    {
        w[(tap * 16u + inCh) * 16u + outCh] = v;
    };
    auto setL2 = [&](uint32_t inCh, uint32_t outCh, float v)
    {
        w[kL2WeightOffset + inCh * 16u + outCh] = v;
    };

    // 3x3 Gaussian weights (sum = 1.0)
    constexpr std::array<float, 9> kGauss = {
        0.0625f, 0.125f, 0.0625f,
        0.125f,  0.25f,  0.125f,
        0.0625f, 0.125f, 0.0625f,
    };
    // 3x3 unsharp / micro-detail Laplacian kernel (sum = 0.0)
    constexpr std::array<float, 9> kDetail = {
        -0.0625f, -0.125f, -0.0625f,
        -0.125f,   0.75f,  -0.125f,
        -0.0625f, -0.125f, -0.0625f,
    };

    for (uint32_t tap = 0u; tap < 9u; ++tap)
    {
        for (uint32_t c = 0u; c < 3u; ++c)
        {
            setL1(tap, c, c, kGauss[tap]);          // hidden 0..2: local smoothed log-RGB
            setL1(tap, c, 3u + c, kDetail[tap]);    // hidden 3..5: high-pass detail RGB (positive)
            setL1(tap, c, 6u + c, -kDetail[tap]);   // hidden 6..8: high-pass detail RGB (negative)
        }
        setL1(tap, 8u, 9u, kGauss[tap]);            // hidden 9: smooth 48px contact AO
        setL1(tap, 10u, 10u, kGauss[tap] * 1.4f);   // hidden 10: smooth positive SSS terminator bleed (R)
    }

    // Center-tap physical relighting cues (neutral-hue, no global color wash)
    setL1(4u, 5u, 11u, 0.8f);   // hidden 11: +N.y cool sky fill
    setL1(4u, 13u, 12u, 1.5f);  // hidden 12: view-angle Fresnel peach-fuzz rim sheen
    setL1(4u, 14u, 13u, 1.8f);  // hidden 13: dual-lobe micro-specular highlight cue
    // Hidden 14: 3x3 world-normal concavity cue (fine anatomical crease darkening)
    setL1(3u, 4u, 14u,  0.65f); // +N.x left
    setL1(5u, 4u, 14u, -0.65f); // -N.x right
    setL1(1u, 5u, 14u,  0.65f); // +N.y top
    setL1(7u, 5u, 14u, -0.65f); // -N.y bottom
    setL1(4u, 15u, 15u, 1.0f);  // constant bias carrier

    // Layer 2: Tone residual (0..2), Structure residual (3..5), Confidence (6).
    for (uint32_t c = 0u; c < 3u; ++c)
    {
        // Crisp edge-preserving micro-detail (reconstruct signed high-pass from +/- SiLU)
        setL2(3u + c, 3u + c, 1.45f);
        setL2(6u + c, 3u + c, -1.45f);
    }

    // 1. Multi-scale contact shadows / cavity AO (deep, cool-neutral crevices — never muddy yellow)
    setL2(9u, 0u, -0.62f);
    setL2(9u, 1u, -0.58f);
    setL2(9u, 2u, -0.48f);

    // 2. True blood-red subsurface scattering ONLY across shadow terminators (zero tint on lit skin)
    setL2(10u, 0u, 0.62f);
    setL2(10u, 1u, 0.22f);
    setL2(10u, 2u, 0.08f);

    // 3. Subtle cool sky fill on upward normals
    setL2(11u, 0u, -0.015f);
    setL2(11u, 1u,  0.010f);
    setL2(11u, 2u,  0.045f);

    // 4. Neutral-warm Fresnel peach-fuzz grazing rim sheen
    setL2(12u, 0u, 0.24f);
    setL2(12u, 1u, 0.22f);
    setL2(12u, 2u, 0.20f);

    // 5. Crisp neutral dual-lobe micro-specular glints (nose tip, brow, cheekbones, lips)
    setL2(13u, 0u, 0.48f);
    setL2(13u, 1u, 0.46f);
    setL2(13u, 2u, 0.45f);

    // 6. Fine 3x3 normal concavity micro-occlusion (nostrils, eyelids, lip line, ear folds)
    setL2(14u, 0u, -0.18f);
    setL2(14u, 1u, -0.16f);
    setL2(14u, 2u, -0.14f);

    // High confidence baseline (tanh(2.5) ~ 0.99 -> conf ~ 0.99)
    w[kL2BiasOffset + 6u] = 2.5f;

    std::vector<uint16_t> halfs(kWeightHalfCount);
    for (size_t i = 0; i < kWeightHalfCount; ++i)
        halfs[i] = FloatToHalf(w[i]);
    return halfs;
}
} // namespace

bool NeuralLookNode::Initialize(std::string nodeId, std::string nodeJson, std::string* outError)
{
    m_WeightsName = "NeuralLook.Weights." + nodeId;
    m_LoadAttempted = false;
    m_FrameWeights = {};
    m_Context.reset();
    m_Effect.reset();
    if (nodeJson.empty())
        return true;

    try
    {
        const nlohmann::json j = nlohmann::json::parse(nodeJson);
        if (j.contains("input") && j["input"].is_string())
            m_InputKey = j["input"].get<std::string>();
        if (j.contains("depth") && j["depth"].is_string())
            m_DepthKey = j["depth"].get<std::string>();
        if (j.contains("normalRoughness") && j["normalRoughness"].is_string())
            m_NormalRoughnessKey = j["normalRoughness"].get<std::string>();
        if (j.contains("exposureBuffer") && j["exposureBuffer"].is_string())
            m_ExposureKey = j["exposureBuffer"].get<std::string>();
        if (j.contains("output") && j["output"].is_string())
            m_OutputKey = j["output"].get<std::string>();
    }
    catch (const std::exception& e)
    {
        if (outError)
            *outError = std::string("JSON parse failed: ") + e.what();
        return false;
    }
    return true;
}

void NeuralLookNode::Declare(RenderPipelineInstance& instance, const PipelineDeclareContext& ctx)
{
    m_FrameWeights = {};
    if (std::ranges::none_of(ctx.Views, [&](const ViewDesc& view)
        { return ctx.Services.GetEffectivePostProcessSettings(view.id, view.worldId).IsNeuralLookActive(); }))
        return;

    LoadResources(instance.GetRenderServices().GetDevice());
    if (!m_Effect)
        return;

    BufferDesc desc{};
    desc.size = kWeightBytes;
    desc.usage = static_cast<uint32_t>(BufferUsage::Storage | BufferUsage::TransferDst);
    desc.memoryUsage = BufferMemoryUsage::DeviceLocal;
    desc.debugName = "NeuralLook.Weights";
    const auto weights = ctx.Frame.ImportPersistentBuffer(m_WeightsName.c_str(), desc);
    if (!weights.IsValid())
        return;

    if (ctx.Frame.PersistentBufferContentKey(weights) != m_WeightsKey)
    {
        const auto upload = ctx.Frame.AllocUpload(kWeightBytes, 16u);
        if (!upload.Valid())
            return;
        std::memcpy(upload.Ptr, m_Weights.data(), kWeightBytes);
        ctx.Frame.AddPass(
            "NeuralLook.UploadWeights", PassPhase::kEarlySetup,
            [&](RenderGraph::RGPassBuilder& pass)
            {
                pass.Write(weights, RenderGraph::RGBufferWrite::CopyDst);
                pass.CommitsContentKey(weights);
            },
            [weights, upload, key = m_WeightsKey](RenderGraph::RGContext& graph)
            {
                if (!graph.Cmd)
                    return;
                graph.Cmd->CopyBuffer(upload.Buffer, graph.GetBuffer(weights), kWeightBytes, upload.Offset, 0);
                graph.CommitContentKey(weights, key);
            });
    }
    m_FrameWeights = weights;
    m_WeightsFrame.Stamp(ctx.Frame);
}

void NeuralLookNode::RequestPipelinesAhead(const ViewPipelinesAhead& ahead)
{
    IDevice* device = ahead.Services.GetDevice();
    if (!device)
        return;
    const PostProcessSettings settings =
        ahead.Services.GetEffectivePostProcessSettings(ahead.View.id, ahead.View.worldId);
    if (!settings.IsNeuralLookActive())
        return;
    LoadResources(device);
    if (m_Context)
        device->RequestComputePipeline(m_Context->Pipeline);
    if (m_Effect)
        device->RequestComputePipeline(m_Effect->Pipeline);
}

void NeuralLookNode::LoadResources(IDevice* device)
{
    if (m_LoadAttempted || !device)
        return;
    m_LoadAttempted = true;

    const char* wmmaEnv = std::getenv("GE_NEURAL_LOOK_WMMA");
    const bool wantFp16 = device->GetCapabilities().supportsCooperativeMatrix16x16FP16 &&
                          !(wmmaEnv && std::strcmp(wmmaEnv, "0") == 0);

    auto loadCompute = [&](const char* pkgPath, const char* debugName) -> std::shared_ptr<const Kernel>
    {
        ShaderPackage pkg{};
        std::string error;
        if (!LoadShaderPkg(pkgPath, device->PreferredShaderSource(), pkg, &error))
        {
            LOG_WARNING("NeuralLookNode: failed to load {}: {}", pkgPath, error);
            return {};
        }
        const auto cs = pkg.stageBytes.find("cs");
        if (cs == pkg.stageBytes.end() || cs->second.empty())
            return {};
        auto kernel = std::make_shared<Kernel>();
        kernel->Meta = std::move(pkg.meta);
        ComputePipelineDesc desc{};
        desc.ComputeShader = std::make_shared<const std::vector<uint8_t>>(std::move(cs->second));
        desc.DebugName = debugName;
        auto patchLayout = [&](uint32_t setIndex, DescriptorSetLayoutDesc& layout)
        {
            if (setIndex != 0u)
                return;
            for (auto& binding : layout.bindings)
            {
                if (binding.type == DescriptorType::CombinedImageSampler || binding.type == DescriptorType::Texture)
                    binding.imageFilterableFloat = true;
            }
            kernel->Set0Layout = layout;
        };
        if (!MaterialHelper::ApplyShaderMetaToComputeDesc(*device, kernel->Meta, desc, MaterialBuilder::MergeMode::Auto,
                                                          {true, 128}, patchLayout, &error))
        {
            LOG_WARNING("NeuralLookNode: layout build failed for {}: {}", pkgPath, error);
            return {};
        }
        kernel->Pipeline = device->InternComputePipeline(std::move(desc));
        return kernel->Pipeline.IsValid() ? kernel : nullptr;
    };

    m_Context = loadCompute("Shaders/neural_look_context.shaderpkg", "NeuralLook.Context");
    if (wantFp16)
        m_Effect = loadCompute("Shaders/neural_look_coopmat.shaderpkg", "NeuralLook.FP16");
    const bool usingWmma = m_Effect != nullptr;
    if (!m_Effect)
        m_Effect = loadCompute("Shaders/neural_look.shaderpkg", "NeuralLook.FP32");
    if (!m_Effect)
        return;

    std::vector<uint16_t> weights;
    bool loadedCustom = false;
    if (const char* path = std::getenv("GE_NEURAL_LOOK_WEIGHTS"); path && path[0] != '\0')
    {
        std::ifstream in(path, std::ios::binary);
        if (in)
        {
            weights.resize(kWeightHalfCount);
            in.read(reinterpret_cast<char*>(weights.data()), static_cast<std::streamsize>(kWeightBytes));
            if (in.gcount() == static_cast<std::streamsize>(kWeightBytes))
            {
                loadedCustom = true;
                Logger::Log::Info("NeuralLookNode: loaded custom FP16 weights from '{}'", path);
            }
            else
            {
                LOG_WARNING("NeuralLookNode: '{}' has {} bytes, expected {}; using default weights",
                            path, static_cast<size_t>(in.gcount()), kWeightBytes);
                weights.clear();
            }
        }
    }
    if (!loadedCustom)
        weights = BuildDefaultWeights();

    m_Weights = std::move(weights);
    m_WeightsKey = std::max<uint64_t>(1, Hashing::Fnv1a64(m_Weights.data(), kWeightBytes));
    Logger::Log::Info("NeuralLookNode: initialized ({}, {} weights, context={})",
                      usingWmma ? "Packed-FP16 16x8" : "FP32 16x8",
                      loadedCustom ? "custom" : "built-in", m_Context ? "quarter-res" : "off");
}

void NeuralLookNode::DeclareForView(ViewDeclare& d)
{
    const RenderGraph::RGTexture source = d.ResolveTexture(m_InputKey);
    if (!source.IsValid())
        return;

    const PostProcessSettings settings =
        d.Services.GetEffectivePostProcessSettings(d.View.id, d.View.worldId);
    const RenderGraph::RGTexture output = d.ResolveTexture(m_OutputKey);
    if (!settings.IsNeuralLookActive() || !m_Effect || !output.IsValid() || !m_FrameWeights.IsValid() ||
        !m_WeightsFrame.IsFor(d.Frame))
    {
        d.PublishTexture(m_OutputKey, source);
        return;
    }
    const auto weights = m_FrameWeights;
    const auto pointSampler = d.Services.Textures().GetSampler(SamplerPreset::PointClamp);
    const auto linearSampler = d.Services.Textures().GetSampler(SamplerPreset::LinearClamp);
    if (!pointSampler.IsValid() || !linearSampler.IsValid())
    {
        d.PublishTexture(m_OutputKey, source);
        return;
    }

    const auto& srcDesc = d.Frame.Graph().ResourceDesc(source.Id);
    const uint32_t width = srcDesc.Width;
    const uint32_t height = srcDesc.Height;
    if (width == 0u || height == 0u)
    {
        d.PublishTexture(m_OutputKey, source);
        return;
    }

    const RenderGraph::RGTexture depth = d.ResolveTexture(m_DepthKey);
    const RenderGraph::RGTexture normalRoughness = d.ResolveTexture(m_NormalRoughnessKey);
    const PipelineBufferBindingRG customExposure =
        (!m_ExposureKey.empty() && m_ExposureKey != "ExposureHistory") ? d.ResolveBuffer(m_ExposureKey)
                                                                       : PipelineBufferBindingRG{};
    const PipelineBufferBindingRG exposure =
        customExposure.IsValid() ? customExposure : ResolveViewExposureHistory(d);
    if (!depth.IsValid() || !exposure.IsValid())
    {
        d.PublishTexture(m_OutputKey, source);
        return;
    }

    // Derive world-space view direction and inverse viewProjRel for 3D-anchored micro-detail synthesis.
    float viewDirX = 0.0f;
    float viewDirY = 0.0f;
    float viewDirZ = -1.0f;
    float hasInvViewProj = 0.0f;
    std::array<float, 16> invVpData = {
        1.0f, 0.0f, 0.0f, 0.0f,
        0.0f, 1.0f, 0.0f, 0.0f,
        0.0f, 0.0f, 1.0f, 0.0f,
        0.0f, 0.0f, 0.0f, 1.0f,
    };
    if (const auto* cam = d.Services.Views().FindCameraData(d.View.cameraId))
    {
        const float* m = cam->viewRel.Data();
        const float fx = -m[2];
        const float fy = -m[6];
        const float fz = -m[10];
        const float len = std::sqrt(fx * fx + fy * fy + fz * fz);
        if (len > 1e-4f)
        {
            viewDirX = fx / len;
            viewDirY = fy / len;
            viewDirZ = fz / len;
        }
        const Mathematics::Matrix4x4 invVp = Mathematics::Inverse(cam->viewProjRel);
        std::memcpy(invVpData.data(), invVp.Data(), sizeof(invVpData));
        hasInvViewProj = 1.0f;
    }

    const RenderGraph::RGTexture normalInput = normalRoughness.IsValid() ? normalRoughness : source;
    RenderGraph::RGTexture contextTex{};
    bool hasContext = false;

    if (m_Context)
    {
        const uint32_t ctxW = std::max(1u, (width + 3u) / 4u);
        const uint32_t ctxH = std::max(1u, (height + 3u) / 4u);
        TextureDesc ctxDesc{};
        ctxDesc.width = ctxW;
        ctxDesc.height = ctxH;
        ctxDesc.mipLevels = 1u;
        ctxDesc.arrayLayers = 1u;
        ctxDesc.sampleCount = 1u;
        ctxDesc.format = static_cast<uint32_t>(TextureFormat::R16G16B16A16_FLOAT);
        ctxDesc.usage = static_cast<uint32_t>(TextureUsage::UnorderedAccess | TextureUsage::ShaderResource);
        ctxDesc.debugName = "NeuralLook.Context";
        contextTex = d.Frame.CreateTexture("NeuralLook.Context", ctxDesc);

        auto ctxUpload = d.Frame.AllocUpload<NeuralLookContextParamsUBO>();
        if (contextTex.IsValid() && ctxUpload.Valid())
        {
            *ctxUpload.Ptr = NeuralLookContextParamsUBO{
                width,
                height,
                ctxW,
                ctxH,
                settings.Exposure,
                settings.IsAutoExposureActive() ? 1.0f : 0.0f,
                normalRoughness.IsValid() ? 1.0f : 0.0f,
                0.0f,
            };
            const uint32_t gx = (ctxW + 7u) / 8u;
            const uint32_t gy = (ctxH + 7u) / 8u;
            d.Frame.AddComputePass(
                d.PassName("NeuralLook.Context").c_str(), PassPhase::kPostProcess,
                [&](RenderGraph::RGPassBuilder& p)
                {
                    p.UsePipeline(m_Context->Pipeline);
                    p.Read(source, RenderGraph::RGTextureRead::Sampled);
                    p.Read(depth, RenderGraph::RGTextureRead::Sampled);
                    if (normalRoughness.IsValid())
                        p.Read(normalRoughness, RenderGraph::RGTextureRead::Sampled);
                    p.Read(exposure.Graph, RenderGraph::RGBufferRead::Storage);
                    p.Write(contextTex, RenderGraph::RGTextureWrite::Storage);
                },
                [kernel = m_Context, source, depth, normalInput, contextTex, exposure, ctxUpload, gx, gy,
                 pointSampler, linearSampler](RenderGraph::RGContext& ctx)
                {
                    IDevice* dev = ctx.GetDevice();
                    CommandList* cl = ctx.Cmd;
                    if (!dev || !cl)
                        return;
                    DescriptorSetDesc dsDesc{};
                    dsDesc.layout = kernel->Set0Layout;
                    dsDesc.transient = true;
                    dsDesc.debugName = "NeuralLook.Context.Set0";
                    const DescriptorSetHandle ds = dev->CreateDescriptorSet(dsDesc);
                    if (!ds.IsValid())
                        return;

                    NamedDescriptorWriter wd(dev, ds, kernel->Meta, 0u);
                    wd.AddUniformBuffer("NeuralLookContextParams", ctxUpload.Buffer, ctxUpload.Offset,
                                        sizeof(NeuralLookContextParamsUBO));
                    wd.AddCombinedImageSampler("uSceneColor", ctx.GetTexture(source), linearSampler);
                    wd.AddCombinedImageSampler("uDepth", ctx.GetTexture(depth), pointSampler);
                    wd.AddCombinedImageSampler("uNormalRoughness", ctx.GetTexture(normalInput), pointSampler);
                    wd.AddStorageBuffer("uExposure", exposure.Buffer, exposure.Offset, exposure.Size);
                    wd.Flush();
                    Detail::BindStorageImageByName(dev, ds, kernel->Meta, "uContextOut", ctx.GetTexture(contextTex));

                    const PipelineHandle pipe = ctx.GetOrCreatePipelineVariant(kernel->Pipeline);
                    if (!pipe.IsValid())
                        return;
                    cl->SetPipeline(pipe);
                    cl->BindDescriptorSet(0u, ds, pipe);
                    cl->Dispatch(gx, gy, 1u);
                });
            hasContext = true;
        }
    }

    const uint32_t tilesX = (width + 15u) / 16u;
    const uint32_t tilesY = (height + 7u) / 8u;
    const uint32_t groups = tilesX * tilesY;

    auto upload = d.Frame.AllocUpload<NeuralLookParamsUBO>();
    if (!upload.Valid())
    {
        d.PublishTexture(m_OutputKey, source);
        return;
    }
    NeuralLookParamsUBO params{};
    params.Width = width;
    params.Height = height;
    params.TilesX = tilesX;
    params.HasNormalRoughness = normalRoughness.IsValid() ? 1u : 0u;
    params.Intensity = Math::Clamp01(settings.NeuralLookIntensity);
    params.ToneIntensity = std::clamp(settings.NeuralLookToneIntensity, 0.0f, 2.0f);
    params.StructureIntensity = std::clamp(settings.NeuralLookStructureIntensity, 0.0f, 2.0f);
    params.HaloGuard = Math::Clamp01(settings.NeuralLookHaloGuard);
    params.SkinProtection = Math::Clamp01(settings.NeuralLookSkinProtection);
    params.ManualExposure = settings.Exposure;
    params.UseAutoExposure = settings.IsAutoExposureActive() ? 1.0f : 0.0f;
    params.HasContext = hasContext ? 1.0f : 0.0f;
    params.ViewDirX = viewDirX;
    params.ViewDirY = viewDirY;
    params.ViewDirZ = viewDirZ;
    params.HasInvViewProj = hasInvViewProj;
    std::memcpy(params.InvViewProj, invVpData.data(), sizeof(params.InvViewProj));
    *upload.Ptr = params;

    const RenderGraph::RGTexture contextInput = hasContext ? contextTex : source;
    d.Frame.AddComputePass(
        d.PassName("NeuralLook").c_str(), PassPhase::kPostProcess,
        [&](RenderGraph::RGPassBuilder& p)
        {
            p.UsePipeline(m_Effect->Pipeline);
            p.Read(weights, RenderGraph::RGBufferRead::Storage);
            p.Read(source, RenderGraph::RGTextureRead::Sampled);
            p.Read(depth, RenderGraph::RGTextureRead::Sampled);
            if (normalRoughness.IsValid())
                p.Read(normalRoughness, RenderGraph::RGTextureRead::Sampled);
            if (hasContext)
                p.Read(contextTex, RenderGraph::RGTextureRead::Sampled);
            p.Read(exposure.Graph, RenderGraph::RGBufferRead::Storage);
            p.Write(output, RenderGraph::RGTextureWrite::Storage);
        },
        [kernel = m_Effect, source, depth, normalInput, contextInput, output, exposure, upload, groups,
         weights, pointSampler, linearSampler](RenderGraph::RGContext& ctx)
        {
            IDevice* dev = ctx.GetDevice();
            CommandList* cl = ctx.Cmd;
            if (!dev || !cl)
                return;
            DescriptorSetDesc dsDesc{};
            dsDesc.layout = kernel->Set0Layout;
            dsDesc.transient = true;
            dsDesc.debugName = "NeuralLook.Set0";
            const DescriptorSetHandle ds = dev->CreateDescriptorSet(dsDesc);
            if (!ds.IsValid())
                return;

            NamedDescriptorWriter wd(dev, ds, kernel->Meta, 0u);
            wd.AddUniformBuffer("NeuralLookParams", upload.Buffer, upload.Offset, sizeof(NeuralLookParamsUBO));
            wd.AddCombinedImageSampler("uSceneColor", ctx.GetTexture(source), pointSampler);
            wd.AddCombinedImageSampler("uDepth", ctx.GetTexture(depth), pointSampler);
            wd.AddCombinedImageSampler("uNormalRoughness", ctx.GetTexture(normalInput), pointSampler);
            wd.AddStorageBuffer("uExposure", exposure.Buffer, exposure.Offset, exposure.Size);
            wd.AddStorageBuffer("NeuralWeights", ctx.GetBuffer(weights), 0, kWeightBytes);
            wd.AddCombinedImageSampler("uContext", ctx.GetTexture(contextInput), linearSampler);
            wd.Flush();
            Detail::BindStorageImageByName(dev, ds, kernel->Meta, "uOutput", ctx.GetTexture(output));

            const PipelineHandle pipe = ctx.GetOrCreatePipelineVariant(kernel->Pipeline);
            if (!pipe.IsValid())
                return;
            cl->SetPipeline(pipe);
            cl->BindDescriptorSet(0u, ds, pipe);
            cl->Dispatch(groups, 1u, 1u);
        });

    d.PublishTexture(m_OutputKey, output);
}

} // namespace GameEngine::Engine::Renderer::Pipeline::Nodes
