#pragma once

#include <cstdint>
#include <string_view>

namespace GameEngine::ShaderGraph
{

enum class SgComputeCollective : uint8_t
{
    PrefixSum,
    ReduceSum,
    Compact,
    Sort,
};

struct SgComputeCollectiveSpec
{
    SgComputeCollective Operation;
    std::string_view NodeType;
    std::string_view DisplayName;
    const char* SourceBinding;

    uint64_t TargetElements(uint64_t sourceElements) const
    {
        switch (Operation)
        {
        case SgComputeCollective::ReduceSum: return 1;
        case SgComputeCollective::Compact: return sourceElements + 1;
        default: return sourceElements;
        }
    }
};

inline constexpr uint32_t kSgComputeCollectiveCapacity = 128;
inline constexpr SgComputeCollectiveSpec kSgComputeCollectives[] = {
    {SgComputeCollective::PrefixSum, "ComputePrefixSum", "Compute Prefix Sum", "GraphPrefixSource"},
    {SgComputeCollective::ReduceSum, "ComputeReduceSum", "Compute Sum Reduction", "GraphReduceSource"},
    {SgComputeCollective::Compact, "ComputeCompact", "Compute Stable Compaction", "GraphCompactSource"},
    {SgComputeCollective::Sort, "ComputeSort", "Compute Sort", "GraphSortSource"},
};

} // namespace GameEngine::ShaderGraph
