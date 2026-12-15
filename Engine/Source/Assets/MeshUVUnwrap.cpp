#include "Assets/MeshUVUnwrap.h"

#include "Assets/MeshLODGeometry.h"
#include "Assets/ModelAsset.h"
#include "Types/FlatMap.h"

#include <algorithm>
#include <cmath>
#include <limits>
#include <memory>
#include <mutex>
#include <utility>

namespace GameEngine
{
namespace
{

struct ProviderRegistryState
{
    std::mutex Mutex;
    uint64_t NextToken = 1;
    uint64_t ActiveToken = 0;
    std::string Name;
    MeshUVUnwrapProvider Provider;
};

const std::shared_ptr<ProviderRegistryState>& RegistryState()
{
    static const auto state = std::make_shared<ProviderRegistryState>();
    return state;
}

template <typename T>
void AppendVertexSlice(Vector<T>& target, const Vector<T>& source, uint32_t sourceVertex, size_t stride)
{
    const size_t offset = static_cast<size_t>(sourceVertex) * stride;
    target.insert(target.end(), source.begin() + static_cast<std::ptrdiff_t>(offset),
                  source.begin() + static_cast<std::ptrdiff_t>(offset + stride));
}

bool ValidateApplyInputs(const Mesh& mesh, const UVUnwrapRawOutput& raw, UVUnwrapChannel targetChannel,
                         std::string* outError)
{
    auto fail = [outError](std::string_view message) {
        if (outError)
            *outError = std::string(message);
        return false;
    };

    if (targetChannel == UVUnwrapChannel::Auto)
        return fail("UV unwrap target channel must resolve to UV0 or UV1 before applying.");
    if (mesh.PrimitiveTopology != MeshPrimitiveTopology::Triangles || mesh.Vertices.empty() || mesh.Indices.empty())
        return fail("UV unwrap requires a non-empty triangle mesh.");
    if (raw.FacePositions.empty() || raw.FacePositions.size() != raw.FaceUVs.size() ||
        raw.FacePositions.size() % 3u != 0u)
    {
        return fail("UV unwrap output face lists are empty or misaligned.");
    }
    if (raw.UVs.empty() || raw.UVs.size() % 2u != 0u)
        return fail("UV unwrap output contains no valid 2D coordinates.");
    const size_t sourceVertexCount = mesh.Vertices.size();
    const size_t uvVertexCount = raw.UVs.size() / 2u;
    for (const uint32_t positionIndex : raw.FacePositions)
    {
        if (positionIndex >= sourceVertexCount)
            return fail("UV unwrap position index exceeds source vertex count.");
    }
    for (const uint32_t uvIndex : raw.FaceUVs)
    {
        if (uvIndex >= uvVertexCount)
            return fail("UV unwrap UV index exceeds output UV count.");
    }
    return true;
}

void RemapMorphTargets(const Mesh& sourceMesh, const std::vector<Vector<uint32_t>>& splitMap,
                       Vector<MorphTarget>& outTargets)
{
    outTargets.clear();
    outTargets.reserve(sourceMesh.MorphTargets.size());
    for (const MorphTarget& source : sourceMesh.MorphTargets)
    {
        struct RemappedEntry
        {
            uint32_t NewVertex = 0;
            uint32_t OldEntry = 0;
        };
        std::vector<RemappedEntry> entries;
        entries.reserve(source.VertexIndices.size());
        const bool hasNormals = source.NormalDeltas.size() == source.VertexIndices.size() * 3u;
        const bool hasTangents = source.TangentDeltas.size() == source.VertexIndices.size() * 3u;
        for (size_t entryIndex = 0; entryIndex < source.VertexIndices.size(); ++entryIndex)
        {
            const uint32_t oldVertex = source.VertexIndices[entryIndex];
            if (oldVertex >= splitMap.size())
                continue;
            for (const uint32_t mappedVertex : splitMap[oldVertex])
                entries.push_back({mappedVertex, static_cast<uint32_t>(entryIndex)});
        }
        std::sort(entries.begin(), entries.end(),
                  [](const RemappedEntry& left, const RemappedEntry& right) {
                      return left.NewVertex < right.NewVertex;
                  });

        MorphTarget target;
        target.Name = source.Name;
        target.VertexIndices.reserve(entries.size());
        target.PositionDeltas.reserve(entries.size() * 3u);
        if (hasNormals)
            target.NormalDeltas.reserve(entries.size() * 3u);
        if (hasTangents)
            target.TangentDeltas.reserve(entries.size() * 3u);

        for (const RemappedEntry& entry : entries)
        {
            target.VertexIndices.push_back(entry.NewVertex);
            AppendVertexSlice(target.PositionDeltas, source.PositionDeltas, entry.OldEntry, 3u);
            if (hasNormals)
                AppendVertexSlice(target.NormalDeltas, source.NormalDeltas, entry.OldEntry, 3u);
            if (hasTangents)
                AppendVertexSlice(target.TangentDeltas, source.TangentDeltas, entry.OldEntry, 3u);
        }
        outTargets.push_back(std::move(target));
    }
}

void CopyPreservedStreams(const Mesh& sourceMesh, uint32_t sourceVertex, bool writeUV0, bool hasColor0, bool hasUv1,
                          bool hasExtraUvs, bool hasSkin0, bool hasSkin1, Mesh& destination)
{
    if (hasColor0)
        AppendVertexSlice(destination.Color0, sourceMesh.Color0, sourceVertex, 4u);
    if (writeUV0 && hasUv1)
        AppendVertexSlice(destination.TexCoords1, sourceMesh.TexCoords1, sourceVertex, 2u);
    if (hasExtraUvs)
    {
        for (size_t streamIndex = 0; streamIndex < sourceMesh.ExtraTexCoords.size(); ++streamIndex)
        {
            if (sourceMesh.ExtraTexCoords[streamIndex].size() == sourceMesh.Vertices.size() * 2u)
            {
                AppendVertexSlice(destination.ExtraTexCoords[streamIndex], sourceMesh.ExtraTexCoords[streamIndex],
                                  sourceVertex, 2u);
            }
        }
    }
    if (hasSkin0)
    {
        AppendVertexSlice(destination.Joints0, sourceMesh.Joints0, sourceVertex, 4u);
        AppendVertexSlice(destination.Weights0, sourceMesh.Weights0, sourceVertex, 4u);
    }
    if (hasSkin1)
    {
        AppendVertexSlice(destination.Joints1, sourceMesh.Joints1, sourceVertex, 4u);
        AppendVertexSlice(destination.Weights1, sourceMesh.Weights1, sourceVertex, 4u);
    }
}

} // namespace

ScopedSubscription RegisterMeshUVUnwrapProvider(std::string_view providerName, MeshUVUnwrapProvider provider)
{
    if (!provider)
        return {};
    const std::shared_ptr<ProviderRegistryState>& state = RegistryState();
    uint64_t token = 0;
    {
        std::lock_guard lock(state->Mutex);
        token = state->NextToken++;
        state->ActiveToken = token;
        state->Name = std::string(providerName);
        state->Provider = std::move(provider);
    }
    return ScopedSubscription(state, [state, token] {
        std::lock_guard lock(state->Mutex);
        if (state->ActiveToken == token)
        {
            state->ActiveToken = 0;
            state->Name.clear();
            state->Provider = nullptr;
        }
    });
}

bool HasMeshUVUnwrapProvider()
{
    const std::shared_ptr<ProviderRegistryState>& state = RegistryState();
    std::lock_guard lock(state->Mutex);
    return static_cast<bool>(state->Provider);
}

std::string GetMeshUVUnwrapProviderName()
{
    const std::shared_ptr<ProviderRegistryState>& state = RegistryState();
    std::lock_guard lock(state->Mutex);
    return state->Name;
}

bool MeshHasAuthoredUV0(const Mesh& mesh)
{
    if (mesh.Vertices.empty())
        return false;
    bool hasFirst = false;
    float firstU = 0.0f;
    float firstV = 0.0f;
    constexpr float kDistinctUvEpsilon = 1e-6f;
    for (const Vertex& vertex : mesh.Vertices)
    {
        const float u = vertex.TexCoords[0];
        const float v = vertex.TexCoords[1];
        if (!std::isfinite(u) || !std::isfinite(v))
            continue;
        if (!hasFirst)
        {
            hasFirst = true;
            firstU = u;
            firstV = v;
            continue;
        }
        if (std::fabs(u - firstU) > kDistinctUvEpsilon || std::fabs(v - firstV) > kDistinctUvEpsilon)
            return true;
    }
    return false;
}

UVUnwrapChannel ResolveUVUnwrapChannel(const Mesh& mesh, UVUnwrapChannel requested)
{
    if (requested == UVUnwrapChannel::UV0 || requested == UVUnwrapChannel::UV1)
        return requested;
    return MeshHasAuthoredUV0(mesh) ? UVUnwrapChannel::UV1 : UVUnwrapChannel::UV0;
}

bool ApplyRawUVUnwrapToMesh(Mesh& mesh, const UVUnwrapRawOutput& raw, UVUnwrapChannel targetChannel,
                            bool regenerateTangentsOnUV0, std::string* outError)
{
    if (!ValidateApplyInputs(mesh, raw, targetChannel, outError))
        return false;

    const Mesh sourceMesh = std::move(mesh);
    mesh = Mesh{};
    mesh.Name = sourceMesh.Name;
    mesh.ForestSectorLocal = sourceMesh.ForestSectorLocal;
    mesh.MaterialIndex = sourceMesh.MaterialIndex;
    mesh.PrimitiveTopology = sourceMesh.PrimitiveTopology;
    mesh.SourceNodeIndex = sourceMesh.SourceNodeIndex;
    mesh.SourceNodeParentIndex = sourceMesh.SourceNodeParentIndex;
    std::copy(std::begin(sourceMesh.SourceNodeTransform), std::end(sourceMesh.SourceNodeTransform),
              std::begin(mesh.SourceNodeTransform));
    std::copy(std::begin(sourceMesh.SourceNodeLocalTransform), std::end(sourceMesh.SourceNodeLocalTransform),
              std::begin(mesh.SourceNodeLocalTransform));
    mesh.ExtraPlacements = sourceMesh.ExtraPlacements;
    mesh.MorphTargetDefaultWeights = sourceMesh.MorphTargetDefaultWeights;
    mesh.Skinned = sourceMesh.Skinned;
    std::copy(std::begin(sourceMesh.MinBounds), std::end(sourceMesh.MinBounds), std::begin(mesh.MinBounds));
    std::copy(std::begin(sourceMesh.MaxBounds), std::end(sourceMesh.MaxBounds), std::begin(mesh.MaxBounds));

    const bool writeUV0 = (targetChannel == UVUnwrapChannel::UV0);
    const bool hasColor0 = sourceMesh.HasColor0();
    const bool hasUv1 = sourceMesh.HasTexCoords1();
    const bool hasExtraUvs = !sourceMesh.ExtraTexCoords.empty();
    const bool hasSkin0 = sourceMesh.IsSkinned();
    const bool hasSkin1 = sourceMesh.HasSkinning1();
    if (hasExtraUvs)
        mesh.ExtraTexCoords.resize(sourceMesh.ExtraTexCoords.size());

    const size_t cornerCount = raw.FacePositions.size();
    mesh.Indices.reserve(cornerCount);
    mesh.Vertices.reserve(sourceMesh.Vertices.size());

    FlatMap<uint64_t, uint32_t> remap;
    std::vector<Vector<uint32_t>> splitMap(sourceMesh.Vertices.size());

    for (size_t cornerIndex = 0; cornerIndex < cornerCount; ++cornerIndex)
    {
        const uint32_t sourceVertex = raw.FacePositions[cornerIndex];
        const uint32_t uvVertex = raw.FaceUVs[cornerIndex];
        const uint64_t key = (static_cast<uint64_t>(sourceVertex) << 32u) | static_cast<uint64_t>(uvVertex);

        if (const uint32_t* existing = remap.Find(key))
        {
            mesh.Indices.push_back(*existing);
            continue;
        }

        const uint32_t newVertexIndex = static_cast<uint32_t>(mesh.Vertices.size());
        remap.InsertOrAssign(key, newVertexIndex);
        splitMap[sourceVertex].push_back(newVertexIndex);

        Vertex vertex = sourceMesh.Vertices[sourceVertex];
        const float u = raw.UVs[static_cast<size_t>(uvVertex) * 2u + 0u];
        const float v = raw.UVs[static_cast<size_t>(uvVertex) * 2u + 1u];
        if (writeUV0)
        {
            vertex.TexCoords[0] = u;
            vertex.TexCoords[1] = v;
        }
        else
        {
            mesh.TexCoords1.push_back(u);
            mesh.TexCoords1.push_back(v);
        }
        mesh.Vertices.push_back(vertex);
        mesh.Indices.push_back(newVertexIndex);

        CopyPreservedStreams(sourceMesh, sourceVertex, writeUV0, hasColor0, hasUv1, hasExtraUvs, hasSkin0, hasSkin1,
                             mesh);
    }

    if (!sourceMesh.MorphTargets.empty())
        RemapMorphTargets(sourceMesh, splitMap, mesh.MorphTargets);

    if (writeUV0 && regenerateTangentsOnUV0)
        GenerateMeshTangents(mesh, true);

    return true;
}

bool UnwrapMeshUVs(Mesh& mesh, const UVUnwrapOptions& options, UVUnwrapResult* outResult)
{
    UVUnwrapResult result{};
    auto fail = [&result, outResult](std::string_view message) {
        result.Error = std::string(message);
        if (outResult)
            *outResult = result;
        return false;
    };

    if (mesh.PrimitiveTopology != MeshPrimitiveTopology::Triangles || mesh.Vertices.empty() || mesh.Indices.empty())
        return fail("Mesh must contain triangle geometry to unwrap.");

    MeshUVUnwrapProvider provider;
    {
        const std::shared_ptr<ProviderRegistryState>& state = RegistryState();
        std::lock_guard lock(state->Mutex);
        provider = state->Provider;
    }
    if (!provider)
        return fail("No mesh UV unwrap provider is registered. Enable the Foil package.");

    std::vector<float> positions;
    positions.reserve(mesh.Vertices.size() * 3u);
    for (const Vertex& vertex : mesh.Vertices)
    {
        positions.push_back(vertex.Position[0]);
        positions.push_back(vertex.Position[1]);
        positions.push_back(vertex.Position[2]);
    }

    const size_t usableIndexCount = (mesh.Indices.size() / 3u) * 3u;
    if (usableIndexCount == 0u)
        return fail("Mesh contains no complete triangles.");

    UVUnwrapRawMeshInput rawInput{};
    rawInput.Positions = positions;
    rawInput.Indices = std::span<const uint32_t>(mesh.Indices.data(), usableIndexCount);

    UVUnwrapRawOutput rawOutput{};
    if (!provider(rawInput, options, rawOutput))
        return fail(rawOutput.Error.empty() ? "Mesh UV unwrap provider failed." : rawOutput.Error);

    const UVUnwrapChannel targetChannel = ResolveUVUnwrapChannel(mesh, options.Channel);
    std::string applyError;
    if (!ApplyRawUVUnwrapToMesh(mesh, rawOutput, targetChannel, options.RegenerateTangentsOnUV0, &applyError))
        return fail(applyError);

    result.WrittenChannel = targetChannel;
    result.ChartCount = rawOutput.ChartCount;
    result.OutputVertexCount = static_cast<uint32_t>(mesh.Vertices.size());
    result.PackScale = rawOutput.PackScale;
    result.RuntimeMs = rawOutput.RuntimeMs;
    if (outResult)
        *outResult = std::move(result);
    return true;
}

bool UnwrapModelUVs(ModelAsset& model, const UVUnwrapOptions& options, std::string* outError)
{
    Vector<Mesh>& meshes = model.GetMeshesMutable();
    bool anyUnwrapped = false;
    for (Mesh& mesh : meshes)
    {
        if (mesh.PrimitiveTopology != MeshPrimitiveTopology::Triangles || mesh.Vertices.empty() || mesh.Indices.empty())
            continue;
        UVUnwrapResult result;
        if (!UnwrapMeshUVs(mesh, options, &result))
        {
            if (outError)
                *outError = result.Error;
            return false;
        }
        anyUnwrapped = true;
    }
    if (!anyUnwrapped)
    {
        if (outError)
            *outError = "Model contains no triangle submeshes to unwrap.";
        return false;
    }
    model.CalculateBoundingBox();
    model.CalculateCounts();
    return true;
}

} // namespace GameEngine
