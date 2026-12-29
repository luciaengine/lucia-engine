#include "Engine/Rendering/Impostors/ImpostorBaker.h"

#include "../IdentityMeshDrawConstants.h"

#include "Engine/Rendering/DrawCommand.h"
#include "Engine/Rendering/Impostors/ImpostorFrameCamera.h"
#include "Engine/Rendering/Material.h"
#include "Engine/Rendering/MaterialRegistry.h"
#include "Engine/Rendering/MaterialSystem.h"
#include "Engine/Rendering/PipelineVariantCache.h"
#include "Engine/Rendering/RenderServices.h"
#include "Engine/Rendering/TextureService.h"
#include "Engine/Rendering/ViewRegistry.h"
#include "Logger/Logger.h"
#include "Platform/Environment.h"
#include "Rendering/Core/GPUInstanceDepthClass.h"
#include "Rendering/Core/PassPhase.h"
#include "Rendering/Core/Pipeline/PipelineDescTranslator.h"
#include "Rendering/Core/RenderGraph/RGFrame.h"
#include "Rendering/Core/RenderGraph/RGFullscreen.h"
#include "Rendering/Materials/Shader/ShaderLayoutShape.h"
#include "Rendering/ShaderCache/ShaderPackageIO.h"

#include <algorithm>
#include <cstring>
#include <utility>

namespace GameEngine::Engine::Renderer
{
namespace
{

namespace RenderGraph = Rendering::RenderGraph;

constexpr Rendering::MaterialKeyword kBakeKeywords = Rendering::MaterialKeyword::ImpostorBake;
// Frames in a row with no pipeline build in flight before a job bakes: the draws of the
// warm-up frame have requested every variant the bake needs by then.
constexpr uint32 kSettleFrames = 2;
constexpr uint32 kMaxMipAttemptsWithoutProgress = 8;
constexpr uint32 kMaxSilhouetteAttempts = 3;
constexpr auto kSilhouetteFormat = Rendering::TextureFormat::RGBA8_UNORM;

Rendering::TextureHandle CreateAtlasTexture(Rendering::IDevice& device, uint32 width, uint32 height, uint32 mipCount,
                                           Rendering::TextureFormat format, const char* name)
{
    Rendering::TextureDesc desc{};
    desc.width = width;
    desc.height = height;
    desc.mipLevels = mipCount;
    desc.format = static_cast<uint32_t>(format);
    desc.usage = static_cast<uint32_t>(Rendering::TextureUsage::RenderTarget | Rendering::TextureUsage::ShaderResource);
    desc.initialState = Rendering::ResourceState::ShaderResource;
    desc.debugName = name;
    return device.CreateTexture(desc);
}

void ReleaseAtlasTexture(Rendering::IDevice& device, Rendering::TextureHandle& texture)
{
    if (texture.IsValid())
        device.DestroyTexture(std::exchange(texture, {}));
}

struct SilhouetteBakeConstants
{
    uint32 FramesPerSide;
    uint32 PackedPole;
};

// The parts draw untransformed, with the non-instanced push constants of adapter_vertex.glsl.
// instanceFlags: kInstanceFlagDepthDoubleSided for a part drawn on both faces, which bakes its
// normal by the two-sided rule (impostor_bake_normal.glsl).
std::array<std::byte, sizeof(IdentityMeshDrawConstants)> MakePushConstants(uint32 materialIndex, uint32 instanceFlags)
{
    IdentityMeshDrawConstants push(materialIndex);
    push.InstanceFlags = instanceFlags;
    std::array<std::byte, sizeof(push)> bytes{};
    std::memcpy(bytes.data(), &push, sizeof(push));
    return bytes;
}

bool HasPoleFrame(const ImpostorAtlasKey& key)
{
    return key.Layout == Mathematics::OctahedralLayout::Hemisphere && key.FramesPerSide == 8u && key.FrameSize == 128u;
}

uint32 AtlasFrameCount(const ImpostorAtlasKey& key)
{
    return key.FramesPerSide * key.FramesPerSide + (HasPoleFrame(key) ? 1u : 0u);
}

uint32 AtlasSide(const ImpostorAtlasKey& key)
{
    return key.FramesPerSide * key.FrameSize;
}

} // namespace

ImpostorBaker::ImpostorBaker() = default;

ImpostorBaker::~ImpostorBaker()
{
    if (m_Device)
        for (auto& [key, textures] : m_Textures)
            DestroyAtlas(*m_Device, textures);
}

ImpostorAtlas ImpostorBaker::Request(const ImpostorBakeRequest& request, const RenderServices& services)
{
    const uint64 frame = services.Spine().WorldFrameEpoch();
    std::lock_guard lock(m_Mutex);
    const ImpostorAtlasCache::State state = m_Cache.Touch(request.Key, frame);
    if (state == ImpostorAtlasCache::State::Ready)
    {
        const AtlasTextures* textures = m_Textures.Find(request.Key);
        return textures ? textures->Atlas : ImpostorAtlas{};
    }
    if (state == ImpostorAtlasCache::State::Absent)
    {
        if (m_RequestFrame != frame)
        {
            m_Requests.Clear();
            m_RequestFrame = frame;
        }
        if (!m_Requests.Contains(request.Key))
            m_Requests.InsertOrAssign(request.Key, request);
    }
    return {};
}

void ImpostorBaker::AdmitRequests(uint64 frame)
{
    if (m_RequestFrame == frame)
    {
        for (auto& [key, request] : m_Requests)
        {
            if (m_Cache.Request(key, frame, m_Evicted) == ImpostorAtlasCache::State::Pending)
                m_Jobs.push_back(BakeJob{std::move(request)});
        }
    }
    m_Requests.Clear();
}

void ImpostorBaker::DeclareFrameStage(RenderGraph::RGFrame& frame, RenderServices& services)
{
    std::lock_guard lock(m_Mutex);
    Rendering::IDevice* device = services.GetDevice();
    if (!device)
        return;
    m_Device = device;

    // Extraction has marked the atlases in use before any new reservation can evict one.
    AdmitRequests(services.Spine().WorldFrameEpoch());
    if (!m_Evicted.empty())
    {
        std::erase_if(m_Jobs, [this](const BakeJob& job)
        {
            return m_Cache.GetState(job.Request.Key) == ImpostorAtlasCache::State::Absent;
        });
        for (const ImpostorAtlasKey& key : m_Evicted)
            FreeTextures(device, key);
        m_Evicted.clear();
    }

    if (m_PendingBake || m_Jobs.empty() || !EnsureBakeView(services))
        return;
    BakeJob& job = m_Jobs.front();
    if (job.MipAttemptsWithoutProgress >= kMaxMipAttemptsWithoutProgress)
    {
        if (auto* textures = m_Textures.Find(job.Request.Key))
        {
            DestroyAtlas(*device, *textures);
            // An empty entry tells the allocator to use one mip on the next attempt.
            *textures = {};
        }
        job = BakeJob{std::move(job.Request)};
        if (m_Jobs.size() > 1)
        {
            m_Jobs.push_back(std::move(job));
            m_Jobs.pop_front();
        }
        return;
    }

    AtlasTextures& textures = EnsureTextures(*device, job.Request.Key);
    if (!textures.Atlas.Color.IsValid() || !textures.Atlas.NormalDepth.IsValid() || !textures.Atlas.Surface.IsValid())
    {
        if (job.Request.Key.FilterMips && m_Jobs.size() > 1)
        {
            m_Jobs.push_back(std::move(job));
            m_Jobs.pop_front();
        }
        return;
    }

    FrameSlot& slot = m_FrameSlots[frame.FrameIndex() % kFrameSlots];
    slot.Commands.clear();
    slot.PushConstants.clear();
    const uint32 frameCount = AtlasFrameCount(job.Request.Key);
    slot.Commands.reserve(static_cast<size_t>(kFramesPerRenderedFrame) * job.Request.Parts.size());
    slot.PushConstants.reserve(slot.Commands.capacity());

    const RenderGraph::RGTexture color = frame.ImportExternalTexture(
        "Impostor.Color", textures.Atlas.Color, Rendering::ResourceState::ShaderResource,
        Rendering::TextureFormat::RGBA8_UNORM, textures.MipCount);
    const RenderGraph::RGTexture normalDepth = frame.ImportExternalTexture(
        "Impostor.NormalDepth", textures.Atlas.NormalDepth, Rendering::ResourceState::ShaderResource,
        Rendering::TextureFormat::R16G16B16A16_FLOAT, textures.MipCount);
    const RenderGraph::RGTexture surface = frame.ImportExternalTexture(
        "Impostor.Surface", textures.Atlas.Surface, Rendering::ResourceState::ShaderResource,
        Rendering::TextureFormat::RGBA8_UNORM, textures.MipCount);
    if (job.NextFrame == frameCount)
    {
        if (textures.Atlas.HighestReadyMip + 1u < textures.MipCount)
        {
            if (!DeclareMip(frame, services, textures, job.Request.Key, {color, normalDepth, surface}))
                ++job.MipAttemptsWithoutProgress;
        }
        else if (job.SilhouetteAttempts >= kMaxSilhouetteAttempts ||
                 !DeclareSilhouette(frame, services, textures, job.Request.Key, color))
        {
            ReleaseAtlasTexture(*device, textures.Atlas.Silhouette);
            m_Cache.MarkReady(job.Request.Key, textures.MipCount);
            m_Jobs.pop_front();
        }
        return;
    }
    // The world pass binds its depth target as ge_sceneDepth at declaration, so the depth must
    // come from the persistent pool, not a transient. Each atlas frame clears it.
    Rendering::TextureDesc depthDesc{};
    depthDesc.width = AtlasSide(job.Request.Key);
    depthDesc.height = depthDesc.width;
    depthDesc.format = static_cast<uint32_t>(services.GetDepthFormat());
    depthDesc.usage = static_cast<uint32_t>(Rendering::TextureUsage::DepthStencil) |
                      static_cast<uint32_t>(Rendering::TextureUsage::ShaderResource);
    depthDesc.debugName = "Impostor.Depth";
    const RenderGraph::RGTexture depth = frame.ImportPersistentTexture("Impostor.Depth", depthDesc);
    if (!depth.IsValid())
        return;

    PendingBake pending{};
    pending.Frame.Stamp(frame);
    pending.Key = job.Request.Key;
    pending.NextFrame = job.NextFrame;
    pending.SettledFrames = SettledFrames(services, job);
    if (!job.Cleared)
    {
        auto* cleared = frame.AllocatePassData<bool>(false);
        pending.ClearSubmitted = cleared;
        frame.AddPass("Impostor.ClearAtlas", Rendering::PassPhase::kEarlySetup,
                      [color, normalDepth, surface, cleared](RenderGraph::RGPassBuilder& p)
                      {
                          RenderGraph::RGAttachmentOps clear{};
                          p.OnSubmitted([cleared] { *cleared = true; });
                          clear.Load = RenderGraph::RGLoadOp::Clear;
                          constexpr RenderGraph::RGRange baseMip{0, 1, 0, 1};
                          p.AttachColor(0, color, clear, baseMip);
                          p.AttachColor(1, normalDepth, clear, baseMip);
                          p.AttachColor(2, surface, clear, baseMip);
                      },
                      [](RenderGraph::RGContext&) {});
    }

    // Warm-up: draw frame 0 until no pipeline the bake needs is still building, then bake from 0.
    if (pending.SettledFrames < kSettleFrames)
    {
        DeclareAtlasFrame(frame, services, job, color, normalDepth, surface, depth, 0u, slot);
    }
    else
    {
        for (uint32 drawn = 0; drawn < kFramesPerRenderedFrame && pending.NextFrame < frameCount; ++drawn)
        {
            bool* submitted = nullptr;
            if (!job.Request.Parts.empty())
            {
                submitted = frame.AllocatePassData<bool>(false);
                pending.TileSubmitted[drawn] = submitted;
            }
            DeclareAtlasFrame(frame, services, job, color, normalDepth, surface, depth, pending.NextFrame++, slot,
                              submitted);
        }
    }
    frame.MarkOutput(color, RenderGraph::RGImageLayout::ShaderReadOnly);
    frame.MarkOutput(normalDepth, RenderGraph::RGImageLayout::ShaderReadOnly);
    frame.MarkOutput(surface, RenderGraph::RGImageLayout::ShaderReadOnly);

    m_PendingBake = pending;
}

void ImpostorBaker::OnFrameSubmittedRG(RenderGraph::RGFrame& frame, const Rendering::IDevice::GpuSyncToken& token)
{
    std::lock_guard lock(m_Mutex);
    if (!m_PendingBake || m_PendingBake->Frame.Frame != &frame)
        return;
    const auto pending = *m_PendingBake;
    m_PendingBake.reset();
    if (!pending.Frame.IsFor(frame) || !token.IsValid() || frame.Graph().Submissions().empty() ||
        frame.Stats().SubmissionsMade != frame.Graph().Submissions().size() ||
        m_Jobs.empty() || m_Jobs.front().Request.Key != pending.Key)
        return;
    auto* textures = m_Textures.Find(pending.Key);
    if (!textures)
        return;
    BakeJob& job = m_Jobs.front();
    if (pending.SilhouetteRecorded)
    {
        if (*pending.SilhouetteRecorded)
        {
            Logger::Log::Info("Impostor atlas {:x}: silhouette strips ready for {} views",
                               pending.Key.MeshHash, AtlasFrameCount(pending.Key));
            m_Cache.MarkReady(pending.Key, textures->MipCount);
            m_Jobs.pop_front();
        }
        else
            ++job.SilhouetteAttempts;
        return;
    }
    if (pending.TargetLevel == 0)
    {
        if (!job.Cleared && (!pending.ClearSubmitted || !*pending.ClearSubmitted))
            return;
        job.Cleared = true;
        job.SettledFrames = pending.SettledFrames;
        if (std::ranges::any_of(pending.TileSubmitted, [](const bool* tile) { return tile && !*tile; }))
        {
            // Retrying a partially drawn tile must start from clear content. Other jobs can bake meanwhile.
            job.NextFrame = 0;
            job.Cleared = false;
            if (m_Jobs.size() > 1)
            {
                m_Jobs.push_back(std::move(job));
                m_Jobs.pop_front();
            }
            return;
        }
        job.NextFrame = pending.NextFrame;
        const uint32 frameCount = AtlasFrameCount(pending.Key);
        if (job.NextFrame == frameCount && textures->MipCount == 1 && job.Request.Parts.empty())
        {
            m_Cache.MarkReady(pending.Key, 1u);
            m_Jobs.pop_front();
        }
        return;
    }
    if (textures->Atlas.HighestReadyMip + 1u != pending.StartLevel)
        return;
    if (pending.RecordedCount == 0u)
    {
        ++job.MipAttemptsWithoutProgress;
        return;
    }
    for (uint32 index = 0; index < pending.RecordedCount; ++index)
    {
        const bool* recorded = pending.Recorded[index];
        if (!recorded || !*recorded)
        {
            ++job.MipAttemptsWithoutProgress;
            return;
        }
    }

    job.MipAttemptsWithoutProgress = 0;
    textures->Atlas.HighestReadyMip = pending.TargetLevel;
}

void ImpostorBaker::OnFrameAbortedRG(RenderGraph::RGFrame& frame)
{
    std::lock_guard lock(m_Mutex);
    if (m_PendingBake && m_PendingBake->Frame.Frame == &frame)
        m_PendingBake.reset();
}

void ImpostorBaker::OnFrameStreamRetiredRG(RenderGraph::RGFrame& frame)
{
    OnFrameAbortedRG(frame);
}

void ImpostorBaker::OnDeviceRebuilt(Rendering::IDevice* device)
{
    std::lock_guard lock(m_Mutex);
    // The rebuild freed the textures; the next request of each atlas bakes it again.
    m_Textures.Clear();
    m_Cache.Clear();
    m_Requests.Clear();
    m_Jobs.clear();
    m_Evicted.clear();
    m_PendingBake.reset();
    m_MipPipeline = {};
    m_MipPipelineRequested = false;
    m_SilhouettePipeline = {};
    m_SilhouettePipelineRequested = false;
    m_Device = device;
}

bool ImpostorBaker::EnsureBakeView(RenderServices& services)
{
    if (m_View != Rendering::ViewId{})
        return true;
    ViewRegistry& views = services.Views();
    m_Camera = views.AllocateCamera("ImpostorBake");
    m_View = views.AllocateView("ImpostorBake", m_Camera);
    // The bake records its own passes: the render pipeline, culling, extraction and shadows skip the view.
    views.SetViewActiveRenderPipeline(m_View, false);
    views.SetViewWorldPaused(m_View, true);
    views.SetViewRenderLayerMask(m_View, Rendering::RenderLayerMask::None());
    return m_View != Rendering::ViewId{};
}

ImpostorBaker::AtlasTextures& ImpostorBaker::EnsureTextures(Rendering::IDevice& device, const ImpostorAtlasKey& key)
{
    AtlasTextures* existing = m_Textures.Find(key);
    if (existing && (!key.FilterMips ||
        (existing->Atlas.Color.IsValid() && existing->Atlas.NormalDepth.IsValid() &&
         existing->Atlas.Surface.IsValid())))
        return *existing;

    const uint32 side = AtlasSide(key);
    AtlasTextures textures{};
    textures.Atlas.HasPoleFrame = HasPoleFrame(key);
    textures.Atlas.FrameSize = key.FrameSize;
    // After a failed allocation, request only base levels. The backend retires
    // released resources between attempts.
    const uint32 requestedMipCount = existing ? 1u : ImpostorAtlasMipCount(key);
    if (requestedMipCount > 1 && EnsureMipPipeline(device))
        textures.MipCount = requestedMipCount;
    textures.Atlas.Color = CreateAtlasTexture(device, side, side, textures.MipCount,
                                             Rendering::TextureFormat::RGBA8_UNORM, "Impostor.Color");
    if (textures.Atlas.Color.IsValid())
        textures.Atlas.NormalDepth = CreateAtlasTexture(device, side, side, textures.MipCount,
            Rendering::TextureFormat::R16G16B16A16_FLOAT, "Impostor.NormalDepth");
    if (textures.Atlas.NormalDepth.IsValid())
        textures.Atlas.Surface = CreateAtlasTexture(device, side, side, textures.MipCount,
            Rendering::TextureFormat::RGBA8_UNORM, "Impostor.Surface");
    if (!textures.Atlas.Color.IsValid() || !textures.Atlas.NormalDepth.IsValid() || !textures.Atlas.Surface.IsValid())
    {
        DestroyAtlas(device, textures);
        textures.Atlas = {};
    }
    return m_Textures.InsertOrAssign(key, std::move(textures));
}

void ImpostorBaker::DestroyAtlas(Rendering::IDevice& device, AtlasTextures& textures)
{
    for (const auto& views : textures.SampleViews)
        for (auto view : views)
            if (view.IsValid())
                device.DestroyTextureView(view);
    ReleaseAtlasTexture(device, textures.Atlas.Color);
    ReleaseAtlasTexture(device, textures.Atlas.NormalDepth);
    ReleaseAtlasTexture(device, textures.Atlas.Surface);
    ReleaseAtlasTexture(device, textures.Atlas.Silhouette);
}

void ImpostorBaker::FreeTextures(Rendering::IDevice* device, const ImpostorAtlasKey& key)
{
    AtlasTextures* textures = m_Textures.Find(key);
    if (!textures)
        return;
    if (device)
        DestroyAtlas(*device, *textures);
    m_Textures.Erase(key);
}

namespace
{

Rendering::GraphicsPipelineId LoadAtlasPipeline(Rendering::IDevice& device, const char* packagePath,
                                               const char* name, Rendering::DescriptorSetLayoutDesc& layout,
                                               uint32 pushConstantSize = 0)
{
    using namespace Rendering;
    ShaderPackage package{};
    if (!LoadShaderPkg(packagePath, device.PreferredShaderSource(), package))
        return {};
    const auto vertex = package.stageBytes.find("vs");
    const auto fragment = package.stageBytes.find("fs");
    if (vertex == package.stageBytes.end() || fragment == package.stageBytes.end() ||
        vertex->second.empty() || fragment->second.empty())
        return {};

    layout = {};
    layout.debugName = name;
    layout.bindings = {{0, DescriptorType::CombinedImageSampler, 1, kShaderStageFragment}};
    ApplyMetaImageShapeToLayout(package.meta, layout);
    auto pipeline = RenderGraph::MakeFullscreenPipelineDesc(name);
    pipeline.vertexShader = vertex->second;
    pipeline.pixelShader = fragment->second;
    pipeline.pushConstantSize = pushConstantSize;
    if (pushConstantSize != 0)
        pipeline.pushConstantStagesMask = kShaderStageFragment;
    pipeline.descriptorSetLayouts.push_back(layout);
    return PipelineDescTranslator::InternGraphics(device, pipeline);
}

} // namespace

bool ImpostorBaker::EnsureMipPipeline(Rendering::IDevice& device)
{
    if (!m_MipPipelineRequested)
    {
        m_MipPipelineRequested = true;
        m_MipPipeline = LoadAtlasPipeline(device, "Shaders/impostor_mip.shaderpkg", "Impostor.Mip", m_MipLayout);
    }
    return m_MipPipeline.IsValid();
}

bool ImpostorBaker::DeclareMip(RenderGraph::RGFrame& frame, RenderServices& services, AtlasTextures& textures,
                              const ImpostorAtlasKey& key, const std::array<RenderGraph::RGTexture, 3>& resources)
{
    using namespace Rendering;
    IDevice* device = services.GetDevice();
    if (!device || !EnsureMipPipeline(*device))
        return false;
    const auto sampler = services.Textures().GetSampler(SamplerPreset::PointClamp);
    if (!sampler.IsValid())
        return false;
    const uint32 startMip = textures.Atlas.HighestReadyMip + 1u;
    const uint32 maxChainEnd = std::min(textures.MipCount - 1u, startMip + (kMaxChainedMipPasses / 3u) - 1u);
    if (startMip > maxChainEnd)
        return false;
    const auto& atlas = textures.Atlas;
    const std::array images{atlas.Color, atlas.NormalDepth, atlas.Surface};
    for (uint32 layer = 0; layer < images.size(); ++layer)
    {
        if (!resources[layer].IsValid())
            return false;
        auto& views = textures.SampleViews[layer];
        if (views.size() < maxChainEnd)
            views.resize(maxChainEnd);
        for (uint32 mip = startMip; mip <= maxChainEnd; ++mip)
        {
            auto& view = views[mip - 1u];
            if (!view.IsValid())
                view = device->CreateTextureView(images[layer], {.baseMip = mip - 1u, .levelCount = 1, .layerCount = 1});
            if (!view.IsValid())
                return false;
        }
    }

    PendingBake pending{};
    pending.Key = key;
    pending.StartLevel = startMip;
    pending.Frame.Stamp(frame);
    for (uint32 mip = startMip; mip <= maxChainEnd; ++mip)
    {
        const uint32 extent = std::max(1u, AtlasSide(key) >> mip);
        const RenderGraph::RGRange input{mip - 1u, 1, 0, 1};
        const RenderGraph::RGRange output{mip, 1, 0, 1};
        bool mipAddedAllLayers = true;
        for (uint32 layer = 0; layer < images.size(); ++layer)
        {
            const auto image = resources[layer];
            const auto view = textures.SampleViews[layer][mip - 1u];
            auto* recorded = frame.AllocatePassData<bool>(false);
            const auto pass = frame.AddPass("Impostor.FilterMip", PassPhase::kFinalize,
                [image, input, output](RenderGraph::RGPassBuilder& builder)
                {
                    builder.Read(image, RenderGraph::RGTextureRead::Sampled, input);
                    RenderGraph::RGAttachmentOps ops{};
                    ops.Load = RenderGraph::RGLoadOp::DontCare;
                    builder.AttachColor(0, image, ops, output);
                },
                [this, view, sampler, extent, recorded](RenderGraph::RGContext& context)
                {
                    auto* device = context.GetDevice();
                    if (!device || !context.Cmd)
                        return;
                    const auto pipeline = context.GetOrCreatePipelineVariant(m_MipPipeline);
                    if (!pipeline.IsValid())
                        return;
                    DescriptorSetDesc descriptor{};
                    descriptor.layout = m_MipLayout;
                    descriptor.transient = true;
                    descriptor.debugName = "Impostor.MipSet";
                    const auto set = device->CreateDescriptorSet(descriptor);
                    if (!set.IsValid())
                        return;
                    device->UpdateCombinedImageSamplerBinding(set, 0, view, sampler);
                    context.Cmd->SetPipeline(pipeline);
                    context.Cmd->SetViewport(0.0f, 0.0f, static_cast<float>(extent), static_cast<float>(extent));
                    context.Cmd->SetScissor(0, 0, extent, extent);
                    context.Cmd->BindDescriptorSet(0, set, pipeline);
                    context.Cmd->Draw(3, 1);
                    *recorded = true;
                });
            if (!pass.IsValid())
            {
                mipAddedAllLayers = false;
                break;
            }
            pending.Recorded[pending.RecordedCount++] = recorded;
        }
        if (mipAddedAllLayers)
            pending.TargetLevel = mip;
        else
            break;
    }
    if (pending.RecordedCount == 0u)
        return false;
    for (uint32 layer = 0; layer < images.size(); ++layer)
        frame.MarkOutput(resources[layer], RenderGraph::RGImageLayout::ShaderReadOnly);
    m_PendingBake = pending;
    return true;
}

bool ImpostorBaker::EnsureSilhouettePipeline(Rendering::IDevice& device)
{
    if (!m_SilhouettePipelineRequested)
    {
        m_SilhouettePipelineRequested = true;
        m_SilhouettePipeline = LoadAtlasPipeline(device, "Shaders/impostor_silhouette.shaderpkg", "Impostor.Silhouette",
                                                  m_SilhouetteLayout, sizeof(SilhouetteBakeConstants));
    }
    return m_SilhouettePipeline.IsValid();
}

bool ImpostorBaker::DeclareSilhouette(RenderGraph::RGFrame& frame, RenderServices& services, AtlasTextures& textures,
                                      const ImpostorAtlasKey& key, RenderGraph::RGTexture color)
{
    using namespace Rendering;
    static const bool enabled = Platform::EnvironmentSwitchEnabled("GE_IMPOSTOR_STRIPS", true);
    IDevice* device = services.GetDevice();
    if (!enabled || !device || !EnsureSilhouettePipeline(*device))
        return false;
    const auto sampler = services.Textures().GetSampler(SamplerPreset::PointClamp);
    if (!sampler.IsValid())
        return false;
    const uint32 viewCount = AtlasFrameCount(key);
    if (!textures.Atlas.Silhouette.IsValid())
        textures.Atlas.Silhouette = CreateAtlasTexture(*device, kImpostorStripTexelsPerView, viewCount, 1,
                                                     kSilhouetteFormat, "Impostor.Silhouette");
    if (!textures.Atlas.Silhouette.IsValid())
        return false;

    const auto target = frame.ImportExternalTexture("Impostor.Silhouette", textures.Atlas.Silhouette,
                                                    ResourceState::ShaderResource, kSilhouetteFormat);
    if (!target.IsValid())
        return false;
    auto* recorded = frame.AllocatePassData<bool>(false);
    const TextureHandle coverage = textures.Atlas.Color;
    const SilhouetteBakeConstants constants{key.FramesPerSide, textures.Atlas.HasPoleFrame ? 1u : 0u};
    const auto pass = frame.AddPass("Impostor.Silhouette", PassPhase::kFinalize,
        [color, target](RenderGraph::RGPassBuilder& builder)
        {
            builder.Read(color, RenderGraph::RGTextureRead::Sampled, {0, 1, 0, 1});
            RenderGraph::RGAttachmentOps ops{};
            ops.Load = RenderGraph::RGLoadOp::DontCare;
            builder.AttachColor(0, target, ops);
        },
        [this, coverage, sampler, viewCount, constants, recorded](RenderGraph::RGContext& context)
        {
            auto* device = context.GetDevice();
            if (!device || !context.Cmd)
                return;
            const auto pipeline = context.GetOrCreatePipelineVariant(m_SilhouettePipeline);
            if (!pipeline.IsValid())
                return;
            DescriptorSetDesc descriptor{};
            descriptor.layout = m_SilhouetteLayout;
            descriptor.transient = true;
            descriptor.debugName = "Impostor.SilhouetteSet";
            const auto set = device->CreateDescriptorSet(descriptor);
            if (!set.IsValid())
                return;
            device->UpdateCombinedImageSamplerBinding(set, 0, coverage, sampler);
            auto& command = *context.Cmd;
            command.SetPipeline(pipeline);
            command.SetViewport(0.0f, 0.0f, static_cast<float>(kImpostorStripTexelsPerView),
                                static_cast<float>(viewCount));
            command.SetScissor(0, 0, kImpostorStripTexelsPerView, viewCount);
            command.BindDescriptorSet(0, set, pipeline);
            command.SetPushConstants(constants);
            command.Draw(3, 1);
            *recorded = true;
        });
    if (!pass.IsValid())
        return false;

    frame.AddPass("Impostor.SilhouetteVertexReady", PassPhase::kFinalize,
        [target](RenderGraph::RGPassBuilder& builder)
        {
            builder.Read(target, RenderGraph::RGTextureRead::SampledVertex);
            builder.PreventCulling();
        }, [](RenderGraph::RGContext&) {});
    frame.MarkOutput(target, RenderGraph::RGImageLayout::ShaderReadOnly);
    PendingBake pending{};
    pending.Frame.Stamp(frame);
    pending.Key = key;
    pending.SilhouetteRecorded = recorded;
    m_PendingBake = pending;
    return true;
}

uint32 ImpostorBaker::SettledFrames(RenderServices& services, const BakeJob& job)
{
    if (job.SettledFrames >= kSettleFrames)
        return kSettleFrames;
    bool building = false;
    for (const ImpostorBakePart& part : job.Request.Parts)
    {
        const Material* material = services.Materials().Registry().Find(part.Material);
        if (!material || services.Materials().Variants().HasPipelineBuildsInFlight(*material))
            building = true;
    }
    return building ? 0u : job.SettledFrames + 1u;
}

void ImpostorBaker::DeclareAtlasFrame(RenderGraph::RGFrame& frame, RenderServices& services, const BakeJob& job,
                                      RenderGraph::RGTexture color, RenderGraph::RGTexture normalDepth,
                                      RenderGraph::RGTexture surface, RenderGraph::RGTexture depth,
                                      uint32 atlasFrame, FrameSlot& slot, bool* submitted)
{
    const ImpostorAtlasKey& key = job.Request.Key;
    const bool pole = atlasFrame == key.FramesPerSide * key.FramesPerSide;
    const uint32 column = pole ? 4u : atlasFrame % key.FramesPerSide;
    const uint32 row = pole ? 3u : atlasFrame / key.FramesPerSide;

    ViewRegistry& views = services.Views();
    const Rendering::CameraData camera = pole
        ? MakeImpostorFrameCamera(key.Layout, 1u, 1u, 3u, job.Request.Center, job.Request.Radius)
        : MakeImpostorFrameCamera(key.Layout, column, row, key.FramesPerSide, job.Request.Center, job.Request.Radius);
    const float radius = job.Request.Radius;
    views.SetCameraData(m_Camera, camera, Rendering::CameraRanges{radius, 3.0f * radius});
    uint32 left = column * key.FrameSize;
    uint32 width = key.FrameSize;
    // Pack the three tiles in row 3, columns 3–5, and the pole into the same atlas rectangle.
    if (HasPoleFrame(key) && row == 3u && column >= 3u && column <= 5u)
    {
        width = key.FrameSize * 3u / 4u;
        const uint32 packedColumn = column - 3u + ((pole || column == 5u) ? 1u : 0u);
        left = 3u * key.FrameSize + packedColumn * width;
    }
    views.SetViewLetterbox(m_View, ViewLetterbox{true, left, row * key.FrameSize, width, key.FrameSize});

    // Cleared to far for each atlas frame: the frames share no depth.
    frame.AddPass("Impostor.ClearDepth", Rendering::PassPhase::kEarlySetup,
                  [depth](RenderGraph::RGPassBuilder& p)
                  {
                      RenderGraph::RGAttachmentOps clear{};
                      clear.Load = RenderGraph::RGLoadOp::Clear;
                      p.AttachDepth(depth, clear, RenderGraph::RGDepthAccess::ReadWrite);
                  },
                  [](RenderGraph::RGContext&) {});

    const size_t first = slot.Commands.size();
    for (const ImpostorBakePart& part : job.Request.Parts)
    {
        const Material* material = services.Materials().Registry().Find(part.Material);
        if (!material || !part.Mesh.IsValid())
            continue;
        const uint32 flags = material->IsDoubleSided() ? Rendering::kInstanceFlagDepthDoubleSided : 0u;
        slot.PushConstants.push_back(MakePushConstants(material->GetGpuSceneMaterialIndex(), flags));
        DrawCommand command{};
        command.Material = material;
        command.Geometry.Mesh = part.Mesh;
        command.Bindings.PushConstants = std::span<const std::byte>(slot.PushConstants.back());
        slot.Commands.push_back(command);
    }
    if (slot.Commands.size() == first || (submitted && slot.Commands.size() - first != job.Request.Parts.size()))
        return;

    RenderServices::WorldPassTargetsRG targets{};
    targets.Color = color;
    targets.Depth = depth;
    RenderGraph::RGAttachmentOps keep{};
    constexpr RenderGraph::RGRange baseMip{0, 1, 0, 1};
    targets.ColorRange = baseMip;
    targets.AddExtraColor(1u, normalDepth, keep, {}, baseMip);
    targets.AddExtraColor(2u, surface, keep, {}, baseMip);
    services.AddForwardCommandPassForView(frame, m_View, targets, kBakeKeywords,
                                          std::span<const DrawCommand>(slot.Commands).subspan(first), {},
                                          "Impostor.BakeFrame", {}, RenderGraph::RGDepthAccess::ReadWrite, submitted);
}

} // namespace GameEngine::Engine::Renderer
