#include "Animation/GpuMorphTargetBuffer.h"

#include "Logger/Logger.h"

#include <algorithm>
#include <bit>
#include <cmath>

namespace GameEngine::Animation
{
namespace
{
bool IsFiniteVec3(const Mathematics::Vector3& v)
{
    return std::isfinite(v.x) && std::isfinite(v.y) && std::isfinite(v.z);
}

float MaxAbsComponent(const Mathematics::Vector3& v)
{
    return std::max({std::abs(v.x), std::abs(v.y), std::abs(v.z)});
}

struct PendingDelta
{
    uint32_t VertexIndex = 0u;
    uint32_t TargetIndex = 0u;
    Mathematics::Vector3 PositionDelta;
    Mathematics::Vector3 NormalDelta;
    Mathematics::Vector3 TangentDelta;
};
} // namespace

bool GpuMorphTargetBuffer::Build(uint32_t vertexCount,
                                 std::span<const GpuMorphTargetInput> targets,
                                 float epsilon)
{
    const float threshold = std::max(0.0f, epsilon);

    std::vector<PendingDelta> pending;
    size_t estimatedCount = 0u;
    for (const GpuMorphTargetInput& target : targets)
        estimatedCount += target.Deltas.size();
    pending.reserve(estimatedCount);

    std::vector<std::string> names;
    names.reserve(targets.size());

    for (size_t targetIdx = 0u; targetIdx < targets.size(); ++targetIdx)
    {
        const GpuMorphTargetInput& target = targets[targetIdx];
        names.push_back(target.Name);
        for (const GpuMorphVertexDelta& delta : target.Deltas)
        {
            if (delta.VertexIndex >= vertexCount)
            {
                Logger::Log::Warning("GpuMorphTargetBuffer: vertex index {} out of range (vertexCount={})",
                                     delta.VertexIndex, vertexCount);
                return false;
            }
            if (!IsFiniteVec3(delta.PositionDelta) ||
                !IsFiniteVec3(delta.NormalDelta) ||
                !IsFiniteVec3(delta.TangentDelta))
            {
                Logger::Log::Warning("GpuMorphTargetBuffer: non-finite delta on target '{}' vertex {}",
                                     target.Name, delta.VertexIndex);
                return false;
            }

            const float magnitude = std::max({
                MaxAbsComponent(delta.PositionDelta),
                MaxAbsComponent(delta.NormalDelta),
                MaxAbsComponent(delta.TangentDelta)
            });
            if (magnitude <= threshold)
                continue;

            pending.push_back(PendingDelta{
                delta.VertexIndex,
                static_cast<uint32_t>(targetIdx),
                delta.PositionDelta,
                delta.NormalDelta,
                delta.TangentDelta
            });
        }
    }

    // Group by vertex index, then ascending target index so GPU and CPU evaluate identically.
    std::sort(pending.begin(), pending.end(),
              [](const PendingDelta& a, const PendingDelta& b)
              {
                  if (a.VertexIndex != b.VertexIndex)
                      return a.VertexIndex < b.VertexIndex;
                  return a.TargetIndex < b.TargetIndex;
              });

    std::vector<GpuMorphVertexRange> ranges(vertexCount);
    std::vector<GpuMorphDeltaEntry> packed;
    packed.reserve(pending.size());

    for (const PendingDelta& item : pending)
    {
        GpuMorphVertexRange& range = ranges[item.VertexIndex];
        if (range.Count == 0u)
            range.Offset = static_cast<uint32_t>(packed.size());
        ++range.Count;

        GpuMorphDeltaEntry entry{};
        entry.PosAndTarget[0] = item.PositionDelta.x;
        entry.PosAndTarget[1] = item.PositionDelta.y;
        entry.PosAndTarget[2] = item.PositionDelta.z;
        entry.PosAndTarget[3] = std::bit_cast<float>(item.TargetIndex);

        entry.NormAndVertex[0] = item.NormalDelta.x;
        entry.NormAndVertex[1] = item.NormalDelta.y;
        entry.NormAndVertex[2] = item.NormalDelta.z;
        entry.NormAndVertex[3] = std::bit_cast<float>(item.VertexIndex);

        entry.TanAndPad[0] = item.TangentDelta.x;
        entry.TanAndPad[1] = item.TangentDelta.y;
        entry.TanAndPad[2] = item.TangentDelta.z;
        entry.TanAndPad[3] = 0.0f;

        packed.push_back(entry);
    }

    m_VertexCount = vertexCount;
    m_TargetNames = std::move(names);
    m_VertexRanges = std::move(ranges);
    m_Deltas = std::move(packed);
    return true;
}

void GpuMorphTargetBuffer::Clear()
{
    m_VertexCount = 0u;
    m_TargetNames.clear();
    m_VertexRanges.clear();
    m_Deltas.clear();
}

GpuMorphInstanceHeader GpuMorphTargetBuffer::MakeInstanceHeader(uint32_t vertexOffset,
                                                                  uint32_t rangeOffset,
                                                                  uint32_t deltaOffset,
                                                                  uint32_t weightOffset) const
{
    GpuMorphInstanceHeader header{};
    header.VertexOffset = vertexOffset;
    header.VertexCount = m_VertexCount;
    header.RangeOffset = rangeOffset;
    header.DeltaOffset = deltaOffset;
    header.WeightOffset = weightOffset;
    header.TargetCount = GetTargetCount();
    return header;
}

size_t GpuMorphTargetBuffer::GetGpuByteSize() const
{
    return m_VertexRanges.size() * sizeof(GpuMorphVertexRange) +
           m_Deltas.size() * sizeof(GpuMorphDeltaEntry);
}

void GpuMorphTargetBuffer::ApplyCpuFallback(std::span<const float> weights,
                                            std::span<Mathematics::Vector3> positions,
                                            std::span<Mathematics::Vector3> normals,
                                            std::span<Mathematics::Vector3> tangents) const
{
    const uint32_t count = std::min<uint32_t>(m_VertexCount, static_cast<uint32_t>(positions.size()));
    const bool applyNormals = normals.size() >= count;
    const bool applyTangents = tangents.size() >= count;
    const uint32_t weightCount = static_cast<uint32_t>(weights.size());

    for (uint32_t v = 0u; v < count; ++v)
    {
        const GpuMorphVertexRange& range = m_VertexRanges[v];
        if (range.Count == 0u)
            continue;

        bool morphed = false;
        for (uint32_t d = 0u; d < range.Count; ++d)
        {
            const GpuMorphDeltaEntry& entry = m_Deltas[range.Offset + d];
            const uint32_t targetIdx = std::bit_cast<uint32_t>(entry.PosAndTarget[3]);
            if (targetIdx >= weightCount)
                continue;

            const float w = weights[targetIdx];
            if (std::abs(w) <= 1e-6f)
                continue;

            positions[v] = positions[v] + Mathematics::Vector3(
                entry.PosAndTarget[0], entry.PosAndTarget[1], entry.PosAndTarget[2]) * w;
            if (applyNormals)
            {
                normals[v] = normals[v] + Mathematics::Vector3(
                    entry.NormAndVertex[0], entry.NormAndVertex[1], entry.NormAndVertex[2]) * w;
            }
            if (applyTangents)
            {
                tangents[v] = tangents[v] + Mathematics::Vector3(
                    entry.TanAndPad[0], entry.TanAndPad[1], entry.TanAndPad[2]) * w;
            }
            morphed = true;
        }

        if (morphed)
        {
            if (applyNormals)
                normals[v] = normals[v].NormalizeOr(normals[v]);
            if (applyTangents)
                tangents[v] = tangents[v].NormalizeOr(tangents[v]);
        }
    }
}

} // namespace GameEngine::Animation
