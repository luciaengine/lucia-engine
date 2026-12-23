#include "Engine/Rendering/Trail3DRenderFeature.h"

#include "Engine/Rendering/RenderOrigin.h"
#include "Engine/Rendering/RenderServices.h"
#include "Engine/Rendering/TextureService.h"
#include "Engine/Rendering/ViewExposureScale.h"
#include "Logger/Logger.h"
#include "Rendering/Common/Frustum.h"
#include "Rendering/Core/Pipeline/PipelineDescTranslator.h"
#include "Rendering/Core/ReverseZ.h"
#include "Rendering/ShaderCache/ShaderPackageIO.h"

#include <algorithm>
#include <cmath>
#include <span>
#include <string>

namespace GameEngine::Engine::Renderer
{
using namespace ::GameEngine::Rendering;

namespace
{
constexpr uint32 kSegmentBinding = 0u;
constexpr uint32 kTextureBinding = 1u;
constexpr uint32 kCameraBinding = 5u;
constexpr uint32 kMinSegmentCapacity = 64u;
constexpr uint32 kVerticesPerQuad = 6u;
} // namespace

Trail3DRenderFeature::Trail3DRenderFeature(RenderServices& services)
    : m_ForwardSubscription(services.RegisterForwardEmit(
          [this](ForwardEmitContext& context) { EmitDraws(context); },
          {.WritesDepth = false, .RequiresFrame = true}))
{
}

Trail3DRenderFeature::~Trail3DRenderFeature()
{
    ReleaseGpuState();
}

bool Trail3DRenderFeature::Initialize(IDevice* device)
{
    if (m_Initialized)
        return true;
    if (!device)
        return false;
    m_Device = device;

    ShaderPackage pkg{};
    std::string loadErr;
    if (!LoadShaderPkg("Shaders/trail3d.shaderpkg", device->PreferredShaderSource(), pkg, &loadErr))
    {
        Logger::Log::Warning("Trail3DRenderFeature: failed to load trail3d.shaderpkg: {}", loadErr);
        return false;
    }

    const auto vs = pkg.stageBytes.find("vs");
    const auto fs = pkg.stageBytes.find("fs");
    if (vs == pkg.stageBytes.end() || fs == pkg.stageBytes.end() || vs->second.empty() || fs->second.empty())
    {
        Logger::Log::Warning("Trail3DRenderFeature: trail3d.shaderpkg missing vs/fs stage bytes.");
        return false;
    }

    m_Layout.debugName = "Trail3D.Set0";
    m_Layout.bindings = {
        {kSegmentBinding, DescriptorType::StorageBuffer, 1, kShaderStageVertex},
        {kTextureBinding, DescriptorType::CombinedImageSampler, 1, kShaderStageFragment},
        {kCameraBinding, DescriptorType::UniformBuffer, 1, kShaderStageVertex},
    };

    auto buildPipeline = [&](BlendFactor dstBlend, const char* debugName)
    {
        PipelineDesc pipeline{};
        pipeline.type = PipelineType::Graphics;
        pipeline.vertexShader = vs->second;
        pipeline.pixelShader = fs->second;
        pipeline.rasterizationSamples = 1;
        pipeline.SetCullingMode(CullModeFlagBits::None);
        pipeline.EnableDepthTest(true, ReverseZ::kNearerOrEqual);
        pipeline.depthStencilState.depthWriteEnable = false;
        pipeline.EnableBlending(true, BlendFactor::SrcAlpha, dstBlend);
        pipeline.pushConstantSize = sizeof(Trail3DPushConstants);
        pipeline.pushConstantStagesMask = kShaderStageVertex;
        pipeline.AddDynamicState(DynamicState::Viewport);
        pipeline.AddDynamicState(DynamicState::Scissor);
        pipeline.descriptorSetLayouts.push_back(m_Layout);
        pipeline.debugName = debugName;
        return PipelineDescTranslator::InternGraphics(*device, pipeline);
    };

    m_AlphaPipelineId = buildPipeline(BlendFactor::OneMinusSrcAlpha, "Trail3D.Alpha");
    m_AdditivePipelineId = buildPipeline(BlendFactor::One, "Trail3D.Additive");
    if (!m_AlphaPipelineId.IsValid() || !m_AdditivePipelineId.IsValid())
    {
        Logger::Log::Warning("Trail3DRenderFeature: failed to intern trail3d pipelines.");
        return false;
    }

    m_Sampler = device->CreateSampler(SamplerDesc::MaterialLinearClamp("Trail3D_LinearSampler"));
    if (!m_Sampler.IsValid())
        return false;

    m_FramesInFlight = device->GetFramesInFlight();
    if (m_FramesInFlight == 0u)
        m_FramesInFlight = 1u;

    m_ShaderMeta = std::move(pkg.meta);
    if (!EnsureQuadIndices())
        return false;

    m_Initialized = true;
    return true;
}

bool Trail3DRenderFeature::EnsureQuadIndices()
{
    if (m_QuadIndices.IsValid())
        return true;
    const uint16 indices[kVerticesPerQuad] = {0, 1, 2, 3, 4, 5};
    BufferDesc desc{};
    desc.size = sizeof(indices);
    desc.usage = static_cast<uint32>(BufferUsage::Index);
    desc.memoryUsage = BufferMemoryUsage::Upload;
    desc.debugName = "Trail3D.QuadIndices";
    m_QuadIndices = m_Device->CreateBuffer(desc);
    if (!m_QuadIndices.IsValid())
        return false;
    m_Device->UpdateBuffer(m_QuadIndices, 0, sizeof(indices), indices);
    return true;
}

void Trail3DRenderFeature::ReleaseGpuState()
{
    if (!m_Device)
        return;
    if (m_QuadIndices.IsValid())
        m_Device->DestroyBuffer(m_QuadIndices);
    m_QuadIndices = {};
    for (auto& [viewId, ring] : m_ViewRings)
    {
        for (BufferHandle buffer : ring.Buffers)
        {
            if (buffer.IsValid())
                m_Device->DestroyBuffer(buffer);
        }
    }
    m_ViewRings.clear();
}

void Trail3DRenderFeature::OnDeviceRebuilt(IDevice* device)
{
    if (!device || !m_Initialized)
        return;
    m_Device = device;
    m_QuadIndices = {};
    EnsureQuadIndices();
    m_ViewRings.clear();
    m_Sampler = device->CreateSampler(SamplerDesc::MaterialLinearClamp("Trail3D_LinearSampler"));
}

void Trail3DRenderFeature::SetTrailDraws(uint64 worldId, std::vector<Trail3DDraw>& draws)
{
    m_WorldId = worldId;
    m_Draws.swap(draws);
}

BufferHandle Trail3DRenderFeature::AcquireSegmentBuffer(uint32 viewId, uint32 segmentCount)
{
    ViewRing& ring = m_ViewRings[viewId];
    if (ring.Buffers.size() != m_FramesInFlight)
    {
        ring.Buffers.assign(m_FramesInFlight, {});
        ring.Capacity.assign(m_FramesInFlight, 0u);
    }

    const uint32 slot = m_Device->GetFrameIndex() % m_FramesInFlight;
    if (!ring.Buffers[slot].IsValid() || ring.Capacity[slot] < segmentCount)
    {
        if (ring.Buffers[slot].IsValid())
            m_Device->DestroyBuffer(ring.Buffers[slot]);
        uint32 capacity = kMinSegmentCapacity;
        while (capacity < segmentCount)
            capacity *= 2u;
        BufferDesc bd{};
        bd.size = static_cast<uint64>(capacity) * sizeof(Trail3DSegmentGpu);
        bd.usage = static_cast<uint32>(BufferUsage::Storage);
        bd.memoryUsage = BufferMemoryUsage::Upload;
        bd.flags = BufferCreateFlags::PersistentlyMapped;
        bd.debugName = "Trail3D_Segments";
        ring.Buffers[slot] = m_Device->CreateBuffer(bd);
        ring.Capacity[slot] = ring.Buffers[slot].IsValid() ? capacity : 0u;
    }
    return ring.Buffers[slot];
}

void Trail3DRenderFeature::EmitDraws(ForwardEmitContext& context)
{
    if (!context.Services || !context.Frame || context.Purpose != ForwardEmitPurpose::World ||
        !HasTrailDraws() || (!IsInitialized() && !Initialize(context.Device)) || !EnsureQuadIndices())
    {
        return;
    }

    auto& services = *context.Services;
    const auto* view = services.Views().FindViewDesc(context.ViewId);
    if (!view || (view->purpose != ViewPurpose::Game && view->purpose != ViewPurpose::EditorScene))
        return;
    const auto* camera = services.Views().FindCameraData(view->cameraId);
    if (!camera || !HasTrailDraws(view->worldId))
        return;

    const Mathematics::WorldPosition renderOrigin =
        Mathematics::WorldPosition::FromSector(CameraRenderOriginSector(*camera), Mathematics::Vector3{});
    const Mathematics::WorldPosition eyeWorld = CameraEye(*camera);
    const Mathematics::Vector3 cameraPosRel = eyeWorld - renderOrigin;
    const Mathematics::Vector3 cameraForward(camera->view[0][2], camera->view[1][2], camera->view[2][2]);

    Mathematics::Vector4 frustumPlanes[6];
    ExtractFrustumPlanes(camera->viewProjRel, frustumPlanes);

    auto& commands = m_ViewCommands[static_cast<uint32>(context.ViewId)];
    commands.Batches.clear();
    m_SegmentScratch.clear();

    const TextureHandle defaultWhite = services.Textures().GetDefaultWhiteTexture();
    const float32 forwardArr[3] = {cameraForward.x, cameraForward.y, cameraForward.z};

    for (const Trail3DDraw& draw : m_Draws)
    {
        if ((draw.RenderLayers & view->ActiveRenderLayerMask().Bits) == 0u)
            continue;
        if (!draw.Config.Enabled || draw.History.SampleCount() < 2u)
            continue;

        const uint32 firstSegment = static_cast<uint32>(m_SegmentScratch.size());
        Mathematics::Vector3 minRel{};
        Mathematics::Vector3 maxRel{};
        const uint32 segCount = BuildTrail3DSegments(
            draw.History, draw.Config, renderOrigin, cameraPosRel, cameraForward,
            draw.NowSeconds, m_SegmentScratch, &minRel, &maxRel);
        if (segCount == 0u)
            continue;

        if (!TestAabbFrustum(minRel, maxRel, frustumPlanes))
        {
            m_SegmentScratch.resize(firstSegment);
            continue;
        }

        TextureHandle tex = defaultWhite;
        if (!draw.Config.Texture.IsNull())
        {
            const TextureHandle customTex = services.Textures().GetOrUpload(draw.Config.Texture.Guid);
            if (customTex.IsValid())
                tex = customTex;
        }
        if (!tex.IsValid())
        {
            m_SegmentScratch.resize(firstSegment);
            continue;
        }

        const Mathematics::WorldPosition headPos = draw.History.Sample(draw.History.SampleCount() - 1u).Position;
        const Mathematics::Vector3 eyeOffset = headPos - eyeWorld;
        const float32 depth = eyeOffset.x * forwardArr[0] + eyeOffset.y * forwardArr[1] + eyeOffset.z * forwardArr[2];

        TrailBatch batch{};
        batch.Entity = draw.Entity;
        batch.Sort = MakeRenderSortKey(RenderSortingData{}, depth, eyeWorld, forwardArr);
        batch.Texture = tex;
        batch.Additive = (draw.Config.BlendMode == Components::Trail3DBlendMode::Additive);
        batch.FirstSegment = firstSegment;
        batch.SegmentCount = segCount;
        commands.Batches.push_back(batch);
    }

    if (commands.Batches.empty() || m_SegmentScratch.empty())
        return;

    const BufferHandle segBuffer =
        AcquireSegmentBuffer(static_cast<uint32>(context.ViewId), static_cast<uint32>(m_SegmentScratch.size()));
    if (!segBuffer.IsValid())
        return;
    m_Device->UpdateBuffer(segBuffer, 0, m_SegmentScratch.size() * sizeof(Trail3DSegmentGpu), m_SegmentScratch.data());

    const float32 displayScale = ResolveDisplayReferredScale(services, *view, context.TargetPreExposed);
    const std::size_t count = commands.Batches.size();
    commands.Pushes.resize(count);
    commands.Buffers.resize(count);
    commands.Textures.resize(count);

    std::vector<TextureHandle> importedTextures;
    importedTextures.reserve(count);

    for (std::size_t index = 0; index < count; ++index)
    {
        auto& batch = commands.Batches[index];
        batch.Segments = segBuffer;

        auto& push = commands.Pushes[index];
        push.Exposure[0] = displayScale;
        push.Exposure[1] = 0.0f;
        push.Exposure[2] = 0.0f;
        push.Exposure[3] = 0.0f;
        push.Batch[0] = batch.FirstSegment;

        auto& buffers = commands.Buffers[index];
        buffers = {{{HashStringId("Segments"), batch.Segments}}};

        auto& textures = commands.Textures[index];
        textures = {{{HashStringId("uTexture"), batch.Texture, m_Sampler}}};

        SortedTransparentCommand submission{};
        submission.Sorting = batch.Sort;
        submission.Family = HashStringId("Trail3D");
        submission.Entity = batch.Entity;
        submission.SubOrder = static_cast<uint32>(index);

        auto& command = submission.Command;
        command.InternedPipeline = batch.Additive ? m_AdditivePipelineId : m_AlphaPipelineId;
        command.PipelineMeta = &m_ShaderMeta;
        command.Geometry.AltGeom.IB = m_QuadIndices;
        command.Geometry.AltGeom.IndexType = IndexType::Uint16;
        command.IndexCount = kVerticesPerQuad;
        command.InstanceCount = batch.SegmentCount;
        command.Bindings.Buffers = std::span(buffers.data(), 1u);
        command.Bindings.Textures = std::span(textures.data(), 1u);
        command.Bindings.PushConstants = std::as_bytes(std::span(&push, 1u));
        services.EmitSortedTransparentCommand(context.ViewId, submission);

        if (std::find(importedTextures.begin(), importedTextures.end(), batch.Texture) == importedTextures.end())
        {
            importedTextures.push_back(batch.Texture);
            services.EmitForwardSampledRead(
                *context.Frame, context.ViewId,
                context.Frame->ImportExternalTexture("Trail3D.Texture", batch.Texture, ResourceState::ShaderResource));
        }
    }

    services.EmitForwardSampledBufferRead(
        *context.Frame, context.ViewId,
        context.Frame->ImportExternalBuffer("Trail3D.Segments", segBuffer),
        RenderGraph::RGBufferRead::Storage, ForwardBufferReaders::WorldPass);
}

} // namespace GameEngine::Engine::Renderer
