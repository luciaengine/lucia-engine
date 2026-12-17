#include "Engine/Rendering/WorldDistanceField.h"

#include "Rendering/Core/CommandList.h"
#include "Rendering/Core/Pipeline/PipelineDescTranslator.h"
#include "Rendering/ShaderCache/ShaderPackageIO.h"

#include <algorithm>
#include <cmath>
#include <cstring>
#include <string>

namespace GameEngine::Engine::Renderer
{

using namespace GameEngine::Rendering;

namespace
{

float TypeBits(const WdfPrimitiveType t)
{
    const uint32 raw = static_cast<uint32>(t);
    float bits = 0.0f;
    std::memcpy(&bits, &raw, sizeof(bits));
    return bits;
}

Mathematics::Vector4 InverseQuatVec4(const Mathematics::Quaternion& q)
{
    const glm::quat n = glm::conjugate(glm::normalize(q.GetGLM()));
    return Mathematics::Vector4(n.x, n.y, n.z, n.w);
}

bool LoadComputeShader(IDevice& device, const char* pkgPath, std::vector<uint8_t>& outBytes)
{
    ShaderPackage pkg{};
    std::string err;
    if (!LoadShaderPkg(pkgPath, device.PreferredShaderSource(), pkg, &err))
        return false;
    const auto it = pkg.stageBytes.find("cs");
    if (it == pkg.stageBytes.end() || it->second.empty())
        return false;
    outBytes = it->second;
    return true;
}

} // namespace

std::vector<WdfCascadeGPU> ComputeWdfCascades(
    const Mathematics::Vector3& focusPos,
    const float baseVoxelSize,
    const uint32 resolution,
    const uint32 cascadeCount)
{
    const uint32 clampedRes = std::max(resolution, 4u);
    const uint32 clampedCascades = std::clamp(cascadeCount, 1u, kWdfMaxCascades);
    const float clampedBaseVoxel = std::max(baseVoxelSize, 0.01f);

    std::vector<WdfCascadeGPU> cascades;
    cascades.reserve(clampedCascades);
    for (uint32 c = 0u; c < clampedCascades; ++c)
    {
        const float voxelSize = clampedBaseVoxel * static_cast<float>(1u << c);
        const float halfExtent = 0.5f * static_cast<float>(clampedRes) * voxelSize;
        const Mathematics::Vector3 snappedCenter(
            std::round(focusPos.x / voxelSize) * voxelSize,
            std::round(focusPos.y / voxelSize) * voxelSize,
            std::round(focusPos.z / voxelSize) * voxelSize);
        const Mathematics::Vector3 minWorld = snappedCenter - Mathematics::Vector3(halfExtent, halfExtent, halfExtent);

        WdfCascadeGPU cas{};
        cas.minAndVoxelSize = Mathematics::Vector4(minWorld, voxelSize);
        cas.centerAndExtent = Mathematics::Vector4(snappedCenter, halfExtent);
        cascades.push_back(cas);
    }
    return cascades;
}

WdfPrimitiveGPU MakeWdfSphere(const Mathematics::Vector3& center, const float radius, const float smoothMinK)
{
    WdfPrimitiveGPU p{};
    p.centerAndType = Mathematics::Vector4(center, TypeBits(WdfPrimitiveType::Sphere));
    p.extentAndParam = Mathematics::Vector4(std::max(radius, 0.0f), 0.0f, 0.0f, 0.0f);
    p.blendAndFlags = Mathematics::Vector4(std::max(smoothMinK, 0.0f), 0.0f, 0.0f, 0.0f);
    return p;
}

WdfPrimitiveGPU MakeWdfBox(const Mathematics::Vector3& center, const Mathematics::Vector3& halfExtents,
                           const Mathematics::Quaternion& rotation, const float smoothMinK)
{
    WdfPrimitiveGPU p{};
    p.centerAndType = Mathematics::Vector4(center, TypeBits(WdfPrimitiveType::Box));
    p.extentAndParam = Mathematics::Vector4(halfExtents, 0.0f);
    p.invRotationQuat = InverseQuatVec4(rotation);
    p.blendAndFlags = Mathematics::Vector4(std::max(smoothMinK, 0.0f), 0.0f, 0.0f, 0.0f);
    return p;
}

WdfPrimitiveGPU MakeWdfCapsule(const Mathematics::Vector3& center, const float radius, const float halfHeightY,
                               const Mathematics::Quaternion& rotation, const float smoothMinK)
{
    WdfPrimitiveGPU p{};
    p.centerAndType = Mathematics::Vector4(center, TypeBits(WdfPrimitiveType::Capsule));
    p.extentAndParam = Mathematics::Vector4(std::max(radius, 0.0f), std::max(halfHeightY, 0.0f), 0.0f, 0.0f);
    p.invRotationQuat = InverseQuatVec4(rotation);
    p.blendAndFlags = Mathematics::Vector4(std::max(smoothMinK, 0.0f), 0.0f, 0.0f, 0.0f);
    return p;
}

WdfPrimitiveGPU MakeWdfPlane(const Mathematics::Vector3& point, const Mathematics::Vector3& unitNormal,
                             const float smoothMinK)
{
    const float len = unitNormal.Length();
    const Mathematics::Vector3 n = len > 1e-6f ? (unitNormal / len) : Mathematics::Vector3(0.0f, 1.0f, 0.0f);
    WdfPrimitiveGPU p{};
    p.centerAndType = Mathematics::Vector4(point, TypeBits(WdfPrimitiveType::Plane));
    p.extentAndParam = Mathematics::Vector4(n, 0.0f);
    p.blendAndFlags = Mathematics::Vector4(std::max(smoothMinK, 0.0f), 0.0f, 0.0f, 0.0f);
    return p;
}

WorldDistanceFieldPass::~WorldDistanceFieldPass()
{
    Shutdown();
}

void WorldDistanceFieldPass::Shutdown()
{
    if (m_Device && m_LinearSampler.IsValid())
        m_Device->DestroySampler(m_LinearSampler);
    m_LinearSampler = {};
    m_UpdatePipe = {};
    m_DfaoPipe = {};
    m_SunShadowPipe = {};
    m_UpdateLayout = {};
    m_TraceLayout = {};
    m_Device = nullptr;
    m_Initialized = false;
}

bool WorldDistanceFieldPass::Initialize(IDevice& device)
{
    Shutdown();
    m_Device = &device;

    SamplerDesc sd{};
    sd.minFilter = 1u; // Linear
    sd.magFilter = 1u;
    sd.mipFilter = 0u;
    sd.addressModeU = 2u; // ClampToEdge
    sd.addressModeV = 2u;
    sd.addressModeW = 2u;
    sd.debugName = "WorldDistanceField.LinearClamp";
    m_LinearSampler = device.CreateSampler(sd);
    if (!m_LinearSampler.IsValid())
    {
        Shutdown();
        return false;
    }

    m_UpdateLayout = {};
    m_UpdateLayout.bindings = {
        {0u, DescriptorType::StorageBuffer, 1u, kShaderStageCompute},
        {1u, DescriptorType::StorageBuffer, 1u, kShaderStageCompute},
        {2u, DescriptorType::StorageBuffer, 1u, kShaderStageCompute},
    };
    m_UpdateLayout.bindings[0].storageReadOnly = true;
    m_UpdateLayout.bindings[1].storageReadOnly = true;
    m_UpdateLayout.debugName = "WorldDFUpdate.Set0";

    m_TraceLayout = {};
    m_TraceLayout.bindings = {
        {0u, DescriptorType::StorageBuffer, 1u, kShaderStageCompute},
        {1u, DescriptorType::StorageBuffer, 1u, kShaderStageCompute},
        {2u, DescriptorType::CombinedImageSampler, 1u, kShaderStageCompute},
        {3u, DescriptorType::CombinedImageSampler, 1u, kShaderStageCompute},
        {4u, DescriptorType::StorageBuffer, 1u, kShaderStageCompute},
        {5u, DescriptorType::StorageImage, 1u, kShaderStageCompute},
    };
    m_TraceLayout.bindings[0].storageReadOnly = true;
    m_TraceLayout.bindings[1].storageReadOnly = true;
    m_TraceLayout.bindings[2].imageDim = 2u;
    m_TraceLayout.bindings[3].imageDim = 2u;
    m_TraceLayout.bindings[4].storageReadOnly = true;
    m_TraceLayout.bindings[5].storageTexelFormat = static_cast<uint32_t>(TextureFormat::R16G16B16A16_FLOAT);
    m_TraceLayout.debugName = "WorldDFTrace.Set0";

    std::vector<uint8_t> updateCs;
    std::vector<uint8_t> dfaoCs;
    std::vector<uint8_t> sunCs;
    if (!LoadComputeShader(device, "Shaders/world_df_update.shaderpkg", updateCs) ||
        !LoadComputeShader(device, "Shaders/dfao.shaderpkg", dfaoCs) ||
        !LoadComputeShader(device, "Shaders/sun_far_shadow.shaderpkg", sunCs))
    {
        Shutdown();
        return false;
    }

    PipelineDesc upDesc{};
    upDesc.type = PipelineType::Compute;
    upDesc.computeShader = std::move(updateCs);
    upDesc.descriptorSetLayouts.push_back(m_UpdateLayout);
    upDesc.pushConstantSize = sizeof(UpdatePushConstants);
    upDesc.pushConstantStagesMask = kShaderStageCompute;
    upDesc.debugName = "WorldDFUpdate";
    m_UpdatePipe = PipelineDescTranslator::InternCompute(device, upDesc);

    PipelineDesc dfaoDesc{};
    dfaoDesc.type = PipelineType::Compute;
    dfaoDesc.computeShader = std::move(dfaoCs);
    dfaoDesc.descriptorSetLayouts.push_back(m_TraceLayout);
    dfaoDesc.debugName = "WorldDFAO";
    m_DfaoPipe = PipelineDescTranslator::InternCompute(device, dfaoDesc);

    PipelineDesc sunDesc{};
    sunDesc.type = PipelineType::Compute;
    sunDesc.computeShader = std::move(sunCs);
    sunDesc.descriptorSetLayouts.push_back(m_TraceLayout);
    sunDesc.debugName = "WorldDFSunFarShadow";
    m_SunShadowPipe = PipelineDescTranslator::InternCompute(device, sunDesc);

    m_Initialized = m_UpdatePipe.IsValid() && m_DfaoPipe.IsValid() && m_SunShadowPipe.IsValid();
    if (!m_Initialized)
        Shutdown();
    return m_Initialized;
}

bool WorldDistanceFieldPass::DeclareUpdate(RenderGraph::RGFrame& frame,
                                           const std::span<const WdfCascadeGPU> cascades,
                                           const std::span<const WdfPrimitiveGPU> primitives,
                                           const uint32 resolution,
                                           const float maxDistance,
                                           const RenderGraph::RGBuffer outCascades,
                                           const RenderGraph::RGBuffer outDistanceField)
{
    if (!m_Initialized || !m_Device || cascades.empty() || resolution == 0u ||
        !outCascades.IsValid() || !outDistanceField.IsValid())
        return false;

    const size_t cascadeBytes = cascades.size() * sizeof(WdfCascadeGPU);
    const size_t primBytes = std::max<size_t>(primitives.size() * sizeof(WdfPrimitiveGPU), sizeof(WdfPrimitiveGPU));
    const RenderGraph::RGUploadRing::Alloc primUpload = frame.AllocUpload(primBytes);
    const RenderGraph::RGUploadRing::Alloc casUpload = frame.AllocUpload(cascadeBytes);
    if (!primUpload.Valid() || !casUpload.Valid())
        return false;

    std::memcpy(casUpload.Ptr, cascades.data(), cascadeBytes);
    if (!primitives.empty())
        std::memcpy(primUpload.Ptr, primitives.data(), primitives.size() * sizeof(WdfPrimitiveGPU));
    else
        std::memset(primUpload.Ptr, 0, primBytes);

    const uint32 cascadeCount = static_cast<uint32>(cascades.size());
    const uint32 primitiveCount = static_cast<uint32>(primitives.size());

    const RenderGraph::RGPass uploadPass = frame.AddPass(
        "WorldDFUploadCascades",
        static_cast<int32_t>(PassPhase::kEarlySetup),
        [outCascades](RenderGraph::RGPassBuilder& builder)
        {
            builder.Write(outCascades, RenderGraph::RGBufferWrite::CopyDst);
        },
        [outCascades, casUpload, cascadeBytes](RenderGraph::RGContext& ctx)
        {
            if (!ctx.Cmd)
                return;
            const BufferHandle casBuf = ctx.GetBuffer(outCascades);
            if (casBuf.IsValid())
                ctx.Cmd->CopyBuffer(casUpload.Buffer, casBuf, cascadeBytes, casUpload.Offset, 0u);
        });

    const RenderGraph::RGPass pass = frame.AddPass(
        "WorldDFUpdate",
        static_cast<int32_t>(PassPhase::kEarlySetup),
        [this, outCascades, outDistanceField](RenderGraph::RGPassBuilder& builder)
        {
            builder.UsePipeline(m_UpdatePipe);
            builder.Read(outCascades, RenderGraph::RGBufferRead::Storage);
            builder.Write(outDistanceField, RenderGraph::RGBufferWrite::Storage);
        },
        [this, outCascades, outDistanceField, primUpload, cascadeBytes, resolution, cascadeCount, primitiveCount, maxDistance](RenderGraph::RGContext& ctx)
        {
            if (!ctx.Cmd)
                return;

            const BufferHandle casBuf = ctx.GetBuffer(outCascades);
            const BufferHandle dfBuf = ctx.GetBuffer(outDistanceField);
            if (!casBuf.IsValid() || !dfBuf.IsValid())
                return;

            const PipelineHandle pipe = ctx.GetOrCreatePipelineVariant(m_UpdatePipe);
            if (!pipe.IsValid())
                return;

            DescriptorSetDesc dsDesc{};
            dsDesc.layout = m_UpdateLayout;
            dsDesc.transient = true;
            dsDesc.debugName = "WorldDFUpdate.DS0";
            const DescriptorSetHandle ds = m_Device->CreateDescriptorSet(dsDesc);
            if (!ds.IsValid())
                return;

            m_Device->UpdateStorageBufferBinding(ds, 0u, casBuf, 0u, cascadeBytes);
            m_Device->UpdateStorageBufferBinding(ds, 1u, primUpload.Buffer, primUpload.Offset,
                                                 std::max<uint64>(primitiveCount, 1u) * sizeof(WdfPrimitiveGPU));
            m_Device->UpdateStorageBufferBinding(ds, 2u, dfBuf, 0u, 0u);

            const UpdatePushConstants pc{resolution, cascadeCount, primitiveCount, std::max(maxDistance, 1.0f)};
            const uint32 groupsXY = (resolution + 3u) / 4u;
            const uint32 groupsZ = (resolution * cascadeCount + 3u) / 4u;
            ctx.Cmd->SetPipeline(pipe);
            ctx.Cmd->BindDescriptorSet(0u, ds, pipe);
            ctx.Cmd->SetPushConstants(pc);
            ctx.Cmd->Dispatch(groupsXY, groupsXY, groupsZ);
        });
    return uploadPass.IsValid() && pass.IsValid();
}

bool WorldDistanceFieldPass::DeclareDFAO(RenderGraph::RGFrame& frame,
                                         const RenderGraph::RGBuffer cascadesBuf,
                                         const RenderGraph::RGBuffer distanceFieldBuf,
                                         const RenderGraph::RGTexture depthTex,
                                         const RenderGraph::RGTexture normalTex,
                                         const WdfTraceParamsGPU& traceParams,
                                         const uint32 outWidth,
                                         const uint32 outHeight,
                                         const RenderGraph::RGTexture outDfao)
{
    if (!m_Initialized || !m_Device || !cascadesBuf.IsValid() || !distanceFieldBuf.IsValid() ||
        !depthTex.IsValid() || !normalTex.IsValid() || !outDfao.IsValid() ||
        outWidth == 0u || outHeight == 0u)
        return false;

    const RenderGraph::RGUploadRing::Alloc paramsUpload = frame.AllocUpload(sizeof(WdfTraceParamsGPU));
    if (!paramsUpload.Valid())
        return false;
    std::memcpy(paramsUpload.Ptr, &traceParams, sizeof(WdfTraceParamsGPU));

    const RenderGraph::RGPass pass = frame.AddPass(
        "WorldDFAO",
        static_cast<int32_t>(PassPhase::kEarlySetup) + 1,
        [this, cascadesBuf, distanceFieldBuf, depthTex, normalTex, outDfao](RenderGraph::RGPassBuilder& builder)
        {
            builder.UsePipeline(m_DfaoPipe);
            builder.Read(cascadesBuf, RenderGraph::RGBufferRead::Storage);
            builder.Read(distanceFieldBuf, RenderGraph::RGBufferRead::Storage);
            builder.Read(depthTex, RenderGraph::RGTextureRead::SampledCompute);
            builder.Read(normalTex, RenderGraph::RGTextureRead::SampledCompute);
            builder.Write(outDfao, RenderGraph::RGTextureWrite::Storage);
        },
        [this, cascadesBuf, distanceFieldBuf, depthTex, normalTex, outDfao, paramsUpload, outWidth, outHeight](RenderGraph::RGContext& ctx)
        {
            if (!ctx.Cmd)
                return;

            const PipelineHandle pipe = ctx.GetOrCreatePipelineVariant(m_DfaoPipe);
            const BufferHandle casBuf = ctx.GetBuffer(cascadesBuf);
            const BufferHandle dfBuf = ctx.GetBuffer(distanceFieldBuf);
            const TextureHandle dTex = ctx.GetTexture(depthTex);
            const TextureHandle nTex = ctx.GetTexture(normalTex);
            const TextureHandle oTex = ctx.GetTexture(outDfao);
            if (!pipe.IsValid() || !casBuf.IsValid() || !dfBuf.IsValid() ||
                !dTex.IsValid() || !nTex.IsValid() || !oTex.IsValid())
                return;

            DescriptorSetDesc dsDesc{};
            dsDesc.layout = m_TraceLayout;
            dsDesc.transient = true;
            dsDesc.debugName = "WorldDFAO.DS0";
            const DescriptorSetHandle ds = m_Device->CreateDescriptorSet(dsDesc);
            if (!ds.IsValid())
                return;

            m_Device->UpdateStorageBufferBinding(ds, 0u, casBuf, 0u, 0u);
            m_Device->UpdateStorageBufferBinding(ds, 1u, dfBuf, 0u, 0u);
            m_Device->UpdateCombinedImageSamplerBinding(ds, 2u, dTex, m_LinearSampler);
            m_Device->UpdateCombinedImageSamplerBinding(ds, 3u, nTex, m_LinearSampler);
            m_Device->UpdateStorageBufferBinding(ds, 4u, paramsUpload.Buffer, paramsUpload.Offset, sizeof(WdfTraceParamsGPU));
            m_Device->UpdateStorageImageBinding(ds, 5u, oTex);

            ctx.Cmd->SetPipeline(pipe);
            ctx.Cmd->BindDescriptorSet(0u, ds, pipe);
            ctx.Cmd->Dispatch((outWidth + 7u) / 8u, (outHeight + 7u) / 8u, 1u);
        });
    return pass.IsValid();
}

bool WorldDistanceFieldPass::DeclareSunFarShadow(RenderGraph::RGFrame& frame,
                                                 const RenderGraph::RGBuffer cascadesBuf,
                                                 const RenderGraph::RGBuffer distanceFieldBuf,
                                                 const RenderGraph::RGTexture depthTex,
                                                 const RenderGraph::RGTexture normalTex,
                                                 const WdfSunShadowParamsGPU& sunParams,
                                                 const uint32 outWidth,
                                                 const uint32 outHeight,
                                                 const RenderGraph::RGTexture outShadow)
{
    if (!m_Initialized || !m_Device || !cascadesBuf.IsValid() || !distanceFieldBuf.IsValid() ||
        !depthTex.IsValid() || !normalTex.IsValid() || !outShadow.IsValid() ||
        outWidth == 0u || outHeight == 0u)
        return false;

    const RenderGraph::RGUploadRing::Alloc paramsUpload = frame.AllocUpload(sizeof(WdfSunShadowParamsGPU));
    if (!paramsUpload.Valid())
        return false;
    std::memcpy(paramsUpload.Ptr, &sunParams, sizeof(WdfSunShadowParamsGPU));

    const RenderGraph::RGPass pass = frame.AddPass(
        "WorldDFSunFarShadow",
        static_cast<int32_t>(PassPhase::kEarlySetup) + 2,
        [this, cascadesBuf, distanceFieldBuf, depthTex, normalTex, outShadow](RenderGraph::RGPassBuilder& builder)
        {
            builder.UsePipeline(m_SunShadowPipe);
            builder.Read(cascadesBuf, RenderGraph::RGBufferRead::Storage);
            builder.Read(distanceFieldBuf, RenderGraph::RGBufferRead::Storage);
            builder.Read(depthTex, RenderGraph::RGTextureRead::SampledCompute);
            builder.Read(normalTex, RenderGraph::RGTextureRead::SampledCompute);
            builder.Write(outShadow, RenderGraph::RGTextureWrite::Storage);
        },
        [this, cascadesBuf, distanceFieldBuf, depthTex, normalTex, outShadow, paramsUpload, outWidth, outHeight](RenderGraph::RGContext& ctx)
        {
            if (!ctx.Cmd)
                return;

            const PipelineHandle pipe = ctx.GetOrCreatePipelineVariant(m_SunShadowPipe);
            const BufferHandle casBuf = ctx.GetBuffer(cascadesBuf);
            const BufferHandle dfBuf = ctx.GetBuffer(distanceFieldBuf);
            const TextureHandle dTex = ctx.GetTexture(depthTex);
            const TextureHandle nTex = ctx.GetTexture(normalTex);
            const TextureHandle oTex = ctx.GetTexture(outShadow);
            if (!pipe.IsValid() || !casBuf.IsValid() || !dfBuf.IsValid() ||
                !dTex.IsValid() || !nTex.IsValid() || !oTex.IsValid())
                return;

            DescriptorSetDesc dsDesc{};
            dsDesc.layout = m_TraceLayout;
            dsDesc.transient = true;
            dsDesc.debugName = "WorldDFSunFarShadow.DS0";
            const DescriptorSetHandle ds = m_Device->CreateDescriptorSet(dsDesc);
            if (!ds.IsValid())
                return;

            m_Device->UpdateStorageBufferBinding(ds, 0u, casBuf, 0u, 0u);
            m_Device->UpdateStorageBufferBinding(ds, 1u, dfBuf, 0u, 0u);
            m_Device->UpdateCombinedImageSamplerBinding(ds, 2u, dTex, m_LinearSampler);
            m_Device->UpdateCombinedImageSamplerBinding(ds, 3u, nTex, m_LinearSampler);
            m_Device->UpdateStorageBufferBinding(ds, 4u, paramsUpload.Buffer, paramsUpload.Offset, sizeof(WdfSunShadowParamsGPU));
            m_Device->UpdateStorageImageBinding(ds, 5u, oTex);

            ctx.Cmd->SetPipeline(pipe);
            ctx.Cmd->BindDescriptorSet(0u, ds, pipe);
            ctx.Cmd->Dispatch((outWidth + 7u) / 8u, (outHeight + 7u) / 8u, 1u);
        });
    return pass.IsValid();
}

namespace
{
RenderGraph::RGTexture CreateFallbackNormalTex(RenderGraph::RGFrame& frame, uint32_t viewId)
{
    const auto upload = frame.AllocUpload(sizeof(Mathematics::Vector4), 16u);
    if (!upload.Valid())
        return {};
    const Mathematics::Vector4 upNormal{0.0f, 1.0f, 0.0f, 0.0f};
    std::memcpy(upload.Ptr, &upNormal, sizeof(upNormal));

    TextureDesc td{};
    td.width = 1u;
    td.height = 1u;
    td.mipLevels = 1u;
    td.arrayLayers = 1u;
    td.format = static_cast<uint32_t>(TextureFormat::R32G32B32A32_FLOAT);
    td.usage = static_cast<uint32_t>(TextureUsage::ShaderResource | TextureUsage::TransferDst);
    td.debugName = "WorldDF.FallbackNormal";
    const RenderGraph::RGTexture tex =
        frame.CreateTexture(("WorldDF.FallbackNormal." + std::to_string(viewId)).c_str(), td);
    if (!tex.IsValid())
        return {};

    frame.AddPass(
        "WorldDF.FallbackNormalUpload", PassPhase::kEarlySetup,
        [tex](RenderGraph::RGPassBuilder& p) { p.Write(tex, RenderGraph::RGTextureWrite::CopyDst); },
        [upload, tex](RenderGraph::RGContext& ctx)
        {
            if (ctx.Cmd)
                ctx.Cmd->CopyBufferToTextureSubresource(upload.Buffer, ctx.GetTexture(tex), 0u, 0u, 1u, 1u,
                                                       upload.Offset, sizeof(Mathematics::Vector4), 1u, 0u, 0u, 0u,
                                                       ResourceState::CopyDest);
        });
    return tex;
}
} // namespace

WorldDistanceFieldFeature::~WorldDistanceFieldFeature()
{
    Shutdown();
}

void WorldDistanceFieldFeature::Shutdown()
{
    m_Pass.Shutdown();
    m_Device = nullptr;
}

void WorldDistanceFieldFeature::OnDeviceRebuilt(IDevice* device)
{
    m_Pass.Shutdown();
    m_Device = device;
}

void WorldDistanceFieldFeature::SetWorldPrimitives(const uint64_t worldId,
                                                 std::vector<WdfPrimitiveGPU> primitives,
                                                 const WorldDistanceFieldConfig& config)
{
    WorldEntry entry{};
    entry.config = config;
    entry.config.resolution = std::clamp(config.resolution, 8u, 128u);
    entry.config.cascadeCount = std::clamp(config.cascadeCount, 1u, kWdfMaxCascades);
    entry.primitives = std::move(primitives);
    m_Worlds.InsertOrAssign(worldId, std::move(entry));
}

void WorldDistanceFieldFeature::ClearWorld(const uint64_t worldId)
{
    m_Worlds.Erase(worldId);
}

bool WorldDistanceFieldFeature::HasWorldData(const uint64_t worldId) const
{
    const WorldEntry* entry = m_Worlds.Find(worldId);
    return entry && !entry->primitives.empty();
}

bool WorldDistanceFieldFeature::DeclareFrame(RenderGraph::RGFrame& frame,
                                           IDevice& device,
                                           const uint64_t worldId,
                                           const uint32_t viewId,
                                           const Mathematics::Vector3& focusPos,
                                           const Mathematics::Matrix4x4& invViewProj,
                                           const Mathematics::Vector3& sunDir,
                                           RenderGraph::RGTexture depthTex,
                                           RenderGraph::RGTexture normalTex,
                                           const uint32_t width,
                                           const uint32_t height,
                                           RenderGraph::RGTexture* outDfao,
                                           RenderGraph::RGTexture* outFarShadow)
{
    const WorldEntry* entry = m_Worlds.Find(worldId);
    if (!entry || entry->primitives.empty() || !depthTex.IsValid() || width == 0u || height == 0u)
        return false;

    if (m_Device != &device)
        OnDeviceRebuilt(&device);
    if (!m_Pass.IsInitialized() && !m_Pass.Initialize(device))
        return false;

    const WorldDistanceFieldConfig& cfg = entry->config;
    const std::vector<WdfCascadeGPU> cascades =
        ComputeWdfCascades(focusPos, cfg.baseVoxelSize, cfg.resolution, cfg.cascadeCount);
    if (cascades.empty())
        return false;

    const size_t casBytes = cascades.size() * sizeof(WdfCascadeGPU);
    const size_t res = static_cast<size_t>(cfg.resolution);
    const size_t dfBytes = cascades.size() * res * res * res * sizeof(float);

    BufferDesc casDesc{casBytes,
                       static_cast<uint32>(BufferUsage::Storage | BufferUsage::TransferDst),
                       BufferMemoryUsage::DeviceLocal};
    BufferDesc dfDesc{dfBytes, static_cast<uint32>(BufferUsage::Storage), BufferMemoryUsage::DeviceLocal};

    const std::string casName = "WorldDF.Cascades." + std::to_string(worldId);
    const std::string dfName = "WorldDF.Buffer." + std::to_string(worldId);
    const RenderGraph::RGBuffer casRG = frame.CreateBuffer(casName.c_str(), casDesc);
    const RenderGraph::RGBuffer dfRG = frame.CreateBuffer(dfName.c_str(), dfDesc);
    if (!casRG.IsValid() || !dfRG.IsValid())
        return false;

    RenderGraph::RGTexture effectiveNormal = normalTex;
    if (!effectiveNormal.IsValid())
        effectiveNormal = CreateFallbackNormalTex(frame, viewId);
    if (!effectiveNormal.IsValid())
        return false;

    if (!m_Pass.DeclareUpdate(frame, cascades, entry->primitives, cfg.resolution, cfg.maxDistance, casRG, dfRG))
        return false;

    TextureDesc outDesc{};
    outDesc.width = width;
    outDesc.height = height;
    outDesc.format = static_cast<uint32_t>(TextureFormat::R16G16B16A16_FLOAT);
    outDesc.usage =
        static_cast<uint32>(TextureUsage::UnorderedAccess | TextureUsage::ShaderResource | TextureUsage::TransferSrc);

    const std::string dfaoName = "WorldDF.DFAO." + std::to_string(viewId);
    const RenderGraph::RGTexture dfaoRG = frame.CreateTexture(dfaoName.c_str(), outDesc);
    if (!dfaoRG.IsValid())
        return false;
    frame.RequireTransferUsage(dfaoRG, TextureUsage::TransferSrc);

    WdfTraceParamsGPU traceParams{};
    traceParams.invViewProj = invViewProj;
    traceParams.originAndMaxDist = Mathematics::Vector4(focusPos.x, focusPos.y, focusPos.z, cfg.traceMaxDistance);
    traceParams.params = Mathematics::Vector4(static_cast<float>(cfg.resolution),
                                              static_cast<float>(cascades.size()),
                                              cfg.maxDistance,
                                              cfg.coneBias);
    if (!m_Pass.DeclareDFAO(frame, casRG, dfRG, depthTex, effectiveNormal, traceParams, width, height, dfaoRG))
        return false;
    frame.MarkOutput(dfaoRG);
    if (outDfao)
        *outDfao = dfaoRG;

    if (cfg.traceSunShadow)
    {
        const std::string sunName = "WorldDF.SunShadow." + std::to_string(viewId);
        const RenderGraph::RGTexture sunRG = frame.CreateTexture(sunName.c_str(), outDesc);
        if (sunRG.IsValid())
        {
            WdfSunShadowParamsGPU sunParams{};
            sunParams.invViewProj = invViewProj;
            sunParams.sunDirAndTanAngle = Mathematics::Vector4(sunDir.x, sunDir.y, sunDir.z, cfg.sunTanAngle);
            sunParams.params = Mathematics::Vector4(static_cast<float>(cfg.resolution),
                                                    static_cast<float>(cascades.size()),
                                                    cfg.maxDistance,
                                                    cfg.traceMaxDistance);
            if (m_Pass.DeclareSunFarShadow(frame, casRG, dfRG, depthTex, effectiveNormal, sunParams, width, height, sunRG))
            {
                frame.MarkOutput(sunRG);
                if (outFarShadow)
                    *outFarShadow = sunRG;
            }
        }
    }

    ++m_DispatchedFrameCount;
    return true;
}

} // namespace GameEngine::Engine::Renderer
