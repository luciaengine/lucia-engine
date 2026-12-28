#include "Rendering/RayTracing/RayTracingPipeline.h"

#include <limits>
#include <string_view>

namespace GameEngine
{
namespace Rendering
{
namespace
{

void SetError(std::string* outError, std::string_view message)
{
    if (outError != nullptr)
    {
        outError->assign(message);
    }
}

bool IsPowerOfTwo(uint32_t value)
{
    return value != 0u && (value & (value - 1u)) == 0u;
}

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
        SetError(outError, std::string(label) + " region offset alignment overflow");
        return false;
    }

    uint64_t size = 0u;
    if (!MultiplyChecked(stride, entryCount, size))
    {
        SetError(outError, std::string(label) + " region size overflow");
        return false;
    }

    uint64_t nextCursor = 0u;
    if (!AddChecked(offset, size, nextCursor))
    {
        SetError(outError, std::string(label) + " region end offset overflow");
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
        SetError(outError, "RayTracingPipelineDesc must declare at least one shader stage");
        return false;
    }
    if (desc.Groups.empty())
    {
        SetError(outError, "RayTracingPipelineDesc must declare at least one shader group");
        return false;
    }
    if (desc.MaxRayRecursionDepth == 0u)
    {
        SetError(outError, "MaxRayRecursionDepth must be at least 1");
        return false;
    }
    if (caps.MaxRayRecursionDepth > 0u && desc.MaxRayRecursionDepth > caps.MaxRayRecursionDepth)
    {
        SetError(outError, "MaxRayRecursionDepth exceeds device limit");
        return false;
    }
    if (caps.SupportsRayTracingPipeline && caps.MaxRayRecursionDepth == 0u)
    {
        SetError(outError, "Device reports ray-tracing pipeline support with zero MaxRayRecursionDepth");
        return false;
    }
    if ((desc.PushConstantSize % 4u) != 0u)
    {
        SetError(outError, "PushConstantSize must be a multiple of 4 bytes");
        return false;
    }

    const size_t stageCount = desc.Stages.size();
    for (size_t i = 0; i < stageCount; ++i)
    {
        const RayTracingShaderStageDesc& stage = desc.Stages[i];
        if (stage.SpirvBytecode.empty())
        {
            SetError(outError, "Ray-tracing shader stage has empty SPIR-V bytecode");
            return false;
        }
        if ((stage.SpirvBytecode.size() % 4u) != 0u)
        {
            SetError(outError, "Ray-tracing shader stage SPIR-V bytecode size must be a multiple of 4 bytes");
            return false;
        }
        if (stage.EntryPoint.empty())
        {
            SetError(outError, "Ray-tracing shader stage entry point must not be empty");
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
                SetError(outError, "General shader group references an out-of-range shader stage index");
                return false;
            }
            if (group.ClosestHitShader != kInvalidRayTracingShaderIndex ||
                group.AnyHitShader != kInvalidRayTracingShaderIndex ||
                group.IntersectionShader != kInvalidRayTracingShaderIndex)
            {
                SetError(outError, "General shader group must not specify hit or intersection shaders");
                return false;
            }
            if (!IsGeneralStage(desc.Stages[group.GeneralShader].Stage))
            {
                SetError(outError, "General shader group must reference a RayGen, Miss, or Callable stage");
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
                SetError(outError, "TrianglesHitGroup must not specify general or intersection shaders");
                return false;
            }
            if (group.ClosestHitShader != kInvalidRayTracingShaderIndex)
            {
                if (group.ClosestHitShader >= stageCount ||
                    desc.Stages[group.ClosestHitShader].Stage != RayTracingShaderStage::ClosestHit)
                {
                    SetError(outError, "TrianglesHitGroup ClosestHitShader index is invalid or wrong stage");
                    return false;
                }
            }
            if (group.AnyHitShader != kInvalidRayTracingShaderIndex)
            {
                if (group.AnyHitShader >= stageCount ||
                    desc.Stages[group.AnyHitShader].Stage != RayTracingShaderStage::AnyHit)
                {
                    SetError(outError, "TrianglesHitGroup AnyHitShader index is invalid or wrong stage");
                    return false;
                }
            }
            break;

        case RayTracingShaderGroupType::ProceduralHitGroup:
            if (group.GeneralShader != kInvalidRayTracingShaderIndex)
            {
                SetError(outError, "ProceduralHitGroup must not specify a general shader");
                return false;
            }
            if (group.IntersectionShader == kInvalidRayTracingShaderIndex ||
                group.IntersectionShader >= stageCount ||
                desc.Stages[group.IntersectionShader].Stage != RayTracingShaderStage::Intersection)
            {
                SetError(outError, "ProceduralHitGroup requires a valid Intersection stage index");
                return false;
            }
            if (group.ClosestHitShader != kInvalidRayTracingShaderIndex)
            {
                if (group.ClosestHitShader >= stageCount ||
                    desc.Stages[group.ClosestHitShader].Stage != RayTracingShaderStage::ClosestHit)
                {
                    SetError(outError, "ProceduralHitGroup ClosestHitShader index is invalid or wrong stage");
                    return false;
                }
            }
            if (group.AnyHitShader != kInvalidRayTracingShaderIndex)
            {
                if (group.AnyHitShader >= stageCount ||
                    desc.Stages[group.AnyHitShader].Stage != RayTracingShaderStage::AnyHit)
                {
                    SetError(outError, "ProceduralHitGroup AnyHitShader index is invalid or wrong stage");
                    return false;
                }
            }
            break;

        default:
            SetError(outError, "Unknown RayTracingShaderGroupType");
            return false;
        }
    }

    if (rayGenGroupCount == 0u)
    {
        SetError(outError, "RayTracingPipelineDesc must include at least one RayGen shader group");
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
        SetError(outError, "ShaderGroupHandleSize must be greater than zero");
        return false;
    }
    if (!IsPowerOfTwo(caps.ShaderGroupHandleAlignment))
    {
        SetError(outError, "ShaderGroupHandleAlignment must be a non-zero power of two");
        return false;
    }
    if (!IsPowerOfTwo(caps.ShaderGroupBaseAlignment))
    {
        SetError(outError, "ShaderGroupBaseAlignment must be a non-zero power of two");
        return false;
    }
    if (caps.ShaderGroupBaseAlignment < caps.ShaderGroupHandleAlignment)
    {
        SetError(outError, "ShaderGroupBaseAlignment must be at least ShaderGroupHandleAlignment");
        return false;
    }
    if (counts.RayGenCount == 0u)
    {
        SetError(outError, "Shader binding table requires at least one ray-generation entry");
        return false;
    }

    uint64_t recordBytes = 0u;
    if (!AddChecked(caps.ShaderGroupHandleSize, counts.ExtraRecordDataBytes, recordBytes))
    {
        SetError(outError, "Shader binding table record byte size overflow");
        return false;
    }

    uint64_t rayGenStride = 0u;
    if (!AlignUpChecked(recordBytes, caps.ShaderGroupBaseAlignment, rayGenStride))
    {
        SetError(outError, "Ray-generation SBT stride alignment overflow");
        return false;
    }

    uint64_t regionStride = 0u;
    if (!AlignUpChecked(recordBytes, caps.ShaderGroupHandleAlignment, regionStride))
    {
        SetError(outError, "Shader binding table entry stride alignment overflow");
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
        SetError(outError, "Shader binding table total buffer size overflow");
        return false;
    }

    layout.TotalSizeBytes = totalSize;
    outLayout = layout;
    return true;
}

} // namespace Rendering
} // namespace GameEngine
