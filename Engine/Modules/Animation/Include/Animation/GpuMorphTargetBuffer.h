#pragma once

#include "Mathematics/Vector3.h"

#include <cstddef>
#include <cstdint>
#include <span>
#include <string>
#include <vector>

namespace GameEngine::Animation
{

/// GPU-pinned std430 layout matching MorphInstanceHeader in animation_skinning.comp (binding 7).
struct alignas(16) GpuMorphInstanceHeader
{
    uint32_t VertexOffset = 0u;
    uint32_t VertexCount = 0u;
    uint32_t RangeOffset = 0u;
    uint32_t DeltaOffset = 0u;
    uint32_t WeightOffset = 0u;
    uint32_t TargetCount = 0u;
    uint32_t Pad0 = 0u;
    uint32_t Pad1 = 0u;
};
static_assert(sizeof(GpuMorphInstanceHeader) == 32u, "GpuMorphInstanceHeader must match std430 layout");

/// GPU-pinned std430 layout matching uvec2 entries in MorphVertexRangesSSBO (binding 8).
struct alignas(8) GpuMorphVertexRange
{
    uint32_t Offset = 0u;
    uint32_t Count = 0u;
};
static_assert(sizeof(GpuMorphVertexRange) == 8u, "GpuMorphVertexRange must match std430 uvec2 layout");

/// GPU-pinned std430 layout matching MorphDelta in animation_skinning.comp (binding 9).
struct alignas(16) GpuMorphDeltaEntry
{
    float PosAndTarget[4] = {0.0f, 0.0f, 0.0f, 0.0f};   // xyz = position delta, w = bit_cast<float>(targetIndex)
    float NormAndVertex[4] = {0.0f, 0.0f, 0.0f, 0.0f};  // xyz = normal delta,   w = bit_cast<float>(vertexIndex)
    float TanAndPad[4] = {0.0f, 0.0f, 0.0f, 0.0f};      // xyz = tangent delta,  w = 0.0
};
static_assert(sizeof(GpuMorphDeltaEntry) == 48u, "GpuMorphDeltaEntry must match std430 layout");

/// CPU authoring delta for one vertex inside a single morph target.
struct GpuMorphVertexDelta
{
    uint32_t VertexIndex = 0u;
    Mathematics::Vector3 PositionDelta{0.0f, 0.0f, 0.0f};
    Mathematics::Vector3 NormalDelta{0.0f, 0.0f, 0.0f};
    Mathematics::Vector3 TangentDelta{0.0f, 0.0f, 0.0f};
};

/// Named collection of sparse vertex deltas for a single morph target.
struct GpuMorphTargetInput
{
    std::string Name;
    std::vector<GpuMorphVertexDelta> Deltas;
};

/// Packs sparse morph targets into a per-vertex CSR buffer for race-free,
/// atomic-free GPU compute evaluation fused before skinning in
/// animation_skinning.comp. Keeps an exact CPU fallback evaluation method.
class GpuMorphTargetBuffer
{
public:
    /// Build CSR vertex ranges and packed delta entries from sparse morph targets.
    /// Deltas whose max component magnitude is <= epsilon are filtered out.
    /// Returns false (and preserves previous state) if any VertexIndex >= vertexCount
    /// or contains non-finite delta values.
    bool Build(uint32_t vertexCount,
               std::span<const GpuMorphTargetInput> targets,
               float epsilon = 1e-6f);

    void Clear();

    bool IsEmpty() const { return m_Deltas.empty(); }
    uint32_t GetVertexCount() const { return m_VertexCount; }
    uint32_t GetTargetCount() const { return static_cast<uint32_t>(m_TargetNames.size()); }
    uint32_t GetDeltaCount() const { return static_cast<uint32_t>(m_Deltas.size()); }

    std::span<const GpuMorphVertexRange> GetVertexRanges() const { return m_VertexRanges; }
    std::span<const GpuMorphDeltaEntry> GetDeltas() const { return m_Deltas; }
    std::span<const std::string> GetTargetNames() const { return m_TargetNames; }

    GpuMorphInstanceHeader MakeInstanceHeader(uint32_t vertexOffset,
                                                uint32_t rangeOffset,
                                                uint32_t deltaOffset,
                                                uint32_t weightOffset) const;

    size_t GetGpuByteSize() const;

    /// Apply packed CSR deltas on the CPU matching the shader accumulation order.
    /// Normals and tangents (when supplied) are renormalized on vertices that changed.
    void ApplyCpuFallback(std::span<const float> weights,
                          std::span<Mathematics::Vector3> positions,
                          std::span<Mathematics::Vector3> normals = {},
                          std::span<Mathematics::Vector3> tangents = {}) const;

private:
    uint32_t m_VertexCount = 0u;
    std::vector<std::string> m_TargetNames;
    std::vector<GpuMorphVertexRange> m_VertexRanges;
    std::vector<GpuMorphDeltaEntry> m_Deltas;
};

} // namespace GameEngine::Animation
