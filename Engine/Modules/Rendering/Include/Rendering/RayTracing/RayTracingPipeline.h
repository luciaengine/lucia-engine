#pragma once

#include "Rendering/Core/Device.h"

#include <cstdint>
#include <span>
#include <string>
#include <string_view>
#include <vector>

namespace GameEngine
{
namespace Rendering
{

// Backend-agnostic ray-tracing shader stage mask bits (matching Vulkan bit positions).
inline constexpr uint32_t kShaderStageRayGen = 0x00000100u;
inline constexpr uint32_t kShaderStageAnyHit = 0x00000200u;
inline constexpr uint32_t kShaderStageClosestHit = 0x00000400u;
inline constexpr uint32_t kShaderStageMiss = 0x00000800u;
inline constexpr uint32_t kShaderStageIntersection = 0x00001000u;
inline constexpr uint32_t kShaderStageCallable = 0x00002000u;

inline constexpr uint32_t kInvalidRayTracingShaderIndex = 0xFFFFFFFFu;

/// Runtime capabilities for hardware ray-tracing pipelines and related extensions.
struct RayTracingPipelineCapabilities
{
    bool SupportsRayQuery = false;
    bool SupportsRayTracingPipeline = false;
    bool SupportsShaderExecutionReordering = false;
    bool SupportsOpacityMicromap = false;
    uint32_t ShaderGroupHandleSize = 0;
    uint32_t ShaderGroupHandleAlignment = 0;
    uint32_t ShaderGroupBaseAlignment = 0;
    uint32_t MaxRayRecursionDepth = 0;
    uint32_t MaxDispatchRaysDimension = 0;

    bool operator==(const RayTracingPipelineCapabilities&) const = default;
};

/// Shader stage kinds permitted in a hardware ray-tracing pipeline.
enum class RayTracingShaderStage : uint8_t
{
    RayGen = 0,
    Miss = 1,
    ClosestHit = 2,
    AnyHit = 3,
    Intersection = 4,
    Callable = 5
};

/// Single compiled shader stage contributing to a ray-tracing pipeline.
struct RayTracingShaderStageDesc
{
    RayTracingShaderStage Stage = RayTracingShaderStage::RayGen;
    std::vector<uint8_t> SpirvBytecode;
    std::string EntryPoint = "main";
};

/// Shader group kind inside a ray-tracing pipeline and its shader binding table.
enum class RayTracingShaderGroupType : uint8_t
{
    General = 0,
    TrianglesHitGroup = 1,
    ProceduralHitGroup = 2
};

/// Indices into RayTracingPipelineDesc::Stages defining one shader group.
struct RayTracingShaderGroupDesc
{
    RayTracingShaderGroupType Type = RayTracingShaderGroupType::General;
    uint32_t GeneralShader = kInvalidRayTracingShaderIndex;
    uint32_t ClosestHitShader = kInvalidRayTracingShaderIndex;
    uint32_t AnyHitShader = kInvalidRayTracingShaderIndex;
    uint32_t IntersectionShader = kInvalidRayTracingShaderIndex;
};

/// Creation descriptor for a hardware ray-tracing pipeline.
struct RayTracingPipelineDesc
{
    std::vector<RayTracingShaderStageDesc> Stages;
    std::vector<RayTracingShaderGroupDesc> Groups;
    std::vector<DescriptorSetLayoutDesc> DescriptorSetLayouts;
    uint32_t PushConstantSize = 0;
    uint32_t PushConstantStagesMask = 0;
    uint32_t MaxRayRecursionDepth = 1;
    std::string DebugName;
};

/// Group counts fed into ComputeShaderBindingTableLayout.
struct ShaderBindingTableCounts
{
    uint32_t RayGenCount = 0;
    uint32_t MissCount = 0;
    uint32_t HitGroupCount = 0;
    uint32_t CallableCount = 0;
    uint32_t ExtraRecordDataBytes = 0;
};

/// Offset, stride, and total byte size of one shader binding table section.
struct ShaderBindingTableRegion
{
    uint64_t Offset = 0;
    uint64_t Stride = 0;
    uint64_t Size = 0;
    uint32_t EntryCount = 0;

    bool operator==(const ShaderBindingTableRegion&) const = default;
};

/// Aligned byte layout of a single shader binding table buffer covering all four regions.
struct ShaderBindingTableLayout
{
    ShaderBindingTableRegion RayGen{};
    ShaderBindingTableRegion Miss{};
    ShaderBindingTableRegion HitGroup{};
    ShaderBindingTableRegion Callable{};
    uint64_t TotalSizeBytes = 0;
    uint32_t HandleSize = 0;
    uint32_t HandleAlignment = 0;
    uint32_t BaseAlignment = 0;

    bool operator==(const ShaderBindingTableLayout&) const = default;
};

/// Device-buffer slice referencing one shader binding table region for TraceRays.
struct ShaderBindingTableBufferRegion
{
    BufferHandle Buffer{};
    uint64_t Offset = 0;
    uint64_t Stride = 0;
    uint64_t Size = 0;
};

/// Arguments for CommandList::TraceRays.
struct DispatchRaysDesc
{
    ShaderBindingTableBufferRegion RayGen{};
    ShaderBindingTableBufferRegion Miss{};
    ShaderBindingTableBufferRegion HitGroup{};
    ShaderBindingTableBufferRegion Callable{};
    uint32_t Width = 0;
    uint32_t Height = 0;
    uint32_t Depth = 1;
};

/// Writes @p message to @p outError when non-null.
inline void SetRayTracingError(std::string* outError, std::string_view message)
{
    if (outError != nullptr)
    {
        outError->assign(message);
    }
}

/// Maps a ray-tracing stage enum value to its backend-agnostic kShaderStage* bit.
uint32_t RayTracingShaderStageToMask(RayTracingShaderStage stage);

/// Validates pipeline stages, group indices, stage-type matching, push-constant alignment,
/// and recursion depth against @p caps. Returns false and writes a diagnostic message to
/// @p outError (when non-null) on the first violation.
bool ValidateRayTracingPipelineDesc(const RayTracingPipelineDesc& desc,
                                    const RayTracingPipelineCapabilities& caps,
                                    std::string* outError = nullptr);

/// Computes aligned offsets, strides, and total buffer size for a shader binding table with
/// overflow checks across all four regions. Ray-generation entries are stride-aligned to
/// ShaderGroupBaseAlignment so each entry offset satisfies base-alignment requirements when
/// launched individually (size == stride). Returns false and writes @p outError on invalid
/// handle/alignment parameters, missing raygen entries, or arithmetic overflow.
bool ComputeShaderBindingTableLayout(const RayTracingPipelineCapabilities& caps,
                                     const ShaderBindingTableCounts& counts,
                                     ShaderBindingTableLayout& outLayout,
                                     std::string* outError = nullptr);

/// Abstract hardware ray-tracing pipeline owning compiled shader groups and handles.
/// Lifetime: must be destroyed before the owning IDevice shuts down or rebuilds.
class IRayTracingPipeline
{
  public:
    virtual ~IRayTracingPipeline() = default;

    virtual bool IsValid() const = 0;
    virtual uint32_t GetShaderGroupCount() const = 0;
    virtual uint32_t GetShaderGroupHandleSize() const = 0;
    virtual bool GetShaderGroupHandles(uint32_t firstGroup,
                                       uint32_t groupCount,
                                       std::span<uint8_t> outHandles) const = 0;
    virtual const ShaderBindingTableLayout& GetDefaultSbtLayout() const = 0;
};

/// Packs shader group handles from @p pipeline into @p outBuffer according to
/// @p layout and the requested group indices for each SBT region.
/// Zero-initializes layout.TotalSizeBytes bytes in @p outBuffer before writing handles.
/// Returns false and writes @p outError (when non-null) on buffer undersize, region
/// count mismatch, out-of-range group index, or handle retrieval failure.
bool WriteShaderBindingTable(const IRayTracingPipeline& pipeline,
                             const ShaderBindingTableLayout& layout,
                             std::span<const uint32_t> rayGenGroups,
                             std::span<const uint32_t> missGroups,
                             std::span<const uint32_t> hitGroups,
                             std::span<const uint32_t> callableGroups,
                             std::span<uint8_t> outBuffer,
                             std::string* outError = nullptr);

/// Null/unsupported fallback returned or instantiated when hardware ray-tracing pipelines
/// are unavailable (for example, devices offering only ray query).
class NullRayTracingPipeline final : public IRayTracingPipeline
{
  public:
    bool IsValid() const override { return false; }
    uint32_t GetShaderGroupCount() const override { return 0; }
    uint32_t GetShaderGroupHandleSize() const override { return 0; }
    bool GetShaderGroupHandles(uint32_t firstGroup,
                               uint32_t groupCount,
                               std::span<uint8_t> outHandles) const override
    {
        (void)firstGroup;
        (void)groupCount;
        (void)outHandles;
        return false;
    }
    const ShaderBindingTableLayout& GetDefaultSbtLayout() const override { return m_EmptyLayout; }

  private:
    ShaderBindingTableLayout m_EmptyLayout{};
};

} // namespace Rendering
} // namespace GameEngine
