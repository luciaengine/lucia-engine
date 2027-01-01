// Adapted from RayEngine RayDenoiserNetwork.cpp and RayDenoiserCoupling.cpp, Copyright 2026 Tyler Ray and
// RayEngine contributors, Apache-2.0 (Licenses/RayEngine). Lucia render graph
// scheduling for the pinned net8cq model (FP16 and QAT INT8 paths, adapted from
// Conv3x3.hlsl, Conv3x3_8.hlsl, Conv3x3_8Fast.hlsl, Couple.hlsl, CoupleGain.hlsli and Elements.hlsl),
// with spatial light coupling.
#include "Engine/Rendering/PathTracingService.h"

#include "Logger/Logger.h"
#include "Rendering/Core/NamedDescriptorWriter.h"
#include "Rendering/Core/PassPhase.h"
#include "RayDenoiserWeights.h"

#include <array>
#include <cstdlib>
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

enum Operation : uint32_t
{
    Convolve, Meter, Exposure, Measure, Balance, Pack, Finish, ProbeLayout,
    CoupleShrink, CoupleWideX, CoupleWideY
};
enum Sampling : uint32_t { Direct, Pool, Upsample };

struct Layer
{
    uint32_t Level, First, Second, Channels, WeightOffset, BiasOffset;
    uint32_t Weight8Offset, ScalesOffset;
    float ActTop;
    Sampling Mode, SkipMode;
};

// Input is tensor 0. Tensor i + 1 holds the output of layer i. Byte offsets
// address the FP16 and QAT INT8 sections of the SHA-256 checked model.
constexpr Layer kLayers[] = {
    {0, 0, 0, 32, 0, 18432, 18688, 27904, 1.00000000f, Direct, Direct},            // enc_conv0
    {0, 1, 0, 32, 28160, 46592, 46848, 56064, 2.50240517f, Direct, Direct},        // enc_conv1
    {1, 2, 0, 32, 56320, 74752, 75008, 84224, 2.51345038f, Pool, Direct},          // enc_conv2
    {2, 3, 0, 32, 84480, 102912, 103168, 112384, 2.11104703f, Pool, Direct},       // enc_conv3
    {3, 4, 0, 32, 112640, 131072, 131328, 140544, 3.22540998f, Pool, Direct},      // enc_conv4
    {4, 5, 0, 32, 140800, 159232, 159488, 168704, 3.18797922f, Pool, Direct},      // enc_conv5a
    {4, 6, 0, 32, 168960, 187392, 187648, 196864, 2.91549540f, Direct, Direct},    // enc_conv5b
    {3, 7, 4, 64, 197120, 270848, 271104, 307968, 3.22540998f, Upsample, Pool},    // dec_conv4a
    {3, 8, 0, 64, 308224, 381952, 382208, 419072, 3.26250911f, Direct, Direct},    // dec_conv4b
    {2, 9, 3, 64, 419328, 529920, 530176, 585472, 3.23473048f, Upsample, Pool},    // dec_conv3a
    {2, 10, 0, 64, 585728, 659456, 659712, 696576, 4.81871319f, Direct, Direct},   // dec_conv3b
    {1, 11, 2, 64, 696832, 807424, 807680, 862976, 3.66998005f, Upsample, Pool},   // dec_conv2a
    {1, 12, 0, 32, 863232, 900096, 900352, 918784, 6.38857651f, Direct, Direct},   // dec_conv2b
    {0, 13, 0, 32, 919040, 955904, 956160, 974592, 4.32511234f, Upsample, Direct}, // dec_conv1a
    {0, 14, 0, 32, 974848, 993280, 993536, 1002752, 4.93051863f, Direct, Direct},  // dec_conv1b
    {0, 15, 0, 16, 1003008, 1012224, 1012480, 1017088, 4.37459183f, Direct, Direct}, // dec_conv0
};

constexpr bool ValidateLayerTable()
{
    for (const Layer& layer : kLayers)
    {
        if (layer.ActTop <= 0.0f)
            return false;
        if ((layer.Weight8Offset & 3u) != 0u || (layer.BiasOffset & 3u) != 0u || (layer.ScalesOffset & 3u) != 0u)
            return false;
        if (kDataOffset + layer.ScalesOffset + layer.Channels * 4u > kModelSize)
            return false;
        if (kDataOffset + layer.Weight8Offset > kModelSize || kDataOffset + layer.BiasOffset > kModelSize)
            return false;
    }
    return true;
}
static_assert(ValidateLayerTable());

struct alignas(16) NetworkParams
{
    uint32_t Width, Height, PaddedWidth, PaddedHeight;
    uint32_t Op, Level, FirstChannels, OutputChannels;
    uint32_t Weights, Bias, Mode, SkipMode;
    uint32_t SecondChannels, Groups, Scales, QuantFlags;
    float InScale, InScaleInv, OutStepInv, SkipRatio;
};
static_assert(sizeof(NetworkParams) == 80);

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

    const bool usingInt8 =
        m_NetworkMode == RayDenoiserMode::CoopMatInt8K16 || m_NetworkMode == RayDenoiserMode::CoopMatInt8K32;
    const bool usingFp16Wmma = m_NetworkMode == RayDenoiserMode::CoopMatFp16;

    if (!m_NetworkWeights.IsValid())
    {
        Rendering::BufferDesc desc{};
        desc.size = kModelSize;
        desc.usage = static_cast<uint32_t>(Rendering::BufferUsage::Storage);
        desc.memoryUsage = Rendering::BufferMemoryUsage::UploadDeviceLocalPreferred;
        desc.debugName = "PathTracing.RayDenoiser.Net8cq";
        m_NetworkWeights = m_Device->CreateBuffer(desc);
        if (!m_NetworkWeights.IsValid())
            return false;
        void* mapped = m_Device->MapBuffer(m_NetworkWeights);
        if (!mapped)
        {
            DestroyOwnedBuffer(m_NetworkWeights);
            return false;
        }
        std::memcpy(mapped, kRayDenoiserWeights, kModelSize);
        m_Device->FlushMappedRange(m_NetworkWeights, 0, kModelSize);
        m_Device->UnmapBuffer(m_NetworkWeights);
        const char* modeName = "FP32";
        if (m_NetworkMode == RayDenoiserMode::CoopMatInt8K32)
            modeName = "WMMA 16x16x32 INT8";
        else if (m_NetworkMode == RayDenoiserMode::CoopMatInt8K16)
            modeName = "WMMA 16x16x16 INT8";
        else if (usingFp16Wmma)
            modeName = "WMMA 16x16 FP16";
        Logger::Log::Info("PathTracing: running RayDenoiser net8cq (16 layers, {}) at {}x{}",
                          modeName, width, height);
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
    params.SkipRatio = 1.0f;

    const char* regEnv = std::getenv("GE_PT_NEURAL_REG_EPILOGUE");
    const bool disableRegEpilogue = (regEnv && std::strcmp(regEnv, "0") == 0);
    const bool forceRegEpilogue = (regEnv && std::strcmp(regEnv, "1") == 0);
    if (usingInt8 && !disableRegEpilogue && !m_NetworkLayoutProbeDone)
    {
        if (!m_NetworkLayoutProbeSubmitted)
        {
            Rendering::BufferDesc rbDesc{};
            rbDesc.size = kRayDenoiserProbeBytes;
            rbDesc.usage = static_cast<uint32_t>(Rendering::BufferUsage::TransferDst);
            rbDesc.memoryUsage = Rendering::BufferMemoryUsage::Readback;
            rbDesc.flags = Rendering::BufferCreateFlags::PersistentlyMapped;
            rbDesc.debugName = "PathTracing.RayDenoiser.LayoutProbeReadback";
            m_NetworkLayoutProbeReadback = m_Device->CreateBuffer(rbDesc);
            if (m_NetworkLayoutProbeReadback.IsValid())
            {
                if (void* mapped = m_Device->MapBuffer(m_NetworkLayoutProbeReadback))
                {
                    // Pre-fill with 0xFF so an unanswered lane never masquerades as element 0.
                    std::memset(mapped, 0xFF, kRayDenoiserProbeBytes);
                    m_Device->FlushMappedRange(m_NetworkLayoutProbeReadback, 0, kRayDenoiserProbeBytes);
                    m_Device->UnmapBuffer(m_NetworkLayoutProbeReadback);
                }
                Rendering::BufferDesc probeDesc{};
                probeDesc.size = kRayDenoiserProbeBytes;
                probeDesc.usage = static_cast<uint32_t>(Rendering::BufferUsage::Storage) |
                                  static_cast<uint32_t>(Rendering::BufferUsage::TransferSrc);
                probeDesc.memoryUsage = Rendering::BufferMemoryUsage::DeviceLocal;
                probeDesc.debugName = "PathTracing.RayDenoiser.LayoutProbe";
                char probeName[kRenderViewNameCapacity];
                FormatViewName(probeName, "PathTracing.RayDenoiser.LayoutProbe.View", viewId, "");
                const RG::RGBuffer probeRG = frame.CreateBuffer(probeName, probeDesc);
                const Tensor probeDummy{passes.Signal.Buffer, passes.Signal.Bytes, 0u};
                if (passes.Dispatch(ProbeLayout, probeDummy, probeDummy, kRayDenoiserProbeBytes, 1u, 1u, probeRG)
                        .Buffer.IsValid())
                {
                    char copyName[kRenderViewNameCapacity];
                    FormatViewName(copyName, "PathTracing.RayDenoiser.LayoutProbeCopy.View", viewId, "");
                    const Rendering::BufferHandle readbackHandle = m_NetworkLayoutProbeReadback;
                    frame.AddPass(
                        copyName, Rendering::PassPhase::kPostProcess,
                        [probeRG](RG::RGPassBuilder& p) {
                            p.Read(probeRG, RG::RGBufferRead::CopySrc);
                            p.PreventCulling();
                        },
                        [probeRG, readbackHandle](RG::RGContext& ctx) {
                            if (!ctx.Cmd)
                                return;
                            ctx.Cmd->CopyBuffer(ctx.GetBuffer(probeRG), readbackHandle,
                                                kRayDenoiserProbeBytes, 0u, 0u);
                        });
                    m_NetworkLayoutProbeFrame = frame.FrameIndex();
                    m_NetworkLayoutProbeSubmitted = true;
                }
                else
                {
                    DestroyOwnedBuffer(m_NetworkLayoutProbeReadback);
                    m_NetworkLayoutProbeDone = true;
                }
            }
            else
            {
                m_NetworkLayoutProbeDone = true;
            }
        }
        else if (frame.FrameIndex() >= m_NetworkLayoutProbeFrame + 3u && m_NetworkLayoutProbeReadback.IsValid())
        {
            std::array<uint32_t, kRayDenoiserProbeWordCount> words{};
            bool readOk = false;
            if (const void* mapped = m_Device->MapBuffer(m_NetworkLayoutProbeReadback))
            {
                std::memcpy(words.data(), mapped, kRayDenoiserProbeBytes);
                m_Device->UnmapBuffer(m_NetworkLayoutProbeReadback);
                readOk = true;
            }
            if (readOk && words.back() == kRayDenoiserProbeSentinel)
            {
                m_NetworkRegLayout = RayDenoiserLayout::ClassifyRegisterLayout(words.data(), words.size());
                const char* layoutName = "Spill";
                if (m_NetworkRegLayout == RayDenoiserRegisterLayout::LaneColumnWave32)
                    layoutName = "LaneColumnWave32";
                else if (m_NetworkRegLayout == RayDenoiserRegisterLayout::PairedQuadWave32)
                    layoutName = "PairedQuadWave32";
                else if (m_NetworkRegLayout == RayDenoiserRegisterLayout::LaneColumnWave64)
                    layoutName = "LaneColumnWave64";
                Logger::Log::Info("PathTracing: RayDenoiser INT8 register layout probe resolved to {}", layoutName);
                if (m_NetworkRegLayout == RayDenoiserRegisterLayout::Spill)
                {
                    const uint32_t sg = words[9] & 0xFFFFu;
                    const uint32_t dumpThreads = (sg == 64u) ? 64u : 32u;
                    for (uint32_t t = 0u; t < dumpThreads; t += 2u)
                    {
                        Logger::Log::Info("PathTracing: RayDenoiser probe {}   {}",
                                          RayDenoiserLayout::DescribeProbeLane(words.data(), t),
                                          RayDenoiserLayout::DescribeProbeLane(words.data(), t + 1u));
                    }
                }
                DestroyOwnedBuffer(m_NetworkLayoutProbeReadback);
                m_NetworkLayoutProbeDone = true;
            }
            else if (frame.FrameIndex() >= m_NetworkLayoutProbeFrame + 16u)
            {
                Logger::Log::Warning("PathTracing: RayDenoiser INT8 register layout probe timed out; keeping Spill");
                DestroyOwnedBuffer(m_NetworkLayoutProbeReadback);
                m_NetworkLayoutProbeDone = true;
            }
        }
    }

    // Coalesced LDS spill outperformed strided lane-column register writes on Wave64;
    // auto-enable register epilogue only for paired-quad layouts unless explicitly forced.
    const bool useProbedReg =
        forceRegEpilogue ||
        (!disableRegEpilogue && m_NetworkRegLayout == RayDenoiserRegisterLayout::PairedQuadWave32);
    const RayDenoiserRegisterLayout activeRegLayout =
        (usingInt8 && useProbedReg) ? m_NetworkRegLayout : RayDenoiserRegisterLayout::Spill;
    const Tensor meter = passes.Dispatch(Meter, passes.Signal, passes.Signal, kGroups * 32, kGroups);
    const Tensor exposure = passes.Dispatch(Exposure, meter, meter, 16, 1);
    std::array<Tensor, std::size(kLayers) + 1> tensors{};
    std::array<float, std::size(kLayers) + 1> tensorActTop{};
    tensorActTop[0] = kLayers[0].ActTop;
    params.OutputChannels = 32;
    params.OutStepInv = usingInt8 ? (127.0f / kLayers[0].ActTop) : 0.0f;
    tensors[0] = passes.Dispatch(Pack, exposure, exposure, padded * (usingInt8 ? 32u : 64u),
                                 static_cast<uint32_t>(usingInt8 ? (padded + 127u) / 128u : padded / 64u));
    size_t index = 1;
    for (size_t layerIdx = 0; layerIdx < std::size(kLayers); ++layerIdx)
    {
        const Layer& layer = kLayers[layerIdx];
        const Tensor a = tensors[layer.First];
        // Every upsample concatenates a skip, including tensor zero (the packed input).
        const bool hasSkip = layer.Mode == Upsample;
        const Tensor b = hasSkip ? tensors[layer.Second] : a;
        const bool isLast = (layerIdx + 1u == std::size(kLayers));
        const float outActTop = isLast ? 0.0f : kLayers[layerIdx + 1u].ActTop;
        tensorActTop[layerIdx + 1u] = outActTop;
        params.Level = layer.Level;
        params.FirstChannels = a.Channels;
        params.SecondChannels = hasSkip ? b.Channels : 0;
        params.OutputChannels = layer.Channels;
        params.Mode = layer.Mode;
        params.SkipMode = layer.SkipMode;
        const uint32_t levelW = paddedW >> layer.Level;
        const uint32_t levelH = paddedH >> layer.Level;
        const uint32_t count = levelW * levelH;
        uint32_t groups = 0;
        size_t outBytes = 0;
        if (usingInt8)
        {
            params.Weights = (kDataOffset + layer.Weight8Offset) / 4u;
            params.Bias = (kDataOffset + layer.BiasOffset) / 4u;
            params.Scales = (kDataOffset + layer.ScalesOffset) / 4u;
            const uint32_t outSlices = layer.Channels / 16u;
            const bool wideOut = (outSlices >= 4u) || (outSlices == 2u && layer.Level == 0u);
            const bool tallTile = (outSlices == 1u) || (outSlices == 2u && wideOut);
            const uint32_t rowsPerGroup = tallTile ? 16u : 8u;
            params.QuantFlags = (isLast ? 0u : 1u) |
                                (static_cast<uint32_t>(activeRegLayout) << 1u) |
                                (wideOut ? 8u : 0u) |
                                (tallTile ? 16u : 0u);
            params.InScale = layer.ActTop / 127.0f;
            params.InScaleInv = 127.0f / layer.ActTop;
            params.OutStepInv = isLast ? 0.0f : (127.0f / outActTop);
            float skipRatio = 1.0f;
            if (hasSkip)
            {
                const float srcTop = tensorActTop[layer.Second];
                const float diff = srcTop - layer.ActTop;
                if (diff > 1e-6f || diff < -1e-6f)
                    skipRatio = srcTop / layer.ActTop;
            }
            params.SkipRatio = skipRatio;
            groups = ((levelW + 15u) / 16u) * ((levelH + rowsPerGroup - 1u) / rowsPerGroup);
            outBytes = count * layer.Channels * (isLast ? 2u : 1u);
        }
        else
        {
            params.Weights = (kDataOffset + layer.WeightOffset) / 2;
            params.Bias = (kDataOffset + layer.BiasOffset) / 2;
            params.Scales = 0;
            params.QuantFlags = 0;
            params.InScale = 0.0f;
            params.InScaleInv = 0.0f;
            params.OutStepInv = 0.0f;
            params.SkipRatio = 1.0f;
            groups = usingFp16Wmma
                ? ((levelW + 15u) / 16u) * ((levelH + 1u) / 2u)
                : (count + 31u) / 32u;
            outBytes = count * layer.Channels * 2u;
        }
        tensors[index++] = passes.Dispatch(Convolve, a, b, outBytes, groups,
                                           usingInt8 ? 1u : layer.Channels / 16u);
    }
    const Tensor estimate = tensors.back();
    // Spatial light coupling (RayEngine v0.1.14 Couple.hlsl + CoupleGain.hlsli):
    // scale the network estimate smoothly so broad lighting follows raw radiance.
    const uint32_t cellsAcross = paddedW / 4u;
    const uint32_t cellsDown = paddedH / 4u;
    const uint32_t cells = cellsAcross * cellsDown;
    const uint32_t coupleGroup = usingInt8 ? 128u : 64u;
    params.QuantFlags = 1u;
    const Tensor smallA = passes.Dispatch(CoupleShrink, estimate, exposure, size_t(cells) * 32u,
                                          (cells + coupleGroup - 1u) / coupleGroup);
    const Tensor smallB = passes.Dispatch(CoupleWideX, smallA, smallA, size_t(cells) * 32u,
                                          (cellsAcross + coupleGroup - 1u) / coupleGroup, cellsDown);
    const Tensor gain = passes.Dispatch(CoupleWideY, smallB, exposure, (size_t(cells) * 2u + 1u) * 4u,
                                        cellsAcross, (cellsDown + coupleGroup - 1u) / coupleGroup);
    return passes.Dispatch(Finish, estimate, gain, pixels * 32u,
                           (pixels + coupleGroup - 1u) / coupleGroup, 1, output).Buffer.IsValid();
}
} // namespace GameEngine::Engine::Renderer
