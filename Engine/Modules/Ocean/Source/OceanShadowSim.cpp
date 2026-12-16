#include "Ocean/OceanShadowSim.h"
#include "Engine/Rendering/FrameOrchestrator.h"
#include "Engine/Rendering/Pipeline/PipelineResourceNames.h"
#include "Engine/Rendering/Pipeline/RenderPipelineNodes.h"
#include "Engine/Rendering/RenderOrigin.h"
#include "Engine/Rendering/RenderServices.h"
#include "Logger/Logger.h"
#include "Ocean/OceanFrameStamp.h"
#include "Ocean/OceanPreparedDispatch.h"
#include "Ocean/OceanShader/OceanShaderProgram.h"
#include "Rendering/Materials/Shader/ShaderLayoutShape.h"
#include "OceanShader/OceanShaderDirectory.h"
#include "Rendering/Core/Pipeline/PipelineTypes.h"
#include "Rendering/Core/RenderGraph/RGFrame.h"
#include <algorithm>
#include <cmath>

namespace GameEngine::Ocean
{
using namespace Rendering;
namespace
{
struct alignas(16) ShadowInputGPU
{
    Mathematics::Vector4 Rect;
    Mathematics::Vector4 Values;
};
struct alignas(16) ShadowParamsGPU
{
    OceanCascadeLayoutGPU Current{}, Previous{};
    Mathematics::Vector4 Simulation; // sea level, soft previous weight, soft jitter diameter, hard jitter diameter
    Mathematics::Vector4 Frame;      // history valid, seed, input count, hard previous weight
    Mathematics::Vector4 Wave;       // weight, max vertical disp, fft cascade count, pattern offset X
    Mathematics::Vector4 Surface;    // pattern offset Z, displacement available, seabed available, unused
    OceanCascadeLayoutGPU Seabed{};
    ShadowInputGPU Inputs[64]{};
};
static_assert(sizeof(ShadowParamsGPU) == 2496);
} // namespace
struct OceanShadowSim::History
{
    OceanCascadeArray Fields[2];
    uint32 Index = 0;
    RenderGraph::RGFrameStamp RecordedFrame, PlannedFrame;
    FramePlan* Plan = nullptr;
    uint64 ClaimedEpoch = ~0ull;
    float Time = 0, Sun[3]{};
    bool Valid = false;
};
struct OceanShadowSim::FramePlan
{
    // Keep both arrays alive if a later declaration prunes or replaces the map entry.
    std::shared_ptr<History> Lease;
    RenderGraph::RGFrameStamp Owner;
    uint32 WriteIndex = 0;
    OceanAnchor ViewAnchor{};
    OceanCascadeLayoutGPU Layout{};
    float Time = 0, Sun[3]{}, Channels[2]{};
    TextureHandle ExpectedOutput{};
    RenderGraph::RGTexture Previous{}, Output{}, ShadowArray{};
    RenderGraph::RGTexture DisplacementRG{}, SeabedRG{};
    TextureHandle Displacement{}, SeabedDepth{};
    SamplerHandle DisplacementSampler{}, SeabedSampler{};
    Engine::Renderer::Pipeline::PipelineBufferBindingRG ShadowData{};
    BufferHandle Params{};
    uint64 ParamsOffset = 0;
    SamplerHandle ShadowSampler{};
    OceanPreparedDispatch Commands;
    bool Recorded = false;
};
OceanShadowSim::OceanShadowSim() = default;
OceanShadowSim::~OceanShadowSim()
{
    m_ViewReleased.Reset();
    if (m_Device && m_Sampler.IsValid())
        m_Device->DestroySampler(m_Sampler);
}
bool OceanShadowSim::Initialize(IDevice *device)
{
    if (m_Pipeline.IsValid())
        return true;
    // A program that failed to load stays failed: logged once, no retry per frame.
    if (m_LoadFailed || !device)
        return false;
    m_LoadFailed = true;
    m_Device = device;
    const auto dir = OceanShaderDirectory("ocean_shadow_sim.comp");
    ShaderProgramCompileRequest req{};
    req.debugName = "ocean_shadow_sim";
    req.baseDirectory = dir;
    req.cacheRoot = ".Cache/Shaders";
    req.includeDirs = {dir.parent_path()};
    req.stages = {{"cs", "ocean_shadow_sim.comp", "main", {}}};
    ShaderProgramCompileResult result{};
    std::string error;
    const auto stage = LoadOceanShaderProgram(req, device->PreferredShaderSource(), result, &error)
                           ? result.stageBytes.find("cs")
                           : result.stageBytes.end();
    if (stage == result.stageBytes.end() || stage->second.empty())
    {
        Logger::Log::Error("Ocean shadows: ocean_shadow_sim failed to load, so water shadows stay off until "
                           "restart: {}",
                           error);
        return false;
    }
    m_Layout.debugName = "Ocean.Shadows.Set0";
    m_Layout.bindings = {{0, DescriptorType::UniformBuffer, 1, kShaderStageCompute},
                         {1, DescriptorType::CombinedImageSampler, 1, kShaderStageCompute},
                         {2, DescriptorType::StorageImage, 1, kShaderStageCompute},
                         {3, DescriptorType::CombinedImageSampler, 1, kShaderStageCompute},
                         {4, DescriptorType::CombinedImageSampler, 1, kShaderStageCompute},
                         {8, DescriptorType::UniformBuffer, 1, kShaderStageCompute},
                         {9, DescriptorType::CombinedImageSampler, 1, kShaderStageCompute}};
    Rendering::ApplyMetaImageShapeToLayout(result.meta, m_Layout);
    ComputePipelineDesc desc{};
    desc.ComputeShader = std::make_shared<const std::vector<uint8_t>>(std::move(stage->second));
    desc.DescriptorSetLayouts.push_back(device->InternDescriptorSetLayout(m_Layout));
    desc.DebugName = "Ocean.Shadows";
    m_Pipeline = device->InternComputePipeline(desc);
    if (!m_Sampler.IsValid())
        m_Sampler = device->CreateSampler(SamplerDesc::MaterialLinearClamp("Ocean.Shadows.Sampler"));
    m_LoadFailed = !m_Pipeline.IsValid() || !m_Sampler.IsValid();
    return !m_LoadFailed;
}

void OceanShadowSim::RequestPipelineAhead(IDevice &device)
{
    if (m_Settings.Enabled && Initialize(&device) && m_Pipeline.IsValid())
        device.RequestComputePipeline(m_Pipeline);
}
void OceanShadowSim::SetSurfaceInputs(TextureHandle displacement, SamplerHandle displacementSampler,
                                      const RenderGraph::RGTexture& displacementRG,
                                      float weight, float maxVerticalDisplacement, uint32 fftCascadeCount,
                                      TextureHandle seabedDepth, SamplerHandle seabedSampler,
                                      const RenderGraph::RGTexture& seabedRG,
                                      const OceanCascadeLayoutGPU& seabedLayout, bool seabedAvailable)
{
    m_Displacement = displacement;
    m_DisplacementSampler = displacementSampler;
    m_DisplacementRG = displacementRG;
    m_WaveWeight = weight;
    m_MaxVerticalDisplacement = maxVerticalDisplacement;
    m_FFTCascadeCount = fftCascadeCount;
    m_SeabedDepth = seabedDepth;
    m_SeabedSampler = seabedSampler;
    m_SeabedRG = seabedRG;
    m_SeabedLayout = seabedLayout;
    m_SeabedAvailable = seabedAvailable && seabedDepth.IsValid() && seabedSampler.IsValid();
}
bool OceanShadowSim::DeclareForView(Engine::Renderer::Pipeline::ViewDeclare &d, const OceanParamsGPU &params,
                                    const OceanAnchor &anchor)
{
    const uint64 frame = d.Frame.FrameIndex();
    if (!m_Settings.Enabled)
    {
        m_Histories.Clear();
        return false;
    }
    const auto data = d.ResolveBuffer(Engine::Renderer::Pipeline::Names::Res::ShadowData);
    const auto array = d.Services.GetShadowMapArrayRG(d.Frame, d.View.id);
    const auto *resources = d.Services.Views().GetViewShadowResources(d.View.id);
    const auto *camera = d.Services.Views().FindCameraData(d.View.cameraId);
    if (!data.IsValid() || !array.IsValid() || !resources || !resources->shadowSampler.IsValid() || !camera ||
        !Initialize(d.Services.GetDevice()))
        return false;
    const uint32 resolution = std::clamp(m_Settings.Resolution, 32u, 1024u);
    const uint32 count = std::clamp(m_Settings.CascadeCount, 1u, kMaxOceanLodCascades);
    if (!m_ViewReleased)
        m_ViewReleased = d.Services.Views().RegisterViewReleased([this](ViewId view) { ReleaseView(view); });
    auto &slot = m_Histories.GetOrInsert(d.View.id);
    if (!slot || slot->Fields[0].GetResolution() != resolution || slot->Fields[0].GetLodCount() != count)
    {
        slot = std::make_shared<History>();
        const std::string prefix = "Ocean.Shadows.View" + std::to_string(d.View.id);
        for (uint32 i = 0; i < 2; ++i)
            if (!slot->Fields[i].Initialize(m_Device, resolution, count, TextureFormat::R16G16_FLOAT, 64.0f,
                                            (prefix + (i ? ".B" : ".A")).c_str()))
            {
                m_Histories.Erase(d.View.id);
                return false;
            }
    }
    auto &h = *slot;
    if (h.PlannedFrame.IsFor(d.Frame))
        return true;
    const uint64 epoch = d.Services.Spine().WorldFrameEpoch();
    if (h.ClaimedEpoch == epoch)
        return false;
    const float elapsed = params.Time - h.Time;
    float sunChange = 0;
    for (uint32 i = 0; i < 3; ++i)
        sunChange += std::abs(h.Sun[i] - params.SunDirection[i]);
    const bool history =
        h.Valid && elapsed >= 0 && elapsed < 1.0f && sunChange < 0.02f &&
        h.RecordedFrame.Frame == &d.Frame && h.RecordedFrame.FrameIndex + 1u == frame;
    const uint32 write = h.Index ^ 1u;
    const Mathematics::Vector3Int viewSector = Engine::Renderer::CameraRenderOriginSector(*camera);
    const OceanAnchor viewAnchor{viewSector.X, viewSector.Z};
    const auto projected = h.Fields[write].ProjectedLayout(OceanEyeInAnchor(*camera, viewAnchor));
    const auto upload = d.Frame.AllocUpload<ShadowParamsGPU>();
    if (!upload.Valid())
        return false;
    ShadowParamsGPU u{};
    u.Current = projected;
    u.Previous = h.Fields[h.Index].LayoutInAnchor(viewAnchor);
    u.Simulation[0] = params.SeaLevel;
    u.Simulation[1] =
        history ? std::pow(std::clamp(m_Settings.TemporalWeight, 0.0f, 0.9999f),
                           std::max(elapsed, 1.0f / 120.0f) * std::max(m_Settings.SimulationFrequency, 1.0f))
                : 0.0f;
    u.Simulation[2] = std::max(m_Settings.JitterDiameter, 0.0f);
    u.Simulation[3] = std::max(m_Settings.HardJitterDiameter, 0.0f);
    u.Frame[0] = history ? 1.0f : 0.0f;
    u.Frame[1] = static_cast<float>(frame % 4096u);
    u.Frame[3] =
        history ? std::pow(std::clamp(m_Settings.HardTemporalWeight, 0.0f, 0.9999f),
                           std::max(elapsed, 1.0f / 120.0f) * std::max(m_Settings.SimulationFrequency, 1.0f))
                : 0.0f;
    const bool dispValid =
        m_Displacement.IsValid() && m_DisplacementSampler.IsValid() && m_FFTCascadeCount > 0u;
    const Mathematics::WorldPosition anchorOrigin = OceanAnchorOrigin(viewAnchor);
    u.Wave[0] = m_WaveWeight;
    u.Wave[1] = m_MaxVerticalDisplacement;
    u.Wave[2] = dispValid ? static_cast<float>(m_FFTCascadeCount) : 0.0f;
    u.Wave[3] = OceanFFTPatternOffset(anchorOrigin.X);
    u.Surface[0] = OceanFFTPatternOffset(anchorOrigin.Z);
    u.Surface[1] = dispValid ? 1.0f : 0.0f;
    u.Surface[2] = m_SeabedAvailable ? 1.0f : 0.0f;
    u.Seabed = m_SeabedAvailable ? m_SeabedLayout : OceanCascadeLayoutGPU{};
    uint32 inputCount = 0;
    for (const auto &input : m_Inputs)
    {
        if (input.Family != OceanInputFamily::Shadow || inputCount == 64u)
            continue;
        auto &target = u.Inputs[inputCount++];
        const Mathematics::Vector3 center =
            OceanPointInAnchor(Mathematics::Vector3(input.CenterX, 0.0f, input.CenterZ), anchor, viewAnchor);
        target.Rect[0] = center.x;
        target.Rect[1] = center.z;
        target.Rect[2] = input.ExtentX;
        target.Rect[3] = input.ExtentZ;
        target.Values[0] = input.Value[0];
        target.Values[1] = input.Value[1];
        target.Values[2] = input.Feather;
        target.Values[3] = static_cast<float>(input.Blend);
    }
    u.Frame[2] = static_cast<float>(inputCount);
    *upload.Ptr = u;
    auto* plan = d.Frame.AllocatePassData<FramePlan>();
    plan->Lease = slot;
    plan->Owner.Stamp(d.Frame);
    plan->WriteIndex = write;
    plan->ViewAnchor = viewAnchor;
    plan->Layout = projected;
    plan->Time = params.Time;
    std::copy_n(params.SunDirection.v, 3, plan->Sun);
    plan->Channels[0] = m_Settings.HardChannelScale;
    plan->Channels[1] = m_Settings.SoftChannelScale;
    plan->ExpectedOutput = h.Fields[write].GetTexture();
    plan->Previous = h.Fields[h.Index].ImportRG(d.Frame);
    plan->Output = h.Fields[write].ImportRG(d.Frame);
    plan->ShadowArray = array;
    plan->DisplacementRG = dispValid ? m_DisplacementRG : RenderGraph::RGTexture{};
    plan->SeabedRG = m_SeabedAvailable ? m_SeabedRG : RenderGraph::RGTexture{};
    plan->Displacement = dispValid ? m_Displacement : TextureHandle{};
    plan->DisplacementSampler = dispValid ? m_DisplacementSampler : SamplerHandle{};
    plan->SeabedDepth = m_SeabedAvailable ? m_SeabedDepth : TextureHandle{};
    plan->SeabedSampler = m_SeabedAvailable ? m_SeabedSampler : SamplerHandle{};
    plan->ShadowData = data;
    plan->Params = upload.Buffer;
    plan->ParamsOffset = upload.Offset;
    plan->ShadowSampler = resources->shadowSampler;
    d.Frame.AddPass(
        "OceanShadowAccumulate", PassPhase::kEarlySetup,
        [this, plan, view = d.View.id](RenderGraph::RGPassBuilder &p) {
            p.UsePipeline(m_Pipeline);
            p.Read(plan->ShadowArray, RenderGraph::RGTextureRead::SampledCompute);
            p.Read(plan->Previous, RenderGraph::RGTextureRead::SampledCompute);
            if (plan->DisplacementRG.IsValid())
                p.Read(plan->DisplacementRG, RenderGraph::RGTextureRead::SampledCompute);
            if (plan->SeabedRG.IsValid())
                p.Read(plan->SeabedRG, RenderGraph::RGTextureRead::SampledCompute);
            p.Write(plan->Output, RenderGraph::RGTextureWrite::Storage);
            if (plan->ShadowData.Graph.IsValid())
                p.Read(plan->ShadowData.Graph, RenderGraph::RGBufferRead::Uniform);
            p.Prepare([this, plan, view](RenderGraph::RGPrepareContext& ctx) { return Prepare(view, *plan, ctx); });
        },
        [this, plan, view = d.View.id](RenderGraph::RGContext &ctx) { Record(view, *plan, ctx); });
    d.Frame.MarkOutput(plan->Output, RenderGraph::RGImageLayout::ShaderReadOnly);
    h.PlannedFrame.Stamp(d.Frame);
    h.Plan = plan;
    h.ClaimedEpoch = epoch;
    return true;
}

void OceanShadowSim::ReleaseView(ViewId view)
{
    m_Histories.Erase(view);
}

bool OceanShadowSim::IsCurrentPlan(ViewId view, const FramePlan& plan) const
{
    const auto* slot = m_Histories.Find(view);
    if (!slot || !*slot || *slot != plan.Lease || plan.Recorded)
        return false;
    const auto& h = **slot;
    return h.Plan == &plan && h.PlannedFrame.Frame == plan.Owner.Frame &&
        h.PlannedFrame.FrameIndex == plan.Owner.FrameIndex &&
        h.Fields[plan.WriteIndex].GetTexture() == plan.ExpectedOutput;
}

bool OceanShadowSim::Prepare(ViewId view, FramePlan& plan, RenderGraph::RGPrepareContext& ctx) const
{
    plan.Commands = {};
    if (!IsCurrentPlan(view, plan))
        return false;
    auto* device = ctx.GetDevice();
    if (!device)
        return false;
    const auto pipeline = ctx.PreparePipeline(m_Pipeline);
    const auto previous = ctx.GetTexture(plan.Previous);
    const auto output = ctx.GetTexture(plan.Output);
    const auto array = ctx.GetTexture(plan.ShadowArray);
    const auto& data = plan.ShadowData;
    const auto dataBuffer = data.Graph.IsValid() ? ctx.GetBuffer(data.Graph) : data.Buffer;
    if (!pipeline || !previous.IsValid() || output != plan.ExpectedOutput || !array.IsValid() ||
        !dataBuffer.IsValid() || !plan.Params.IsValid())
        return false;
    DescriptorSetDesc desc{};
    desc.layout = m_Layout;
    desc.transient = true;
    desc.debugName = "Ocean.Shadows.DS";
    const auto set = device->CreateDescriptorSet(desc);
    if (!set.IsValid())
        return false;
    device->UpdateBufferBinding(set, 0, plan.Params, plan.ParamsOffset, sizeof(ShadowParamsGPU));
    device->UpdateCombinedImageSamplerBinding(set, 1, previous, m_Sampler);
    device->UpdateStorageImageBinding(set, 2, output);
    device->UpdateCombinedImageSamplerBinding(set, 3,
        plan.Displacement.IsValid() ? plan.Displacement : previous,
        plan.DisplacementSampler.IsValid() ? plan.DisplacementSampler : m_Sampler);
    device->UpdateCombinedImageSamplerBinding(set, 4,
        plan.SeabedDepth.IsValid() ? plan.SeabedDepth : previous,
        plan.SeabedSampler.IsValid() ? plan.SeabedSampler : m_Sampler);
    device->UpdateBufferBinding(set, 8, dataBuffer, data.Offset, data.Size);
    device->UpdateCombinedImageSamplerBinding(set, 9, array, plan.ShadowSampler);
    const auto& field = plan.Lease->Fields[plan.WriteIndex];
    const uint32 groups = (field.GetResolution() + 7u) / 8u;
    plan.Commands = {pipeline, set, groups, groups, field.GetLodCount(), output};
    return true;
}

void OceanShadowSim::Record(ViewId view, FramePlan& plan, RenderGraph::RGContext& ctx)
{
    if (!IsCurrentPlan(view, plan) || plan.Commands.Target != plan.ExpectedOutput ||
        !RecordOceanPreparedDispatch(ctx.Cmd, plan.Commands))
        return;
    plan.Recorded = true;
    auto& h = *plan.Lease;
    h.Fields[plan.WriteIndex].CommitLayout(plan.Layout, plan.ViewAnchor);
    h.Index = plan.WriteIndex;
    h.RecordedFrame = plan.Owner;
    h.Time = plan.Time;
    h.Valid = true;
    std::copy_n(plan.Sun, 3, h.Sun);
}

const OceanShadowSim::FramePlan* OceanShadowSim::FindPlan(ViewId view, const RenderGraph::RGFrame& frame) const
{
    const auto* slot = m_Histories.Find(view);
    return slot && *slot && (*slot)->PlannedFrame.IsFor(frame) ? (*slot)->Plan : nullptr;
}

bool OceanShadowSim::FillSampling(ViewId view, const RenderGraph::RGFrame& frame,
                                  OceanShadowSamplingGPU& out) const
{
    out = {};
    const auto* plan = FindPlan(view, frame);
    if (!plan)
        return false;
    out.Layout = plan->Layout;
    out.Channels[0] = plan->Channels[0];
    out.Channels[1] = plan->Channels[1];
    out.Channels[2] = 1.0f;
    return true;
}

TextureHandle OceanShadowSim::GetTexture(ViewId view) const
{
    const auto* slot = m_Histories.Find(view);
    return slot && *slot && (*slot)->Valid ? (*slot)->Fields[(*slot)->Index].GetTexture() : TextureHandle{};
}

TextureHandle OceanShadowSim::GetTexture(ViewId view, const RenderGraph::RGFrame& frame) const
{
    const auto* plan = FindPlan(view, frame);
    return plan ? plan->ExpectedOutput : GetTexture(view);
}

RenderGraph::RGTexture OceanShadowSim::ImportRG(RenderGraph::RGFrame& frame, ViewId view) const
{
    const auto* plan = FindPlan(view, frame);
    const auto* slot = m_Histories.Find(view);
    if (plan)
        return plan->Lease->Fields[plan->WriteIndex].ImportRG(frame);
    return slot && *slot && (*slot)->Valid ? (*slot)->Fields[(*slot)->Index].ImportRG(frame)
                                         : RenderGraph::RGTexture{};
}

void OceanShadowSim::ForgetFrame(const RenderGraph::RGFrame& frame)
{
    for (auto& [view, h] : m_Histories)
    {
        if (h->PlannedFrame.Frame == &frame)
        {
            h->PlannedFrame = {};
            h->Plan = nullptr;
        }
        if (h->RecordedFrame.Frame == &frame)
            h->RecordedFrame = {};
    }
}
} // namespace GameEngine::Ocean
