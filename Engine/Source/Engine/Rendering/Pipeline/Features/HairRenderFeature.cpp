#include "Engine/Rendering/Pipeline/Features/HairRenderFeature.h"

#include "Engine/Rendering/Pipeline/Nodes/PipelineNodeUtils.h"
#include "Logger/Logger.h"
#include "Mathematics/Geometry.h"
#include "Rendering/Core/CommandList.h"
#include "Rendering/Core/NamedDescriptorWriter.h"
#include "Rendering/Materials/MaterialHelper.h"
#include "Rendering/ShaderCache/ShaderPackageIO.h"

#include <glm/glm.hpp>

#include <algorithm>
#include <array>
#include <cstring>
#include <string>
#include <vector>

namespace GameEngine::Engine::Renderer
{
using namespace ::GameEngine::Rendering;

namespace
{
struct alignas(16) HairSimParamsGPU
{
    Mathematics::Vector4 GravityAndDt{};
    Mathematics::Vector4 WindDirAndStrength{};
    Mathematics::Vector4 DampingStiffBendTime{};
    glm::uvec4 Counts{};
};
static_assert(sizeof(HairSimParamsGPU) == 64u, "HairSimParamsGPU must match std140");

struct alignas(16) HairShadeParamsGPU
{
    Mathematics::Matrix4x4 ViewProj{};
    Mathematics::Vector4 CameraPosAndNear{};
    Mathematics::Vector4 SunDirAndIntensity{};
    Mathematics::Vector4 AmbientAndFlags{};
    Mathematics::Vector4 OpacityBounds{};
    glm::uvec4 ViewportAndCounts{};
};
static_assert(sizeof(HairShadeParamsGPU) == 144u, "HairShadeParamsGPU must match std140");
} // namespace

HairRenderFeature::HairRenderFeature() = default;
HairRenderFeature::~HairRenderFeature() = default;

void HairRenderFeature::OnDeviceRebuilt(IDevice* device)
{
    {
        std::scoped_lock lock(m_GroomMutex);
        for (auto& [id, groom] : m_ViewGrooms)
        {
            groom.UploadedRevision = 0u;
            groom.UploadedMaterialRevision = 0u;
        }
    }
    ResetCachedResources();
    m_Device = device;
}

void HairRenderFeature::ResetCachedResources()
{
    m_LoadAttempted = false;
    m_ShadersReady = false;
    for (auto& prog : m_Programs)
    {
        prog.Pipeline = {};
        prog.Meta.reset();
        prog.Set0Layout = {};
    }
    m_PointSampler = {};
}

bool HairRenderFeature::EnsureResources(IDevice& device)
{
    if (m_Device != &device)
    {
        ResetCachedResources();
        m_Device = &device;
    }
    if (m_ShadersReady)
        return true;
    if (m_LoadAttempted)
        return false;
    m_LoadAttempted = true;

    constexpr std::array<const char*, ProgramCount> paths = {
        "Shaders/hair_simulate.shaderpkg",
        "Shaders/hair_bin.shaderpkg",
        "Shaders/hair_shade.shaderpkg",
        "Shaders/hair_opacity.shaderpkg",
    };
    constexpr std::array<const char*, ProgramCount> names = {
        "NextGen_HairSimulate",
        "NextGen_HairBin",
        "NextGen_HairShade",
        "NextGen_HairOpacity",
    };

    bool ok = true;
    for (size_t i = 0; i < ProgramCount; ++i)
    {
        ShaderPackage pkg{};
        std::string error;
        if (!LoadShaderPkg(paths[i], device.PreferredShaderSource(), pkg, &error))
        {
            Logger::Log::Warning("HairRenderFeature: failed to load {}: {}", paths[i], error);
            ok = false;
            continue;
        }
        const auto cs = pkg.stageBytes.find("cs");
        if (cs == pkg.stageBytes.end() || cs->second.empty())
        {
            ok = false;
            continue;
        }

        ComputeProgram& prog = m_Programs[i];
        prog.Meta = std::make_unique<ShaderMeta>(std::move(pkg.meta));
        ComputePipelineDesc desc{};
        desc.ComputeShader = std::make_shared<const std::vector<uint8_t>>(std::move(cs->second));
        desc.DebugName = names[i];
        auto patchLayout = [&](uint32_t setIndex, DescriptorSetLayoutDesc& layout)
        {
            if (setIndex != 0u)
                return;
            for (auto& binding : layout.bindings)
            {
                if (binding.type == DescriptorType::CombinedImageSampler || binding.type == DescriptorType::Texture)
                    binding.imageFilterableFloat = true;
            }
            prog.Set0Layout = layout;
        };
        if (!MaterialHelper::ApplyShaderMetaToComputeDesc(
                device, *prog.Meta, desc, MaterialBuilder::MergeMode::Auto, {true, 128}, patchLayout, &error))
        {
            Logger::Log::Warning("HairRenderFeature: layout failed for {}: {}", paths[i], error);
            ok = false;
            continue;
        }
        prog.Pipeline = device.InternComputePipeline(std::move(desc));
        ok &= prog.Pipeline.IsValid();
    }

    if (!m_PointSampler.IsValid())
        m_PointSampler = device.CreateSampler(SamplerDesc::PointClamp("HairRender.PointClamp"));

    m_ShadersReady = ok && m_PointSampler.IsValid();
    return m_ShadersReady;
}

void HairRenderFeature::RequestPipelinesAhead(IDevice& device)
{
    if (!EnsureResources(device))
        return;
    for (const ComputeProgram& prog : m_Programs)
    {
        if (prog.Pipeline.IsValid())
            device.RequestComputePipeline(prog.Pipeline);
    }
}

void HairRenderFeature::SetViewGroom(
    ViewId viewId,
    std::span<const HairStrandHeaderGPU> headers,
    std::span<const HairStrandVertexGPU> vertices,
    std::span<const HairMaterialParamsGPU> materials,
    std::span<const HairCapsuleColliderGPU> colliders,
    const HairSimSettings& simSettings,
    std::span<const uint8_t> materialFollowsWeather)
{
    if (headers.empty() || vertices.empty() || materials.empty())
        return;

    std::scoped_lock lock(m_GroomMutex);
    HairGroomBuffers groom{};
    groom.Headers.assign(headers.begin(), headers.end());
    groom.Vertices.assign(vertices.begin(), vertices.end());
    groom.Materials.assign(materials.begin(), materials.end());
    groom.BaseMaterialWetness.reserve(materials.size());
    groom.MaterialFollowsWeather.reserve(materials.size());
    for (size_t i = 0; i < materials.size(); ++i)
    {
        groom.BaseMaterialWetness.push_back(std::clamp(materials[i].WetnessParams.x, 0.0f, 1.0f));
        groom.MaterialFollowsWeather.push_back(
            i < materialFollowsWeather.size() ? materialFollowsWeather[i] : 0u);
    }
    groom.Colliders.assign(colliders.begin(), colliders.end());
    groom.SimSettings = simSettings;
    auto bounds = Mathematics::AABB::Empty();
    for (const auto& vertex : vertices)
    {
        const auto& p = vertex.PositionInvMass;
        bounds.Expand(Mathematics::Vector3(p.x, p.y, p.z));
    }
    // A view-independent sphere encloses every light rotation, with margin for simulated motion.
    const float diameter = (bounds.max - bounds.min).Length() * 1.25f;
    if (diameter > 1e-5f)
        groom.OpacityBounds = Mathematics::Vector4((bounds.min + bounds.max) * 0.5f, 1.0f / diameter);
    groom.Revision = m_NextRevision++;
    groom.UploadedRevision = 0u;
    groom.MaterialRevision = groom.Revision;
    groom.UploadedMaterialRevision = 0u;
    m_ViewGrooms.InsertOrAssign(static_cast<uint64_t>(viewId), std::move(groom));
}

void HairRenderFeature::UpdateViewWeatherWetness(ViewId viewId, float weatherWetness)
{
    const float clampedWeather = std::clamp(weatherWetness, 0.0f, 1.0f);
    std::scoped_lock lock(m_GroomMutex);
    HairGroomBuffers* groom = m_ViewGrooms.Find(static_cast<uint64_t>(viewId));
    if (!groom)
        return;
    bool changed = false;
    for (size_t i = 0; i < groom->Materials.size(); ++i)
    {
        if (i >= groom->MaterialFollowsWeather.size() || !groom->MaterialFollowsWeather[i])
            continue;
        const float base = i < groom->BaseMaterialWetness.size() ? groom->BaseMaterialWetness[i] : 0.0f;
        const float target = std::max(base, clampedWeather);
        if (std::abs(groom->Materials[i].WetnessParams.x - target) > 1.0e-3f)
        {
            groom->Materials[i].WetnessParams.x = target;
            changed = true;
        }
    }
    if (changed)
        groom->MaterialRevision = m_NextRevision++;
}

void HairRenderFeature::ClearViewGrooms(ViewId viewId)
{
    std::scoped_lock lock(m_GroomMutex);
    m_ViewGrooms.Erase(static_cast<uint64_t>(viewId));
}

bool HairRenderFeature::HasViewGrooms(ViewId viewId) const
{
    std::scoped_lock lock(m_GroomMutex);
    const HairGroomBuffers* groom = m_ViewGrooms.Find(static_cast<uint64_t>(viewId));
    return groom != nullptr && !groom->Headers.empty() && !groom->Vertices.empty() && !groom->Materials.empty();
}

const HairGroomBuffers* HairRenderFeature::GetViewGroom(ViewId viewId) const
{
    std::scoped_lock lock(m_GroomMutex);
    return m_ViewGrooms.Find(static_cast<uint64_t>(viewId));
}

void HairRenderFeature::DeclareSimulatePass(
    RenderGraph::RGFrame& frame,
    IDevice& device,
    const HairSimulateInputs& inputs)
{
    if (inputs.StrandCount == 0u || !inputs.HeadersBuffer.IsValid() || !inputs.VerticesBuffer.IsValid())
        return;
    if (!EnsureResources(device))
        return;

    const auto paramsUpload = frame.AllocUpload<HairSimParamsGPU>();
    if (!paramsUpload.Valid())
        return;
    *paramsUpload.Ptr = HairSimParamsGPU{
        Mathematics::Vector4(inputs.Settings.Gravity.x, inputs.Settings.Gravity.y, inputs.Settings.Gravity.z,
                             inputs.Settings.DeltaTime),
        Mathematics::Vector4(inputs.Settings.WindDirection.x, inputs.Settings.WindDirection.y,
                             inputs.Settings.WindDirection.z, inputs.Settings.WindStrength),
        Mathematics::Vector4(inputs.Settings.Damping, inputs.Settings.Stiffness, inputs.Settings.BendingStiffness,
                             inputs.Settings.WindTime),
        glm::uvec4(inputs.StrandCount, inputs.ColliderCount, std::max(1u, inputs.Settings.Substeps), 0u),
    };

    const RenderGraph::RGBuffer headersBuf = inputs.HeadersBuffer;
    const uint64_t headersBytes = inputs.HeadersBytes;
    const RenderGraph::RGBuffer verticesBuf = inputs.VerticesBuffer;
    const uint64_t verticesBytes = inputs.VerticesBytes;
    const RenderGraph::RGBuffer collidersBuf = inputs.CollidersBuffer.IsValid()
        ? inputs.CollidersBuffer
        : frame.CreateBuffer("Hair.FallbackColliders", BufferDesc{
              .size = sizeof(HairCapsuleColliderGPU),
              .usage = static_cast<uint32_t>(BufferUsage::Storage),
              .memoryUsage = BufferMemoryUsage::DeviceLocal,
              .debugName = "Hair.FallbackColliders",
          });
    const uint64_t collidersBytes =
        inputs.CollidersBuffer.IsValid() ? std::max<uint64_t>(inputs.CollidersBytes, sizeof(HairCapsuleColliderGPU))
                                         : sizeof(HairCapsuleColliderGPU);
    const BufferHandle paramsBuf = paramsUpload.Buffer;
    const uint64_t paramsOffset = paramsUpload.Offset;
    const uint32_t groups = (inputs.StrandCount + 63u) / 64u;

    frame.AddComputePass(
        "NextGen.HairSimulate", PassPhase::kDefault,
        [&](RenderGraph::RGPassBuilder& builder)
        {
            builder.UsePipeline(m_Programs[Simulate].Pipeline);
            builder.Read(headersBuf, RenderGraph::RGBufferRead::Storage);
            builder.Read(collidersBuf, RenderGraph::RGBufferRead::Storage);
            builder.Write(verticesBuf, RenderGraph::RGBufferWrite::Storage);
        },
        [this, headersBuf, headersBytes, verticesBuf, verticesBytes, collidersBuf, collidersBytes, paramsBuf,
         paramsOffset, groups](RenderGraph::RGContext& ctx)
        {
            IDevice* dev = ctx.GetDevice();
            CommandList* cl = ctx.Cmd;
            if (!dev || !cl)
                return;
            const ComputeProgram& prog = m_Programs[Simulate];
            DescriptorSetDesc dsDesc{};
            dsDesc.layout = prog.Set0Layout;
            dsDesc.transient = true;
            dsDesc.debugName = "NextGen.HairSimulate.Set0";
            const DescriptorSetHandle ds = dev->CreateDescriptorSet(dsDesc);
            if (!ds.IsValid())
                return;

            NamedDescriptorWriter wd(dev, ds, *prog.Meta, 0u);
            wd.AddUniformBuffer("SimParamsBlock", paramsBuf, paramsOffset, sizeof(HairSimParamsGPU));
            wd.AddStorageBuffer("uHeaders", ctx.GetBuffer(headersBuf), 0u, headersBytes);
            wd.AddStorageBuffer("uVertices", ctx.GetBuffer(verticesBuf), 0u, verticesBytes);
            wd.AddStorageBuffer("uColliders", ctx.GetBuffer(collidersBuf), 0u, collidersBytes);
            wd.Flush();

            const PipelineHandle pipe = ctx.GetOrCreatePipelineVariant(prog.Pipeline);
            if (!pipe.IsValid())
                return;
            cl->SetPipeline(pipe);
            cl->BindDescriptorSet(0u, ds, pipe);
            cl->Dispatch(groups, 1u, 1u);
        });
}

RenderGraph::RGTexture HairRenderFeature::DeclareShadePass(
    RenderGraph::RGFrame& frame,
    IDevice& device,
    const HairShadeInputs& inputs,
    RenderGraph::RGTexture explicitOutput)
{
    if (inputs.Settings.Width == 0u || inputs.Settings.Height == 0u || inputs.StrandCount == 0u ||
        !inputs.SceneColor.IsValid() || !inputs.HeadersBuffer.IsValid() || !inputs.VerticesBuffer.IsValid() ||
        !inputs.MaterialsBuffer.IsValid())
    {
        return {};
    }
    if (!EnsureResources(device))
        return {};

    TextureDesc outDesc{};
    outDesc.width = inputs.Settings.Width;
    outDesc.height = inputs.Settings.Height;
    outDesc.mipLevels = 1u;
    outDesc.arrayLayers = 1u;
    outDesc.sampleCount = 1u;
    outDesc.format = static_cast<uint32_t>(TextureFormat::R16G16B16A16_FLOAT);
    outDesc.usage = static_cast<uint32_t>(TextureUsage::RenderTarget | TextureUsage::UnorderedAccess |
                                          TextureUsage::ShaderResource | TextureUsage::TransferSrc);
    outDesc.debugName = "NextGen.HairOutput";
    const RenderGraph::RGTexture outTex = explicitOutput.IsValid()
        ? explicitOutput
        : frame.CreateTexture("NextGen.HairOutput", outDesc);
    if (!outTex.IsValid())
        return {};

    const bool hasDepth = inputs.SceneDepth.IsValid();
    const RenderGraph::RGTexture depthTex = hasDepth
        ? inputs.SceneDepth
        : Pipeline::Nodes::Detail::CreateClearedFallbackTexture(frame, "Hair.FallbackDepth", TextureFormat::R32_FLOAT);

    const auto paramsUpload = frame.AllocUpload<HairShadeParamsGPU>();
    if (!paramsUpload.Valid())
        return {};
    *paramsUpload.Ptr = HairShadeParamsGPU{
        inputs.Settings.ViewProj,
        Mathematics::Vector4(inputs.Settings.CameraPos.x, inputs.Settings.CameraPos.y, inputs.Settings.CameraPos.z,
                             inputs.Settings.NearPlane),
        Mathematics::Vector4(inputs.Settings.SunDirection.x, inputs.Settings.SunDirection.y,
                             inputs.Settings.SunDirection.z, inputs.Settings.SunIntensity),
        Mathematics::Vector4(inputs.Settings.AmbientColor.x, inputs.Settings.AmbientColor.y,
                             inputs.Settings.AmbientColor.z, hasDepth ? 1.0f : 0.0f),
        inputs.OpacityBounds,
        glm::uvec4(inputs.Settings.Width, inputs.Settings.Height, inputs.StrandCount,
                   std::max(1u, inputs.MaterialCount)),
    };

    const RenderGraph::RGTexture sceneColor = inputs.SceneColor;
    const RenderGraph::RGBuffer headersBuf = inputs.HeadersBuffer;
    const uint64_t headersBytes = inputs.HeadersBytes;
    const RenderGraph::RGBuffer verticesBuf = inputs.VerticesBuffer;
    const uint64_t verticesBytes = inputs.VerticesBytes;
    const RenderGraph::RGBuffer materialsBuf = inputs.MaterialsBuffer;
    const uint64_t materialsBytes = inputs.MaterialsBytes;
    const BufferHandle paramsBuf = paramsUpload.Buffer;
    const uint64_t paramsOffset = paramsUpload.Offset;
    const uint32_t tilesX = std::max(1u, HairTileBinConfig::ComputeTileCountX(inputs.Settings.Width));
    const uint32_t tilesY = std::max(1u, HairTileBinConfig::ComputeTileCountY(inputs.Settings.Height));
    const uint32_t tileCount = tilesX * tilesY;
    const uint64_t tileCountsBytes = static_cast<uint64_t>(tileCount) * sizeof(uint32_t);
    const uint64_t tileSegmentsBytes =
        static_cast<uint64_t>(tileCount) * static_cast<uint64_t>(HairTileBinConfig::kMaxStrandsPerTile) *
        sizeof(uint32_t);
    const uint64_t tileOverflowBytes = sizeof(uint32_t);
    const uint32_t binGroups = (inputs.StrandCount + 63u) / 64u;

    const auto makeTileBuffer = [&](const char* name, uint64_t bytes)
    {
        return frame.CreateBuffer(name, BufferDesc{
            .size = bytes,
            .usage = static_cast<uint32_t>(BufferUsage::Storage | BufferUsage::TransferDst),
            .memoryUsage = BufferMemoryUsage::DeviceLocal,
            .debugName = name,
        });
    };
    const RenderGraph::RGBuffer tileCountsRg = makeTileBuffer("Hair.TileCounts", tileCountsBytes);
    const RenderGraph::RGBuffer tileSegmentsRg = makeTileBuffer("Hair.TileSegments", tileSegmentsBytes);
    const RenderGraph::RGBuffer tileOverflowRg = makeTileBuffer("Hair.TileOverflow", tileOverflowBytes);
    if (!tileCountsRg.IsValid() || !tileSegmentsRg.IsValid() || !tileOverflowRg.IsValid())
        return {};

    frame.AddPass(
        "Hair.TileBinClear", PassPhase::kDefault,
        [&](RenderGraph::RGPassBuilder& builder)
        {
            builder.Write(tileCountsRg, RenderGraph::RGBufferWrite::CopyDst);
            builder.Write(tileOverflowRg, RenderGraph::RGBufferWrite::CopyDst);
        },
        [tileCountsRg, tileOverflowRg, tileCountsBytes, tileOverflowBytes](RenderGraph::RGContext& ctx)
        {
            if (!ctx.Cmd)
                return;
            ctx.Cmd->FillBuffer(ctx.GetBuffer(tileCountsRg), 0u, tileCountsBytes, 0u);
            ctx.Cmd->FillBuffer(ctx.GetBuffer(tileOverflowRg), 0u, tileOverflowBytes, 0u);
        });

    frame.AddComputePass(
        "Hair.TileBin", PassPhase::kDefault,
        [&](RenderGraph::RGPassBuilder& builder)
        {
            builder.UsePipeline(m_Programs[Bin].Pipeline);
            builder.Read(headersBuf, RenderGraph::RGBufferRead::Storage);
            builder.Read(verticesBuf, RenderGraph::RGBufferRead::Storage);
            builder.Read(materialsBuf, RenderGraph::RGBufferRead::Storage);
            builder.Write(tileCountsRg, RenderGraph::RGBufferWrite::Storage);
            builder.Write(tileSegmentsRg, RenderGraph::RGBufferWrite::Storage);
            builder.Write(tileOverflowRg, RenderGraph::RGBufferWrite::Storage);
        },
        [this, headersBuf, headersBytes, verticesBuf, verticesBytes, materialsBuf, materialsBytes,
         tileCountsRg, tileCountsBytes, tileSegmentsRg, tileSegmentsBytes, tileOverflowRg, tileOverflowBytes,
         paramsBuf, paramsOffset, binGroups](RenderGraph::RGContext& ctx)
        {
            IDevice* dev = ctx.GetDevice();
            CommandList* cl = ctx.Cmd;
            if (!dev || !cl)
                return;
            const ComputeProgram& prog = m_Programs[Bin];
            DescriptorSetDesc dsDesc{};
            dsDesc.layout = prog.Set0Layout;
            dsDesc.transient = true;
            dsDesc.debugName = "Hair.TileBin.Set0";
            const DescriptorSetHandle ds = dev->CreateDescriptorSet(dsDesc);
            if (!ds.IsValid())
                return;

            NamedDescriptorWriter wd(dev, ds, *prog.Meta, 0u);
            wd.AddUniformBuffer("ShadeParamsBlock", paramsBuf, paramsOffset, sizeof(HairShadeParamsGPU));
            wd.AddStorageBuffer("uHeaders", ctx.GetBuffer(headersBuf), 0u, headersBytes);
            wd.AddStorageBuffer("uVertices", ctx.GetBuffer(verticesBuf), 0u, verticesBytes);
            wd.AddStorageBuffer("uMaterials", ctx.GetBuffer(materialsBuf), 0u, materialsBytes);
            wd.AddStorageBuffer("uTileCounts", ctx.GetBuffer(tileCountsRg), 0u, tileCountsBytes);
            wd.AddStorageBuffer("uTileSegments", ctx.GetBuffer(tileSegmentsRg), 0u, tileSegmentsBytes);
            wd.AddStorageBuffer("uTileOverflow", ctx.GetBuffer(tileOverflowRg), 0u, tileOverflowBytes);
            wd.Flush();

            const PipelineHandle pipe = ctx.GetOrCreatePipelineVariant(prog.Pipeline);
            if (!pipe.IsValid())
                return;
            cl->SetPipeline(pipe);
            cl->BindDescriptorSet(0u, ds, pipe);
            cl->Dispatch(binGroups, 1u, 1u);
        });

    RenderGraph::RGTexture opacity = depthTex;
    if (inputs.OpacityBounds.w > 0.0f)
    {
        constexpr uint32_t resolution = 128u;
        TextureDesc desc = outDesc;
        desc.width = desc.height = resolution;
        desc.debugName = "Hair.DeepOpacity";
        opacity = frame.CreateTexture(desc.debugName, desc);
        if (!opacity.IsValid())
            return {};
        frame.AddComputePass(
            "Hair.DeepOpacity", PassPhase::kDefault,
            [&](RenderGraph::RGPassBuilder& builder)
            {
                builder.UsePipeline(m_Programs[Opacity].Pipeline);
                builder.Read(headersBuf, RenderGraph::RGBufferRead::Storage);
                builder.Read(verticesBuf, RenderGraph::RGBufferRead::Storage);
                builder.Read(materialsBuf, RenderGraph::RGBufferRead::Storage);
                builder.Write(opacity, RenderGraph::RGTextureWrite::Storage);
            },
            [this, headersBuf, headersBytes, verticesBuf, verticesBytes, materialsBuf, materialsBytes,
             opacity, paramsBuf, paramsOffset](RenderGraph::RGContext& ctx)
            {
                auto* dev = ctx.GetDevice();
                if (!dev || !ctx.Cmd)
                    return;
                const auto& program = m_Programs[Opacity];
                DescriptorSetDesc layout{};
                layout.layout = program.Set0Layout;
                layout.transient = true;
                layout.debugName = "Hair.DeepOpacity.Set0";
                const auto set = dev->CreateDescriptorSet(layout);
                const auto pipeline = ctx.GetOrCreatePipelineVariant(program.Pipeline);
                if (!set.IsValid() || !pipeline.IsValid())
                    return;
                NamedDescriptorWriter writer(dev, set, *program.Meta, 0u);
                writer.AddUniformBuffer("ShadeParamsBlock", paramsBuf, paramsOffset, sizeof(HairShadeParamsGPU));
                writer.AddStorageBuffer("uHeaders", ctx.GetBuffer(headersBuf), 0u, headersBytes);
                writer.AddStorageBuffer("uVertices", ctx.GetBuffer(verticesBuf), 0u, verticesBytes);
                writer.AddStorageBuffer("uMaterials", ctx.GetBuffer(materialsBuf), 0u, materialsBytes);
                writer.Flush();
                Pipeline::Nodes::Detail::BindStorageImageByName(dev, set, *program.Meta, "oOpacity", ctx.GetTexture(opacity));
                ctx.Cmd->SetPipeline(pipeline);
                ctx.Cmd->BindDescriptorSet(0u, set, pipeline);
                ctx.Cmd->Dispatch(resolution / 8u, resolution / 8u, 1u);
            });
    }
    frame.AddComputePass(
        "NextGen.HairShade", PassPhase::kDefault,
        [&](RenderGraph::RGPassBuilder& builder)
        {
            builder.UsePipeline(m_Programs[Shade].Pipeline);
            builder.Read(sceneColor, RenderGraph::RGTextureRead::Sampled);
            builder.Read(depthTex, RenderGraph::RGTextureRead::Sampled);
            if (inputs.OpacityBounds.w > 0.0f)
                builder.Read(opacity, RenderGraph::RGTextureRead::Sampled);
            builder.Read(headersBuf, RenderGraph::RGBufferRead::Storage);
            builder.Read(verticesBuf, RenderGraph::RGBufferRead::Storage);
            builder.Read(materialsBuf, RenderGraph::RGBufferRead::Storage);
            builder.Read(tileCountsRg, RenderGraph::RGBufferRead::Storage);
            builder.Read(tileSegmentsRg, RenderGraph::RGBufferRead::Storage);
            builder.Write(outTex, RenderGraph::RGTextureWrite::Storage);
        },
        [this, sceneColor, depthTex, opacity, headersBuf, headersBytes, verticesBuf, verticesBytes, materialsBuf, materialsBytes,
         tileCountsRg, tileCountsBytes, tileSegmentsRg, tileSegmentsBytes,
         outTex, paramsBuf, paramsOffset, tilesX, tilesY](RenderGraph::RGContext& ctx)
        {
            IDevice* dev = ctx.GetDevice();
            CommandList* cl = ctx.Cmd;
            if (!dev || !cl)
                return;
            const ComputeProgram& prog = m_Programs[Shade];
            DescriptorSetDesc dsDesc{};
            dsDesc.layout = prog.Set0Layout;
            dsDesc.transient = true;
            dsDesc.debugName = "NextGen.HairShade.Set0";
            const DescriptorSetHandle ds = dev->CreateDescriptorSet(dsDesc);
            if (!ds.IsValid())
                return;

            NamedDescriptorWriter wd(dev, ds, *prog.Meta, 0u);
            wd.AddUniformBuffer("ShadeParamsBlock", paramsBuf, paramsOffset, sizeof(HairShadeParamsGPU));
            wd.AddCombinedImageSampler("uSceneColor", ctx.GetTexture(sceneColor), m_PointSampler);
            wd.AddCombinedImageSampler("uSceneDepth", ctx.GetTexture(depthTex), m_PointSampler);
            wd.AddCombinedImageSampler("uDeepOpacity", ctx.GetTexture(opacity), m_PointSampler);
            wd.AddStorageBuffer("uHeaders", ctx.GetBuffer(headersBuf), 0u, headersBytes);
            wd.AddStorageBuffer("uVertices", ctx.GetBuffer(verticesBuf), 0u, verticesBytes);
            wd.AddStorageBuffer("uMaterials", ctx.GetBuffer(materialsBuf), 0u, materialsBytes);
            wd.AddStorageBuffer("uTileCounts", ctx.GetBuffer(tileCountsRg), 0u, tileCountsBytes);
            wd.AddStorageBuffer("uTileSegments", ctx.GetBuffer(tileSegmentsRg), 0u, tileSegmentsBytes);
            wd.Flush();
            Pipeline::Nodes::Detail::BindStorageImageByName(dev, ds, *prog.Meta, "oOutputColor", ctx.GetTexture(outTex));

            const PipelineHandle pipe = ctx.GetOrCreatePipelineVariant(prog.Pipeline);
            if (!pipe.IsValid())
                return;
            cl->SetPipeline(pipe);
            cl->BindDescriptorSet(0u, ds, pipe);
            cl->Dispatch(tilesX, tilesY, 1u);
        });

    return outTex;
}

} // namespace GameEngine::Engine::Renderer
