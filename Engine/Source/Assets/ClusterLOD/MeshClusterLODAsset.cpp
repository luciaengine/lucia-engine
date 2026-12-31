#include "Assets/ClusterLOD/MeshClusterLODAsset.h"

#include "FileSystem/SharedFileRead.h"
#include "Assets/AssetDecodeCancellation.h"
#include "Assets/AssetManager.h"
#include "Assets/ImportedMaterialCache.h"
#include "../ImportedMaterialExtensions.h"
#include "FileSystem/FileSystem.h"
#include "FileSystem/ScopedFileLock.h"
#include "Logger/Logger.h"
#include "Mathematics/Geometry.h"
#include "Mathematics/Vector3.h"
#include "Types/FlatSet.h"
#include "Types/Fnv1a.h"

#include <algorithm>
#include <array>
#include <bit>
#include <cmath>
#include <cstring>
#include <format>
#include <fstream>
#include <limits>
#include <type_traits>

#include <meshoptimizer.h>
#include <nlohmann/json.hpp>

namespace GameEngine
{
namespace
{

constexpr uint64 kMagic = 0x315453554c434547ull;
constexpr uint32 kVersion = 7;
constexpr uint32 kMeshFlagSkinned = 1u;
constexpr uint32 kMeshFlagSkinning1 = 2u;
constexpr uint32 kMeshFlagMorphTargets = 4u;
constexpr uint32 kMaximumMorphTargets = 64u;
struct PackedSkinInfluence
{
    uint16 Joints[4]{0u, 0u, 0u, 0u};
    float Weights[4]{0.0f, 0.0f, 0.0f, 0.0f};
};
static_assert(sizeof(PackedSkinInfluence) == 24, "PackedSkinInfluence must be tightly packed 24 bytes");
// Fine pages encode their vertices with meshoptimizer and their topology as meshlets.
constexpr int kPageVertexVersion = 1;
constexpr int kPageVertexLevel = 2;
constexpr uint64 kMaximumFileBytes = MeshClusterLODManifest::kMaximumFileBytes;
constexpr uint64 kMaximumImageBytes = 128ull * 1024ull * 1024ull;
constexpr uint32 kMaximumMaterialBytes = 1024u * 1024u;
// Meshes and placements of one model.
constexpr uint32 kMaximumGroups = 4096;
constexpr uint32 kMaximumDagGroups = 65536;
constexpr uint32 kMaximumUnits = 262144;
// The DAG halves its triangles per level; deeper data is malformed.
constexpr uint32 kMaximumDepth = 64;
// A fine page is one unit; a coarse mesh is bounded by the file size only.
constexpr uint32 kMaximumPageVertices = 65535;
constexpr uint32 kMaximumCoarseVertices = static_cast<uint32>(kMaximumFileBytes / sizeof(Vertex));
constexpr uint32 kMaximumMaterials = 128;
constexpr uint32 kMaximumImages = 128;
constexpr uint32 kMaximumStringBytes = 4096;
constexpr float kMaximumComponent = 100000000.0f;
constexpr std::array<String ImportedMaterialData::*, 7> kTextureFields{
    &ImportedMaterialData::DiffuseTexture, &ImportedMaterialData::NormalTexture,
    &ImportedMaterialData::SpecularTexture, &ImportedMaterialData::EmissiveTexture,
    &ImportedMaterialData::OcclusionTexture, &ImportedMaterialData::RoughnessTexture,
    &ImportedMaterialData::MetallicTexture};
static_assert(std::endian::native == std::endian::little);
static_assert(sizeof(Vertex) == 12 * sizeof(float));

class Writer
{
  public:
    template <typename T> requires std::is_trivially_copyable_v<T>
    bool Value(const T& value) { return Bytes(&value, sizeof(value)); }

    bool Bytes(const void* data, size_t size)
    {
        if (size > kMaximumFileBytes - m_Bytes.size())
            return false;
        const auto* first = static_cast<const uint8*>(data);
        if (size != 0)
            m_Bytes.insert(m_Bytes.end(), first, first + size);
        return true;
    }

    bool Text(const String& text)
    {
        return text.size() <= kMaximumStringBytes && Value(static_cast<uint32>(text.size())) &&
            Bytes(text.data(), text.size());
    }

    std::span<const uint8> Data() const { return m_Bytes; }

  private:
    Vector<uint8> m_Bytes;
};

class Reader
{
  public:
    explicit Reader(std::span<const uint8> bytes) : m_Bytes(bytes) {}

    template <typename T> requires std::is_trivially_copyable_v<T>
    bool Value(T& value) { return Bytes(&value, sizeof(value)); }

    bool Bytes(void* destination, size_t size)
    {
        if (size > Remaining())
            return false;
        if (size != 0)
            std::memcpy(destination, m_Bytes.data() + m_Cursor, size);
        m_Cursor += size;
        return true;
    }

    bool Text(String& text, uint32 maximum = kMaximumStringBytes)
    {
        uint32 size = 0;
        if (!Value(size) || size > maximum || size > Remaining())
            return false;
        text.assign(reinterpret_cast<const char*>(m_Bytes.data() + m_Cursor), size);
        m_Cursor += size;
        return true;
    }

    size_t Remaining() const { return m_Bytes.size() - m_Cursor; }

  private:
    std::span<const uint8> m_Bytes;
    size_t m_Cursor = 0;
};

bool ValidFloats(std::span<const float> values)
{
    return std::all_of(values.begin(), values.end(), [](float value)
        { return std::isfinite(value) && std::abs(value) <= kMaximumComponent; });
}

bool ValidTransform(std::span<const float, 16> transform)
{
    return ValidFloats(transform) && transform[3] == 0.0f && transform[7] == 0.0f &&
        transform[11] == 0.0f && transform[15] == 1.0f;
}

template<class Material, class Visit>
bool VisitTextureReferences(Material& material, Visit&& visit)
{
    for (const auto field : kTextureFields)
        if (!visit(material.*field))
            return false;
    bool valid = true;
    VisitImportedMaterialExtensions(material, [&](const char*, auto& extension, auto fields) {
        if (extension)
            fields(*extension, [&](const char*, auto& field) {
                if constexpr (std::is_same_v<std::remove_cvref_t<decltype(field)>, ImportedMaterialTexture>)
                    valid = valid && visit(field.Reference);
            });
    });
    return valid;
}

bool ValidExtensions(const ImportedMaterialData& material)
{
    bool valid = true;
    VisitImportedMaterialExtensions(material, [&](const char*, const auto& extension, auto fields) {
        if (!extension)
            return;
        fields(*extension, [&](std::string_view key, const auto& field) {
            using Field = std::remove_cvref_t<decltype(field)>;
            if constexpr (std::is_same_v<Field, ImportedMaterialTexture>)
                valid = valid && field.TexCoord >= 0 && ValidFloats(field.Transform);
            else if constexpr (std::is_same_v<Field, float>)
                valid = valid && (key == "attenuationDistance" ? field > 0.0f : std::isfinite(field));
            else
                valid = valid && ValidFloats(std::array{field.r, field.g, field.b});
        });
    });
    return valid;
}

bool ValidMaterial(const ImportedMaterialData& material)
{
    return material.Name.size() <= kMaximumStringBytes &&
        (material.AlphaMode == AlphaMode::Opaque || material.AlphaMode == AlphaMode::Mask) &&
        ValidFloats(material.DiffuseColor) && ValidFloats(material.SpecularColor) &&
        ValidFloats(material.EmissiveColor) &&
        ValidFloats(material.DiffuseTextureTransform) && ValidFloats(material.NormalTextureTransform) &&
        ValidFloats(material.SpecularTextureTransform) && ValidFloats(material.EmissiveTextureTransform) &&
        ValidFloats(material.OcclusionTextureTransform) && ValidFloats(material.RoughnessTextureTransform) &&
        ValidFloats(material.MetallicTextureTransform) && ValidExtensions(material) &&
        std::isfinite(material.Shininess) && std::isfinite(material.Metallic) &&
        std::isfinite(material.Roughness) && std::isfinite(material.AlphaCutoff);
}

bool ValidTextureReferences(const Vector<ImportedMaterialData>& materials, const Vector<EmbeddedImage>& images)
{
    for (const ImportedMaterialData& material : materials)
    {
        if (!VisitTextureReferences(material, [&](const String& reference) {
            if (reference.empty())
                return true;
            if (reference.size() > kMaximumStringBytes)
                return false;
            if (!GUID(reference).IsNull())
                return true;
            for (size_t image = 0; image < images.size(); ++image)
                if (reference == std::format("{}{}", kEmbeddedTexturePrefix, image) && images[image].HasContent())
                    return true;
            return false;
        }))
            return false;
    }
    return true;
}

bool RebaseTextures(const ModelAsset& source, Vector<ImportedMaterialData>& materials, String& error)
{
    AssetManager* manager = AssetManager::GetThreadCurrent();
    for (ImportedMaterialData& material : materials)
    {
        if (!ValidMaterial(material))
        {
            error = "Cluster models require finite opaque materials";
            return false;
        }
        if (!VisitTextureReferences(material, [&](String& reference) {
            if (reference.empty() || IsEmbeddedTextureRef(reference) || !GUID(reference).IsNull())
                return true;
            const auto path = std::filesystem::path(reference);
            const GUID guid = manager ? manager->GetRegistry().GetAssetGUID(
                path.is_absolute() ? path : source.GetPath().parent_path() / path) : GUID::Null();
            if (guid.IsNull())
            {
                error = std::format("Register texture '{}' before cooking the cluster model", reference);
                return false;
            }
            reference = guid.ToString();
            return true;
        }))
            return false;
    }
    if (!ValidTextureReferences(materials, source.GetEmbeddedImages()))
    {
        error = "Cluster material references a missing embedded image or invalid texture identity";
        return false;
    }
    return true;
}

bool WritePlacement(Writer& writer, const Mesh& mesh)
{
    if (!writer.Text(mesh.Name) || !writer.Value(mesh.MaterialIndex) ||
        !writer.Value(mesh.SourceNodeIndex) || !writer.Value(mesh.SourceNodeParentIndex) ||
        !writer.Value(mesh.SourceNodeTransform) || !writer.Value(mesh.SourceNodeLocalTransform) ||
        !writer.Value(static_cast<uint32>(mesh.ExtraPlacements.size())))
        return false;
    for (const MeshPlacement& placement : mesh.ExtraPlacements)
        if (!writer.Value(placement.SourceNodeIndex) || !writer.Value(placement.SourceNodeTransform) ||
            !writer.Value(placement.SourceNodeLocalTransform))
            return false;
    return writer.Value(mesh.MinBounds) && writer.Value(mesh.MaxBounds);
}

bool ReadPlacement(Reader& reader, Mesh& mesh, uint32& placements)
{
    uint32 count = 0;
    if (!reader.Text(mesh.Name) || !reader.Value(mesh.MaterialIndex) ||
        !reader.Value(mesh.SourceNodeIndex) || !reader.Value(mesh.SourceNodeParentIndex) ||
        !reader.Value(mesh.SourceNodeTransform) || !reader.Value(mesh.SourceNodeLocalTransform) ||
        !reader.Value(count) || count > 1024 || placements >= kMaximumGroups ||
        count > kMaximumGroups - placements - 1 ||
        !ValidTransform(mesh.SourceNodeTransform) || !ValidTransform(mesh.SourceNodeLocalTransform))
        return false;
    placements += count + 1;
    mesh.ExtraPlacements.resize(count);
    for (MeshPlacement& placement : mesh.ExtraPlacements)
        if (!reader.Value(placement.SourceNodeIndex) || !reader.Value(placement.SourceNodeTransform) ||
            !reader.Value(placement.SourceNodeLocalTransform) || !ValidTransform(placement.SourceNodeTransform) ||
            !ValidTransform(placement.SourceNodeLocalTransform))
            return false;
    if (!reader.Value(mesh.MinBounds) || !reader.Value(mesh.MaxBounds) ||
        !ValidFloats(mesh.MinBounds) || !ValidFloats(mesh.MaxBounds))
        return false;
    for (size_t axis = 0; axis < 3; ++axis)
        if (mesh.MinBounds[axis] > mesh.MaxBounds[axis])
            return false;
    return true;
}

// Finite vertices inside the mesh bounds, indices in range and positive-area triangles.
bool ValidGeometry(const Mesh& mesh)
{
    const auto vertices = static_cast<uint32>(mesh.Vertices.size());
    for (const Vertex& vertex : mesh.Vertices)
    {
        if (!ValidFloats(vertex.Position) || !ValidFloats(vertex.Normal) ||
            !ValidFloats(vertex.TexCoords) || !ValidFloats(vertex.Tangent))
            return false;
        for (size_t axis = 0; axis < 3; ++axis)
            if (vertex.Position[axis] < mesh.MinBounds[axis] || vertex.Position[axis] > mesh.MaxBounds[axis])
                return false;
    }
    if (!std::all_of(mesh.Indices.begin(), mesh.Indices.end(),
        [vertices](uint32 index) { return index < vertices; }))
        return false;
    for (size_t offset = 0; offset < mesh.Indices.size(); offset += 3)
    {
        const auto& first = mesh.Vertices[mesh.Indices[offset]].Position;
        const auto& second = mesh.Vertices[mesh.Indices[offset + 1]].Position;
        const auto& third = mesh.Vertices[mesh.Indices[offset + 2]].Position;
        const Mathematics::Vector3 edgeA{second[0] - first[0], second[1] - first[1], second[2] - first[2]};
        const Mathematics::Vector3 edgeB{third[0] - first[0], third[1] - first[1], third[2] - first[2]};
        if (Mathematics::Vector3::Cross(edgeA, edgeB).LengthSquared() <= 0.0f)
            return false;
    }
    return true;
}

bool ReadVertices(Reader& reader, uint32 vertices, Mesh& mesh)
{
    if (vertices == 0 || vertices > kMaximumCoarseVertices ||
        static_cast<uint64>(vertices) * sizeof(Vertex) > reader.Remaining())
        return false;
    mesh.Vertices.resize(vertices);
    if (!reader.Bytes(mesh.Vertices.data(), vertices * sizeof(Vertex)))
        return false;
    mesh.Indices.clear();
    return ValidGeometry(mesh);
}

// A leaf stores its bounds, a vertex remap, and three local bytes per triangle.
constexpr size_t kMeshletHeaderBytes = 2 * sizeof(uint16) + 2 * sizeof(Mathematics::Vector3);
constexpr uint32 kMaximumMeshletVertices = 256;
constexpr uint32 kMaximumMeshletTriangles = 512;

bool ValidSkinning(const Mesh& mesh)
{
    if (!mesh.IsSkinned())
        return false;
    const bool hasSkin1 = mesh.HasSkinning1();
    if ((!mesh.Joints1.empty() || !mesh.Weights1.empty()) && !hasSkin1)
        return false;
    for (size_t v = 0; v < mesh.Vertices.size(); ++v)
    {
        float sum = 0.0f;
        for (size_t c = 0; c < 4; ++c)
        {
            const float w = mesh.Weights0[v * 4u + c];
            if (!std::isfinite(w) || w < 0.0f)
                return false;
            sum += w;
            if (hasSkin1)
            {
                const float w1 = mesh.Weights1[v * 4u + c];
                if (!std::isfinite(w1) || w1 < 0.0f)
                    return false;
                sum += w1;
            }
        }
        if (sum <= 0.0f)
            return false;
    }
    return true;
}

bool WriteSkinning(Writer& writer, const Mesh& mesh, bool writeSkin1)
{
    if (!mesh.IsSkinned())
        return false;
    if (!writer.Bytes(mesh.Joints0.data(), mesh.Joints0.size() * sizeof(uint16)) ||
        !writer.Bytes(mesh.Weights0.data(), mesh.Weights0.size() * sizeof(float)))
        return false;
    if (writeSkin1)
    {
        if (!mesh.HasSkinning1())
            return false;
        if (!writer.Bytes(mesh.Joints1.data(), mesh.Joints1.size() * sizeof(uint16)) ||
            !writer.Bytes(mesh.Weights1.data(), mesh.Weights1.size() * sizeof(float)))
            return false;
    }
    return true;
}

bool ReadSkinning(Reader& reader, Mesh& mesh, bool readSkin1)
{
    const size_t count = mesh.Vertices.size() * 4u;
    const uint64 streamBytes = static_cast<uint64>(count) * (sizeof(uint16) + sizeof(float));
    if (streamBytes * (readSkin1 ? 2ull : 1ull) > reader.Remaining())
        return false;
    mesh.Joints0.resize(count);
    mesh.Weights0.resize(count);
    if (!reader.Bytes(mesh.Joints0.data(), count * sizeof(uint16)) ||
        !reader.Bytes(mesh.Weights0.data(), count * sizeof(float)))
        return false;
    if (readSkin1)
    {
        mesh.Joints1.resize(count);
        mesh.Weights1.resize(count);
        if (!reader.Bytes(mesh.Joints1.data(), count * sizeof(uint16)) ||
            !reader.Bytes(mesh.Weights1.data(), count * sizeof(float)))
            return false;
    }
    mesh.Skinned = true;
    return ValidSkinning(mesh);
}

bool WriteMorphTargets(Writer& writer, const Mesh& mesh, bool allowEmptyTargetDeltas)
{
    const uint32 targetCount = static_cast<uint32>(mesh.MorphTargets.size());
    if (targetCount == 0u || targetCount > kMaximumMorphTargets)
        return false;
    if (!writer.Value(targetCount))
        return false;
    const uint32 defaultWeightCount = static_cast<uint32>(mesh.MorphTargetDefaultWeights.size());
    if (defaultWeightCount != 0u && defaultWeightCount != targetCount)
        return false;
    if (!writer.Value(defaultWeightCount) ||
        (defaultWeightCount > 0u &&
         !writer.Bytes(mesh.MorphTargetDefaultWeights.data(), defaultWeightCount * sizeof(float))))
        return false;
    for (const MorphTarget& target : mesh.MorphTargets)
    {
        const uint32 nameLen = static_cast<uint32>(target.Name.size());
        const uint32 deltaCount = static_cast<uint32>(target.VertexIndices.size());
        if (nameLen > 256u || (!allowEmptyTargetDeltas && deltaCount == 0u) ||
            target.PositionDeltas.size() != static_cast<size_t>(deltaCount) * 3u)
            return false;
        const uint32 hasNormals = !target.NormalDeltas.empty() ? 1u : 0u;
        const uint32 hasTangents = !target.TangentDeltas.empty() ? 1u : 0u;
        if ((hasNormals && target.NormalDeltas.size() != static_cast<size_t>(deltaCount) * 3u) ||
            (hasTangents && target.TangentDeltas.size() != static_cast<size_t>(deltaCount) * 3u))
            return false;
        if (!writer.Value(nameLen) || (nameLen > 0u && !writer.Bytes(target.Name.data(), nameLen)) ||
            !writer.Value(deltaCount) ||
            (deltaCount > 0u && !writer.Bytes(target.VertexIndices.data(), deltaCount * sizeof(uint32))) ||
            (deltaCount > 0u && !writer.Bytes(target.PositionDeltas.data(), deltaCount * 3u * sizeof(float))) ||
            !writer.Value(hasNormals) ||
            (hasNormals && deltaCount > 0u && !writer.Bytes(target.NormalDeltas.data(), deltaCount * 3u * sizeof(float))) ||
            !writer.Value(hasTangents) ||
            (hasTangents && deltaCount > 0u && !writer.Bytes(target.TangentDeltas.data(), deltaCount * 3u * sizeof(float))))
            return false;
    }
    return true;
}

bool ReadMorphTargets(Reader& reader, Mesh& mesh, uint32 expectedCount = 0u)
{
    uint32 targetCount = 0u;
    if (!reader.Value(targetCount) || targetCount == 0u || targetCount > kMaximumMorphTargets ||
        (expectedCount != 0u && targetCount != expectedCount))
        return false;
    uint32 defaultWeightCount = 0u;
    if (!reader.Value(defaultWeightCount) || (defaultWeightCount != 0u && defaultWeightCount != targetCount))
        return false;
    if (defaultWeightCount > 0u)
    {
        if (static_cast<uint64>(defaultWeightCount) * sizeof(float) > reader.Remaining())
            return false;
        mesh.MorphTargetDefaultWeights.resize(defaultWeightCount);
        if (!reader.Bytes(mesh.MorphTargetDefaultWeights.data(), defaultWeightCount * sizeof(float)) ||
            !ValidFloats(mesh.MorphTargetDefaultWeights))
            return false;
    }
    mesh.MorphTargets.resize(targetCount);
    for (uint32 ti = 0u; ti < targetCount; ++ti)
    {
        MorphTarget& target = mesh.MorphTargets[ti];
        uint32 nameLen = 0u;
        if (!reader.Value(nameLen) || nameLen > 256u || nameLen > reader.Remaining())
            return false;
        target.Name.resize(nameLen);
        if (nameLen > 0u && !reader.Bytes(target.Name.data(), nameLen))
            return false;
        uint32 deltaCount = 0u;
        if (!reader.Value(deltaCount) || deltaCount > mesh.Vertices.size())
            return false;
        const uint64 idxBytes = static_cast<uint64>(deltaCount) * sizeof(uint32);
        const uint64 vecBytes = static_cast<uint64>(deltaCount) * 3u * sizeof(float);
        if (idxBytes + vecBytes > reader.Remaining())
            return false;
        target.VertexIndices.resize(deltaCount);
        target.PositionDeltas.resize(static_cast<size_t>(deltaCount) * 3u);
        if (deltaCount > 0u &&
            (!reader.Bytes(target.VertexIndices.data(), idxBytes) ||
             !reader.Bytes(target.PositionDeltas.data(), vecBytes) ||
             !ValidFloats(target.PositionDeltas)))
            return false;
        for (uint32 i = 0u; i < deltaCount; ++i)
            if (target.VertexIndices[i] >= mesh.Vertices.size() ||
                (i > 0u && target.VertexIndices[i] <= target.VertexIndices[i - 1u]))
                return false;
        uint32 hasNormals = 0u;
        if (!reader.Value(hasNormals) || hasNormals > 1u)
            return false;
        if (hasNormals)
        {
            if (vecBytes > reader.Remaining())
                return false;
            target.NormalDeltas.resize(static_cast<size_t>(deltaCount) * 3u);
            if (deltaCount > 0u && (!reader.Bytes(target.NormalDeltas.data(), vecBytes) || !ValidFloats(target.NormalDeltas)))
                return false;
        }
        uint32 hasTangents = 0u;
        if (!reader.Value(hasTangents) || hasTangents > 1u)
            return false;
        if (hasTangents)
        {
            if (vecBytes > reader.Remaining())
                return false;
            target.TangentDeltas.resize(static_cast<size_t>(deltaCount) * 3u);
            if (deltaCount > 0u && (!reader.Bytes(target.TangentDeltas.data(), vecBytes) || !ValidFloats(target.TangentDeltas)))
                return false;
        }
    }
    return true;
}

uint64 EncodedPageBound(uint32 vertices, uint32 indices, bool skinned, bool hasSkin1, bool hasMorphs)
{
    if (hasMorphs)
        return kMaximumFileBytes;
    return meshopt_encodeVertexBufferBound(vertices, sizeof(Vertex)) +
        (skinned ? meshopt_encodeVertexBufferBound(vertices, sizeof(PackedSkinInfluence)) : 0ull) +
        (hasSkin1 ? meshopt_encodeVertexBufferBound(vertices, sizeof(PackedSkinInfluence)) : 0ull) +
        static_cast<uint64>(indices) * (sizeof(uint32) + sizeof(uint8)) +
        static_cast<uint64>(indices / 3) * kMeshletHeaderBytes;
}

bool WriteMeshlets(Writer& writer, std::span<const uint16> triangleCounts, std::span<const uint32> indices,
                   std::span<const Vertex> vertices, std::span<uint32> local, uint64& geometryBytes)
{
    std::array<uint32, kMaximumMeshletVertices> remap;
    std::array<uint8, kMaximumMeshletTriangles * 3> corners;
    for (const uint16 count : triangleCounts)
    {
        const size_t size = 3u * count;
        if (count == 0 || count > kMaximumMeshletTriangles || size > indices.size())
            return false;
        uint16 used = 0;
        Mathematics::AABB bounds = Mathematics::AABB::Empty();
        for (size_t corner = 0; corner < size; ++corner)
        {
            const uint32 vertex = indices[corner];
            if (local[vertex] == kMeshClusterLODUnusedVertex)
            {
                if (used == kMaximumMeshletVertices)
                    return false;
                remap[used] = vertex;
                local[vertex] = used++;
                const auto& position = vertices[vertex].Position;
                bounds.Expand({position[0], position[1], position[2]});
            }
            corners[corner] = static_cast<uint8>(local[vertex]);
        }
        if (!writer.Value(used) || !writer.Value(count) || !writer.Value(bounds.min) || !writer.Value(bounds.max) ||
            !writer.Bytes(remap.data(), used * sizeof(uint32)) || !writer.Bytes(corners.data(), size))
            return false;
        geometryBytes += (static_cast<uint64>(used) + count) * sizeof(uint32);
        for (uint32 index = 0; index < used; ++index)
            local[remap[index]] = kMeshClusterLODUnusedVertex;
        indices = indices.subspan(size);
    }
    return indices.empty();
}

bool WriteEncodedPage(Writer& writer, const Mesh& mesh, std::span<const uint16> triangleCounts,
                      MeshClusterLODManifest::Unit& unit, std::span<uint32> local, uint64& geometryBytes,
                      bool skinned, bool hasSkin1, bool hasMorphs, uint32 expectedMorphCount)
{
    Vector<uint8> encoded(meshopt_encodeVertexBufferBound(mesh.Vertices.size(), sizeof(Vertex)));
    const size_t vertexBytes = meshopt_encodeVertexBufferLevel(encoded.data(), encoded.size(), mesh.Vertices.data(),
                                                               mesh.Vertices.size(), sizeof(Vertex), kPageVertexLevel,
                                                               kPageVertexVersion);
    if (vertexBytes == 0 || !writer.Bytes(encoded.data(), vertexBytes))
        return false;
    unit.EncodedSkinBytes = 0u;
    unit.EncodedSkin1Bytes = 0u;
    unit.EncodedMorphBytes = 0u;
    if (skinned)
    {
        if (!mesh.IsSkinned())
            return false;
        Vector<PackedSkinInfluence> packed(mesh.Vertices.size());
        for (size_t v = 0; v < mesh.Vertices.size(); ++v)
            for (size_t c = 0; c < 4; ++c)
            {
                packed[v].Joints[c] = mesh.Joints0[v * 4u + c];
                packed[v].Weights[c] = mesh.Weights0[v * 4u + c];
            }
        Vector<uint8> skinEncoded(meshopt_encodeVertexBufferBound(packed.size(), sizeof(PackedSkinInfluence)));
        const size_t skinBytes = meshopt_encodeVertexBufferLevel(
            skinEncoded.data(), skinEncoded.size(), packed.data(), packed.size(), sizeof(PackedSkinInfluence),
            kPageVertexLevel, kPageVertexVersion);
        if (skinBytes == 0 || !writer.Bytes(skinEncoded.data(), skinBytes))
            return false;
        unit.EncodedSkinBytes = static_cast<uint32>(skinBytes);
        geometryBytes += skinBytes;
    }
    if (hasSkin1)
    {
        if (!mesh.HasSkinning1())
            return false;
        Vector<PackedSkinInfluence> packed1(mesh.Vertices.size());
        for (size_t v = 0; v < mesh.Vertices.size(); ++v)
            for (size_t c = 0; c < 4; ++c)
            {
                packed1[v].Joints[c] = mesh.Joints1[v * 4u + c];
                packed1[v].Weights[c] = mesh.Weights1[v * 4u + c];
            }
        Vector<uint8> skin1Encoded(meshopt_encodeVertexBufferBound(packed1.size(), sizeof(PackedSkinInfluence)));
        const size_t skin1Bytes = meshopt_encodeVertexBufferLevel(
            skin1Encoded.data(), skin1Encoded.size(), packed1.data(), packed1.size(), sizeof(PackedSkinInfluence),
            kPageVertexLevel, kPageVertexVersion);
        if (skin1Bytes == 0 || !writer.Bytes(skin1Encoded.data(), skin1Bytes))
            return false;
        unit.EncodedSkin1Bytes = static_cast<uint32>(skin1Bytes);
        geometryBytes += skin1Bytes;
    }
    if (hasMorphs)
    {
        // Pad fine-page morph target list to match source target count/order so target indices stay aligned.
        Writer morphWriter;
        const uint32 defaultWeightCount = static_cast<uint32>(mesh.MorphTargetDefaultWeights.size());
        if (!morphWriter.Value(expectedMorphCount) ||
            !morphWriter.Value(defaultWeightCount == expectedMorphCount ? defaultWeightCount : 0u) ||
            (defaultWeightCount == expectedMorphCount && defaultWeightCount > 0u &&
             !morphWriter.Bytes(mesh.MorphTargetDefaultWeights.data(), defaultWeightCount * sizeof(float))))
            return false;
        for (uint32 ti = 0u; ti < expectedMorphCount; ++ti)
        {
            const MorphTarget* src = (ti < mesh.MorphTargets.size()) ? &mesh.MorphTargets[ti] : nullptr;
            const uint32 nameLen = src ? static_cast<uint32>(src->Name.size()) : 0u;
            const uint32 deltaCount = src ? static_cast<uint32>(src->VertexIndices.size()) : 0u;
            const uint32 hasNormals = (src && !src->NormalDeltas.empty()) ? 1u : 0u;
            const uint32 hasTangents = (src && !src->TangentDeltas.empty()) ? 1u : 0u;
            if (!morphWriter.Value(nameLen) || (nameLen > 0u && !morphWriter.Bytes(src->Name.data(), nameLen)) ||
                !morphWriter.Value(deltaCount) ||
                (deltaCount > 0u && !morphWriter.Bytes(src->VertexIndices.data(), deltaCount * sizeof(uint32))) ||
                (deltaCount > 0u && !morphWriter.Bytes(src->PositionDeltas.data(), deltaCount * 3u * sizeof(float))) ||
                !morphWriter.Value(hasNormals) ||
                (hasNormals && deltaCount > 0u && !morphWriter.Bytes(src->NormalDeltas.data(), deltaCount * 3u * sizeof(float))) ||
                !morphWriter.Value(hasTangents) ||
                (hasTangents && deltaCount > 0u && !morphWriter.Bytes(src->TangentDeltas.data(), deltaCount * 3u * sizeof(float))))
                return false;
        }
        const auto morphData = morphWriter.Data();
        if (!writer.Bytes(morphData.data(), morphData.size()))
            return false;
        unit.EncodedMorphBytes = static_cast<uint32>(morphData.size());
        geometryBytes += morphData.size();
    }
    if (!WriteMeshlets(writer, triangleCounts, mesh.Indices, mesh.Vertices, local, geometryBytes))
        return false;
    unit.EncodedVertexBytes = static_cast<uint32>(vertexBytes);
    unit.Bytes = writer.Data().size() - unit.Offset;
    return true;
}

bool ValidBounds(const Mathematics::Vector3& low, const Mathematics::Vector3& high)
{
    const std::array<float, 6> bounds{low.x, low.y, low.z, high.x, high.y, high.z};
    return ValidFloats(bounds) && low.x <= high.x && low.y <= high.y && low.z <= high.z;
}

bool Contains(const MeshClusterLODManifest::Unit& unit, const float (&position)[3])
{
    return position[0] >= unit.MinBounds.x && position[0] <= unit.MaxBounds.x &&
        position[1] >= unit.MinBounds.y && position[1] <= unit.MaxBounds.y &&
        position[2] >= unit.MinBounds.z && position[2] <= unit.MaxBounds.z;
}

void SetUnitBounds(const MeshClusterLODManifest::Unit& unit, Mesh& mesh)
{
    for (size_t axis = 0; axis < 3; ++axis)
    {
        mesh.MinBounds[axis] = unit.MinBounds[axis];
        mesh.MaxBounds[axis] = unit.MaxBounds[axis];
    }
}

bool WriteGroup(Writer& writer, const MeshClusterLODDagGroup& group)
{
    return writer.Value(group.Center) && writer.Value(group.Radius) && writer.Value(group.Error) &&
        writer.Value(group.Depth) && writer.Value(static_cast<uint32>(group.Terminal ? 1 : 0));
}

bool ReadGroup(Reader& reader, MeshClusterLODManifest::Group& group)
{
    uint32 terminal = 0;
    if (!reader.Value(group.Center) || !reader.Value(group.Radius) || !reader.Value(group.Error) ||
        !reader.Value(group.Depth) || !reader.Value(terminal) || terminal > 1)
        return false;
    group.Terminal = terminal != 0;
    const std::array<float, 5> values{group.Center.x, group.Center.y, group.Center.z, group.Radius, group.Error};
    return ValidFloats(values) && group.Radius >= 0.0f && group.Error >= 0.0f && group.Depth < kMaximumDepth;
}

// A unit header precedes its meshlet count and either a fine page record or resident meshlets.
bool WriteUnitHeader(Writer& writer, uint32 group, uint32 producer, const MeshClusterLODManifest::Unit& unit, bool streamed)
{
    return writer.Value(group) && writer.Value(producer) && writer.Value(unit.MinBounds) && writer.Value(unit.MaxBounds) &&
        writer.Value(unit.IndexCount) && writer.Value(static_cast<uint32>(streamed ? 1 : 0));
}

bool WritePage(Writer& writer, const MeshClusterLODManifest::Unit& unit,
               bool skinned, bool hasSkin1, bool hasMorphs)
{
    const bool ok = writer.Value(unit.Offset) && writer.Value(unit.Bytes) && writer.Value(unit.ContentHash) &&
        writer.Value(unit.EncodedVertexBytes) && writer.Value(unit.VertexCount);
    return ok &&
        (!skinned || writer.Value(unit.EncodedSkinBytes)) &&
        (!hasSkin1 || writer.Value(unit.EncodedSkin1Bytes)) &&
        (!hasMorphs || writer.Value(unit.EncodedMorphBytes));
}

// Pages follow each other in the fine store in unit order.
bool ReadPage(Reader& reader, uint64 storeBytes, uint64 expectedOffset, MeshClusterLODManifest::Unit& unit,
              bool skinned, bool hasSkin1, bool hasMorphs)
{
    if (!reader.Value(unit.Offset) || !reader.Value(unit.Bytes) || !reader.Value(unit.ContentHash) ||
        !reader.Value(unit.EncodedVertexBytes) || !reader.Value(unit.VertexCount))
        return false;
    unit.EncodedSkinBytes = 0u;
    unit.EncodedSkin1Bytes = 0u;
    unit.EncodedMorphBytes = 0u;
    if (skinned && !reader.Value(unit.EncodedSkinBytes))
        return false;
    if (hasSkin1 && !reader.Value(unit.EncodedSkin1Bytes))
        return false;
    if (hasMorphs && !reader.Value(unit.EncodedMorphBytes))
        return false;
    const uint64 encodedTotal = static_cast<uint64>(unit.EncodedVertexBytes) +
        static_cast<uint64>(unit.EncodedSkinBytes) +
        static_cast<uint64>(unit.EncodedSkin1Bytes) +
        static_cast<uint64>(unit.EncodedMorphBytes);
    return unit.Offset == expectedOffset && unit.Offset <= storeBytes && unit.Bytes != 0 &&
        unit.Bytes <= storeBytes - unit.Offset && unit.VertexCount != 0 && unit.VertexCount <= kMaximumPageVertices &&
        static_cast<uint64>(unit.VertexCount) * sizeof(Vertex) + static_cast<uint64>(unit.IndexCount) * sizeof(uint32) <=
            kMaximumFileBytes &&
        unit.EncodedVertexBytes != 0 && (!skinned || unit.EncodedSkinBytes != 0) &&
        (!hasSkin1 || unit.EncodedSkin1Bytes != 0) && (!hasMorphs || unit.EncodedMorphBytes != 0) &&
        encodedTotal < unit.Bytes &&
        unit.EncodedVertexBytes <= meshopt_encodeVertexBufferBound(unit.VertexCount, sizeof(Vertex)) &&
        (!skinned || unit.EncodedSkinBytes <= meshopt_encodeVertexBufferBound(unit.VertexCount, sizeof(PackedSkinInfluence))) &&
        (!hasSkin1 || unit.EncodedSkin1Bytes <= meshopt_encodeVertexBufferBound(unit.VertexCount, sizeof(PackedSkinInfluence))) &&
        unit.Bytes <= EncodedPageBound(unit.VertexCount, unit.IndexCount, skinned, hasSkin1, hasMorphs);
}

// Coarse indices of a resident unit: in range, positive area and inside the unit bounds.
bool ReadResidentIndices(Reader& reader, const Mesh& coarse, const MeshClusterLODManifest::Unit& unit,
                         Vector<uint32>& indices)
{
    if (static_cast<uint64>(unit.IndexCount) * sizeof(uint32) > reader.Remaining())
        return false;
    indices.resize(unit.IndexCount);
    if (!reader.Bytes(indices.data(), indices.size() * sizeof(uint32)))
        return false;
    for (size_t offset = 0; offset < indices.size(); offset += 3)
    {
        for (size_t corner = 0; corner < 3; ++corner)
            if (indices[offset + corner] >= coarse.Vertices.size() ||
                !Contains(unit, coarse.Vertices[indices[offset + corner]].Position))
                return false;
        const auto& first = coarse.Vertices[indices[offset]].Position;
        const auto& second = coarse.Vertices[indices[offset + 1]].Position;
        const auto& third = coarse.Vertices[indices[offset + 2]].Position;
        const Mathematics::Vector3 edgeA{second[0] - first[0], second[1] - first[1], second[2] - first[2]};
        const Mathematics::Vector3 edgeB{third[0] - first[0], third[1] - first[1], third[2] - first[2]};
        if (Mathematics::Vector3::Cross(edgeA, edgeB).LengthSquared() <= 0.0f)
            return false;
    }
    return true;
}

bool ReadMeshlets(Reader& reader, const MeshClusterLODManifest::Unit& unit, std::span<const Vertex> vertices,
                  MeshletGeometry* geometry, Vector<uint32>& indices)
{
    std::array<uint32, kMaximumMeshletVertices> remap;
    uint32 remaining = unit.IndexCount / 3;
    std::array<uint8, kMaximumMeshletTriangles * 3> corners;
    for (uint32 leaf = 0; leaf < unit.MeshletCount; ++leaf)
    {
        uint16 vertexCount = 0;
        uint16 triangleCount = 0;
        MeshletGeometry::Range range;
        if (!reader.Value(vertexCount) || !reader.Value(triangleCount) ||
            vertexCount < 3 || vertexCount > kMaximumMeshletVertices || triangleCount == 0 ||
            triangleCount > kMaximumMeshletTriangles || triangleCount > remaining || vertexCount > 3u * triangleCount ||
            !reader.Value(range.MinBounds) || !reader.Value(range.MaxBounds) ||
            !ValidBounds(range.MinBounds, range.MaxBounds))
            return false;
        range.FirstVertex = geometry ? static_cast<uint32>(geometry->Vertices.size()) : 0u;
        range.FirstTriangle = geometry ? static_cast<uint32>(geometry->Triangles.size()) : 0u;
        range.VertexCount = vertexCount;
        range.TriangleCount = triangleCount;
        for (uint32 index = 0; index < vertexCount; ++index)
        {
            uint32 vertex = 0;
            if (!reader.Value(vertex) || vertex >= vertices.size())
                return false;
            const auto& pos = vertices[vertex].Position;
            if (!Contains(unit, pos) || pos[0] < range.MinBounds.x || pos[0] > range.MaxBounds.x ||
                pos[1] < range.MinBounds.y || pos[1] > range.MaxBounds.y ||
                pos[2] < range.MinBounds.z || pos[2] > range.MaxBounds.z)
                return false;
            remap[index] = vertex;
        }
        if (geometry)
            geometry->Vertices.insert(geometry->Vertices.end(), remap.begin(), remap.begin() + vertexCount);
        if (!reader.Bytes(corners.data(), 3u * triangleCount))
            return false;
        std::array<bool, kMaximumMeshletVertices> referenced{};
        for (size_t offset = 0; offset < 3u * triangleCount; offset += 3)
        {
            uint32 triangle = 0;
            for (size_t corner = 0; corner < 3; ++corner)
            {
                const uint32 local = corners[offset + corner];
                if (local >= vertexCount)
                    return false;
                referenced[local] = true;
                indices.push_back(remap[local]);
                triangle |= local << (8u * corner);
            }
            if (geometry)
                geometry->Triangles.push_back(triangle);
        }
        if (!std::all_of(referenced.begin(), referenced.begin() + vertexCount, [](bool used) { return used; }))
            return false;
        if (geometry)
        {
            static_assert(sizeof(Vertex) % sizeof(float) == 0u);
            static_assert(offsetof(Vertex, Position) == 0u);
            const size_t strideFloats = sizeof(Vertex) / sizeof(float);
            range.PackedCone = ComputeMeshletNormalCone(
                std::span<const float>(&vertices.front().Position[0], vertices.size() * strideFloats),
                strideFloats,
                std::span<const uint32>(remap.data(), vertexCount),
                std::span<const uint8>(corners.data(), 3u * triangleCount));
            geometry->Ranges.push_back(range);
        }
        remaining -= triangleCount;
    }
    return remaining == 0;
}

// A unit is resident when a uniform cut at or over the resident depth draws it.
bool IsResident(uint32 groupDepth, bool groupTerminal, uint32 residentDepth)
{
    return groupTerminal || groupDepth >= residentDepth;
}

// The DAG level of LOD0: the first level whose uniform cut has at most `ratio` of the source
// triangles, or a finer one when that level's error is over `maximumError` (mesh units). The
// error of a level is the largest error of the groups that made its units.
uint32 ChooseResidentDepth(const MeshClusterLODDag& dag, size_t sourceTriangles, float ratio, float maximumError)
{
    uint32 maximumDepth = 0;
    for (const MeshClusterLODDagGroup& group : dag.Groups)
        maximumDepth = std::max(maximumDepth, group.Depth);
    Vector<uint64> triangles(maximumDepth + 1, 0);
    Vector<float> errors(maximumDepth + 1, 0.0f);
    for (const MeshClusterLODDagUnit& unit : dag.Units)
    {
        const MeshClusterLODDagGroup& group = dag.Groups[unit.Group];
        const float error = unit.Producer == kMeshClusterLODSourceGroup ? 0.0f : dag.Groups[unit.Producer].Error;
        for (uint32 depth = group.Depth; depth <= (group.Terminal ? maximumDepth : group.Depth); ++depth)
        {
            triangles[depth] += unit.Indices.size() / 3;
            errors[depth] = std::max(errors[depth], error);
        }
    }
    const auto limit = static_cast<uint64>(static_cast<double>(sourceTriangles) * ratio);
    uint32 resident = 0;
    for (uint32 depth = 1; depth <= maximumDepth && errors[depth] <= maximumError; ++depth)
    {
        resident = depth;
        if (triangles[depth] <= limit)
            break;
    }
    return resident;
}

// Builds LOD0, the resident cut, of one mesh from its resident units and records each unit's
// range. Every group is at or under the resident level.
bool BuildResidentCut(MeshClusterLODManifest& manifest, const MeshClusterLODManifest::MeshRange& range,
                      const Vector<Vector<uint32>>& residentIndices, Mesh& coarse)
{
    coarse.Indices.clear();
    coarse.ExtraLODs.clear();
    coarse.ExtraLODErrors.clear();
    coarse.ExtraLODSloppy.clear();
    for (uint32 local = 0; local < range.UnitCount; ++local)
    {
        auto& unit = manifest.Units[range.FirstUnit + local];
        const auto& group = manifest.Groups[unit.Group];
        if (group.Depth > range.ResidentDepth)
            return false;
        if (unit.IsStreamed())
            continue;
        if (coarse.Indices.size() > std::numeric_limits<uint32>::max() - unit.IndexCount)
            return false;
        unit.FirstIndex = static_cast<uint32>(coarse.Indices.size());
        coarse.Indices.insert(coarse.Indices.end(), residentIndices[local].begin(), residentIndices[local].end());
    }
    return !coarse.Indices.empty();
}

// Drops the groups over the resident level: the generated chain over LOD0 draws those distances.
// The groups at the resident level become terminal, so LOD0 is the coarsest cut of a split.
void TruncateAtResidentDepth(MeshClusterLODDag& dag, uint32 residentDepth)
{
    Vector<uint32> remap(dag.Groups.size(), kMeshClusterLODSourceGroup);
    Vector<MeshClusterLODDagGroup> groups;
    for (uint32 group = 0; group < dag.Groups.size(); ++group)
    {
        if (dag.Groups[group].Depth > residentDepth)
            continue;
        remap[group] = static_cast<uint32>(groups.size());
        groups.push_back(dag.Groups[group]);
        groups.back().Terminal = groups.back().Terminal || groups.back().Depth == residentDepth;
    }
    Vector<MeshClusterLODDagUnit> units;
    for (MeshClusterLODDagUnit& unit : dag.Units)
    {
        if (remap[unit.Group] == kMeshClusterLODSourceGroup)
            continue;
        unit.Group = remap[unit.Group];
        if (unit.Producer != kMeshClusterLODSourceGroup)
            unit.Producer = remap[unit.Producer];
        units.push_back(std::move(unit));
    }
    dag.Groups = std::move(groups);
    dag.Units = std::move(units);
}

// Checks the DAG edges of one mesh and derives the unit and produced-unit ranges of its groups.
// A unit's group is one level above its producer, never under a terminal producer, and its
// error is at least the producer's, so a cut chosen top-down is crack-free and monotone.
bool LinkGroups(MeshClusterLODManifest& manifest, const MeshClusterLODManifest::MeshRange& range)
{
    for (uint32 local = 0; local < range.UnitCount; ++local)
    {
        const auto& unit = manifest.Units[range.FirstUnit + local];
        const auto& group = manifest.Groups[unit.Group];
        if (local != 0)
        {
            const auto& previous = manifest.Units[range.FirstUnit + local - 1];
            if (previous.Group > unit.Group || (previous.Group == unit.Group && previous.Producer >= unit.Producer))
                return false;
        }
        if (unit.Producer == kMeshClusterLODSourceGroup)
        {
            if (group.Depth != 0)
                return false;
            continue;
        }
        const auto& producer = manifest.Groups[unit.Producer];
        if (producer.Terminal || group.Depth != producer.Depth + 1 || (!group.Terminal && group.Error < producer.Error))
            return false;
    }
    Vector<uint32> produced(range.GroupCount, 0);
    for (uint32 local = 0; local < range.UnitCount; ++local)
    {
        const auto& unit = manifest.Units[range.FirstUnit + local];
        auto& group = manifest.Groups[unit.Group];
        if (group.UnitCount == 0)
            group.FirstUnit = range.FirstUnit + local;
        ++group.UnitCount;
        if (unit.Producer != kMeshClusterLODSourceGroup)
            ++produced[unit.Producer - range.FirstGroup];
    }
    auto first = static_cast<uint32>(manifest.ProducedUnits.size());
    for (uint32 local = 0; local < range.GroupCount; ++local)
    {
        auto& group = manifest.Groups[range.FirstGroup + local];
        if (group.UnitCount == 0 || group.Terminal != (produced[local] == 0))
            return false;
        group.FirstProduced = first;
        first += produced[local];
    }
    manifest.ProducedUnits.resize(first);
    for (uint32 local = 0; local < range.UnitCount; ++local)
    {
        const auto& unit = manifest.Units[range.FirstUnit + local];
        if (unit.Producer == kMeshClusterLODSourceGroup)
            continue;
        auto& producer = manifest.Groups[unit.Producer];
        manifest.ProducedUnits[producer.FirstProduced + producer.ProducedCount++] = range.FirstUnit + local;
    }
    return true;
}

bool Publish(const std::filesystem::path& path, std::span<const uint8> bytes)
{
    std::error_code error;
    std::filesystem::create_directories(path.parent_path(), error);
    if (error)
        return false;
    const auto temporary = FileSystem::MakeTemporarySiblingPath(path);
    {
        std::ofstream stream(temporary, std::ios::binary | std::ios::trunc);
        stream.write(reinterpret_cast<const char*>(bytes.data()), static_cast<std::streamsize>(bytes.size()));
        stream.close();
        if (!stream)
        {
            std::filesystem::remove(temporary, error);
            return false;
        }
    }
    if (IsAssetDecodeCancelled() || !FileSystem::PublishFile(temporary, path))
    {
        std::filesystem::remove(temporary, error);
        return false;
    }
    return true;
}

String StoreName(uint64 hash) { return std::format("{:016x}.pages", hash); }

bool StoreMatches(SharedFileReader& reader, std::span<const uint8> expected)
{
    if (reader.Size() != static_cast<int64>(expected.size()))
        return false;
    std::array<uint8, 16384> chunk;
    size_t cursor = 0;
    while (cursor < expected.size())
    {
        const size_t size = std::min(chunk.size(), expected.size() - cursor);
        if (reader.Read(chunk.data(), size) != static_cast<int64>(size) ||
            !std::equal(chunk.begin(), chunk.begin() + size, expected.begin() + cursor, expected.begin() + cursor + size))
            return false;
        cursor += size;
    }
    uint8 extra = 0;
    return reader.Read(&extra, 1) == 0;
}

class MaterialSyntax final : public nlohmann::json_sax<nlohmann::json>
{
  public:
    bool null() override { return Count(); }
    bool boolean(bool) override { return Count(); }
    bool number_integer(number_integer_t) override { return Count(); }
    bool number_unsigned(number_unsigned_t) override { return Count(); }
    bool number_float(number_float_t, const string_t&) override { return Count(); }
    bool string(string_t& text) override { return text.size() <= kMaximumStringBytes && Count(); }
    bool binary(binary_t&) override { return false; }
    bool start_object(size_t) override { return ++m_Depth <= 8 && Count(); }
    bool key(string_t& text) override { return text.size() <= kMaximumStringBytes && Count(); }
    bool end_object() override { --m_Depth; return true; }
    bool start_array(size_t) override { return ++m_Depth <= 8 && Count(); }
    bool end_array() override { --m_Depth; return true; }
    bool parse_error(size_t, const std::string&, const nlohmann::detail::exception&) override { return false; }

  private:
    bool Count() { return ++m_Values <= 65536; }
    size_t m_Depth = 0;
    size_t m_Values = 0;
};

bool ReadMaterials(Reader& reader, Vector<ImportedMaterialData>& materials)
{
    String text;
    if (!reader.Text(text, kMaximumMaterialBytes))
        return false;
    MaterialSyntax syntax;
    if (!nlohmann::json::sax_parse(text.begin(), text.end(), &syntax))
        return false;
    auto decoded = DeserializeImportedMaterials(text);
    if (!decoded || decoded->size() > kMaximumMaterials ||
        !std::all_of(decoded->begin(), decoded->end(), ValidMaterial))
        return false;
    materials = std::move(*decoded);
    return true;
}

bool ReadImages(Reader& reader, Vector<EmbeddedImage>& images)
{
    uint32 count = 0;
    if (!reader.Value(count) || count > kMaximumImages)
        return false;
    images.resize(count);
    uint64 remaining = kMaximumImageBytes;
    for (EmbeddedImage& image : images)
    {
        GUID::Data guid;
        uint32 size = 0;
        if (!reader.Text(image.MimeType) || !reader.Value(guid) || !reader.Value(size) ||
            size > remaining || size > reader.Remaining())
            return false;
        image.AssetGuid = GUID(guid);
        image.Data = ByteBuffer(size);
        if (!reader.Bytes(image.Data.Data(), size))
            return false;
        remaining -= size;
    }
    return true;
}

bool WriteImages(Writer& writer, const Vector<EmbeddedImage>& images)
{
    if (images.size() > kMaximumImages || !writer.Value(static_cast<uint32>(images.size())))
        return false;
    uint64 remaining = kMaximumImageBytes;
    for (const EmbeddedImage& image : images)
    {
        if (image.Data.Size() > remaining || !writer.Text(image.MimeType) ||
            !writer.Value(image.AssetGuid.GetData()) || !writer.Value(static_cast<uint32>(image.Data.Size())) ||
            !writer.Bytes(image.Data.Data(), image.Data.Size()))
            return false;
        remaining -= image.Data.Size();
    }
    return true;
}

} // namespace

bool DecodeMeshClusterLODAsset(std::span<const uint8> bytes, MeshClusterLODAssetData& output, String& error)
{
    error = "Cluster model is truncated, invalid, or exceeds its limits";
    if (bytes.size() > kMaximumFileBytes)
        return false;
    Reader reader(bytes);
    uint64 magic = 0;
    uint32 version = 0;
    MeshClusterLODAssetData decoded;
    auto& manifest = decoded.Manifest;
    if (!reader.Value(magic) || magic != kMagic || !reader.Value(version) ||
        (version != 4 && version != 5 && version != 6 && version != kVersion) ||
        !reader.Value(manifest.Incarnation) ||
        Hashing::Fnv1a64(bytes.data() + bytes.size() - reader.Remaining(), reader.Remaining()) != manifest.Incarnation)
        return false;
    if (!reader.Value(manifest.StoreHash) || !reader.Value(manifest.StoreBytes) ||
        manifest.StoreBytes > kMaximumFileBytes)
    {
        error = "Cluster fine store size exceeds its limit";
        return false;
    }
    if (!ReadMaterials(reader, decoded.Materials) || !ReadImages(reader, decoded.Images) ||
        !ValidTextureReferences(decoded.Materials, decoded.Images))
    {
        error = "Cluster material or image metadata is invalid";
        return false;
    }
    uint32 meshes = 0;
    if (!reader.Value(meshes) || meshes == 0 || meshes > kMaximumGroups)
        return false;
    decoded.CoarseMeshes.resize(meshes);
    manifest.Meshes.resize(meshes);
    uint64 offset = 0;
    uint32 placements = 0;
    FlatSet<String> names;
    names.Reserve(meshes);
    Vector<Vector<uint32>> residentIndices;
    for (uint32 meshIndex = 0; meshIndex < meshes; ++meshIndex)
    {
        Mesh& mesh = decoded.CoarseMeshes[meshIndex];
        auto meshlets = std::make_shared<MeshletGeometry>();
        auto& range = manifest.Meshes[meshIndex];
        uint32 vertices = 0;
        if (!ReadPlacement(reader, mesh, placements) || !names.Insert(mesh.Name) ||
            (!decoded.Materials.empty() && mesh.MaterialIndex >= decoded.Materials.size()) ||
            (decoded.Materials.empty() && mesh.MaterialIndex != 0))
        {
            error = std::format("Cluster mesh {} has invalid placement, bounds, name, or material", meshIndex);
            return false;
        }
        if (!reader.Value(range.ResidentDepth) || range.ResidentDepth >= kMaximumDepth)
        {
            error = std::format("Cluster mesh {} has invalid resident depth", meshIndex);
            return false;
        }
        uint32 meshFlags = 0u;
        const uint32 allowedFlags = (version >= 7)
            ? (kMeshFlagSkinned | kMeshFlagSkinning1 | kMeshFlagMorphTargets)
            : kMeshFlagSkinned;
        if (version >= 6 && (!reader.Value(meshFlags) || (meshFlags & ~allowedFlags) != 0u))
        {
            error = std::format("Cluster mesh {} has invalid mesh flags", meshIndex);
            return false;
        }
        range.Skinned = (meshFlags & kMeshFlagSkinned) != 0u;
        range.HasSkinning1 = (meshFlags & kMeshFlagSkinning1) != 0u;
        const bool hasMorphs = (meshFlags & kMeshFlagMorphTargets) != 0u;
        if (range.HasSkinning1 && !range.Skinned)
        {
            error = std::format("Cluster mesh {} sets secondary skinning without primary skinning", meshIndex);
            return false;
        }
        if (!reader.Value(vertices) || !ReadVertices(reader, vertices, mesh) ||
            (range.Skinned && !ReadSkinning(reader, mesh, range.HasSkinning1)) ||
            (hasMorphs && !ReadMorphTargets(reader, mesh)))
        {
            error = std::format("Cluster mesh {} has invalid coarse vertices", meshIndex);
            return false;
        }
        range.MorphTargetCount = static_cast<uint32>(mesh.MorphTargets.size());
        uint32 groups = 0;
        if (!reader.Value(groups) || groups == 0 || groups > kMaximumDagGroups - manifest.Groups.size())
            return false;
        range.FirstGroup = static_cast<uint32>(manifest.Groups.size());
        range.GroupCount = groups;
        for (uint32 group = 0; group < groups; ++group)
        {
            MeshClusterLODManifest::Group decodedGroup;
            if (!ReadGroup(reader, decodedGroup))
            {
                error = std::format("Cluster mesh {} group {} is invalid", meshIndex, group);
                return false;
            }
            decodedGroup.Mesh = meshIndex;
            manifest.Groups.push_back(decodedGroup);
        }
        uint32 units = 0;
        if (!reader.Value(units) || units == 0 || units > kMaximumUnits - manifest.Units.size())
            return false;
        range.FirstUnit = static_cast<uint32>(manifest.Units.size());
        range.UnitCount = units;
        residentIndices.assign(units, {});
        for (uint32 local = 0; local < units; ++local)
        {
            MeshClusterLODManifest::Unit unit;
            uint32 group = 0;
            uint32 producer = 0;
            uint32 streamed = 0;
            unit.Mesh = meshIndex;
            const bool header = reader.Value(group) && reader.Value(producer) && reader.Value(unit.MinBounds) &&
                reader.Value(unit.MaxBounds) && reader.Value(unit.IndexCount) && reader.Value(streamed) &&
                group < groups && (producer == kMeshClusterLODSourceGroup || producer < groups) && streamed <= 1 &&
                unit.IndexCount != 0 && unit.IndexCount % 3 == 0 && ValidBounds(unit.MinBounds, unit.MaxBounds);
            if (!header || (version >= 5 && (!reader.Value(unit.MeshletCount) || unit.MeshletCount == 0 ||
                                            unit.MeshletCount > unit.IndexCount / 3)))
            {
                error = std::format("Cluster mesh {} unit {} has an invalid record", meshIndex, local);
                return false;
            }
            unit.Group = range.FirstGroup + group;
            unit.Producer = producer == kMeshClusterLODSourceGroup ? producer : range.FirstGroup + producer;
            const auto& owner = manifest.Groups[unit.Group];
            unit.FirstMeshlet = streamed ? 0u : static_cast<uint32>(meshlets->Ranges.size());
            const bool payload = streamed != 0
                ? ReadPage(reader, manifest.StoreBytes, offset, unit, range.Skinned, range.HasSkinning1, hasMorphs)
                : version == 4 ? ReadResidentIndices(reader, mesh, unit, residentIndices[local])
                               : ReadMeshlets(reader, unit, mesh.Vertices, meshlets.get(), residentIndices[local]);
            if (!payload || (streamed != 0) == IsResident(owner.Depth, owner.Terminal, range.ResidentDepth))
            {
                error = std::format("Cluster mesh {} unit {} has an invalid page or resident range", meshIndex, local);
                return false;
            }
            offset += unit.Bytes;
            manifest.Units.push_back(unit);
        }
        if (version >= 5)
            mesh.Meshlets = std::move(meshlets);
        if (!LinkGroups(manifest, range) || !BuildResidentCut(manifest, range, residentIndices, mesh) || !ValidGeometry(mesh))
        {
            error = std::format("Cluster mesh {} has an invalid DAG or LOD chain", meshIndex);
            return false;
        }
    }
    if (offset != manifest.StoreBytes || reader.Remaining() != 0 || IsAssetDecodeCancelled())
        return false;
    FlatSet<GUID> dependencies;
    for (const ImportedMaterialData& material : decoded.Materials)
        VisitTextureReferences(material, [&](const String& reference) {
            const GUID guid(reference);
            if (!guid.IsNull())
                dependencies.Insert(guid);
            return true;
        });
    for (const EmbeddedImage& image : decoded.Images)
        if (!image.AssetGuid.IsNull())
            dependencies.Insert(image.AssetGuid);
    manifest.TextureDependencies.assign(dependencies.begin(), dependencies.end());
    output = std::move(decoded);
    error.clear();
    return true;
}

bool ModelAsset::LoadClusterLOD(std::span<const uint8> data)
{
    MeshClusterLODAssetData decoded;
    String error;
    if (!DecodeMeshClusterLODAsset(data, decoded, error))
    {
        Logger::Log::Error("Cannot load cluster model '{}': {}", GetPath().string(), error);
        return false;
    }
    m_Meshes = std::move(decoded.CoarseMeshes);
    m_Materials = std::move(decoded.Materials);
    m_EmbeddedImages = std::move(decoded.Images);
    m_ClusterLODManifest = std::make_shared<const MeshClusterLODManifest>(std::move(decoded.Manifest));
    return true;
}

uint64 ModelAsset::GetMaximumReadBytes() const
{
    return m_ClusterLODManifest || FormatFromPath(GetPath()) == ModelFormat::ClusterLOD
        ? MeshClusterLODManifest::kMaximumFileBytes : std::numeric_limits<uint64>::max();
}

bool ModelAsset::ReloadFromData(std::span<const uint8> data)
{
    if (!m_ClusterLODManifest && FormatFromPath(GetPath()) != ModelFormat::ClusterLOD)
        return ReloadThroughStagedInstance<ModelAsset>(data);
    MeshClusterLODAssetData decoded;
    String error;
    if (!m_ClusterLODManifest || !DecodeMeshClusterLODAsset(data, decoded, error) ||
        decoded.Manifest.Incarnation != m_ClusterLODManifest->Incarnation)
    {
        Logger::Log::Error("Cluster model '{}' cannot replace its live groups; reload the scene after recooking", GetPath().string());
        return false;
    }
    return true;
}

namespace
{

// The source vertices that resident units use, in first-use order, and the source-to-coarse map.
Mesh BuildResidentVertices(const Mesh& source, const MeshClusterLODDag& dag, uint32 residentDepth, Vector<uint32>& remap)
{
    Mesh coarse;
    CopyMeshClusterLODPlacement(source, coarse);
    const bool copySkin = source.IsSkinned();
    const bool copySkin1 = source.HasSkinning1();
    if (copySkin)
        coarse.Skinned = true;
    remap.assign(source.Vertices.size(), kMeshClusterLODUnusedVertex);
    for (const MeshClusterLODDagUnit& unit : dag.Units)
    {
        const MeshClusterLODDagGroup& group = dag.Groups[unit.Group];
        if (!IsResident(group.Depth, group.Terminal, residentDepth))
            continue;
        for (const uint32 index : unit.Indices)
            if (remap[index] == kMeshClusterLODUnusedVertex)
            {
                remap[index] = static_cast<uint32>(coarse.Vertices.size());
                coarse.Vertices.push_back(source.Vertices[index]);
                if (copySkin)
                {
                    for (size_t c = 0; c < 4; ++c)
                    {
                        coarse.Joints0.push_back(source.Joints0[index * 4u + c]);
                        coarse.Weights0.push_back(source.Weights0[index * 4u + c]);
                        if (copySkin1)
                        {
                            coarse.Joints1.push_back(source.Joints1[index * 4u + c]);
                            coarse.Weights1.push_back(source.Weights1[index * 4u + c]);
                        }
                    }
                }
            }
    }
    if (source.HasMorphTargets())
    {
        coarse.MorphTargetDefaultWeights = source.MorphTargetDefaultWeights;
        coarse.MorphTargets.reserve(source.MorphTargets.size());
        for (const MorphTarget& target : source.MorphTargets)
        {
            MorphTarget outTarget;
            outTarget.Name = target.Name;
            const bool copyNormals = !target.NormalDeltas.empty();
            const bool copyTangents = !target.TangentDeltas.empty();
            Vector<size_t> order;
            for (size_t i = 0; i < target.VertexIndices.size(); ++i)
                if (target.VertexIndices[i] < remap.size() && remap[target.VertexIndices[i]] != kMeshClusterLODUnusedVertex)
                    order.push_back(i);
            std::sort(order.begin(), order.end(), [&](size_t a, size_t b)
            { return remap[target.VertexIndices[a]] < remap[target.VertexIndices[b]]; });
            for (const size_t i : order)
            {
                outTarget.VertexIndices.push_back(remap[target.VertexIndices[i]]);
                for (size_t axis = 0; axis < 3; ++axis)
                {
                    outTarget.PositionDeltas.push_back(target.PositionDeltas[i * 3u + axis]);
                    if (copyNormals)
                        outTarget.NormalDeltas.push_back(target.NormalDeltas[i * 3u + axis]);
                    if (copyTangents)
                        outTarget.TangentDeltas.push_back(target.TangentDeltas[i * 3u + axis]);
                }
            }
            coarse.MorphTargets.push_back(std::move(outTarget));
        }
    }
    // The coarse bounds cover the source, so they cover every streamed unit too.
    Mathematics::AABB bounds = Mathematics::AABB::Empty();
    for (const MeshClusterLODDagUnit& unit : dag.Units)
        for (const uint32 index : unit.Indices)
        {
            const auto& position = source.Vertices[index].Position;
            bounds.Expand({position[0], position[1], position[2]});
        }
    for (size_t axis = 0; axis < 3; ++axis)
    {
        coarse.MinBounds[axis] = bounds.min[axis];
        coarse.MaxBounds[axis] = bounds.max[axis];
    }
    return coarse;
}

void SetBoundsOfIndices(const Mesh& source, std::span<const uint32> indices, MeshClusterLODManifest::Unit& unit)
{
    Mathematics::AABB bounds = Mathematics::AABB::Empty();
    for (const uint32 index : indices)
    {
        const auto& position = source.Vertices[index].Position;
        bounds.Expand({position[0], position[1], position[2]});
    }
    unit.MinBounds = bounds.min;
    unit.MaxBounds = bounds.max;
}

} // namespace

bool CookMeshClusterLODAsset(const ModelAsset& source, const std::filesystem::path& output,
                            const MeshClusterLODConfig& config, String& error)
{
    error = "Cluster cooking requires a loaded model and a .gecluster output path";
    if (!source.IsLoaded() || source.GetClusterLODManifest() || source.GetMeshCount() == 0 || source.GetMeshCount() > kMaximumGroups ||
        source.GetMaterials().size() > kMaximumMaterials ||
        ModelAsset::FormatFromPath(output) != ModelFormat::ClusterLOD)
        return false;
    Vector<ImportedMaterialData> materials = source.GetMaterials();
    if (!RebaseTextures(source, materials, error))
        return false;
    const String materialText = SerializeImportedMaterials(materials);
    if (materialText.size() > kMaximumMaterialBytes)
    {
        error = "Cluster material metadata exceeds one MiB";
        return false;
    }
    Writer fine;
    Writer meshes;
    FlatSet<String> names;
    uint32 meshCount = 0;
    uint32 placements = 0;
    uint64 groupCount = 0;
    uint64 unitCount = 0;
    uint64 geometryBytes = 0;
    uint64 metadataBytes = 0;
    Vector<uint32> remap;
    Vector<uint32> pageRemap;
    Vector<uint32> pageVertices;
    for (const Mesh& mesh : source.GetMeshes())
    {
        if (!ValidTransform(mesh.SourceNodeTransform) || !ValidTransform(mesh.SourceNodeLocalTransform) ||
            (!materials.empty() && mesh.MaterialIndex >= materials.size()) ||
            (materials.empty() && mesh.MaterialIndex != 0) ||
            std::any_of(mesh.ExtraPlacements.begin(), mesh.ExtraPlacements.end(), [](const MeshPlacement& placement)
                { return !ValidTransform(placement.SourceNodeTransform) || !ValidTransform(placement.SourceNodeLocalTransform); }))
        {
            error = "Cluster mesh has an invalid material index or non-affine placement";
            return false;
        }
        MeshClusterLODDag dag;
        if (!GenerateMeshClusterLODDag(mesh, config, dag, error))
            return false;
        // config.MaximumGroups bounds the DAG groups of the whole model, as it does each mesh.
        if (placements >= kMaximumGroups || mesh.ExtraPlacements.size() > kMaximumGroups - placements - 1 ||
            dag.Groups.size() > std::min<uint64>(kMaximumDagGroups, config.MaximumGroups) - groupCount ||
            dag.Units.size() > kMaximumUnits - unitCount)
        {
            error = "Cluster model exceeds its placement, group or unit limit";
            return false;
        }
        placements += static_cast<uint32>(mesh.ExtraPlacements.size()) + 1;
        groupCount += dag.Groups.size();
        unitCount += dag.Units.size();
        const float extent = meshopt_simplifyScale(mesh.Vertices.front().Position, mesh.Vertices.size(), sizeof(Vertex));
        const uint32 residentDepth = ChooseResidentDepth(dag, mesh.Indices.size() / 3, config.ResidentRatio,
                                                         config.ResidentRelativeError * extent);
        TruncateAtResidentDepth(dag, residentDepth);
        Mesh extendedMesh;
        const Mesh* activeMesh = &mesh;
        if (!dag.ExtraVertices.empty())
        {
            extendedMesh = mesh;
            AppendMeshClusterLODExtraVertices(extendedMesh, dag);
            activeMesh = &extendedMesh;
        }
        Mesh coarse = BuildResidentVertices(*activeMesh, dag, residentDepth, remap);
        if (!names.Insert(coarse.Name))
            coarse.Name = std::format("{} {}", mesh.Name, meshCount);
        if (coarse.Name != mesh.Name && !names.Insert(coarse.Name))
        {
            error = "Cluster mesh names are not unique";
            return false;
        }
        const uint64 meshMetadata = sizeof(Mesh) + coarse.Name.size() +
            dag.Groups.size() * sizeof(MeshClusterLODManifest::Group) +
            dag.Units.size() * sizeof(MeshClusterLODManifest::Unit) + coarse.ExtraPlacements.size() * sizeof(MeshPlacement);
        if (meshMetadata > config.MaximumMetadataBytes - metadataBytes)
        {
            error = "Cluster model exceeds the group metadata limit";
            return false;
        }
        metadataBytes += meshMetadata;
        const bool meshSkinned = coarse.IsSkinned();
        const bool meshSkin1 = coarse.HasSkinning1();
        const bool meshMorphs = activeMesh->HasMorphTargets();
        const uint32 expectedMorphCount = static_cast<uint32>(activeMesh->MorphTargets.size());
        const uint32 meshFlags = (meshSkinned ? kMeshFlagSkinned : 0u) |
            (meshSkin1 ? kMeshFlagSkinning1 : 0u) |
            (meshMorphs ? kMeshFlagMorphTargets : 0u);
        if (!WritePlacement(meshes, coarse) || !meshes.Value(residentDepth) || !meshes.Value(meshFlags) ||
            !meshes.Value(static_cast<uint32>(coarse.Vertices.size())) ||
            !meshes.Bytes(coarse.Vertices.data(), coarse.Vertices.size() * sizeof(Vertex)) ||
            (meshSkinned && !WriteSkinning(meshes, coarse, meshSkin1)) ||
            (meshMorphs && !WriteMorphTargets(meshes, coarse, true)) ||
            !meshes.Value(static_cast<uint32>(dag.Groups.size())))
        {
            error = "Cluster groups exceed their serialized file limit";
            return false;
        }
        for (const MeshClusterLODDagGroup& group : dag.Groups)
            if (!WriteGroup(meshes, group))
            {
                error = "Cluster groups exceed their serialized file limit";
                return false;
            }
        if (!meshes.Value(static_cast<uint32>(dag.Units.size())))
        {
            error = "Cluster units exceed their serialized file limit";
            return false;
        }
        geometryBytes += coarse.Vertices.size() * sizeof(Vertex);
        pageRemap.assign(activeMesh->Vertices.size(), kMeshClusterLODUnusedVertex);
        for (const MeshClusterLODDagUnit& dagUnit : dag.Units)
        {
            const MeshClusterLODDagGroup& group = dag.Groups[dagUnit.Group];
            const bool streamed = !IsResident(group.Depth, group.Terminal, residentDepth);
            MeshClusterLODManifest::Unit unit;
            unit.IndexCount = static_cast<uint32>(dagUnit.Indices.size());
            SetBoundsOfIndices(*activeMesh, dagUnit.Indices, unit);
            Mesh page;
            if (streamed)
            {
                page = CompactMeshClusterLODTriangles(*activeMesh, dagUnit.Indices, pageRemap, pageVertices);
                unit.VertexCount = static_cast<uint32>(page.Vertices.size());
            }
            const uint64 bytes = streamed ? page.Vertices.size() * sizeof(Vertex) + page.Indices.size() * sizeof(uint32)
                                          : dagUnit.Indices.size() * sizeof(uint32);
            if (bytes > config.MaximumGeometryBytes - std::min(geometryBytes, config.MaximumGeometryBytes) ||
                unit.VertexCount > kMaximumPageVertices)
            {
                error = "Cluster model exceeds the total geometry payload limit";
                return false;
            }
            geometryBytes += bytes;
            const auto& counts = dagUnit.MeshletTriangleCounts;
            const size_t meshletBytes = counts.size() * sizeof(MeshletGeometry::Range);
            if (meshletBytes > config.MaximumMetadataBytes - metadataBytes)
            {
                error = "Cluster meshlet ranges exceed the metadata limit";
                return false;
            }
            metadataBytes += meshletBytes;
            if (!WriteUnitHeader(meshes, dagUnit.Group, dagUnit.Producer, unit, streamed) ||
                !meshes.Value(static_cast<uint32>(counts.size())))
            {
                error = "Cluster units exceed their serialized file limit";
                return false;
            }
            if (!streamed)
            {
                Vector<uint32> indices;
                indices.reserve(dagUnit.Indices.size());
                for (const uint32 index : dagUnit.Indices)
                    indices.push_back(remap[index]);
                if (!WriteMeshlets(meshes, counts, indices, coarse.Vertices, pageRemap, geometryBytes))
                {
                    error = "Cluster resident meshlets exceed their serialized file limit";
                    return false;
                }
                if (geometryBytes > config.MaximumGeometryBytes)
                {
                    error = "Cluster meshlet payload exceeds the geometry limit";
                    return false;
                }
                continue;
            }
            unit.Offset = fine.Data().size();
            if (!WriteEncodedPage(fine, page, counts, unit, pageRemap, geometryBytes,
                                  meshSkinned, meshSkin1, meshMorphs, expectedMorphCount))
            {
                error = "Cluster fine store exceeds its serialized file limit";
                return false;
            }
            if (geometryBytes > config.MaximumGeometryBytes)
            {
                error = "Cluster meshlet payload exceeds the geometry limit";
                return false;
            }
            const auto payload = fine.Data().subspan(static_cast<size_t>(unit.Offset), static_cast<size_t>(unit.Bytes));
            unit.ContentHash = Hashing::Fnv1a64(payload.data(), payload.size());
            if (!WritePage(meshes, unit, meshSkinned, meshSkin1, meshMorphs))
            {
                error = "Cluster units exceed their serialized file limit";
                return false;
            }
        }
        ++meshCount;
    }
    const uint64 storeHash = Hashing::Fnv1a64(fine.Data().data(), fine.Data().size());
    Writer body;
    if (!body.Value(storeHash) || !body.Value(static_cast<uint64>(fine.Data().size())) ||
        !body.Value(static_cast<uint32>(materialText.size())) || !body.Bytes(materialText.data(), materialText.size()) ||
        !WriteImages(body, source.GetEmbeddedImages()) || !body.Value(meshCount) || !body.Bytes(meshes.Data().data(), meshes.Data().size()))
    {
        error = "Cluster model exceeds its serialized file or image limit";
        return false;
    }
    Writer file;
    const uint64 incarnation = Hashing::Fnv1a64(body.Data().data(), body.Data().size());
    if (!file.Value(kMagic) || !file.Value(kVersion) || !file.Value(incarnation) ||
        !file.Bytes(body.Data().data(), body.Data().size()))
    {
        error = "Cluster coarse model exceeds its serialized file limit";
        return false;
    }
    MeshClusterLODAssetData roundtrip;
    if (!DecodeMeshClusterLODAsset(file.Data(), roundtrip, error))
        return false;
    const auto store = output.parent_path() / ".cluster" / StoreName(storeHash);
    std::error_code filesystemError;
    std::filesystem::create_directories(store.parent_path(), filesystemError);
    if (filesystemError)
    {
        error = "Cannot create the cluster store directory";
        return false;
    }
    auto lockPath = store;
    lockPath += ".lock";
    FileSystem::ScopedFileLock storeLock(lockPath);
    if (!storeLock.IsLocked())
    {
        error = std::format("Cannot lock the cluster store: {}", storeLock.FailureReason());
        return false;
    }
    const bool exists = std::filesystem::exists(store, filesystemError);
    if (filesystemError)
    {
        error = "Cannot inspect the cluster fine store destination";
        return false;
    }
    if (exists)
    {
        SharedFileReader existing(store);
        if (!StoreMatches(existing, fine.Data()))
        {
            error = "Cluster store identity collides with different existing bytes";
            return false;
        }
    }
    else if (!Publish(store, fine.Data()))
    {
        error = "Cannot publish the cluster fine store";
        return false;
    }
    if (!Publish(output, file.Data()))
    {
        error = "Cannot publish the cluster coarse model or cooking was cancelled";
        return false;
    }
    error.clear();
    return true;
}

bool DecodeMeshClusterLODFinePage(std::span<const uint8> bytes, const MeshClusterLODManifest::Unit& unit,
                                 const Mesh& coarse, Mesh& output, String& error, bool retainMeshlets)
{
    error.clear();
    const uint64 encodedTotal = static_cast<uint64>(unit.EncodedVertexBytes) +
        static_cast<uint64>(unit.EncodedSkinBytes) +
        static_cast<uint64>(unit.EncodedSkin1Bytes) +
        static_cast<uint64>(unit.EncodedMorphBytes);
    if (!unit.IsStreamed() || unit.VertexCount == 0 || unit.VertexCount > kMaximumPageVertices ||
        unit.IndexCount == 0 || unit.IndexCount % 3 != 0 ||
        static_cast<uint64>(unit.IndexCount) * sizeof(uint32) + static_cast<uint64>(unit.VertexCount) * sizeof(Vertex) > kMaximumFileBytes ||
        unit.MeshletCount > unit.IndexCount / 3 || bytes.size() > kMaximumFileBytes || bytes.size() != unit.Bytes ||
        encodedTotal >= bytes.size() || Hashing::Fnv1a64(bytes.data(), bytes.size()) != unit.ContentHash)
    {
        error = "Cluster fine page is truncated or has the wrong checksum";
        return false;
    }
    const auto vertexStream = bytes.first(unit.EncodedVertexBytes);
    const size_t skin0Off = unit.EncodedVertexBytes;
    const size_t skin1Off = skin0Off + unit.EncodedSkinBytes;
    const size_t morphOff = skin1Off + unit.EncodedSkin1Bytes;
    const auto skinStream = unit.EncodedSkinBytes != 0u
        ? bytes.subspan(skin0Off, unit.EncodedSkinBytes)
        : std::span<const uint8>{};
    const auto skin1Stream = unit.EncodedSkin1Bytes != 0u
        ? bytes.subspan(skin1Off, unit.EncodedSkin1Bytes)
        : std::span<const uint8>{};
    const auto morphStream = unit.EncodedMorphBytes != 0u
        ? bytes.subspan(morphOff, unit.EncodedMorphBytes)
        : std::span<const uint8>{};
    const auto indexStream = bytes.subspan(static_cast<size_t>(encodedTotal));
    Mesh decoded;
    CopyMeshClusterLODPlacement(coarse, decoded);
    SetUnitBounds(unit, decoded);
    decoded.Vertices.resize(unit.VertexCount);
    if (meshopt_decodeVertexBuffer(decoded.Vertices.data(), unit.VertexCount, sizeof(Vertex), vertexStream.data(),
                                   vertexStream.size()) != 0)
    {
        error = "Cluster fine page has invalid vertex data";
        return false;
    }
    if (unit.EncodedSkinBytes != 0u)
    {
        Vector<PackedSkinInfluence> packed(unit.VertexCount);
        if (meshopt_decodeVertexBuffer(packed.data(), unit.VertexCount, sizeof(PackedSkinInfluence),
                                       skinStream.data(), skinStream.size()) != 0)
        {
            error = "Cluster fine page has invalid skinning data";
            return false;
        }
        decoded.Skinned = true;
        decoded.Joints0.resize(static_cast<size_t>(unit.VertexCount) * 4u);
        decoded.Weights0.resize(static_cast<size_t>(unit.VertexCount) * 4u);
        for (uint32 v = 0u; v < unit.VertexCount; ++v)
            for (size_t c = 0; c < 4; ++c)
            {
                decoded.Joints0[static_cast<size_t>(v) * 4u + c] = packed[v].Joints[c];
                decoded.Weights0[static_cast<size_t>(v) * 4u + c] = packed[v].Weights[c];
            }
        if (unit.EncodedSkin1Bytes != 0u)
        {
            Vector<PackedSkinInfluence> packed1(unit.VertexCount);
            if (meshopt_decodeVertexBuffer(packed1.data(), unit.VertexCount, sizeof(PackedSkinInfluence),
                                           skin1Stream.data(), skin1Stream.size()) != 0)
            {
                error = "Cluster fine page has invalid secondary skinning data";
                return false;
            }
            decoded.Joints1.resize(static_cast<size_t>(unit.VertexCount) * 4u);
            decoded.Weights1.resize(static_cast<size_t>(unit.VertexCount) * 4u);
            for (uint32 v = 0u; v < unit.VertexCount; ++v)
                for (size_t c = 0; c < 4; ++c)
                {
                    decoded.Joints1[static_cast<size_t>(v) * 4u + c] = packed1[v].Joints[c];
                    decoded.Weights1[static_cast<size_t>(v) * 4u + c] = packed1[v].Weights[c];
                }
        }
        if (!ValidSkinning(decoded))
        {
            error = "Cluster fine page has invalid skin weights";
            return false;
        }
    }
    if (unit.EncodedMorphBytes != 0u)
    {
        Reader morphReader(morphStream);
        if (!ReadMorphTargets(morphReader, decoded, static_cast<uint32>(coarse.MorphTargets.size())) ||
            morphReader.Remaining() != 0u)
        {
            error = "Cluster fine page has invalid morph target data";
            return false;
        }
    }
    bool valid = false;
    if (unit.MeshletCount == 0)
    {
        // Version 4 pages carry a meshoptimizer index stream and use indexed draws.
        decoded.Indices.resize(unit.IndexCount);
        valid = meshopt_decodeIndexBuffer(decoded.Indices.data(), unit.IndexCount, sizeof(uint32),
                                          indexStream.data(), indexStream.size()) == 0;
    }
    else
    {
        auto meshlets = retainMeshlets ? std::make_shared<MeshletGeometry>() : nullptr;
        decoded.Indices.reserve(unit.IndexCount);
        Reader topology(indexStream);
        valid = ReadMeshlets(topology, unit, decoded.Vertices, meshlets.get(), decoded.Indices) && topology.Remaining() == 0;
        decoded.Meshlets = std::move(meshlets);
    }
    if (!valid || !ValidGeometry(decoded) || IsAssetDecodeCancelled())
    {
        error = "Cluster fine page has invalid geometry or was cancelled";
        return false;
    }
    output = std::move(decoded);
    return true;
}

Mesh ExtractMeshClusterLODResidentUnit(const Mesh& coarse, const MeshClusterLODManifest::Unit& unit)
{
    Vector<uint32> remap(coarse.Vertices.size(), kMeshClusterLODUnusedVertex);
    Vector<uint32> sourceVertices;
    Mesh result = CompactMeshClusterLODTriangles(
        coarse, std::span<const uint32>(coarse.Indices.data() + unit.FirstIndex, unit.IndexCount), remap,
        sourceVertices);
    if (coarse.Meshlets && unit.MeshletCount != 0)
    {
        for (size_t local = 0; local < sourceVertices.size(); ++local)
            remap[sourceVertices[local]] = static_cast<uint32>(local);
        auto geometry = std::make_shared<MeshletGeometry>();
        const MeshletGeometry& source = *coarse.Meshlets;
        for (const auto& range : std::span(source.Ranges).subspan(unit.FirstMeshlet, unit.MeshletCount))
        {
            auto compact = range;
            compact.FirstVertex = static_cast<uint32>(geometry->Vertices.size());
            compact.FirstTriangle = static_cast<uint32>(geometry->Triangles.size());
            for (uint32 vertex : std::span(source.Vertices).subspan(range.FirstVertex, range.VertexCount))
                geometry->Vertices.push_back(remap[vertex]);
            const auto triangles = std::span(source.Triangles).subspan(range.FirstTriangle, range.TriangleCount);
            geometry->Triangles.insert(geometry->Triangles.end(), triangles.begin(), triangles.end());
            geometry->Ranges.push_back(compact);
        }
        result.Meshlets = std::move(geometry);
    }
    SetUnitBounds(unit, result);
    return result;
}

Mesh ExtractMeshClusterLODCutMesh(const MeshClusterLODManifest& manifest, uint32 meshIndex, const Mesh& coarseMesh,
                                  float maxLocalError, std::span<const Mesh* const> residentFineUnitMeshes)
{
    Mesh result;
    result.Name = coarseMesh.Name;
    result.MaterialIndex = coarseMesh.MaterialIndex;
    result.SourceNodeIndex = coarseMesh.SourceNodeIndex;
    result.SourceNodeParentIndex = coarseMesh.SourceNodeParentIndex;
    std::copy_n(coarseMesh.SourceNodeTransform, 16, result.SourceNodeTransform);
    std::copy_n(coarseMesh.SourceNodeLocalTransform, 16, result.SourceNodeLocalTransform);

    if (meshIndex >= manifest.Meshes.size())
        return coarseMesh;

    const auto& range = manifest.Meshes[meshIndex];
    if (range.GroupCount == 0u || range.UnitCount == 0u)
        return coarseMesh;

    const bool hasFineMeshes = residentFineUnitMeshes.size() >= range.UnitCount;
    const float safeMaxError = std::isnan(maxLocalError) ? 0.0f : std::max(0.0f, maxLocalError);

    Vector<uint8> refined(range.GroupCount, 0u);
    for (uint32 local = 0u; local < range.GroupCount; ++local)
    {
        const auto& group = manifest.Groups[range.FirstGroup + local];
        if (group.Terminal || group.Depth >= range.ResidentDepth)
        {
            refined[local] = 1u;
            continue;
        }
        if (safeMaxError > 0.0f && group.Error <= safeMaxError)
            continue;
        bool allReady = true;
        for (uint32 u = group.FirstUnit; u < group.FirstUnit + group.UnitCount; ++u)
        {
            const auto& unit = manifest.Units[u];
            if (!unit.IsStreamed())
                continue;
            const uint32 localUnit = u - range.FirstUnit;
            if (!hasFineMeshes || localUnit >= residentFineUnitMeshes.size() || !residentFineUnitMeshes[localUnit])
            {
                allReady = false;
                break;
            }
        }
        refined[local] = allReady ? 1u : 0u;
    }

    // Enforce parent-child closure so a group below a non-refined producer is never drawn.
    // Iterate until stable because group ordering is not strictly guaranteed topological.
    bool changed = true;
    while (changed)
    {
        changed = false;
        for (uint32 local = 0u; local < range.GroupCount; ++local)
        {
            if (refined[local] == 0u)
                continue;
            const auto& group = manifest.Groups[range.FirstGroup + local];
            if (group.Terminal || group.Depth >= range.ResidentDepth)
                continue;
            for (uint32 p = group.FirstProduced; p < group.FirstProduced + group.ProducedCount; ++p)
            {
                const uint32 producedUnit = manifest.ProducedUnits[p];
                if (producedUnit < range.FirstUnit || producedUnit >= range.FirstUnit + range.UnitCount)
                    continue;
                const uint32 ownerLocal = manifest.Units[producedUnit].Group - range.FirstGroup;
                if (ownerLocal < range.GroupCount && refined[ownerLocal] == 0u)
                {
                    refined[local] = 0u;
                    changed = true;
                    break;
                }
            }
        }
    }

    Vector<uint32> coarseRemap(coarseMesh.Vertices.size(), kMeshClusterLODUnusedVertex);
    bool hasBounds = false;
    Mathematics::Vector3 minB{};
    Mathematics::Vector3 maxB{};
    auto includeVertex = [&](const Vertex& v) -> uint32
    {
        const uint32 dst = static_cast<uint32>(result.Vertices.size());
        result.Vertices.push_back(v);
        const Mathematics::Vector3 pos{v.Position[0], v.Position[1], v.Position[2]};
        if (!hasBounds)
        {
            minB = maxB = pos;
            hasBounds = true;
        }
        else
        {
            minB.x = std::min(minB.x, pos.x);
            minB.y = std::min(minB.y, pos.y);
            minB.z = std::min(minB.z, pos.z);
            maxB.x = std::max(maxB.x, pos.x);
            maxB.y = std::max(maxB.y, pos.y);
            maxB.z = std::max(maxB.z, pos.z);
        }
        return dst;
    };

    for (uint32 localUnit = 0u; localUnit < range.UnitCount; ++localUnit)
    {
        const auto& unit = manifest.Units[range.FirstUnit + localUnit];
        const uint32 ownerLocal = unit.Group - range.FirstGroup;
        const bool ownerRefined = ownerLocal < range.GroupCount && refined[ownerLocal] != 0u;
        bool producerRefined = false;
        if (unit.Producer != kMeshClusterLODSourceGroup)
        {
            const uint32 prodLocal = unit.Producer - range.FirstGroup;
            producerRefined = prodLocal < range.GroupCount && refined[prodLocal] != 0u;
        }
        if (!ownerRefined || producerRefined)
            continue;

        if (!unit.IsStreamed())
        {
            if (static_cast<uint64>(unit.FirstIndex) + unit.IndexCount > coarseMesh.Indices.size())
                continue;
            for (uint32 i = 0u; i < unit.IndexCount; ++i)
            {
                const uint32 srcIdx = coarseMesh.Indices[unit.FirstIndex + i];
                if (srcIdx >= coarseMesh.Vertices.size())
                    continue;
                uint32 dstIdx = coarseRemap[srcIdx];
                if (dstIdx == kMeshClusterLODUnusedVertex)
                {
                    dstIdx = includeVertex(coarseMesh.Vertices[srcIdx]);
                    coarseRemap[srcIdx] = dstIdx;
                }
                result.Indices.push_back(dstIdx);
            }
        }
        else if (hasFineMeshes && localUnit < residentFineUnitMeshes.size() && residentFineUnitMeshes[localUnit])
        {
            const Mesh& fine = *residentFineUnitMeshes[localUnit];
            Vector<uint32> fineRemap(fine.Vertices.size(), kMeshClusterLODUnusedVertex);
            for (uint32 srcIdx : fine.Indices)
            {
                if (srcIdx >= fine.Vertices.size())
                    continue;
                uint32 dstIdx = fineRemap[srcIdx];
                if (dstIdx == kMeshClusterLODUnusedVertex)
                {
                    dstIdx = includeVertex(fine.Vertices[srcIdx]);
                    fineRemap[srcIdx] = dstIdx;
                }
                result.Indices.push_back(dstIdx);
            }
        }
    }

    if (result.Vertices.empty() || result.Indices.empty())
        return coarseMesh;

    for (size_t axis = 0; axis < 3; ++axis)
    {
        result.MinBounds[axis] = minB[axis];
        result.MaxBounds[axis] = maxB[axis];
    }
    return result;
}

float MeshClusterLODRelativeCoarseError(const MeshClusterLODManifest& manifest, uint32 mesh, const Mesh& coarse)
{
    float error = 0.0f;
    if (mesh < manifest.Meshes.size())
    {
        const auto& range = manifest.Meshes[mesh];
        for (uint32 unit = range.FirstUnit; unit < range.FirstUnit + range.UnitCount; ++unit)
        {
            const auto& record = manifest.Units[unit];
            if (!record.IsStreamed() && record.Producer != kMeshClusterLODSourceGroup)
                error = std::max(error, manifest.Groups[record.Producer].Error);
        }
    }
    const float extent = std::max({coarse.MaxBounds[0] - coarse.MinBounds[0], coarse.MaxBounds[1] - coarse.MinBounds[1],
                                   coarse.MaxBounds[2] - coarse.MinBounds[2]});
    return extent > 0.0f ? error / extent : 0.0f;
}

std::filesystem::path ResolveMeshClusterLODStore(const std::filesystem::path& modelPath,
                                                const std::filesystem::path& assetRoot,
                                                const MeshClusterLODManifest& manifest)
{
    const auto sibling = modelPath.parent_path() / ".cluster" / StoreName(manifest.StoreHash);
    std::error_code error;
    if (std::filesystem::is_regular_file(sibling, error))
        return sibling;
    return assetRoot.empty() ? sibling : assetRoot / ".cluster" / StoreName(manifest.StoreHash);
}

} // namespace GameEngine
