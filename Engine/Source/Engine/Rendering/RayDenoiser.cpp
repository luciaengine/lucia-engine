// Adapted from RayEngine RayDenoiserNetwork.cpp, Copyright 2026 Tyler Ray and
// RayEngine contributors, Apache-2.0 (Licenses/RayEngine). Lucia render graph
// scheduling for the pinned net8rq model, with scene-linear energy correction.
#include "Engine/Rendering/PathTracingService.h"

#include "Logger/Logger.h"
#include "Rendering/Core/NamedDescriptorWriter.h"
#include "Rendering/Core/PassPhase.h"
#include "RayDenoiserWeights.h"

#include <array>
#include <cstring>

namespace GameEngine::Engine::Renderer
{
namespace
{
namespace RG = Rendering::RenderGraph;

constexpr size_t kModelSize = sizeof(kRayDenoiserWeights) - 1; // EmbedTextFile appends a null.
constexpr uint32_t kDataOffset = 8448;
constexpr uint32_t kGroups = 256;
static_assert(kModelSize == 1025600);

enum Operation : uint32_t { Convolve, Meter, Exposure, Measure, Balance, Pack, Finish };
enum Sampling : uint32_t { Direct, Pool, Upsample };

struct Layer
{
    uint32_t Level, First, Second, Channels, WeightOffset, BiasOffset;
    Sampling Mode, SkipMode;
};

// Input is tensor 0. Tensor i + 1 holds the output of layer i. Byte offsets
// address the half-precision section of the SHA-256 checked model.
constexpr Layer kLayers[] = {
    {0, 0, 0, 32, 0, 18432, Direct, Direct}, // enc_conv0
    {0, 1, 0, 32, 28160, 46592, Direct, Direct}, // enc_conv1
    {1, 2, 0, 32, 56320, 74752, Pool, Direct}, // enc_conv2
    {2, 3, 0, 32, 84480, 102912, Pool, Direct}, // enc_conv3
    {3, 4, 0, 32, 112640, 131072, Pool, Direct}, // enc_conv4
    {4, 5, 0, 32, 140800, 159232, Pool, Direct}, // enc_conv5a
    {4, 6, 0, 32, 168960, 187392, Direct, Direct}, // enc_conv5b
    {3, 7, 4, 64, 197120, 270848, Upsample, Pool}, // dec_conv4a
    {3, 8, 0, 64, 308224, 381952, Direct, Direct}, // dec_conv4b
    {2, 9, 3, 64, 419328, 529920, Upsample, Pool}, // dec_conv3a
    {2, 10, 0, 64, 585728, 659456, Direct, Direct}, // dec_conv3b
    {1, 11, 2, 64, 696832, 807424, Upsample, Pool}, // dec_conv2a
    {1, 12, 0, 32, 863232, 900096, Direct, Direct}, // dec_conv2b
    {0, 13, 0, 32, 919040, 955904, Upsample, Direct}, // dec_conv1a
    {0, 14, 0, 32, 974848, 993280, Direct, Direct}, // dec_conv1b
    {0, 15, 0, 16, 1003008, 1012224, Direct, Direct}, // dec_conv0
};

struct alignas(16) NetworkParams
{
    uint32_t Width, Height, PaddedWidth, PaddedHeight;
    uint32_t Op, Level, FirstChannels, OutputChannels;
    uint32_t Weights, Bias, Mode, SkipMode;
    uint32_t SecondChannels, Groups, Padding[2];
};
static_assert(sizeof(NetworkParams) == 64);

struct Tensor
{
    RG::RGBuffer Buffer{};
    size_t Bytes{};
    uint32_t Channels{};
};

struct NetworkPasses
{
    RG::RGFrame& Frame;
    const Rendering::ShaderMeta& Meta;
    const Rendering::DescriptorSetLayoutDesc& Layout;
    Rendering::ComputePipelineId Pipeline;
    Rendering::BufferHandle Model;
    uint32_t ViewId;
    Tensor Signal, Guide;
    NetworkParams Params;
    uint32_t Index = 0;

    Tensor Dispatch(Operation op, Tensor a, Tensor b, size_t bytes, uint32_t groups,
                    uint32_t columns = 1, RG::RGBuffer target = {})
    {
        if (!a.Buffer.IsValid() || !b.Buffer.IsValid())
            return {};
        char name[kRenderViewNameCapacity];
        FormatIndexedViewName(name, "PathTracing.RayDenoiser.", Index++, ".View", ViewId);
        auto upload = Frame.AllocUpload<NetworkParams>();
        if (!upload.Valid())
            return {};
        Params.Op = op;
        *upload.Ptr = Params;
        if (!target.IsValid())
        {
            Rendering::BufferDesc desc{};
            desc.size = bytes;
            desc.usage = static_cast<uint32_t>(Rendering::BufferUsage::Storage);
            desc.memoryUsage = Rendering::BufferMemoryUsage::DeviceLocal;
            desc.debugName = name;
            target = Frame.CreateBuffer(name, desc);
        }
        if (!target.IsValid())
            return {};
        Frame.AddComputePass(name, Rendering::PassPhase::kPostProcess,
            [&](RG::RGPassBuilder& pass) {
                pass.UsePipeline(Pipeline);
                pass.Read(Signal.Buffer);
                pass.Read(Guide.Buffer);
                if (a.Buffer.Id != Signal.Buffer.Id)
                    pass.Read(a.Buffer);
                if (b.Buffer.Id != Signal.Buffer.Id && b.Buffer.Id != a.Buffer.Id)
                    pass.Read(b.Buffer);
                pass.Write(target);
            },
            [meta = &Meta, layout = &Layout, pipe = Pipeline, model = Model, signal = Signal, guide = Guide,
             a, b, target, bytes, upload, groups, columns](RG::RGContext& ctx) {
                auto* device = ctx.GetDevice();
                Rendering::DescriptorSetDesc desc{};
                desc.layout = *layout;
                desc.transient = true;
                desc.debugName = "PathTracing.RayDenoiser";
                const auto set = device->CreateDescriptorSet(desc);
                if (!set.IsValid())
                    return;
                Rendering::NamedDescriptorWriter writer(device, set, *meta, 0);
                writer.AddUniformBuffer("NetworkParams", upload.Buffer, upload.Offset, sizeof(NetworkParams));
                writer.AddStorageBuffer("NetworkWeights", model, 0, kModelSize);
                writer.AddStorageBuffer("NetworkFirst", ctx.GetBuffer(a.Buffer), 0, a.Bytes);
                writer.AddStorageBuffer("NetworkSecond", ctx.GetBuffer(b.Buffer), 0, b.Bytes);
                writer.AddStorageBuffer("NetworkSignal", ctx.GetBuffer(signal.Buffer), 0, signal.Bytes);
                writer.AddStorageBuffer("NetworkGuide", ctx.GetBuffer(guide.Buffer), 0, guide.Bytes);
                writer.AddStorageBuffer("NetworkOutput", ctx.GetBuffer(target), 0, bytes);
                writer.Flush();
                const auto pipeline = ctx.GetOrCreatePipelineVariant(pipe);
                if (!pipeline.IsValid())
                    return;
                ctx.Cmd->SetPipeline(pipeline);
                ctx.Cmd->BindDescriptorSet(0, set, pipeline);
                ctx.Cmd->Dispatch(groups, columns, 1u);
            });
        return {target, bytes, Params.OutputChannels};
    }
};
} // namespace

bool PathTracingService::DeclareRayDenoiser(RG::RGFrame& frame, uint32_t viewId, uint32_t width, uint32_t height,
                                            RG::RGBuffer signal, RG::RGBuffer guide, RG::RGBuffer output)
{
    if (!m_NetworkMeta || !m_NetworkPipeline.IsValid() ||
        m_Device->RequestComputePipeline(m_NetworkPipeline) != Rendering::PipelineBuildState::Warm)
        return false;

    const uint32_t paddedW = (width + 15u) & ~15u;
    const uint32_t paddedH = (height + 15u) & ~15u;
    const size_t padded = size_t(paddedW) * paddedH;
    const size_t limit = m_Device->GetCapabilities().maxStorageBufferBindingSize;
    if (padded > 32u * 65535u || (limit && padded * 64u > limit))
        return false;

    if (!m_NetworkWeights.IsValid())
    {
        Rendering::BufferDesc desc{};
        desc.size = kModelSize;
        desc.usage = static_cast<uint32_t>(Rendering::BufferUsage::Storage);
        desc.memoryUsage = Rendering::BufferMemoryUsage::UploadDeviceLocalPreferred;
        desc.debugName = "PathTracing.RayDenoiser.Net8rq";
        m_NetworkWeights = m_Device->CreateBuffer(desc);
        if (!m_NetworkWeights.IsValid())
            return false;
        void* mapped = m_Device->MapBuffer(m_NetworkWeights);
        if (!mapped)
        {
            m_Device->DestroyBuffer(m_NetworkWeights);
            m_NetworkWeights = {};
            return false;
        }
        std::memcpy(mapped, kRayDenoiserWeights, kModelSize);
        m_Device->FlushMappedRange(m_NetworkWeights, 0, kModelSize);
        m_Device->UnmapBuffer(m_NetworkWeights);
        const char* wmmaEnv = std::getenv("GE_PT_NEURAL_WMMA");
        const bool usingWmma = m_Device->GetCapabilities().supportsCooperativeMatrix16x16FP16 &&
                               !(wmmaEnv && std::strcmp(wmmaEnv, "0") == 0);
        Logger::Log::Info("PathTracing: running RayDenoiser net8rq (16 layers, {}) at {}x{}",
                          usingWmma ? "WMMA 16x16 FP16" : "FP32", width, height);
    }

    const uint32_t pixels = width * height;
    NetworkPasses passes{frame, *m_NetworkMeta, m_NetworkSet0Layout, m_NetworkPipeline, m_NetworkWeights,
                         viewId, {signal, pixels * 32u}, {guide, pixels * kGuideStride}, {}};
    NetworkParams& params = passes.Params;
    params.Width = width;
    params.Height = height;
    params.PaddedWidth = paddedW;
    params.PaddedHeight = paddedH;
    params.Groups = kGroups;
    const Tensor meter = passes.Dispatch(Meter, passes.Signal, passes.Signal, kGroups * 32, kGroups);
    const Tensor exposure = passes.Dispatch(Exposure, meter, meter, 16, 1);
    std::array<Tensor, std::size(kLayers) + 1> tensors{};
    params.OutputChannels = 32;
    tensors[0] = passes.Dispatch(Pack, exposure, exposure, padded * 64, static_cast<uint32_t>(padded / 64));
    const char* wmmaEnv = std::getenv("GE_PT_NEURAL_WMMA");
    const bool usingWmma = m_Device->GetCapabilities().supportsCooperativeMatrix16x16FP16 &&
                           !(wmmaEnv && std::strcmp(wmmaEnv, "0") == 0);
    size_t index = 1;
    for (const Layer& layer : kLayers)
    {
        const Tensor a = tensors[layer.First];
        // Every upsample concatenates a skip, including tensor zero (the packed input).
        const bool hasSkip = layer.Mode == Upsample;
        const Tensor b = hasSkip ? tensors[layer.Second] : a;
        params.Level = layer.Level;
        params.FirstChannels = a.Channels;
        params.SecondChannels = hasSkip ? b.Channels : 0;
        params.OutputChannels = layer.Channels;
        params.Weights = (kDataOffset + layer.WeightOffset) / 2;
        params.Bias = (kDataOffset + layer.BiasOffset) / 2;
        params.Mode = layer.Mode;
        params.SkipMode = layer.SkipMode;
        const uint32_t levelW = paddedW >> layer.Level;
        const uint32_t levelH = paddedH >> layer.Level;
        const uint32_t count = levelW * levelH;
        const uint32_t groups = usingWmma
            ? ((levelW + 15u) / 16u) * ((levelH + 1u) / 2u)
            : (count + 31u) / 32u;
        tensors[index++] = passes.Dispatch(Convolve, a, b, count * layer.Channels * 2u,
                                           groups, layer.Channels / 16u);
    }
    const Tensor estimate = tensors.back();
    const Tensor partial = passes.Dispatch(Measure, estimate, exposure, kGroups * 32, kGroups);
    const Tensor balance = passes.Dispatch(Balance, partial, partial, 16, 1);
    return passes.Dispatch(Finish, estimate, balance, pixels * 32u, (pixels + 63u) / 64u, 1, output).Buffer.IsValid();
}
} // namespace GameEngine::Engine::Renderer
