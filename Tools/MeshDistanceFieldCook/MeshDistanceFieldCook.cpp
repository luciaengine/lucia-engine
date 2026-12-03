#include "Assets/AssetManager.h"
#include "Assets/ModelAsset.h"
#include "SceneBvh/ThreadedBvhBuilder.h"

#include <algorithm>
#include <charconv>
#include <cmath>
#include <filesystem>
#include <iostream>
#include <stdexcept>

#include <ktx.h>
#include <meshoptimizer.h>
#include <vulkan/vulkan_core.h>

namespace
{
using namespace GameEngine;
using Mathematics::Vector3;

Vector3 VertexPosition(const SceneBvh::ThreadedBvh& bvh, uint32 triangleCorner)
{
    const size_t offset = size_t(bvh.TriangleIndices[triangleCorner]) * SceneBvh::kVertexDataStrideFloats;
    return {bvh.VertexData[offset], bvh.VertexData[offset + 1], bvh.VertexData[offset + 2]};
}

// A shared edge belongs to one of the two faces that meet there. The rule
// makes a ray through a face diagonal count once in the parity test.
double EdgeYZ(const Vector3& a, const Vector3& b, const Vector3& point)
{
    return (double(b.y) - a.y) * (double(point.z) - a.z) -
           (double(b.z) - a.z) * (double(point.y) - a.y);
}

bool InsideEdge(double edge, const Vector3& a, const Vector3& b)
{
    if (edge != 0.0)
        return edge > 0.0;
    return a.z < b.z || (a.z == b.z && a.y > b.y);
}

bool CrossesPositiveX(const Vector3& point, Vector3 a, Vector3 b, const Vector3& c)
{
    const double area = EdgeYZ(a, b, c);
    if (area == 0.0)
        return false;
    if (area < 0.0)
        std::swap(a, b);
    const double wa = EdgeYZ(b, c, point);
    const double wb = EdgeYZ(c, a, point);
    const double wc = EdgeYZ(a, b, point);
    return InsideEdge(wa, b, c) && InsideEdge(wb, c, a) && InsideEdge(wc, a, b) &&
           wa * (double(a.x) - point.x) + wb * (double(b.x) - point.x) + wc * (double(c.x) - point.x) > 0.0;
}

void RequireClosedMesh(const std::vector<float>& positions, const Mesh& mesh)
{
    if (positions.empty() || mesh.Indices.empty())
        throw std::runtime_error("Select a mesh with indexed triangles.");
    std::vector<uint32> remap(mesh.Vertices.size());
    meshopt_generatePositionRemap(remap.data(), positions.data(), remap.size(), 3 * sizeof(float));
    std::vector<uint64> edges;
    edges.reserve(mesh.Indices.size());
    for (size_t i = 0; i < mesh.Indices.size(); i += 3)
    {
        for (size_t j = 0; j < 3; ++j)
        {
            const uint32 from = mesh.Indices[i + j];
            const uint32 to = mesh.Indices[i + (j + 1) % 3];
            if (from >= remap.size() || to >= remap.size() || remap[from] == remap[to])
                throw std::runtime_error("Mesh contains an invalid triangle.");
            const auto [low, high] = std::minmax(remap[from], remap[to]);
            edges.push_back((uint64(low) << 32) | high);
        }
    }
    std::sort(edges.begin(), edges.end());
    for (size_t i = 0; i < edges.size(); i += 2)
        if (i + 1 == edges.size() || edges[i] != edges[i + 1] ||
            (i + 2 < edges.size() && edges[i] == edges[i + 2]))
            throw std::runtime_error("A signed field requires a closed mesh with two faces at every edge.");
}

float DistanceToMesh(const SceneBvh::ThreadedBvh& bvh, const Vector3& point)
{
    float closestSquared = std::numeric_limits<float>::max();
    uint32 crossings = 0;
    for (uint32 node = 0; node < bvh.NodeCount();)
    {
        const auto bounds = SceneBvh::DecodeNodeBounds(bvh.Nodes.data(), node);
        const Vector3 nearest{std::clamp(point.x, bounds.min.x, bounds.max.x),
                              std::clamp(point.y, bounds.min.y, bounds.max.y),
                              std::clamp(point.z, bounds.min.z, bounds.max.z)};
        const bool testDistance = (point - nearest).LengthSquared() < closestSquared;
        const bool testCrossings = point.x <= bounds.max.x && point.y >= bounds.min.y &&
            point.y <= bounds.max.y && point.z >= bounds.min.z && point.z <= bounds.max.z;
        const uint32 leaf = SceneBvh::DecodeNodeLeafWord(bvh.Nodes.data(), node);
        if ((testDistance || testCrossings) && SceneBvh::IsInteriorLeafWord(leaf))
        {
            ++node;
            continue;
        }
        node = SceneBvh::DecodeNodeMissLink(bvh.Nodes.data(), node);
        if (!testDistance && !testCrossings)
            continue;
        const uint32 first = SceneBvh::DecodeLeafTriangleOffset(leaf);
        const uint32 end = first + SceneBvh::DecodeLeafTriangleCount(leaf);
        for (uint32 triangle = first; triangle < end; ++triangle)
        {
            const Vector3 a = VertexPosition(bvh, 3 * triangle);
            const Vector3 b = VertexPosition(bvh, 3 * triangle + 1);
            const Vector3 c = VertexPosition(bvh, 3 * triangle + 2);
            if (testDistance)
            {
                const Vector3 closest = Mathematics::ClosestPointOnTriangle(point, a, b, c);
                closestSquared = std::min(closestSquared, (point - closest).LengthSquared());
            }
            if (testCrossings && CrossesPositiveX(point, a, b, c))
                ++crossings;
        }
    }
    const float distance = std::sqrt(closestSquared);
    return crossings % 2 == 0 ? distance : -distance;
}

void WriteFieldTexture(const std::filesystem::path& output, const std::vector<uint8>& pixels, uint32 size)
{
    ktxTextureCreateInfo info{};
    info.vkFormat = VK_FORMAT_R8G8B8A8_UNORM;
    info.baseWidth = size * size;
    info.baseHeight = size;
    info.baseDepth = 1;
    info.numDimensions = 2;
    info.numLevels = 1;
    info.numLayers = 1;
    info.numFaces = 1;
    ktxTexture2* texture = nullptr;
    auto error = ktxTexture2_Create(&info, KTX_TEXTURE_CREATE_ALLOC_STORAGE, &texture);
    if (error == KTX_SUCCESS)
    {
        error = ktxTexture_SetImageFromMemory(ktxTexture(texture), 0, 0, 0, pixels.data(), pixels.size());
        if (error == KTX_SUCCESS)
            error = ktxTexture_WriteToNamedFile(ktxTexture(texture), output.string().c_str());
        ktxTexture_Destroy(ktxTexture(texture));
    }
    if (error != KTX_SUCCESS)
        throw std::runtime_error(ktxErrorString(error));
}

void CookField(const Mesh& mesh, uint32 resolution, const std::filesystem::path& output)
{
    if (mesh.PrimitiveTopology != MeshPrimitiveTopology::Triangles || mesh.Indices.size() % 3 != 0)
        throw std::runtime_error("Select a closed triangle mesh.");
    std::vector<float> positions;
    positions.reserve(mesh.Vertices.size() * 3);
    for (const Vertex& vertex : mesh.Vertices)
    {
        for (float position : vertex.Position)
        {
            if (!std::isfinite(position))
                throw std::runtime_error("Mesh contains a nonfinite position.");
            positions.push_back(position);
        }
    }
    RequireClosedMesh(positions, mesh);
    const auto bvh = SceneBvh::ThreadedBvhBuilder::Build({positions, {}, {}, mesh.Indices, {}});
    if (bvh.IsEmpty())
        throw std::runtime_error("Could not build the mesh BVH.");
    const auto bounds = bvh.LocalBounds;
    const Vector3 dimensions = bounds.max - bounds.min;
    // Two samples of padding at either end of the longest axis.
    const float extent = std::max({dimensions.x, dimensions.y, dimensions.z}) *
                         float(resolution - 1) / float(resolution - 5);
    if (!std::isfinite(extent) || extent <= 0.0f)
        throw std::runtime_error("Mesh bounds have no finite extent.");
    const Vector3 origin = (bounds.min + bounds.max - Vector3(extent, extent, extent)) * 0.5f;
    const float spacing = extent / float(resolution - 1);
    std::vector<uint8> pixels(size_t(resolution) * resolution * resolution * 4, 255);
    for (uint32 z = 0; z < resolution; ++z)
        for (uint32 y = 0; y < resolution; ++y)
            for (uint32 x = 0; x < resolution; ++x)
            {
                const Vector3 point = origin + Vector3(float(x), float(y), float(z)) * spacing;
                const float distance = DistanceToMesh(bvh, point);
                const float encoded = std::clamp(distance / extent * 0.5f + 0.5f, 0.0f, 1.0f);
                const uint32 sample = static_cast<uint32>(std::lround(encoded * 65535.0f));
                const size_t offset = ((y * resolution + z) * resolution + x) * 4;
                pixels[offset] = uint8(sample >> 8);
                pixels[offset + 1] = uint8(sample & 255);
            }
    WriteFieldTexture(output, pixels, resolution);
    std::cout.precision(std::numeric_limits<float>::max_digits10);
    std::cout << "Mesh-local field origin (" << origin.x << ", " << origin.y << ", " << origin.z
              << "), width " << extent << ", voxel spacing " << spacing << '\n';
}

uint32 ReadNumber(std::string_view text)
{
    uint32 value = 0;
    const auto result = std::from_chars(text.data(), text.data() + text.size(), value);
    if (result.ec != std::errc{} || result.ptr != text.data() + text.size())
        throw std::runtime_error("Mesh index and resolution must be unsigned integers.");
    return value;
}
}

int main(int argc, char** argv)
{
    using namespace GameEngine;
    try
    {
        if (argc != 5)
            throw std::runtime_error("Usage: MeshDistanceFieldCook MODEL MESH_INDEX RESOLUTION NEW.ktx2");
        const auto meshIndex = ReadNumber(argv[2]);
        const auto resolution = ReadNumber(argv[3]);
        const std::filesystem::path output = argv[4];
        if (resolution < 8 || resolution > 64 || output.extension() != ".ktx2" ||
            std::filesystem::exists(output) || std::filesystem::is_symlink(output))
            throw std::runtime_error("Choose a resolution from 8 to 64 and a new KTX2 output path.");
        AssetManager manager;
        if (!manager.Initialize())
            throw std::runtime_error("Could not initialize asset parsers.");
        AssetManager::ScopedThreadAssetManager current(&manager);
        ModelAsset model(GUID::Generate(), std::filesystem::canonical(argv[1]));
        if (!model.Load() || meshIndex >= model.GetMeshCount())
            throw std::runtime_error("Could not load the selected mesh.");
        CookField(model.GetMesh(meshIndex), resolution, output);
        return 0;
    }
    catch (const std::exception& error)
    {
        std::cerr << error.what() << '\n';
        return 1;
    }
}
