#include "Engine/Rendering/SkinnedMeshletBoundsPass.h"

#include "Mathematics/Interpolation.h"
#include "Rendering/Core/CommandList.h"
#include "Rendering/Core/Pipeline/PipelineDescTranslator.h"
#include "Rendering/ShaderCache/ShaderPackageIO.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstring>
#include <string>
#include <utility>

namespace GameEngine::Engine::Renderer
{

using namespace GameEngine::Rendering;

std::vector<SkinnedMeshletDescGPU> BuildSkinnedMeshletDescs(
    const MeshletGeometry& geometry,
    const std::span<const std::array<uint32, 4>> vertexJointIndices,
    const std::span<const Mathematics::Vector4> vertexJointWeights,
    const float paddingRadius,
    const float baseLodError)
{
    constexpr uint32 kVertexInfluenceCount = 4u;
    const float safePaddingRadius =
        (std::isfinite(paddingRadius) && paddingRadius > 0.0f) ? paddingRadius : 0.0f;
    const float safeBaseLodError =
        (std::isfinite(baseLodError) && baseLodError > 0.0f) ? baseLodError : 0.0f;

    std::vector<SkinnedMeshletDescGPU> result;
    result.reserve(geometry.Ranges.size());

    const size_t vertexCount = std::min(vertexJointIndices.size(), vertexJointWeights.size());
    std::vector<std::pair<uint32, double>> jointWeights;
    for (const MeshletGeometry::Range& range : geometry.Ranges)
    {
        SkinnedMeshletDescGPU desc{};
        desc.restMin = range.MinBounds;
        desc.restMax = range.MaxBounds;
        desc.paddingRadius = safePaddingRadius;
        desc.baseLodError = safeBaseLodError;

        if (vertexCount > 0u && range.VertexCount > 0u)
        {
            jointWeights.clear();
            const uint32 vertexEnd = std::min<uint32>(
                range.FirstVertex + range.VertexCount,
                static_cast<uint32>(geometry.Vertices.size()));
            for (uint32 vertexCursor = range.FirstVertex; vertexCursor < vertexEnd; ++vertexCursor)
            {
                const uint32 vertexIndex = geometry.Vertices[vertexCursor];
                if (vertexIndex >= vertexCount)
                    continue;

                const std::array<uint32, 4>& jointSet = vertexJointIndices[vertexIndex];
                const Mathematics::Vector4& weightVec = vertexJointWeights[vertexIndex];
                double vertexWeightSum = 0.0;
                for (uint32 lane = 0u; lane < kVertexInfluenceCount; ++lane)
                {
                    const float rawWeight = weightVec[lane];
                    if (std::isfinite(rawWeight) && rawWeight > 0.0f)
                        vertexWeightSum += static_cast<double>(rawWeight);
                }
                if (!(vertexWeightSum > 0.0) || !std::isfinite(vertexWeightSum))
                    continue;

                const double invVertexWeightSum = 1.0 / vertexWeightSum;
                for (uint32 lane = 0u; lane < kVertexInfluenceCount; ++lane)
                {
                    const float rawWeight = weightVec[lane];
                    if (!std::isfinite(rawWeight) || rawWeight <= 0.0f)
                        continue;

                    // Normalize each vertex's influence sum so unnormalized weights cannot skew ranking.
                    const float normalizedWeight =
                        Math::Clamp01(static_cast<float>(static_cast<double>(rawWeight) * invVertexWeightSum));
                    if (normalizedWeight <= 0.0f)
                        continue;

                    const uint32 jointIndex = jointSet[lane];
                    auto existing = std::find_if(jointWeights.begin(), jointWeights.end(),
                                                 [jointIndex](const auto& entry) { return entry.first == jointIndex; });
                    if (existing != jointWeights.end())
                        existing->second += static_cast<double>(normalizedWeight);
                    else
                        jointWeights.emplace_back(jointIndex, static_cast<double>(normalizedWeight));
                }
            }

            std::sort(jointWeights.begin(), jointWeights.end(),
                      [](const auto& left, const auto& right)
                      {
                          if (left.second != right.second)
                              return left.second > right.second;
                          return left.first < right.first;
                      });

            const uint32 pickCount = static_cast<uint32>(
                std::min<size_t>(jointWeights.size(), kSkinnedMeshletMaxBones));
            desc.boneCount = pickCount;
            for (uint32 slot = 0u; slot < pickCount; ++slot)
                desc.boneIndices[slot] = jointWeights[slot].first;
        }

        result.push_back(desc);
    }
    return result;
}

SkinnedMeshletBoundsPass::~SkinnedMeshletBoundsPass()
{
    Shutdown();
}

void SkinnedMeshletBoundsPass::Shutdown()
{
    m_PipelineId = {};
    m_Layout = {};
    m_Device = nullptr;
    m_Initialized = false;
}

bool SkinnedMeshletBoundsPass::Initialize(IDevice& device)
{
    Shutdown();
    m_Device = &device;

    constexpr uint32 kBindingCount = 4u;
    constexpr uint32 kOutBoundsBinding = 3u;
    m_Layout = {};
    m_Layout.debugName = "SkinnedMeshletBounds.Set0";
    m_Layout.bindings.reserve(kBindingCount);
    for (uint32 i = 0u; i < kBindingCount; ++i)
    {
        DescriptorBinding b{};
        b.binding = i;
        b.type = DescriptorType::StorageBuffer;
        b.count = 1u;
        b.shaderStages = kShaderStageCompute;
        b.storageReadOnly = (i != kOutBoundsBinding);
        m_Layout.bindings.push_back(b);
    }

    ShaderPackage pkg{};
    std::string err;
    if (!LoadShaderPkg("Shaders/skinned_meshlet_bounds.shaderpkg", device.PreferredShaderSource(), pkg, &err))
    {
        Shutdown();
        return false;
    }
    const auto csIt = pkg.stageBytes.find("cs");
    if (csIt == pkg.stageBytes.end() || csIt->second.empty())
    {
        Shutdown();
        return false;
    }

    PipelineDesc pd{};
    pd.type = PipelineType::Compute;
    pd.computeShader = csIt->second;
    pd.descriptorSetLayouts.push_back(m_Layout);
    pd.pushConstantSize = static_cast<uint32>(sizeof(SkinnedBoundsPushConstants));
    pd.pushConstantStagesMask = kShaderStageCompute;
    pd.debugName = "SkinnedMeshletBounds";
    m_PipelineId = PipelineDescTranslator::InternCompute(device, pd);
    m_Initialized = m_PipelineId.IsValid();
    if (!m_Initialized)
        Shutdown();
    return m_Initialized;
}

bool SkinnedMeshletBoundsPass::Declare(RenderGraph::RGFrame& frame,
                                       const RenderGraph::RGBuffer meshletDescs,
                                       const std::span<const SkinnedMeshletWorkItemGPU> workItems,
                                       const RenderGraph::RGBuffer bonePaletteAtlas,
                                       const RenderGraph::RGBuffer outBounds)
{
    if (!m_Initialized || !m_Device || !meshletDescs.IsValid() ||
        !bonePaletteAtlas.IsValid() || !outBounds.IsValid() || workItems.empty())
        return false;

    const size_t itemBytes = workItems.size() * sizeof(SkinnedMeshletWorkItemGPU);
    const RenderGraph::RGUploadRing::Alloc upload = frame.AllocUpload(itemBytes);
    if (!upload.Valid())
        return false;

    auto* dst = static_cast<SkinnedMeshletWorkItemGPU*>(upload.Ptr);
    uint32 prefix = 0u;
    for (size_t i = 0u; i < workItems.size(); ++i)
    {
        dst[i] = workItems[i];
        dst[i].prefixStart = prefix;
        prefix += dst[i].meshletCount;
    }
    if (prefix == 0u)
        return false;

    const uint32 totalMeshlets = prefix;
    const uint32 workItemCount = static_cast<uint32>(workItems.size());

    const RenderGraph::RGPass pass = frame.AddPass(
        "SkinnedMeshletBounds",
        static_cast<int32_t>(PassPhase::kEarlySetup) + 1,
        [this, meshletDescs, bonePaletteAtlas, outBounds](RenderGraph::RGPassBuilder& builder)
        {
            builder.UsePipeline(m_PipelineId);
            builder.Read(meshletDescs, RenderGraph::RGBufferRead::Storage);
            builder.Read(bonePaletteAtlas, RenderGraph::RGBufferRead::Storage);
            builder.Write(outBounds, RenderGraph::RGBufferWrite::Storage);
        },
        [this, meshletDescs, bonePaletteAtlas, outBounds, upload, totalMeshlets, workItemCount](RenderGraph::RGContext& ctx)
        {
            if (!ctx.Cmd)
                return;

            const PipelineHandle pipe = ctx.GetOrCreatePipelineVariant(m_PipelineId);
            const BufferHandle descsBuf = ctx.GetBuffer(meshletDescs);
            const BufferHandle atlasBuf = ctx.GetBuffer(bonePaletteAtlas);
            const BufferHandle outBuf = ctx.GetBuffer(outBounds);
            if (!pipe.IsValid() || !descsBuf.IsValid() || !atlasBuf.IsValid() || !outBuf.IsValid())
                return;

            DescriptorSetDesc dsDesc{};
            dsDesc.layout = m_Layout;
            dsDesc.transient = true;
            dsDesc.debugName = "SkinnedMeshletBounds.DS0";
            const DescriptorSetHandle ds = m_Device->CreateDescriptorSet(dsDesc);
            if (!ds.IsValid())
                return;

            m_Device->UpdateStorageBufferBinding(ds, 0u, descsBuf, 0u, 0u);
            m_Device->UpdateStorageBufferBinding(ds, 1u, upload.Buffer, upload.Offset,
                                                 static_cast<uint64>(workItemCount) * sizeof(SkinnedMeshletWorkItemGPU));
            m_Device->UpdateStorageBufferBinding(ds, 2u, atlasBuf, 0u, 0u);
            m_Device->UpdateStorageBufferBinding(ds, 3u, outBuf, 0u, 0u);

            const SkinnedBoundsPushConstants pc{totalMeshlets, workItemCount, 0u, 0u};
            ctx.Cmd->SetPipeline(pipe);
            ctx.Cmd->BindDescriptorSet(0u, ds, pipe);
            ctx.Cmd->SetPushConstants(pc);
            ctx.Cmd->Dispatch((totalMeshlets + 63u) / 64u, 1u, 1u);
        });
    return pass.IsValid();
}

} // namespace GameEngine::Engine::Renderer
