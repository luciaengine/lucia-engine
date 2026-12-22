#include "Engine/Rendering/Pipeline/Nodes/NeuralLookNode.h"

#include "Engine/Rendering/Pipeline/Nodes/PipelineNodeUtils.h"
#include "Engine/Rendering/Pipeline/RenderPipeline.h"
#include "Engine/Rendering/Pipeline/ViewExposureHistory.h"
#include "Engine/Rendering/PostProcessSettings.h"
#include "Engine/Rendering/RenderServices.h"

#include "Logger/Logger.h"
#include "Mathematics/Interpolation.h"
#include "Rendering/Core/NamedDescriptorWriter.h"
#include "Rendering/Materials/MaterialHelper.h"
#include "Rendering/ShaderCache/ShaderPackageIO.h"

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

struct alignas(16) NeuralLookParamsUBO
{
    uint32_t Width, Height, TilesX, HasNormalRoughness;
    float Intensity, ToneIntensity, StructureIntensity, HaloGuard;
    float SkinProtection, ManualExposure, UseAutoExposure, Padding;
};
static_assert(sizeof(NeuralLookParamsUBO) == 48);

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

// Build calibrated default FP16 weights for the 2-layer residual network:
//   Layer 1 (Conv3x3 16->16): extracts local bounce RGB, high-pass detail RGB,
//   normal/sky fill cues, and luminance contrast.
//   Layer 2 (Conv1x1 16->16): projects into tone residual (0..2), structure
//   residual (3..5), and adaptive confidence logit (6).
// Can be overridden at runtime with any trained 5184-byte weight file via
// GE_NEURAL_LOOK_WEIGHTS=<path>.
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

    // 3x3 Gaussian weights for local bounce / tonal smoothing (sum = 1.0)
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
        setL1(tap, 3u, 9u, kGauss[tap]);            // hidden 9: local mean luminance
    }
    // Center-tap surface cues: sky-facing normal bounce, grazing rim, smoothness, normal-curvature crevice AO, skin
    setL1(4u, 5u, 10u, 0.65f);  // +N.y sky fill
    setL1(4u, 5u, 11u, -0.55f); // -N.y ground bounce
    setL1(4u, 7u, 12u, -0.6f);  // smoothness (1 - roughness)
    w[kL1BiasOffset + 12u] = 0.6f;
    // Hidden 13: 3x3 world-normal concavity cue (crevice/contact-shadow darkening around eyes/nose/lips/ears)
    setL1(3u, 4u, 13u,  0.45f); // +N.x left
    setL1(5u, 4u, 13u, -0.45f); // -N.x right
    setL1(1u, 5u, 13u,  0.45f); // +N.y top
    setL1(7u, 5u, 13u, -0.45f); // -N.y bottom
    setL1(4u, 9u, 14u, 1.0f);   // skin cue
    setL1(4u, 15u, 15u, 1.0f);  // constant bias carrier

    // Layer 2: project hidden features to Tone residual (0..2), Structure residual (3..5), Confidence (6).
    // Calibrated to be exposure-neutral on flat midtones while adding filmic shadow depth,
    // normal-driven sky/ground color separation, warm skin subsurface richness, and crisp micro-detail.
    for (uint32_t c = 0u; c < 3u; ++c)
    {
        // Local color contrast + gentle S-curve deepening of shadow crevices
        setL2(c, c, 0.18f);
        setL2(9u, c, -0.22f);
        // Edge-preserving micro-detail (reconstruct signed high-pass from positive & negative SiLU channels)
        setL2(3u + c, 3u + c, 0.85f);
        setL2(6u + c, 3u + c, -0.85f);
    }
    // Luminance-neutral sky-fill cool tint on upward normals, warm ground bounce on downward normals
    setL2(10u, 0u, -0.04f);
    setL2(10u, 1u, 0.005f);
    setL2(10u, 2u, 0.065f);
    setL2(11u, 0u, 0.055f);
    setL2(11u, 1u, 0.01f);
    setL2(11u, 2u, -0.05f);
    // Subtle specular crispness on smooth surfaces (offset against bias for zero flat-roughness shift)
    setL2(12u, 0u, 0.03f);
    setL2(12u, 1u, 0.03f);
    setL2(12u, 2u, 0.03f);
    w[kL2BiasOffset + 0u] = -0.015f;
    w[kL2BiasOffset + 1u] = -0.015f;
    w[kL2BiasOffset + 2u] = -0.015f;
    // Normal-curvature crevice micro-occlusion (subtle contact-shadow depth in concave folds)
    setL2(13u, 0u, -0.07f);
    setL2(13u, 1u, -0.075f);
    setL2(13u, 2u, -0.08f);
    // Luminance-neutral warm subsurface richness on skin tones
    setL2(14u, 0u, 0.055f);
    setL2(14u, 1u, 0.005f);
    setL2(14u, 2u, -0.045f);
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
    m_Id = std::move(nodeId);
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

void NeuralLookNode::Declare(RenderPipelineInstance& instance, const PipelineDeclareContext& /*ctx*/)
{
    if (auto* device = instance.GetRenderServices().GetDevice())
        LoadResources(device);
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
    if (m_Ready && m_Pipeline.IsValid())
        device->RequestComputePipeline(m_Pipeline);
}

void NeuralLookNode::LoadResources(IDevice* device)
{
    if (m_LoadAttempted || !device)
        return;
    m_LoadAttempted = true;

    const char* wmmaEnv = std::getenv("GE_NEURAL_LOOK_WMMA");
    const bool wantWmma = device->GetCapabilities().supportsCooperativeMatrix16x16FP16 &&
                          !(wmmaEnv && std::strcmp(wmmaEnv, "0") == 0);

    auto tryLoad = [&](const char* pkgPath, const char* debugName) -> bool
    {
        ShaderPackage pkg{};
        std::string error;
        if (!LoadShaderPkg(pkgPath, device->PreferredShaderSource(), pkg, &error))
        {
            LOG_WARNING("NeuralLookNode: failed to load {}: {}", pkgPath, error);
            return false;
        }
        const auto cs = pkg.stageBytes.find("cs");
        if (cs == pkg.stageBytes.end() || cs->second.empty())
            return false;
        m_Meta = std::make_unique<ShaderMeta>(std::move(pkg.meta));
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
            m_Set0Layout = layout;
        };
        if (!MaterialHelper::ApplyShaderMetaToComputeDesc(*device, *m_Meta, desc, MaterialBuilder::MergeMode::Auto,
                                                          {true, 128}, patchLayout, &error))
        {
            LOG_WARNING("NeuralLookNode: layout build failed for {}: {}", pkgPath, error);
            m_Meta.reset();
            return false;
        }
        m_Pipeline = device->InternComputePipeline(std::move(desc));
        return m_Pipeline.IsValid();
    };

    if (wantWmma && tryLoad("Shaders/neural_look_coopmat.shaderpkg", "NeuralLook.WMMA"))
    {
        m_UsingWmma = true;
    }
    else if (!tryLoad("Shaders/neural_look.shaderpkg", "NeuralLook.FP32"))
    {
        return;
    }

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

    BufferDesc bufDesc{};
    bufDesc.size = kWeightBytes;
    bufDesc.usage = static_cast<uint32_t>(BufferUsage::Storage);
    bufDesc.memoryUsage = BufferMemoryUsage::UploadDeviceLocalPreferred;
    bufDesc.debugName = "NeuralLook.Weights";
    m_WeightsBuffer = device->CreateBuffer(bufDesc);
    if (!m_WeightsBuffer.IsValid())
        return;
    void* mapped = device->MapBuffer(m_WeightsBuffer);
    if (!mapped)
    {
        device->DestroyBuffer(m_WeightsBuffer);
        m_WeightsBuffer = {};
        return;
    }
    std::memcpy(mapped, weights.data(), kWeightBytes);
    device->FlushMappedRange(m_WeightsBuffer, 0, kWeightBytes);
    device->UnmapBuffer(m_WeightsBuffer);

    m_PointSampler = device->CreateSampler(SamplerDesc::PointClamp("NeuralLook.PointClamp"));
    m_Ready = m_Pipeline.IsValid() && m_WeightsBuffer.IsValid() && m_PointSampler.IsValid();
    if (m_Ready)
    {
        Logger::Log::Info("NeuralLookNode: initialized ({}, {} weights)",
                          m_UsingWmma ? "WMMA 16x16 FP16" : "FP32",
                          loadedCustom ? "custom" : "built-in");
    }
}

void NeuralLookNode::DeclareForView(ViewDeclare& d)
{
    const RenderGraph::RGTexture source = d.ResolveTexture(m_InputKey);
    if (!source.IsValid())
        return;

    const PostProcessSettings settings =
        d.Services.GetEffectivePostProcessSettings(d.View.id, d.View.worldId);
    const RenderGraph::RGTexture output = d.ResolveTexture(m_OutputKey);
    if (!settings.IsNeuralLookActive() || !m_Ready || !output.IsValid())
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

    const uint32_t tilesX = (width + 15u) / 16u;
    const uint32_t tilesY = (height + 7u) / 8u;
    const uint32_t groups = tilesX * tilesY;

    auto upload = d.Frame.AllocUpload<NeuralLookParamsUBO>();
    if (!upload.Valid())
    {
        d.PublishTexture(m_OutputKey, source);
        return;
    }
    *upload.Ptr = NeuralLookParamsUBO{
        width,
        height,
        tilesX,
        normalRoughness.IsValid() ? 1u : 0u,
        Math::Clamp01(settings.NeuralLookIntensity),
        std::clamp(settings.NeuralLookToneIntensity, 0.0f, 2.0f),
        std::clamp(settings.NeuralLookStructureIntensity, 0.0f, 2.0f),
        Math::Clamp01(settings.NeuralLookHaloGuard),
        Math::Clamp01(settings.NeuralLookSkinProtection),
        settings.Exposure,
        settings.IsAutoExposureActive() ? 1.0f : 0.0f,
        0.0f,
    };

    const RenderGraph::RGTexture normalInput = normalRoughness.IsValid() ? normalRoughness : source;
    d.Frame.AddComputePass(
        d.PassName("NeuralLook").c_str(), PassPhase::kPostProcess,
        [&](RenderGraph::RGPassBuilder& p)
        {
            p.UsePipeline(m_Pipeline);
            p.Read(source, RenderGraph::RGTextureRead::Sampled);
            p.Read(depth, RenderGraph::RGTextureRead::Sampled);
            if (normalRoughness.IsValid())
                p.Read(normalRoughness, RenderGraph::RGTextureRead::Sampled);
            p.Read(exposure.Graph, RenderGraph::RGBufferRead::Storage);
            p.Write(output, RenderGraph::RGTextureWrite::Storage);
        },
        [this, source, depth, normalInput, output, exposure, upload, groups](RenderGraph::RGContext& ctx)
        {
            IDevice* dev = ctx.GetDevice();
            CommandList* cl = ctx.Cmd;
            if (!dev || !cl)
                return;
            DescriptorSetDesc dsDesc{};
            dsDesc.layout = m_Set0Layout;
            dsDesc.transient = true;
            dsDesc.debugName = "NeuralLook.Set0";
            const DescriptorSetHandle ds = dev->CreateDescriptorSet(dsDesc);
            if (!ds.IsValid())
                return;

            NamedDescriptorWriter wd(dev, ds, *m_Meta, 0u);
            wd.AddUniformBuffer("NeuralLookParams", upload.Buffer, upload.Offset, sizeof(NeuralLookParamsUBO));
            wd.AddCombinedImageSampler("uSceneColor", ctx.GetTexture(source), m_PointSampler);
            wd.AddCombinedImageSampler("uDepth", ctx.GetTexture(depth), m_PointSampler);
            wd.AddCombinedImageSampler("uNormalRoughness", ctx.GetTexture(normalInput), m_PointSampler);
            wd.AddStorageBuffer("uExposure", exposure.Buffer, exposure.Offset, exposure.Size);
            wd.AddStorageBuffer("NeuralWeights", m_WeightsBuffer, 0, kWeightBytes);
            wd.Flush();
            Detail::BindStorageImageByName(dev, ds, *m_Meta, "uOutput", ctx.GetTexture(output));

            const PipelineHandle pipe = ctx.GetOrCreatePipelineVariant(m_Pipeline);
            if (!pipe.IsValid())
                return;
            cl->SetPipeline(pipe);
            cl->BindDescriptorSet(0u, ds, pipe);
            cl->Dispatch(groups, 1u, 1u);
        });

    d.PublishTexture(m_OutputKey, output);
}

} // namespace GameEngine::Engine::Renderer::Pipeline::Nodes
