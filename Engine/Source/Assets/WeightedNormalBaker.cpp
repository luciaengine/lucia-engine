#include "Assets/WeightedNormalBaker.h"

#include "Assets/ModelAsset.h"
#include "Mathematics/Angle.h"
#include "Mathematics/Vector3.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <limits>
#include "Types/DisjointSets.h"
#include <tuple>
#include <span>
#include <utility>
#include <vector>

namespace GameEngine
{
namespace
{
using Mathematics::Vector3;

constexpr uint32 kPreserveNormalGroup = std::numeric_limits<uint32>::max();
constexpr float32 kMinCrossLength = 1.0e-12f;
constexpr float32 kAngleTolerance = 1.0e-6f;
constexpr double kPositionQuantization = 1.0e5;

using PositionKey = std::tuple<int64_t, int64_t, int64_t>;

uint64 PairKey(uint32 a, uint32 b)
{
    return (static_cast<uint64>(a) << 32u) | b;
}

struct FaceInfo
{
    std::array<uint32, 3> VertexIndices{};
    std::array<uint32, 3> PositionClusters{};
    Vector3 Normal{};
    double Weight = 0.0;
    size_t TriangleIndex = 0;
};

struct GroupAccumulation
{
    Vector3 Sum{};
    Vector3 Fallback{};
};

Vector3 ReadPosition(const Vertex& vertex)
{
    return Vector3{vertex.Position[0], vertex.Position[1], vertex.Position[2]};
}

Vector3 ReadNormal(const Vertex& vertex)
{
    return Vector3{vertex.Normal[0], vertex.Normal[1], vertex.Normal[2]};
}

void WriteNormal(Vertex& vertex, const Vector3& normal)
{
    vertex.Normal[0] = normal.x;
    vertex.Normal[1] = normal.y;
    vertex.Normal[2] = normal.z;
}

bool IsFinite(const Vector3& value)
{
    return std::isfinite(value.x) && std::isfinite(value.y) && std::isfinite(value.z);
}

int64_t QuantizeCoordinate(float32 value)
{
    return static_cast<int64_t>(std::llround(static_cast<double>(value) * kPositionQuantization));
}

PositionKey MakePositionKey(const Vector3& position)
{
    return PositionKey{QuantizeCoordinate(position.x), QuantizeCoordinate(position.y),
                       QuantizeCoordinate(position.z)};
}

bool IsValidOptions(const WeightedNormalBakeOptions& options)
{
    return std::isfinite(options.AreaExponent) && options.AreaExponent >= 0.0f &&
           std::isfinite(options.AngleThresholdDegrees) &&
           options.AngleThresholdDegrees >= 0.0f && options.AngleThresholdDegrees <= 180.0f;
}

uint32 MakeNormalGroup(FastHashMap<uint64, uint32>& groupLookup,
                       std::vector<GroupAccumulation>& groups,
                       uint64 key,
                       const Vector3& fallback)
{
    const auto found = groupLookup.find(key);
    if (found != groupLookup.end())
        return found->second;
    const uint32 group = static_cast<uint32>(groups.size());
    groupLookup.emplace(key, group);
    groups.push_back(GroupAccumulation{Vector3{}, fallback});
    return group;
}

void AppendGroupWeight(std::vector<GroupAccumulation>& groups, uint32 group,
                       const Vector3& normal, double weight)
{
    GroupAccumulation& accumulation = groups[group];
    accumulation.Sum.x += static_cast<float32>(static_cast<double>(normal.x) * weight);
    accumulation.Sum.y += static_cast<float32>(static_cast<double>(normal.y) * weight);
    accumulation.Sum.z += static_cast<float32>(static_cast<double>(normal.z) * weight);
}

void RemapIndexOnlyLODs(Mesh& mesh, std::span<const uint32> oldToFirstOutput)
{
    for (size_t level = 0; level < mesh.ExtraLODs.size(); ++level)
    {
        const bool ownsVertices = level < mesh.ExtraLODVertices.size() &&
                                  !mesh.ExtraLODVertices[level].empty();
        if (ownsVertices)
            continue;
        for (uint32& index : mesh.ExtraLODs[level])
        {
            if (index < oldToFirstOutput.size())
                index = oldToFirstOutput[index];
        }
    }
}

template <typename T>
void RemapPerVertexStream(std::vector<T>& stream, size_t oldVertexCount,
                          std::span<const uint32> outputSourceVertex, uint32 valuesPerVertex)
{
    if (stream.size() != oldVertexCount * valuesPerVertex)
        return;
    std::vector<T> rebuilt;
    rebuilt.reserve(outputSourceVertex.size() * valuesPerVertex);
    for (const uint32 source : outputSourceVertex)
    {
        const size_t offset = static_cast<size_t>(source) * valuesPerVertex;
        rebuilt.insert(rebuilt.end(), stream.begin() + offset,
                       stream.begin() + offset + valuesPerVertex);
    }
    stream = std::move(rebuilt);
}

void RemapExtraTexCoords(Mesh& mesh, size_t oldVertexCount,
                         std::span<const uint32> outputSourceVertex)
{
    for (std::vector<float>& stream : mesh.ExtraTexCoords)
        RemapPerVertexStream(stream, oldVertexCount, outputSourceVertex, 2u);
}

void RemapMorphTargets(Mesh& mesh, size_t oldVertexCount,
                       std::span<const uint32> outputSourceVertex)
{
    for (MorphTarget& target : mesh.MorphTargets)
    {
        std::vector<int32> sourceToTarget(oldVertexCount, -1);
        for (size_t i = 0; i < target.VertexIndices.size(); ++i)
        {
            const uint32 source = target.VertexIndices[i];
            if (source < oldVertexCount)
                sourceToTarget[source] = static_cast<int32>(i);
        }
        const bool hasPositionDeltas = target.PositionDeltas.size() == target.VertexIndices.size() * 3u;
        const bool hasNormalDeltas = target.NormalDeltas.size() == target.VertexIndices.size() * 3u;
        const bool hasTangentDeltas = target.TangentDeltas.size() == target.VertexIndices.size() * 3u;

        Vector<uint32> indices;
        Vector<float> positionDeltas;
        Vector<float> normalDeltas;
        Vector<float> tangentDeltas;
        indices.reserve(outputSourceVertex.size());
        if (hasPositionDeltas)
            positionDeltas.reserve(outputSourceVertex.size() * 3u);
        if (hasNormalDeltas)
            normalDeltas.reserve(outputSourceVertex.size() * 3u);
        if (hasTangentDeltas)
            tangentDeltas.reserve(outputSourceVertex.size() * 3u);

        for (size_t output = 0; output < outputSourceVertex.size(); ++output)
        {
            const int32 targetIndex = sourceToTarget[outputSourceVertex[output]];
            if (targetIndex < 0)
                continue;
            indices.push_back(static_cast<uint32>(output));
            const size_t offset = static_cast<size_t>(targetIndex) * 3u;
            if (hasPositionDeltas)
                positionDeltas.insert(positionDeltas.end(),
                                      target.PositionDeltas.begin() + offset,
                                      target.PositionDeltas.begin() + offset + 3u);
            if (hasNormalDeltas)
                normalDeltas.insert(normalDeltas.end(),
                                    target.NormalDeltas.begin() + offset,
                                    target.NormalDeltas.begin() + offset + 3u);
            if (hasTangentDeltas)
                tangentDeltas.insert(tangentDeltas.end(),
                                     target.TangentDeltas.begin() + offset,
                                     target.TangentDeltas.begin() + offset + 3u);
        }
        target.VertexIndices = std::move(indices);
        target.PositionDeltas = std::move(positionDeltas);
        target.NormalDeltas = std::move(normalDeltas);
        target.TangentDeltas = std::move(tangentDeltas);
    }
}

} // namespace

bool BakeWeightedNormals(Mesh& mesh, const WeightedNormalBakeOptions& options,
                         WeightedNormalBakeStats* outStats)
{
    if (!options.Enabled || !IsValidOptions(options))
        return false;
    if (mesh.Vertices.empty() || mesh.Indices.empty())
        return false;
    for (const uint32 index : mesh.Indices)
    {
        if (index >= mesh.Vertices.size())
            return false;
    }

    const size_t oldVertexCount = mesh.Vertices.size();
    const size_t triangleCount = mesh.Indices.size() / 3u;
    std::vector<uint32> vertexClusters(oldVertexCount, kPreserveNormalGroup);
    FastHashMap<PositionKey, uint32, ankerl::unordered_dense::hash<PositionKey>> clusterLookup;
    for (size_t i = 0; i < oldVertexCount; ++i)
    {
        const Vector3 position = ReadPosition(mesh.Vertices[i]);
        if (!IsFinite(position))
            continue;
        const PositionKey key = MakePositionKey(position);
        auto [it, inserted] = clusterLookup.emplace(key, static_cast<uint32>(clusterLookup.size()));
        vertexClusters[i] = it->second;
    }

    std::vector<FaceInfo> faces;
    faces.reserve(triangleCount);
    std::vector<uint32> triangleFace(triangleCount, kPreserveNormalGroup);
    std::vector<uint32> cornerGroup(triangleCount * 3u, kPreserveNormalGroup);
    uint32 degenerateTriangles = 0;

    for (size_t triangle = 0; triangle < triangleCount; ++triangle)
    {
        const uint32 i0 = mesh.Indices[triangle * 3u];
        const uint32 i1 = mesh.Indices[triangle * 3u + 1u];
        const uint32 i2 = mesh.Indices[triangle * 3u + 2u];
        const Vector3 p0 = ReadPosition(mesh.Vertices[i0]);
        const Vector3 p1 = ReadPosition(mesh.Vertices[i1]);
        const Vector3 p2 = ReadPosition(mesh.Vertices[i2]);
        const Vector3 cross = Vector3::Cross(p1 - p0, p2 - p0);
        const float32 crossLength = cross.Length();
        if (!IsFinite(p0) || !IsFinite(p1) || !IsFinite(p2) ||
            !std::isfinite(crossLength) || crossLength <= kMinCrossLength ||
            vertexClusters[i0] == kPreserveNormalGroup ||
            vertexClusters[i1] == kPreserveNormalGroup ||
            vertexClusters[i2] == kPreserveNormalGroup)
        {
            ++degenerateTriangles;
            continue;
        }
        const Vector3 normal{cross.x / crossLength, cross.y / crossLength,
                             cross.z / crossLength};
        const double weight = options.AreaExponent == 0.0f
                                  ? 1.0
                                  : std::pow(static_cast<double>(crossLength),
                                             static_cast<double>(options.AreaExponent));
        if (!std::isfinite(weight) || weight <= 0.0)
        {
            ++degenerateTriangles;
            continue;
        }
        const uint32 face = static_cast<uint32>(faces.size());
        triangleFace[triangle] = face;
        FaceInfo info{};
        info.VertexIndices = {i0, i1, i2};
        info.PositionClusters = {vertexClusters[i0], vertexClusters[i1], vertexClusters[i2]};
        info.Normal = normal;
        info.Weight = weight;
        info.TriangleIndex = triangle;
        faces.push_back(info);
    }

    if (faces.empty())
        return false;

    FastHashMap<uint64, std::vector<uint32>> edgeFaces;
    for (size_t face = 0; face < faces.size(); ++face)
    {
        const FaceInfo& info = faces[face];
        for (size_t corner = 0; corner < 3u; ++corner)
        {
            uint32 a = info.PositionClusters[corner];
            uint32 b = info.PositionClusters[(corner + 1u) % 3u];
            if (a > b)
                std::swap(a, b);
            edgeFaces[PairKey(a, b)].push_back(static_cast<uint32>(face));
        }
    }

    const float32 clampedAngle = std::min(180.0f, std::max(0.0f, options.AngleThresholdDegrees));
    const float32 cosineThreshold =
        std::cos(Mathematics::ToRadians(clampedAngle)) - kAngleTolerance;
    DisjointSets smoothingGroups(faces.size());
    for (const auto& [edge, incident] : edgeFaces)
    {
        (void)edge;
        for (size_t i = 0; i < incident.size(); ++i)
        {
            for (size_t j = i + 1u; j < incident.size(); ++j)
            {
                const Vector3& a = faces[incident[i]].Normal;
                const Vector3& b = faces[incident[j]].Normal;
                if (Vector3::Dot(a, b) >= cosineThreshold)
                    smoothingGroups.Join(incident[i], incident[j]);
            }
        }
    }

    FastHashMap<uint64, uint32> groupLookup;
    std::vector<GroupAccumulation> groups;
    groups.reserve(faces.size());
    for (size_t face = 0; face < faces.size(); ++face)
    {
        const FaceInfo& info = faces[face];
        const uint32 root = smoothingGroups.Find(static_cast<uint32>(face));
        std::array<uint32, 3> faceGroups{};
        for (size_t corner = 0; corner < 3u; ++corner)
        {
            const uint32 group = MakeNormalGroup(
                groupLookup, groups, PairKey(info.PositionClusters[corner], root), info.Normal);
            faceGroups[corner] = group;
            cornerGroup[info.TriangleIndex * 3u + corner] = group;
        }
        std::sort(faceGroups.begin(), faceGroups.end());
        const auto uniqueEnd = std::unique(faceGroups.begin(), faceGroups.end());
        for (auto it = faceGroups.begin(); it != uniqueEnd; ++it)
            AppendGroupWeight(groups, *it, info.Normal, info.Weight);
    }

    std::vector<Vector3> groupNormals(groups.size());
    for (size_t group = 0; group < groups.size(); ++group)
        groupNormals[group] = groups[group].Sum.NormalizeOr(groups[group].Fallback);

    Vector<Vertex> rebuiltVertices;
    rebuiltVertices.reserve(oldVertexCount);
    Vector<uint32> rebuiltIndices(mesh.Indices.size(), 0u);
    FastHashMap<uint64, uint32> cornerOutput;
    std::vector<uint32> oldToFirstOutput(oldVertexCount, kPreserveNormalGroup);
    std::vector<uint32> outputSourceVertex;
    outputSourceVertex.reserve(oldVertexCount);

    const auto appendVertex = [&](uint32 oldIndex, uint32 group) -> uint32
    {
        const uint64 key = (static_cast<uint64>(oldIndex) << 32u) | static_cast<uint64>(group);
        const auto found = cornerOutput.find(key);
        if (found != cornerOutput.end())
            return found->second;
        Vertex vertex = mesh.Vertices[oldIndex];
        if (group != kPreserveNormalGroup)
            WriteNormal(vertex, groupNormals[group]);
        const uint32 output = static_cast<uint32>(rebuiltVertices.size());
        rebuiltVertices.push_back(vertex);
        outputSourceVertex.push_back(oldIndex);
        cornerOutput.emplace(key, output);
        if (oldToFirstOutput[oldIndex] == kPreserveNormalGroup)
            oldToFirstOutput[oldIndex] = output;
        return output;
    };

    for (size_t triangle = 0; triangle < triangleCount; ++triangle)
    {
        const uint32 face = triangleFace[triangle];
        for (size_t corner = 0; corner < 3u; ++corner)
        {
            const uint32 oldIndex = mesh.Indices[triangle * 3u + corner];
            const uint32 group = face == kPreserveNormalGroup
                                     ? kPreserveNormalGroup
                                     : cornerGroup[triangle * 3u + corner];
            rebuiltIndices[triangle * 3u + corner] = appendVertex(oldIndex, group);
        }
    }
    for (size_t oldIndex = 0; oldIndex < oldVertexCount; ++oldIndex)
    {
        if (oldToFirstOutput[oldIndex] == kPreserveNormalGroup)
            appendVertex(static_cast<uint32>(oldIndex), kPreserveNormalGroup);
    }

    RemapPerVertexStream(mesh.Color0, oldVertexCount, outputSourceVertex, 4u);
    RemapPerVertexStream(mesh.TexCoords1, oldVertexCount, outputSourceVertex, 2u);
    RemapExtraTexCoords(mesh, oldVertexCount, outputSourceVertex);
    RemapPerVertexStream(mesh.Joints0, oldVertexCount, outputSourceVertex, 4u);
    RemapPerVertexStream(mesh.Weights0, oldVertexCount, outputSourceVertex, 4u);
    RemapPerVertexStream(mesh.Joints1, oldVertexCount, outputSourceVertex, 4u);
    RemapPerVertexStream(mesh.Weights1, oldVertexCount, outputSourceVertex, 4u);
    RemapMorphTargets(mesh, oldVertexCount, outputSourceVertex);
    RemapIndexOnlyLODs(mesh, oldToFirstOutput);

    if (outStats)
    {
        outStats->NormalGroups = static_cast<uint32>(groups.size());
        outStats->SplitVertices = rebuiltVertices.size() > oldVertexCount
                                      ? static_cast<uint32>(rebuiltVertices.size() - oldVertexCount)
                                      : 0u;
        outStats->DegenerateTrianglesSkipped = degenerateTriangles;
    }

    mesh.Vertices = std::move(rebuiltVertices);
    mesh.Indices = std::move(rebuiltIndices);
    mesh.Meshlets.reset();
    return true;
}

} // namespace GameEngine
