#include "Ocean/OceanGPUQuery.h"
#include "Ocean/OceanAnchor.h"
#include "Ocean/OceanShader/OceanShaderProgram.h"
#include "Rendering/Materials/Shader/ShaderLayoutShape.h"
#include "OceanQuerySector.h"
#include "OceanShader/OceanShaderDirectory.h"

#include "Logger/Logger.h"
#include "Mathematics/WorldPosition.h"
#include "Rendering/Core/CommandList.h"
#include "Rendering/Core/Pipeline/PipelineTypes.h"
#include "Rendering/Materials/Shader/ShaderCompileService.h"

#include <algorithm>
#include <cstring>
#include <filesystem>
#include <memory>

namespace GameEngine::Ocean
{
namespace fs = std::filesystem;
using namespace ::GameEngine::Rendering;

bool OceanGPUQuery::Initialize(IDevice* device)
{
    if (m_Ready)
        return true;
    if (!device)
        return false;
    m_Device = device;
    const fs::path shaderDirectory = OceanShaderDirectory("ocean_gpu_query.comp");
    if (shaderDirectory.empty())
        return false;

    ShaderProgramCompileRequest request{};
    request.debugName = "ocean_gpu_query";
    request.baseDirectory = shaderDirectory;
    request.cacheRoot = fs::path(".Cache") / "Shaders";
    request.includeDirs = {shaderDirectory.parent_path()};
    request.stages = {{"cs", "ocean_gpu_query.comp", "main", {}}};
    ShaderProgramCompileResult result{};
    std::string error;
    if (!LoadOceanShaderProgram(request, device->PreferredShaderSource(), result, &error))
    {
        Logger::Log::Warning("OceanGPUQuery: compile failed: {}", error);
        return false;
    }
    auto stage = result.stageBytes.find("cs");
    if (stage == result.stageBytes.end() || stage->second.empty())
        return false;
    auto shaderBytes = std::make_shared<const std::vector<uint8_t>>(std::move(stage->second));

    m_Layout.debugName = "OceanGPUQuery_Set0";
    auto binding = [&](uint32 index, DescriptorType type) {
        DescriptorBinding desc{};
        desc.binding = index;
        desc.type = type;
        desc.count = 1u;
        desc.shaderStages = kShaderStageCompute;
        m_Layout.bindings.push_back(desc);
    };
    binding(0u, DescriptorType::UniformBuffer);
    binding(1u, DescriptorType::CombinedImageSampler);
    binding(2u, DescriptorType::CombinedImageSampler);
    binding(3u, DescriptorType::StorageBuffer);
    binding(4u, DescriptorType::CombinedImageSampler);
    binding(5u, DescriptorType::CombinedImageSampler);
    binding(6u, DescriptorType::CombinedImageSampler);

    ComputePipelineDesc pipeline{};
    pipeline.ComputeShader = shaderBytes;
    Rendering::ApplyMetaImageShapeToLayout(result.meta, m_Layout);
    pipeline.DescriptorSetLayouts.push_back(device->InternDescriptorSetLayout(m_Layout));
    pipeline.DebugName = "OceanGPUQuery";
    m_Pipeline = device->InternComputePipeline(pipeline);
    if (!m_Pipeline.IsValid())
        return false;

    // The dispatch writes results straight into the slot as a storage UAV, and
    // the CPU reads them back — Readback asks VMA for a host-cached type, which
    // is what the CPU-side copy wants.
    BufferDesc output{};
    output.size = sizeof(ResultGPU) * kMaxOceanGPUQueryPointsPerDispatch;
    output.usage = static_cast<uint32>(BufferUsage::Storage) |
                   static_cast<uint32>(BufferUsage::TransferDst);
    output.memoryUsage = BufferMemoryUsage::Readback;
    output.flags = BufferCreateFlags::PersistentlyMapped;
    output.debugName = "Ocean_GPUQuery_Readback";
    const uint32 ringCount = std::max(device->GetFramesInFlight(), 1u) + 2u;
    if (!m_Readback.Init(device, output, ringCount, RenderGraph::RGReadbackRetention::PreserveUnread))
        return false;
    m_Ready = true;
    return true;
}

OceanGPUQueryToken OceanGPUQuery::Enqueue(const Mathematics::WorldPosition* points, uint32 count,
                                          float32 minimumSpatialLength)
{
    if (!points || count == 0u || count > kMaxOceanGPUQueryPointsPerDispatch)
        return 0u;
    OceanGPUQueryToken token = m_NextToken.fetch_add(1u, std::memory_order_relaxed);
    if (token == 0u)
        token = m_NextToken.fetch_add(1u, std::memory_order_relaxed);
    Request request{};
    request.Token = token;
    request.MinimumSpatialLength = std::max(minimumSpatialLength, 0.0f);
    request.Points.assign(points, points + count);
    std::lock_guard<std::mutex> lock(m_Mutex);
    m_Pending.push_back(std::move(request));
    m_Awaited.try_emplace(token);
    return token;
}

bool OceanGPUQuery::HasPending() const
{
    std::lock_guard<std::mutex> lock(m_Mutex);
    return m_Active.Token != 0u || !m_Pending.empty();
}

OceanGPUQueryToken OceanGPUQuery::PrepareNext(const OceanParamsGPU& ocean,
                                const OceanCascadeLayoutGPU& combinedLayout,
                                const OceanAnchor& combinedAnchor,
                                bool combinedAvailable,
                                const OceanGPUQueryExtraInputs& extra)
{
    std::lock_guard<std::mutex> lock(m_Mutex);
    if (m_Active.Token == 0u)
    {
        if (m_Pending.empty())
            return 0u;
        m_Active = std::move(m_Pending.front());
        m_Pending.pop_front();
        m_Active.PolledFrames = m_PolledFrames;
    }
    m_Params = {};
    m_Params.PointCount = static_cast<uint32>(m_Active.Points.size());
    m_Params.FFTCascadeCount = ocean.FFTCascadeCount;
    m_Params.CombinedAvailable = combinedAvailable ? 1u : 0u;
    m_Params.SeaLevel = ocean.SeaLevel;
    m_Params.Weight = ocean.Weight;
    m_Params.MaxHorizontal = ocean.MaxHorizontalDisplacement;
    m_Params.MaxVertical = ocean.MaxVerticalDisplacement;
    m_Params.MinimumSpatialLength = m_Active.MinimumSpatialLength;
    m_Params.DynWavesAvailable = extra.DynWavesAvailable ? 1u : 0u;
    m_Params.WaveMaskAvailable = extra.WaveMaskAvailable ? 1u : 0u;
    m_Params.SeabedAvailable = extra.SeabedAvailable ? 1u : 0u;
    m_Params.DynWavesAmplitude = extra.DynWavesAmplitude;
    m_Params.RespectShallowAttenuation = ocean.RespectShallowAttenuation;
    m_Params.SubSurfaceDepthMax = ocean.SubSurfaceDepthMax;
    // A point's result does not depend on the other points of its request: its pattern offset comes from its
    // own sector, and the combined layout is read in the sector of the layout's own origin, near every point
    // that the layout covers. With no combined layout the reference is the first point's sector. A sector
    // step is exact in 32 bits up to 2^24 sectors from the reference.
    const bool readsCombined = combinedAvailable && combinedLayout.LodCount > 0u;
    const Mathematics::Vector4& layoutOrigin = combinedLayout.CascadeOriginScale[0];
    const OceanQuerySectorPoint reference =
        readsCombined ? SplitOceanQueryPoint(OceanAnchorPointToWorld(
                            combinedAnchor, Mathematics::Vector3(layoutOrigin[0], 0.0f, layoutOrigin[1])))
                      : SplitOceanQueryPoint(m_Active.Points[0]);
    m_Params.PatternOffsetX = OceanFFTPatternOffset(reference.SectorOriginX);
    m_Params.PatternOffsetZ = OceanFFTPatternOffset(reference.SectorOriginZ);
    // The combined layout moves from its anchor into the reference sector's frame by the exact sector step.
    const OceanAnchor referenceFrame{
        static_cast<int32>(reference.SectorOriginX / Mathematics::kWorldSectorSize),
        static_cast<int32>(reference.SectorOriginZ / Mathematics::kWorldSectorSize)};
    auto rebaseLayout = [&](const OceanCascadeLayoutGPU& src, const OceanAnchor& srcAnchor) {
        OceanCascadeLayoutGPU dst = src;
        for (uint32 lod = 0u; lod < std::min(dst.LodCount, kMaxOceanLodCascades); ++lod)
        {
            Mathematics::Vector4& layer = dst.CascadeOriginScale[lod];
            const Mathematics::Vector3 origin =
                OceanPointInAnchor(Mathematics::Vector3(layer[0], 0.0f, layer[1]), srcAnchor, referenceFrame);
            layer[0] = origin.x;
            layer[1] = origin.z;
        }
        return dst;
    };
    m_Params.CombinedCascade = rebaseLayout(combinedLayout, combinedAnchor);
    if (extra.DynWavesAvailable)
        m_Params.DynWavesCascade = rebaseLayout(extra.DynWavesCascade, extra.Anchor);
    if (extra.WaveMaskAvailable)
        m_Params.WaveMaskCascade = rebaseLayout(extra.WaveMaskCascade, extra.Anchor);
    if (extra.SeabedAvailable)
        m_Params.SeabedCascade = rebaseLayout(extra.SeabedCascade, extra.Anchor);
    for (uint32 i = 0u; i < m_Params.PointCount; ++i)
    {
        const OceanQuerySectorPoint point = SplitOceanQueryPoint(m_Active.Points[i]);
        m_Params.Points[i][0] = point.LocalX;
        m_Params.Points[i][1] = point.LocalZ;
        m_Params.Points[i][2] =
            static_cast<float32>((point.SectorOriginX - reference.SectorOriginX) / Mathematics::kWorldSectorSize);
        m_Params.Points[i][3] =
            static_cast<float32>((point.SectorOriginZ - reference.SectorOriginZ) / Mathematics::kWorldSectorSize);
    }
    return m_Active.Token;
}

void OceanGPUQuery::SetFrameInputs(TextureHandle fft, SamplerHandle fftSampler,
                                   TextureHandle combined, SamplerHandle combinedSampler,
                                   TextureHandle dynWaves, SamplerHandle dynWavesSampler,
                                   TextureHandle waveMask, SamplerHandle waveMaskSampler,
                                   TextureHandle seabedDepth, SamplerHandle seabedDepthSampler)
{
    m_FFT = fft;
    m_FFTSampler = fftSampler;
    m_Combined = combined;
    m_CombinedSampler = combinedSampler;
    m_DynWaves = dynWaves;
    m_DynWavesSampler = dynWavesSampler;
    m_WaveMask = waveMask;
    m_WaveMaskSampler = waveMaskSampler;
    m_SeabedDepth = seabedDepth;
    m_SeabedDepthSampler = seabedDepthSampler;
}

bool OceanGPUQuery::PrepareDispatch(IDevice* device, RenderGraph::RGFrame& frame,
    BufferHandle paramsBuffer, uint64 paramsOffset, const OceanGPUQueryParamsGPU& params,
    OceanGPUQueryToken token, OceanPreparedQueryDispatch& prepared)
{
    prepared.Readback.Commands = {};
    prepared.Readback.Owner = {};
    if (!m_Ready || !device || !paramsBuffer.IsValid() || !m_FFT.IsValid() ||
        !m_FFTSampler.IsValid() || token == 0u)
        return true;
    ReadbackMeta metadata{};
    {
        std::lock_guard<std::mutex> lock(m_Mutex);
        if (m_Active.Token != token)
            return true;
        metadata.Token = m_Active.Token;
        for (const Mathematics::WorldPosition& point : m_Active.Points)
            metadata.Points.PushBack(point);
        metadata.PolledFrames = m_Active.PolledFrames;
    }
    if ((prepared.Token != 0u && prepared.Token != token) ||
        params.PointCount == 0u || params.PointCount > kMaxOceanGPUQueryPointsPerDispatch ||
        metadata.Points.Empty())
        return false;
    const PipelineHandle pipeline = device->TryGetWarmComputePipeline(m_Pipeline);
    if (!pipeline.IsValid())
        return false;
    DescriptorSetDesc desc{};
    desc.layout = m_Layout;
    desc.transient = true;
    desc.debugName = "OceanGPUQuery_DS";
    const auto set = device->CreateDescriptorSet(desc);
    if (!set.IsValid())
        return false;
    auto& readback = prepared.Readback;
    if (readback.Output.IsValid() &&
        !m_Readback.HasPendingWrite(frame, readback.Output, readback.Reservation))
        readback.Output = {};
    prepared.Token = token;
    if (!readback.Output.IsValid())
        readback.Output = m_Readback.ReserveWrite(frame, metadata, readback.Reservation);
    if (!readback.Output.IsValid())
        return true;
    device->UpdateBufferBinding(set, 0u, paramsBuffer, paramsOffset, sizeof(OceanGPUQueryParamsGPU));
    device->UpdateCombinedImageSamplerBinding(set, 1u, m_FFT, m_FFTSampler);
    device->UpdateCombinedImageSamplerBinding(set, 2u,
        m_Combined.IsValid() ? m_Combined : m_FFT,
        m_CombinedSampler.IsValid() ? m_CombinedSampler : m_FFTSampler);
    device->UpdateStorageBufferBinding(set, 3u, readback.Output, 0u,
                                       sizeof(ResultGPU) * kMaxOceanGPUQueryPointsPerDispatch);
    device->UpdateCombinedImageSamplerBinding(set, 4u,
        m_DynWaves.IsValid() ? m_DynWaves : m_FFT,
        m_DynWavesSampler.IsValid() ? m_DynWavesSampler : m_FFTSampler);
    device->UpdateCombinedImageSamplerBinding(set, 5u,
        m_WaveMask.IsValid() ? m_WaveMask : m_FFT,
        m_WaveMaskSampler.IsValid() ? m_WaveMaskSampler : m_FFTSampler);
    device->UpdateCombinedImageSamplerBinding(set, 6u,
        m_SeabedDepth.IsValid() ? m_SeabedDepth : m_FFT,
        m_SeabedDepthSampler.IsValid() ? m_SeabedDepthSampler : m_FFTSampler);
    readback.Owner.Stamp(frame);
    readback.Commands = {pipeline, set, (params.PointCount + 63u) / 64u, 1u, 1u, {}};
    return true;
}

void OceanGPUQuery::RecordDispatch(CommandList* commands, const OceanPreparedQueryDispatch& prepared)
{
    const auto& readback = prepared.Readback;
    if (!readback.Owner.Frame || !readback.Owner.IsFor(*readback.Owner.Frame) ||
        !m_Readback.HasPendingWrite(*readback.Owner.Frame, readback.Output, readback.Reservation))
        return;
    if (!RecordOceanPreparedDispatch(commands, readback.Commands))
        return;
    m_Readback.RecordResolve(commands, readback.Output);
    if (!m_Readback.MarkRecorded(readback.Output, readback.Reservation))
        return;
    std::lock_guard<std::mutex> lock(m_Mutex);
    if (m_Active.Token == prepared.Token)
        m_Active = {};
}

void OceanGPUQuery::PollCompleted(IDevice* device)
{
    if (!m_Ready || !device)
        return;
    CountPoll();
    ReadbackMeta metadata{};
    while (const auto* mapped = static_cast<const ResultGPU*>(
        m_Readback.MapOldestReady(device, &metadata)))
    {
        if (metadata.Token == 0u || metadata.Points.Empty())
        {
            m_Readback.Unmap(device);
            continue;
        }
        std::vector<OceanSurfaceSample> samples(metadata.Points.Size());
        for (size_t i = 0u; i < samples.size(); ++i)
        {
            OceanSurfaceSample& sample = samples[i];
            sample.Valid = true;
            sample.Source = OceanQuerySource::GPUQuery;
            // The shader returns X and Z relative to the point's own sector.
            sample.PositionWS = ComposeOceanQueryPosition(SplitOceanQueryPoint(metadata.Points[i]), mapped[i].Position.x,
                                                          mapped[i].Position.y, mapped[i].Position.z);
            sample.NormalWS = Mathematics::Vector3(mapped[i].Normal.x, mapped[i].Normal.y, mapped[i].Normal.z);
            sample.DisplacementWS =
                Mathematics::Vector3(mapped[i].Displacement.x, mapped[i].Displacement.y, mapped[i].Displacement.z);
            sample.Height = mapped[i].Position.y;
        }
        m_Readback.Unmap(device);
        StoreResult(metadata.Token, metadata.PolledFrames, std::move(samples));
    }
}

void OceanGPUQuery::MarkProviderUpdate()
{
    std::lock_guard<std::mutex> lock(m_Mutex);
    m_UpdatedSincePoll = true;
}

void OceanGPUQuery::CountPoll()
{
    std::lock_guard<std::mutex> lock(m_Mutex);
    if (!m_UpdatedSincePoll)
        return;
    m_UpdatedSincePoll = false;
    ++m_PolledFrames;
}

void OceanGPUQuery::StoreResult(OceanGPUQueryToken token, uint64 polledFramesAtDispatch,
                                std::vector<OceanSurfaceSample> samples)
{
    std::lock_guard<std::mutex> lock(m_Mutex);
    // A poll of another window can return a dispatch before the next update. That return counts one frame, the fewest
    // that a prediction uses, so 0 stays the mark of no return.
    const uint64 returnFrames = std::max(m_PolledFrames - polledFramesAtDispatch, uint64{1u});
    if (m_FewestReturnFrames == 0u || returnFrames < m_FewestReturnFrames)
        m_FewestReturnFrames = returnFrames;
    const auto awaited = m_Awaited.find(token);
    if (awaited == m_Awaited.end())
        return;
    awaited->second.Samples = std::move(samples);
    awaited->second.Returned = true;
}

bool OceanGPUQuery::TryTake(OceanGPUQueryToken token, std::vector<OceanSurfaceSample>& out)
{
    std::lock_guard<std::mutex> lock(m_Mutex);
    const auto awaited = m_Awaited.find(token);
    if (awaited == m_Awaited.end() || !awaited->second.Returned)
        return false;
    out = std::move(awaited->second.Samples);
    m_Awaited.erase(awaited);
    return true;
}

void OceanGPUQuery::Cancel(OceanGPUQueryToken token)
{
    std::lock_guard<std::mutex> lock(m_Mutex);
    if (m_Awaited.erase(token) == 0u)
        return;
    const auto waiting = std::find_if(m_Pending.begin(), m_Pending.end(),
                                      [token](const Request& request) { return request.Token == token; });
    if (waiting != m_Pending.end())
        m_Pending.erase(waiting);
}

void OceanGPUQuery::Clear()
{
    std::lock_guard<std::mutex> lock(m_Mutex);
    m_Pending.clear();
    m_Awaited.clear();
    m_Active = {};
    m_Readback.DropPendings();
}

uint64 OceanGPUQuery::PredictRoundTripFrames() const
{
    std::lock_guard<std::mutex> lock(m_Mutex);
    return m_Pending.size() + std::max(m_FewestReturnFrames, uint64{1u}) + 1u;
}

} // namespace GameEngine::Ocean
