#include "Rendering/RayTracing/RayTracingPipeline.h"

#include <bit>
#include <cstring>
#include <limits>
#include <string_view>

namespace GameEngine
{
namespace Rendering
{
namespace
{

bool AddChecked(uint64_t a, uint64_t b, uint64_t& out)
{
    if (a > std::numeric_limits<uint64_t>::max() - b)
    {
        return false;
    }
    out = a + b;
    return true;
}

bool MultiplyChecked(uint64_t a, uint64_t b, uint64_t& out)
{
    if (a != 0u && b > std::numeric_limits<uint64_t>::max() / a)
    {
        return false;
    }
    out = a * b;
    return true;
}

bool AlignUpChecked(uint64_t value, uint64_t alignment, uint64_t& out)
{
    if (alignment == 0u || (alignment & (alignment - 1u)) != 0u)
    {
        return false;
    }
    const uint64_t mask = alignment - 1u;
    uint64_t biased = 0u;
    if (!AddChecked(value, mask, biased))
    {
        return false;
    }
    out = biased & ~mask;
    return true;
}

bool IsGeneralStage(RayTracingShaderStage stage)
{
    return stage == RayTracingShaderStage::RayGen ||
           stage == RayTracingShaderStage::Miss ||
           stage == RayTracingShaderStage::Callable;
}

bool PlaceOptionalRegion(uint64_t& cursor,
                         uint32_t entryCount,
                         uint64_t stride,
                         uint64_t baseAlignment,
                         ShaderBindingTableRegion& outRegion,
                         std::string* outError,
                         std::string_view label)
{
    outRegion = {};
    if (entryCount == 0u)
    {
        return true;
    }

    uint64_t offset = 0u;
    if (!AlignUpChecked(cursor, baseAlignment, offset))
    {
        SetRayTracingError(outError, std::string(label) + " region offset alignment overflow");
        return false;
    }

    uint64_t size = 0u;
    if (!MultiplyChecked(stride, entryCount, size))
    {
        SetRayTracingError(outError, std::string(label) + " region size overflow");
        return false;
    }

    uint64_t nextCursor = 0u;
    if (!AddChecked(offset, size, nextCursor))
    {
        SetRayTracingError(outError, std::string(label) + " region end offset overflow");
        return false;
    }

    outRegion.Offset = offset;
    outRegion.Stride = stride;
    outRegion.Size = size;
    outRegion.EntryCount = entryCount;
    cursor = nextCursor;
    return true;
}

} // namespace

uint32_t RayTracingShaderStageToMask(RayTracingShaderStage stage)
{
    switch (stage)
    {
    case RayTracingShaderStage::RayGen:       return kShaderStageRayGen;
    case RayTracingShaderStage::Miss:         return kShaderStageMiss;
    case RayTracingShaderStage::ClosestHit:   return kShaderStageClosestHit;
    case RayTracingShaderStage::AnyHit:       return kShaderStageAnyHit;
    case RayTracingShaderStage::Intersection: return kShaderStageIntersection;
    case RayTracingShaderStage::Callable:     return kShaderStageCallable;
    }
    return 0u;
}

bool ValidateRayTracingPipelineDesc(const RayTracingPipelineDesc& desc,
                                    const RayTracingPipelineCapabilities& caps,
                                    std::string* outError)
{
    if (desc.Stages.empty())
    {
        SetRayTracingError(outError, "RayTracingPipelineDesc must declare at least one shader stage");
        return false;
    }
    if (desc.Groups.empty())
    {
        SetRayTracingError(outError, "RayTracingPipelineDesc must declare at least one shader group");
        return false;
    }
    if (desc.MaxRayRecursionDepth == 0u)
    {
        SetRayTracingError(outError, "MaxRayRecursionDepth must be at least 1");
        return false;
    }
    if (caps.MaxRayRecursionDepth > 0u && desc.MaxRayRecursionDepth > caps.MaxRayRecursionDepth)
    {
        SetRayTracingError(outError, "MaxRayRecursionDepth exceeds device limit");
        return false;
    }
    if (caps.SupportsRayTracingPipeline && caps.MaxRayRecursionDepth == 0u)
    {
        SetRayTracingError(outError, "Device reports ray-tracing pipeline support with zero MaxRayRecursionDepth");
        return false;
    }
    if ((desc.PushConstantSize % 4u) != 0u)
    {
        SetRayTracingError(outError, "PushConstantSize must be a multiple of 4 bytes");
        return false;
    }

    const size_t stageCount = desc.Stages.size();
    for (size_t i = 0; i < stageCount; ++i)
    {
        const RayTracingShaderStageDesc& stage = desc.Stages[i];
        if (stage.SpirvBytecode.empty())
        {
            SetRayTracingError(outError, "Ray-tracing shader stage has empty SPIR-V bytecode");
            return false;
        }
        if ((stage.SpirvBytecode.size() % 4u) != 0u)
        {
            SetRayTracingError(outError, "Ray-tracing shader stage SPIR-V bytecode size must be a multiple of 4 bytes");
            return false;
        }
        if (stage.EntryPoint.empty())
        {
            SetRayTracingError(outError, "Ray-tracing shader stage entry point must not be empty");
            return false;
        }
    }

    uint32_t rayGenGroupCount = 0u;
    for (const RayTracingShaderGroupDesc& group : desc.Groups)
    {
        switch (group.Type)
        {
        case RayTracingShaderGroupType::General:
            if (group.GeneralShader == kInvalidRayTracingShaderIndex || group.GeneralShader >= stageCount)
            {
                SetRayTracingError(outError, "General shader group references an out-of-range shader stage index");
                return false;
            }
            if (group.ClosestHitShader != kInvalidRayTracingShaderIndex ||
                group.AnyHitShader != kInvalidRayTracingShaderIndex ||
                group.IntersectionShader != kInvalidRayTracingShaderIndex)
            {
                SetRayTracingError(outError, "General shader group must not specify hit or intersection shaders");
                return false;
            }
            if (!IsGeneralStage(desc.Stages[group.GeneralShader].Stage))
            {
                SetRayTracingError(outError, "General shader group must reference a RayGen, Miss, or Callable stage");
                return false;
            }
            if (desc.Stages[group.GeneralShader].Stage == RayTracingShaderStage::RayGen)
            {
                ++rayGenGroupCount;
            }
            break;

        case RayTracingShaderGroupType::TrianglesHitGroup:
            if (group.GeneralShader != kInvalidRayTracingShaderIndex ||
                group.IntersectionShader != kInvalidRayTracingShaderIndex)
            {
                SetRayTracingError(outError, "TrianglesHitGroup must not specify general or intersection shaders");
                return false;
            }
            if (group.ClosestHitShader != kInvalidRayTracingShaderIndex)
            {
                if (group.ClosestHitShader >= stageCount ||
                    desc.Stages[group.ClosestHitShader].Stage != RayTracingShaderStage::ClosestHit)
                {
                    SetRayTracingError(outError, "TrianglesHitGroup ClosestHitShader index is invalid or wrong stage");
                    return false;
                }
            }
            if (group.AnyHitShader != kInvalidRayTracingShaderIndex)
            {
                if (group.AnyHitShader >= stageCount ||
                    desc.Stages[group.AnyHitShader].Stage != RayTracingShaderStage::AnyHit)
                {
                    SetRayTracingError(outError, "TrianglesHitGroup AnyHitShader index is invalid or wrong stage");
                    return false;
                }
            }
            break;

        case RayTracingShaderGroupType::ProceduralHitGroup:
            if (group.GeneralShader != kInvalidRayTracingShaderIndex)
            {
                SetRayTracingError(outError, "ProceduralHitGroup must not specify a general shader");
                return false;
            }
            if (group.IntersectionShader == kInvalidRayTracingShaderIndex ||
                group.IntersectionShader >= stageCount ||
                desc.Stages[group.IntersectionShader].Stage != RayTracingShaderStage::Intersection)
            {
                SetRayTracingError(outError, "ProceduralHitGroup requires a valid Intersection stage index");
                return false;
            }
            if (group.ClosestHitShader != kInvalidRayTracingShaderIndex)
            {
                if (group.ClosestHitShader >= stageCount ||
                    desc.Stages[group.ClosestHitShader].Stage != RayTracingShaderStage::ClosestHit)
                {
                    SetRayTracingError(outError, "ProceduralHitGroup ClosestHitShader index is invalid or wrong stage");
                    return false;
                }
            }
            if (group.AnyHitShader != kInvalidRayTracingShaderIndex)
            {
                if (group.AnyHitShader >= stageCount ||
                    desc.Stages[group.AnyHitShader].Stage != RayTracingShaderStage::AnyHit)
                {
                    SetRayTracingError(outError, "ProceduralHitGroup AnyHitShader index is invalid or wrong stage");
                    return false;
                }
            }
            break;

        default:
            SetRayTracingError(outError, "Unknown RayTracingShaderGroupType");
            return false;
        }
    }

    if (rayGenGroupCount == 0u)
    {
        SetRayTracingError(outError, "RayTracingPipelineDesc must include at least one RayGen shader group");
        return false;
    }

    return true;
}

bool ComputeShaderBindingTableLayout(const RayTracingPipelineCapabilities& caps,
                                     const ShaderBindingTableCounts& counts,
                                     ShaderBindingTableLayout& outLayout,
                                     std::string* outError)
{
    outLayout = {};

    if (caps.ShaderGroupHandleSize == 0u)
    {
        SetRayTracingError(outError, "ShaderGroupHandleSize must be greater than zero");
        return false;
    }
    if (!std::has_single_bit(caps.ShaderGroupHandleAlignment))
    {
        SetRayTracingError(outError, "ShaderGroupHandleAlignment must be a non-zero power of two");
        return false;
    }
    if (!std::has_single_bit(caps.ShaderGroupBaseAlignment))
    {
        SetRayTracingError(outError, "ShaderGroupBaseAlignment must be a non-zero power of two");
        return false;
    }
    if (caps.ShaderGroupBaseAlignment < caps.ShaderGroupHandleAlignment)
    {
        SetRayTracingError(outError, "ShaderGroupBaseAlignment must be at least ShaderGroupHandleAlignment");
        return false;
    }
    if (counts.RayGenCount == 0u)
    {
        SetRayTracingError(outError, "Shader binding table requires at least one ray-generation entry");
        return false;
    }

    uint64_t recordBytes = 0u;
    if (!AddChecked(caps.ShaderGroupHandleSize, counts.ExtraRecordDataBytes, recordBytes))
    {
        SetRayTracingError(outError, "Shader binding table record byte size overflow");
        return false;
    }

    uint64_t rayGenStride = 0u;
    if (!AlignUpChecked(recordBytes, caps.ShaderGroupBaseAlignment, rayGenStride))
    {
        SetRayTracingError(outError, "Ray-generation SBT stride alignment overflow");
        return false;
    }

    uint64_t regionStride = 0u;
    if (!AlignUpChecked(recordBytes, caps.ShaderGroupHandleAlignment, regionStride))
    {
        SetRayTracingError(outError, "Shader binding table entry stride alignment overflow");
        return false;
    }

    ShaderBindingTableLayout layout{};
    layout.HandleSize = caps.ShaderGroupHandleSize;
    layout.HandleAlignment = caps.ShaderGroupHandleAlignment;
    layout.BaseAlignment = caps.ShaderGroupBaseAlignment;

    uint64_t cursor = 0u;
    if (!PlaceOptionalRegion(cursor, counts.RayGenCount, rayGenStride, caps.ShaderGroupBaseAlignment,
                             layout.RayGen, outError, "RayGen") ||
        !PlaceOptionalRegion(cursor, counts.MissCount, regionStride, caps.ShaderGroupBaseAlignment,
                             layout.Miss, outError, "Miss") ||
        !PlaceOptionalRegion(cursor, counts.HitGroupCount, regionStride, caps.ShaderGroupBaseAlignment,
                             layout.HitGroup, outError, "HitGroup") ||
        !PlaceOptionalRegion(cursor, counts.CallableCount, regionStride, caps.ShaderGroupBaseAlignment,
                             layout.Callable, outError, "Callable"))
    {
        return false;
    }

    uint64_t totalSize = 0u;
    if (!AlignUpChecked(cursor, caps.ShaderGroupBaseAlignment, totalSize))
    {
        SetRayTracingError(outError, "Shader binding table total buffer size overflow");
        return false;
    }

    layout.TotalSizeBytes = totalSize;
    outLayout = layout;
    return true;
}

bool WriteShaderBindingTable(const IRayTracingPipeline& pipeline,
                             const ShaderBindingTableLayout& layout,
                             std::span<const uint32_t> rayGenGroups,
                             std::span<const uint32_t> missGroups,
                             std::span<const uint32_t> hitGroups,
                             std::span<const uint32_t> callableGroups,
                             std::span<uint8_t> outBuffer,
                             std::string* outError)
{
    if (!pipeline.IsValid())
    {
        SetRayTracingError(outError, "Cannot write SBT from an invalid ray-tracing pipeline");
        return false;
    }

    const uint32_t handleSize = pipeline.GetShaderGroupHandleSize();
    if (handleSize == 0u || handleSize != layout.HandleSize)
    {
        SetRayTracingError(outError, "Pipeline shader group handle size does not match SBT layout");
        return false;
    }
    if (layout.TotalSizeBytes == 0u || outBuffer.size() < layout.TotalSizeBytes)
    {
        SetRayTracingError(outError, "Destination SBT buffer is smaller than layout.TotalSizeBytes");
        return false;
    }

    const uint32_t groupCount = pipeline.GetShaderGroupCount();
    auto writeRegion = [&pipeline, &layout, outBuffer, outError, handleSize, groupCount](
                           const ShaderBindingTableRegion& region,
                           std::span<const uint32_t> groups,
                           std::string_view label) -> bool
    {
        if (groups.size() != region.EntryCount)
        {
            SetRayTracingError(outError, std::string(label) + " group count does not match SBT region entry count");
            return false;
        }
        if (groups.empty())
        {
            return true;
        }
        if (region.Stride < handleSize)
        {
            SetRayTracingError(outError, std::string(label) + " SBT region stride is smaller than handle size");
            return false;
        }
        for (size_t entryIndex = 0; entryIndex < groups.size(); ++entryIndex)
        {
            const uint32_t groupIndex = groups[entryIndex];
            if (groupIndex >= groupCount)
            {
                SetRayTracingError(outError, std::string(label) + " SBT group index exceeds pipeline group count");
                return false;
            }
            const uint64_t offsetInRegion = static_cast<uint64_t>(entryIndex) * region.Stride;
            if (offsetInRegion > region.Size || region.Size - offsetInRegion < handleSize)
            {
                SetRayTracingError(outError, std::string(label) + " SBT entry exceeds region byte size");
                return false;
            }
            const uint64_t dstOffset = region.Offset + offsetInRegion;
            if (dstOffset > layout.TotalSizeBytes || layout.TotalSizeBytes - dstOffset < handleSize)
            {
                SetRayTracingError(outError, std::string(label) + " SBT entry exceeds total buffer size");
                return false;
            }
            const std::span<uint8_t> dstSlice = outBuffer.subspan(static_cast<size_t>(dstOffset), handleSize);
            if (!pipeline.GetShaderGroupHandles(groupIndex, 1u, dstSlice))
            {
                SetRayTracingError(outError, std::string(label) + " failed to copy shader group handle");
                return false;
            }
        }
        return true;
    };

    std::memset(outBuffer.data(), 0, static_cast<size_t>(layout.TotalSizeBytes));
    return writeRegion(layout.RayGen, rayGenGroups, "RayGen") &&
           writeRegion(layout.Miss, missGroups, "Miss") &&
           writeRegion(layout.HitGroup, hitGroups, "HitGroup") &&
           writeRegion(layout.Callable, callableGroups, "Callable");
}

} // namespace Rendering
} // namespace GameEngine
