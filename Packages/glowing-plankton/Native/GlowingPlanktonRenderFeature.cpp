// Adapted from Aureliengmz/Glowing-plankton, MIT, Copyright (c) 2027 Lumaris. See ../Licenses/LICENSE.txt.
#include "GlowingPlanktonRenderFeature.h"

#include "Components/Rendering/Look.h"
#include "Engine/Rendering/DrawCommand.h"
#include "Engine/Rendering/RenderOrigin.h"
#include "Engine/Rendering/RenderServices.h"
#include "Engine/Rendering/ViewExposureScale.h"
#include "GlowingPlanktonShaders.inl"
#include "Logger/Logger.h"
#include "Rendering/Core/Pipeline/PipelineDescTranslator.h"
#include "Rendering/Core/RenderGraph/RGFrame.h"
#include "Rendering/Core/ReverseZ.h"
#include "Types/StringId.h"

#include <glm/glm.hpp>

#include <algorithm>
#include <cmath>
#include <cstring>

namespace GameEngine::GlowingPlankton
{
namespace
{

struct CompositeUBO
{
    float Params[4]; // x=exposure, y=bloomStrength, z=time, w=displayScale
    float Flags[4];  // x=includeSky, y=upstreamFilmicLook, z=neutralUndo, w=0
    float Proj[4];   // x=proj[2][2], y=proj[3][2]/scale, z=tanHalfFovY, w=aspect
};

Mathematics::Vector3 ToPlanktonLocal(const glm::mat3& invEntityRot, const glm::vec3& worldVec) noexcept
{
    const glm::vec3 l = invEntityRot * worldVec;
    // Lucia LH (+Z forward) -> Plankton RH (-Z forward), matching Shadeland CameraVector.
    return {l.x, l.y, -l.z};
}

} // namespace

GlowingPlanktonRenderFeature::GlowingPlanktonRenderFeature(Engine::Renderer::RenderServices& services)
    : m_ForwardSubscription(services.RegisterForwardEmit(
          [this](Engine::Renderer::ForwardEmitContext& ctx) { EmitDraws(ctx); },
          {.WritesDepth = false, .RequiresFrame = true}))
{
}

GlowingPlanktonRenderFeature::~GlowingPlanktonRenderFeature()
{
    m_ForwardSubscription = {};
    ReleaseAll();
}

void GlowingPlanktonRenderFeature::SetActiveEntities(std::uint64_t worldId,
                                                     std::vector<PlanktonSceneEntity> entities)
{
    std::lock_guard lock(m_Mutex);
    if (entities.empty())
        m_EntitiesByWorld.erase(worldId);
    else
        m_EntitiesByWorld[worldId] = std::move(entities);
    m_HasActiveEntities.store(!m_EntitiesByWorld.empty(), std::memory_order_relaxed);
}

void GlowingPlanktonRenderFeature::ClearEntities(std::uint64_t worldId)
{
    std::lock_guard lock(m_Mutex);
    m_EntitiesByWorld.erase(worldId);
    for (auto it = m_Views.begin(); it != m_Views.end();)
    {
        if (it->second.WorldId == worldId)
            it = m_Views.erase(it);
        else
            ++it;
    }
    m_HasActiveEntities.store(!m_EntitiesByWorld.empty(), std::memory_order_relaxed);
}

void GlowingPlanktonRenderFeature::ClearAllEntities()
{
    std::lock_guard lock(m_Mutex);
    m_EntitiesByWorld.clear();
    m_Views.clear();
    m_HasActiveEntities.store(false, std::memory_order_relaxed);
}

void GlowingPlanktonRenderFeature::OnViewReleased(Rendering::ViewId viewId)
{
    std::lock_guard lock(m_Mutex);
    m_Views.erase(viewId);
}

void GlowingPlanktonRenderFeature::OnDeviceRebuilt(Rendering::IDevice*)
{
    std::lock_guard lock(m_Mutex);
    ReleaseAll();
}

void GlowingPlanktonRenderFeature::ReleaseAll()
{
    m_Views.clear();
    if (m_Device)
    {
        if (m_TriIB.IsValid())
            m_Device->DestroyBuffer(m_TriIB);
        if (m_LinearClamp.IsValid())
            m_Device->DestroySampler(m_LinearClamp);
        if (m_PointClamp.IsValid())
            m_Device->DestroySampler(m_PointClamp);
    }
    m_TriIB = {};
    m_LinearClamp = {};
    m_PointClamp = {};
    m_CompositePipeline = {};
    m_CompositeMeta = {};
    m_Device = nullptr;
    m_InitFailed = false;
}

bool GlowingPlanktonRenderFeature::InitializeComposite(Rendering::IDevice* device)
{
    if (!device)
        return false;
    if (m_Device == device && m_CompositePipeline.IsValid())
        return true;
    if (m_InitFailed)
        return false;

    m_Device = device;
    Rendering::DescriptorSetLayoutDesc set0{};
    set0.debugName = "GP.Composite.Set0";
    set0.bindings = {
        {0u, Rendering::DescriptorType::CombinedImageSampler, 1u, Rendering::kShaderStageFragment},
        {1u, Rendering::DescriptorType::CombinedImageSampler, 1u, Rendering::kShaderStageFragment},
        {2u, Rendering::DescriptorType::CombinedImageSampler, 1u, Rendering::kShaderStageFragment},
        {3u, Rendering::DescriptorType::UniformBuffer, 1u, Rendering::kShaderStageFragment},
    };
    set0.bindings[0].imageFilterableFloat = true;
    set0.bindings[1].imageFilterableFloat = true;
    set0.bindings[2].imageFilterableFloat = true;

    Rendering::PipelineDesc pipe{};
    pipe.type = Rendering::PipelineType::Graphics;
    pipe.vertexShader.assign(std::begin(EmbeddedShaders::kCompositeVertSpv),
                             std::end(EmbeddedShaders::kCompositeVertSpv));
    pipe.pixelShader.assign(std::begin(EmbeddedShaders::kCompositeFragSpv),
                            std::end(EmbeddedShaders::kCompositeFragSpv));
    pipe.rasterizationSamples = 1u;
    pipe.SetCullingMode(Rendering::CullModeFlagBits::None);
    pipe.EnableDepthTest(true, Rendering::ReverseZ::kNearerOrEqual);
    pipe.depthStencilState.depthWriteEnable = true;
    pipe.AddDynamicState(Rendering::DynamicState::Viewport);
    pipe.AddDynamicState(Rendering::DynamicState::Scissor);
    pipe.descriptorSetLayouts.push_back(set0);
    pipe.debugName = "GP.Composite";
    m_CompositePipeline = Rendering::PipelineDescTranslator::InternGraphics(*device, pipe);
    if (!m_CompositePipeline.IsValid())
    {
        Logger::Log::Error("[GlowingPlankton] Failed to intern GP.Composite pipeline.");
        m_InitFailed = true;
        return false;
    }

    m_CompositeMeta = {};
    Rendering::DescriptorSetMeta metaSet{};
    metaSet.Set = 0u;
    const char* texNames[3] = {"uHdr", "uBloom", "uRayDist"};
    for (std::uint32_t i = 0u; i < 3u; ++i)
    {
        Rendering::DescriptorBindingMeta bm{};
        bm.Binding = i;
        bm.Name = texNames[i];
        bm.Type = Rendering::ShaderMetaBindingType::kCombinedImageSampler;
        bm.Count = 1u;
        bm.StagesMask = Rendering::ShaderMetaStage::kFragment;
        bm.Image = Rendering::DescriptorBindingMeta::ImageInfo{.Dim = 2u, .Filtered = true};
        metaSet.Bindings.push_back(std::move(bm));
    }
    {
        Rendering::DescriptorBindingMeta bm{};
        bm.Binding = 3u;
        bm.Name = "CompositeUBO";
        bm.Type = Rendering::ShaderMetaBindingType::kUniformBuffer;
        bm.Count = 1u;
        bm.StagesMask = Rendering::ShaderMetaStage::kFragment;
        metaSet.Bindings.push_back(std::move(bm));
    }
    Rendering::FinalizeSetLayout(metaSet);
    m_CompositeMeta.Sets.push_back(std::move(metaSet));

    m_LinearClamp = device->CreateSampler(Rendering::SamplerDesc::MaterialLinearClamp("GP.CompLinear"));
    m_PointClamp = device->CreateSampler(Rendering::SamplerDesc::PointClamp("GP.CompPoint"));

    const std::uint16_t indices[3] = {0u, 1u, 2u};
    Rendering::BufferDesc ibDesc{};
    ibDesc.size = sizeof(indices);
    ibDesc.usage = static_cast<std::uint32_t>(Rendering::BufferUsage::Index);
    ibDesc.memoryUsage = Rendering::BufferMemoryUsage::Upload;
    ibDesc.debugName = "GP.CompTriIB";
    m_TriIB = device->CreateBuffer(ibDesc);
    if (!m_TriIB.IsValid())
    {
        m_InitFailed = true;
        return false;
    }
    device->UpdateBuffer(m_TriIB, 0u, sizeof(indices), indices);
    return true;
}

void GlowingPlanktonRenderFeature::EmitDraws(Engine::Renderer::ForwardEmitContext& context)
{
    if (!m_HasActiveEntities.load(std::memory_order_relaxed) || !context.Services || !context.Frame || !context.Device)
        return;

    auto& services = *context.Services;
    const auto* viewDesc = services.Views().FindViewDesc(context.ViewId);
    if (!viewDesc)
        return;
    const auto* camera = services.Views().FindCameraData(viewDesc->cameraId);
    if (!camera)
        return;

    std::lock_guard lock(m_Mutex);
    const auto it = m_EntitiesByWorld.find(viewDesc->worldId);
    if (it == m_EntitiesByWorld.end() || it->second.empty())
        return;

    const bool isEditorScene = (viewDesc->purpose == Rendering::ViewPurpose::EditorScene);
    const PlanktonSceneEntity* selected = nullptr;
    for (const auto& e : it->second)
    {
        if (!e.Settings.Enabled)
            continue;
        if (isEditorScene && !e.Settings.RenderInSceneView)
            continue;
        selected = &e;
        break;
    }
    if (!selected || !InitializeComposite(context.Device))
        return;

    const float scale = std::max(0.01f, selected->UniformScale);
    const float vpH = static_cast<float>(std::max(2u, services.Views().GetViewWorldViewportHeight(context.ViewId)));
    const float aspect = std::max(0.1f, std::abs(camera->proj[1][1] / std::max(std::abs(camera->proj[0][0]), 1e-4f)));
    const float resScale = std::clamp(selected->Settings.ResolutionScale, 0.4f, 1.0f);
    const std::uint32_t renderH = static_cast<std::uint32_t>(std::clamp(std::lround(vpH * resScale), 64L, 2160L));
    const std::uint32_t renderW = static_cast<std::uint32_t>(std::clamp(std::lround(static_cast<float>(renderH) * aspect), 64L, 3840L));

    // Convert Lucia camera pose into Plankton entity-local right-handed space.
    const auto eyeWorld = Engine::Renderer::CameraEye(*camera);
    const glm::vec3 eyeOffset(
        static_cast<float>(eyeWorld.X) - selected->Position.x,
        static_cast<float>(eyeWorld.Y) - selected->Position.y,
        static_cast<float>(eyeWorld.Z) - selected->Position.z);
    const glm::mat3 invEntityRot = glm::transpose(glm::mat3_cast(selected->Rotation.Normalized().GetGLM()));
    const glm::mat3 camAxes = glm::mat3(glm::inverse(camera->viewRel.GetGLM()));

    PlanktonCameraParams camParams{};
    const Mathematics::Vector3 localPos = ToPlanktonLocal(invEntityRot, eyeOffset / scale);
    camParams.Pos = localPos;
    camParams.Right = ToPlanktonLocal(invEntityRot, glm::normalize(camAxes[0]));
    camParams.Up = ToPlanktonLocal(invEntityRot, glm::normalize(camAxes[1]));
    camParams.Forward = ToPlanktonLocal(invEntityRot, glm::normalize(camAxes[2]));
    camParams.TanHalfFovY = 1.0f / std::max(std::abs(camera->proj[1][1]), 1e-4f);
    camParams.Aspect = aspect;
    camParams.NearPlane = 0.1f;
    camParams.FarPlane = 200.0f;

    ViewState& vs = m_Views[context.ViewId];
    if (!vs.Renderer || vs.EntityKey != selected->EntityKey || vs.WorldId != viewDesc->worldId)
    {
        vs.EntityKey = selected->EntityKey;
        vs.WorldId = viewDesc->worldId;
        vs.Renderer = std::make_unique<GlowingPlanktonRenderer>(*context.Device);
    }
    if (selected->ResetEpoch != vs.LastResetEpoch)
    {
        vs.LastResetEpoch = selected->ResetEpoch;
        vs.Renderer->ResetFields();
    }

    if (!vs.Output.RenderedFor.IsFor(*context.Frame))
    {
        if (!vs.Renderer->Render(*context.Frame, renderW, renderH, camParams, selected->Settings, selected->Step, vs.Output))
            return;
        vs.Output.RenderedFor.Stamp(*context.Frame);
    }

    const auto uboAlloc = context.Frame->AllocUpload(sizeof(CompositeUBO), 256u);
    if (!uboAlloc.Valid())
        return;

    const auto& post = services.GetEffectivePostProcessSettings(context.ViewId, viewDesc->worldId);
    const float displayScale = Engine::Renderer::ResolveDisplayReferredScale(services, *viewDesc, context.TargetPreExposed);
    const bool neutralUndo = (post.ViewOutput == Engine::Renderer::PostProcessViewOutput::Look &&
                              post.Look == static_cast<std::int32_t>(Components::Look::Neutral));

    auto* ubo = static_cast<CompositeUBO*>(uboAlloc.Ptr);
    ubo->Params[0] = selected->Settings.Exposure;
    ubo->Params[1] = selected->Settings.BloomStrength;
    ubo->Params[2] = selected->Step.Time;
    ubo->Params[3] = displayScale * std::exp2(post.ExposureCompensationEv);
    ubo->Flags[0] = selected->Settings.IncludeSky ? 1.0f : 0.0f;
    ubo->Flags[1] = selected->Settings.UpstreamFilmicLook ? 1.0f : 0.0f;
    ubo->Flags[2] = neutralUndo ? 1.0f : 0.0f;
    ubo->Flags[3] = 0.0f;
    ubo->Proj[0] = camera->proj[2][2];
    ubo->Proj[1] = camera->proj[3][2] / scale;
    ubo->Proj[2] = camParams.TanHalfFovY;
    ubo->Proj[3] = aspect;

    vs.Cache.Buffers = {{{HashStringId("CompositeUBO"), uboAlloc.Buffer, uboAlloc.Offset, sizeof(CompositeUBO)}}};
    vs.Cache.Textures = {{
        {HashStringId("uHdr"), vs.Output.Hdr, m_LinearClamp},
        {HashStringId("uBloom"), vs.Output.Bloom, m_LinearClamp},
        {HashStringId("uRayDist"), vs.Output.RayDist, m_PointClamp},
    }};

    Engine::Renderer::DrawCommand cmd{};
    cmd.InternedPipeline = m_CompositePipeline;
    cmd.PipelineMeta = &m_CompositeMeta;
    cmd.Geometry.AltGeom.IB = m_TriIB;
    cmd.Geometry.AltGeom.IndexType = Rendering::IndexType::Uint16;
    cmd.IndexCount = 3u;
    cmd.InstanceCount = 1u;
    cmd.Bindings.Buffers = vs.Cache.Buffers;
    cmd.Bindings.Textures = vs.Cache.Textures;

    services.EmitForwardSampledRead(*context.Frame, context.ViewId, vs.Output.HdrRG);
    services.EmitForwardSampledRead(*context.Frame, context.ViewId, vs.Output.BloomRG);
    services.EmitForwardSampledRead(*context.Frame, context.ViewId, vs.Output.RayDistRG);
    services.EmitForwardCommand(context.ViewId, cmd, Engine::Renderer::ForwardDrawDepth::ColourPass);
    services.NotifyUnversionedMotion(context.ViewId);
}

} // namespace GameEngine::GlowingPlankton
