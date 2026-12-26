#include "VoxelChunk.h"

#include <algorithm>
#include <cmath>
#include <cstdlib>

namespace GameEngine::VoxelWorld
{
namespace
{

VoxelMaterialId SampleExtended(const VoxelChunk& chunk,
                               const VoxelChunkNeighbors* neighbors,
                               int x,
                               int y,
                               int z) noexcept
{
    if (VoxelChunk::IsInBounds(x, y, z))
        return chunk.Get(x, y, z);

    if (!neighbors)
        return kMaterialAir;

    if (x < 0 && x >= -kChunkSize && y >= 0 && y < kChunkSize && z >= 0 && z < kChunkSize && neighbors->NegX)
        return neighbors->NegX->Get(x + kChunkSize, y, z);
    if (x >= kChunkSize && x < 2 * kChunkSize && y >= 0 && y < kChunkSize && z >= 0 && z < kChunkSize && neighbors->PosX)
        return neighbors->PosX->Get(x - kChunkSize, y, z);
    if (y < 0 && y >= -kChunkSize && x >= 0 && x < kChunkSize && z >= 0 && z < kChunkSize && neighbors->NegY)
        return neighbors->NegY->Get(x, y + kChunkSize, z);
    if (y >= kChunkSize && y < 2 * kChunkSize && x >= 0 && x < kChunkSize && z >= 0 && z < kChunkSize && neighbors->PosY)
        return neighbors->PosY->Get(x, y - kChunkSize, z);
    if (z < 0 && z >= -kChunkSize && x >= 0 && x < kChunkSize && y >= 0 && y < kChunkSize && neighbors->NegZ)
        return neighbors->NegZ->Get(x, y, z + kChunkSize);
    if (z >= kChunkSize && z < 2 * kChunkSize && x >= 0 && x < kChunkSize && y >= 0 && y < kChunkSize && neighbors->PosZ)
        return neighbors->PosZ->Get(x, y, z - kChunkSize);

    return kMaterialAir;
}

std::uint8_t ComputeVertexAo(bool side1, bool side2, bool corner) noexcept
{
    if (side1 && side2)
        return 0;
    return static_cast<std::uint8_t>(3 - (static_cast<int>(side1) + static_cast<int>(side2) + static_cast<int>(corner)));
}

std::uint8_t ComputeFaceAoMask(const VoxelChunk& chunk,
                               const VoxelChunkNeighbors* neighbors,
                               int airX,
                               int airY,
                               int airZ,
                               int uAxis,
                               int vAxis) noexcept
{
    const auto isSolid = [&](int x, int y, int z) noexcept {
        return SampleExtended(chunk, neighbors, x, y, z) != kMaterialAir;
    };

    constexpr int kCornerOffsets[4][2] = {{-1, -1}, {1, -1}, {1, 1}, {-1, 1}};
    std::uint8_t mask = 0;
    for (int cornerIndex = 0; cornerIndex < 4; ++cornerIndex)
    {
        const int su = kCornerOffsets[cornerIndex][0];
        const int sv = kCornerOffsets[cornerIndex][1];

        int p1[3] = {airX, airY, airZ};
        p1[uAxis] += su;
        int p2[3] = {airX, airY, airZ};
        p2[vAxis] += sv;
        int pc[3] = {airX, airY, airZ};
        pc[uAxis] += su;
        pc[vAxis] += sv;

        const std::uint8_t ao = ComputeVertexAo(
            isSolid(p1[0], p1[1], p1[2]),
            isSolid(p2[0], p2[1], p2[2]),
            isSolid(pc[0], pc[1], pc[2]));
        mask |= static_cast<std::uint8_t>(ao << (cornerIndex * 2));
    }
    return mask;
}

void EmitQuad(VoxelMesh& mesh,
              int axis,
              bool positiveFace,
              int planeCoord,
              int uStart,
              int vStart,
              int width,
              int height,
              VoxelMaterialId material,
              std::uint8_t aoMask)
{
    const int uAxis = (axis + 1) % 3;
    const int vAxis = (axis + 2) % 3;

    float base[3] = {0.0f, 0.0f, 0.0f};
    base[axis] = static_cast<float>(planeCoord);
    base[uAxis] = static_cast<float>(uStart);
    base[vAxis] = static_cast<float>(vStart);

    float du[3] = {0.0f, 0.0f, 0.0f};
    du[uAxis] = static_cast<float>(width);

    float dv[3] = {0.0f, 0.0f, 0.0f};
    dv[vAxis] = static_cast<float>(height);

    Mathematics::Vector3 normal(0.0f, 0.0f, 0.0f);
    normal[axis] = positiveFace ? 1.0f : -1.0f;

    const float uMax = static_cast<float>(width);
    const float vMax = static_cast<float>(height);

    const std::uint32_t baseVertex = static_cast<std::uint32_t>(mesh.Vertices.size());
    const std::uint8_t ao[4] = {
        static_cast<std::uint8_t>(aoMask & 0x3u),
        static_cast<std::uint8_t>((aoMask >> 2) & 0x3u),
        static_cast<std::uint8_t>((aoMask >> 4) & 0x3u),
        static_cast<std::uint8_t>((aoMask >> 6) & 0x3u),
    };

    const Mathematics::Vector3 p0(base[0], base[1], base[2]);
    const Mathematics::Vector3 p1(base[0] + du[0], base[1] + du[1], base[2] + du[2]);
    const Mathematics::Vector3 p2(base[0] + du[0] + dv[0], base[1] + du[1] + dv[1], base[2] + du[2] + dv[2]);
    const Mathematics::Vector3 p3(base[0] + dv[0], base[1] + dv[1], base[2] + dv[2]);

    mesh.Vertices.push_back({p0, normal, 0.0f, 0.0f, material, ao[0]});
    mesh.Vertices.push_back({p1, normal, uMax, 0.0f, material, ao[1]});
    mesh.Vertices.push_back({p2, normal, uMax, vMax, material, ao[2]});
    mesh.Vertices.push_back({p3, normal, 0.0f, vMax, material, ao[3]});

    VoxelQuad quad;
    quad.Axis = static_cast<std::uint8_t>(axis);
    quad.PositiveFace = positiveFace;
    quad.Material = material;
    quad.AoMask = aoMask;

    const bool flipDiag = (ao[0] + ao[2]) < (ao[1] + ao[3]);
    if (positiveFace)
    {
        quad.VertexIndices = {baseVertex + 0, baseVertex + 1, baseVertex + 2, baseVertex + 3};
        if (flipDiag)
        {
            mesh.Indices.insert(mesh.Indices.end(),
                                {baseVertex + 1, baseVertex + 2, baseVertex + 3,
                                 baseVertex + 1, baseVertex + 3, baseVertex + 0});
        }
        else
        {
            mesh.Indices.insert(mesh.Indices.end(),
                                {baseVertex + 0, baseVertex + 1, baseVertex + 2,
                                 baseVertex + 0, baseVertex + 2, baseVertex + 3});
        }
    }
    else
    {
        quad.VertexIndices = {baseVertex + 0, baseVertex + 3, baseVertex + 2, baseVertex + 1};
        if (flipDiag)
        {
            mesh.Indices.insert(mesh.Indices.end(),
                                {baseVertex + 1, baseVertex + 0, baseVertex + 3,
                                 baseVertex + 1, baseVertex + 3, baseVertex + 2});
        }
        else
        {
            mesh.Indices.insert(mesh.Indices.end(),
                                {baseVertex + 0, baseVertex + 3, baseVertex + 2,
                                 baseVertex + 0, baseVertex + 2, baseVertex + 1});
        }
    }

    mesh.Quads.push_back(quad);
}

struct SliceMaskCell
{
    VoxelMaterialId Material = kMaterialAir;
    std::uint8_t AoMask = 0;
    bool Valid = false;

    bool operator==(const SliceMaskCell& other) const noexcept
    {
        return Valid == other.Valid && Material == other.Material && AoMask == other.AoMask;
    }
};

std::uint32_t Hash2D(std::int32_t x, std::int32_t z, std::uint32_t seed) noexcept
{
    std::uint32_t h = static_cast<std::uint32_t>(x) * 374761393u +
                      static_cast<std::uint32_t>(z) * 668265263u +
                      seed * 2246822519u;
    h = (h ^ (h >> 13)) * 1274126177u;
    return h ^ (h >> 16);
}

float ValueNoise2D(float x, float z, std::uint32_t seed) noexcept
{
    const float fx = std::floor(x);
    const float fz = std::floor(z);
    const std::int32_t ix = static_cast<std::int32_t>(fx);
    const std::int32_t iz = static_cast<std::int32_t>(fz);

    const float tx = x - fx;
    const float tz = z - fz;
    const float sx = tx * tx * (3.0f - 2.0f * tx);
    const float sz = tz * tz * (3.0f - 2.0f * tz);

    const auto toUnit = [](std::uint32_t v) noexcept {
        return static_cast<float>(v & 0x00FFFFFFu) / static_cast<float>(0x01000000u);
    };

    const float n00 = toUnit(Hash2D(ix, iz, seed));
    const float n10 = toUnit(Hash2D(ix + 1, iz, seed));
    const float n01 = toUnit(Hash2D(ix, iz + 1, seed));
    const float n11 = toUnit(Hash2D(ix + 1, iz + 1, seed));

    const float nx0 = n00 + (n10 - n00) * sx;
    const float nx1 = n01 + (n11 - n01) * sx;
    return nx0 + (nx1 - nx0) * sz;
}

float Fbm2D(float x, float z, std::uint32_t seed, int octaves) noexcept
{
    float sum = 0.0f;
    float amp = 0.5f;
    float freq = 1.0f;
    float norm = 0.0f;
    for (int i = 0; i < octaves; ++i)
    {
        sum += ValueNoise2D(x * freq, z * freq, seed + static_cast<std::uint32_t>(i * 97)) * amp;
        norm += amp;
        amp *= 0.5f;
        freq *= 2.03f;
    }
    return norm > 0.0f ? (sum / norm) : 0.0f;
}

int ChebyshevDistance(const VoxelChunkCoord& a, const VoxelChunkCoord& b) noexcept
{
    const int dx = std::abs(a.X - b.X);
    const int dz = std::abs(a.Z - b.Z);
    return std::max(dx, dz);
}

} // namespace

VoxelChunk::VoxelChunk(VoxelChunkCoord coord)
    : m_Coord(coord)
{
}

VoxelMaterialId VoxelChunk::Get(int x, int y, int z) const noexcept
{
    if (!IsInBounds(x, y, z))
        return kMaterialAir;
    return m_Voxels[ToIndex(x, y, z)];
}

void VoxelChunk::Set(int x, int y, int z, VoxelMaterialId material) noexcept
{
    if (!IsInBounds(x, y, z))
        return;
    m_Voxels[ToIndex(x, y, z)] = material;
}

void VoxelChunk::Clear() noexcept
{
    m_Voxels.fill(kMaterialAir);
}

void VoxelChunk::Fill(VoxelMaterialId material) noexcept
{
    m_Voxels.fill(material);
}

std::size_t VoxelChunk::CountSolid() const noexcept
{
    std::size_t count = 0;
    for (const VoxelMaterialId mat : m_Voxels)
    {
        if (mat != kMaterialAir)
            ++count;
    }
    return count;
}

float VoxelMesh::ComputeSurfaceArea() const noexcept
{
    float totalArea = 0.0f;
    for (std::size_t i = 0; i + 2 < Indices.size(); i += 3)
    {
        const Mathematics::Vector3& a = Vertices[Indices[i]].Position;
        const Mathematics::Vector3& b = Vertices[Indices[i + 1]].Position;
        const Mathematics::Vector3& c = Vertices[Indices[i + 2]].Position;
        totalArea += 0.5f * Mathematics::Vector3::Cross(b - a, c - a).Length();
    }
    return totalArea;
}

bool VoxelMesh::VerifyOutwardNormals() const noexcept
{
    for (std::size_t i = 0; i + 2 < Indices.size(); i += 3)
    {
        const VoxelVertex& va = Vertices[Indices[i]];
        const VoxelVertex& vb = Vertices[Indices[i + 1]];
        const VoxelVertex& vc = Vertices[Indices[i + 2]];
        const Mathematics::Vector3 geomNormal = Mathematics::Vector3::Cross(
            vb.Position - va.Position, vc.Position - va.Position);
        if (geomNormal.LengthSquared() <= 1e-8f)
            return false;
        if (Mathematics::Vector3::Dot(geomNormal, va.Normal) <= 0.0f)
            return false;
    }
    return true;
}

VoxelMesh MeshChunkNaive(const VoxelChunk& chunk, const VoxelChunkNeighbors* neighbors)
{
    VoxelMesh mesh;
    for (int axis = 0; axis < 3; ++axis)
    {
        const int uAxis = (axis + 1) % 3;
        const int vAxis = (axis + 2) % 3;

        for (int faceSign = 0; faceSign < 2; ++faceSign)
        {
            const bool positiveFace = (faceSign == 1);
            const int step = positiveFace ? 1 : -1;

            for (int d = 0; d < kChunkSize; ++d)
            {
                const int planeCoord = positiveFace ? (d + 1) : d;
                for (int v = 0; v < kChunkSize; ++v)
                {
                    for (int u = 0; u < kChunkSize; ++u)
                    {
                        int cell[3] = {0, 0, 0};
                        cell[axis] = d;
                        cell[uAxis] = u;
                        cell[vAxis] = v;

                        const VoxelMaterialId mat = chunk.Get(cell[0], cell[1], cell[2]);
                        if (mat == kMaterialAir)
                            continue;

                        int adj[3] = {cell[0], cell[1], cell[2]};
                        adj[axis] += step;
                        if (SampleExtended(chunk, neighbors, adj[0], adj[1], adj[2]) != kMaterialAir)
                            continue;

                        const std::uint8_t aoMask = ComputeFaceAoMask(
                            chunk, neighbors, adj[0], adj[1], adj[2], uAxis, vAxis);
                        EmitQuad(mesh, axis, positiveFace, planeCoord, u, v, 1, 1, mat, aoMask);
                    }
                }
            }
        }
    }
    return mesh;
}

VoxelMesh MeshChunkGreedy(const VoxelChunk& chunk, const VoxelChunkNeighbors* neighbors)
{
    VoxelMesh mesh;
    std::array<SliceMaskCell, kChunkSize * kChunkSize> mask{};

    for (int axis = 0; axis < 3; ++axis)
    {
        const int uAxis = (axis + 1) % 3;
        const int vAxis = (axis + 2) % 3;

        for (int faceSign = 0; faceSign < 2; ++faceSign)
        {
            const bool positiveFace = (faceSign == 1);
            const int step = positiveFace ? 1 : -1;

            for (int d = 0; d < kChunkSize; ++d)
            {
                const int planeCoord = positiveFace ? (d + 1) : d;

                for (int v = 0; v < kChunkSize; ++v)
                {
                    for (int u = 0; u < kChunkSize; ++u)
                    {
                        SliceMaskCell& entry = mask[static_cast<std::size_t>(v * kChunkSize + u)];
                        entry = {};

                        int cell[3] = {0, 0, 0};
                        cell[axis] = d;
                        cell[uAxis] = u;
                        cell[vAxis] = v;

                        const VoxelMaterialId mat = chunk.Get(cell[0], cell[1], cell[2]);
                        if (mat == kMaterialAir)
                            continue;

                        int adj[3] = {cell[0], cell[1], cell[2]};
                        adj[axis] += step;
                        if (SampleExtended(chunk, neighbors, adj[0], adj[1], adj[2]) != kMaterialAir)
                            continue;

                        entry.Valid = true;
                        entry.Material = mat;
                        entry.AoMask = ComputeFaceAoMask(chunk, neighbors, adj[0], adj[1], adj[2], uAxis, vAxis);
                    }
                }

                for (int v = 0; v < kChunkSize; ++v)
                {
                    for (int u = 0; u < kChunkSize;)
                    {
                        const SliceMaskCell seed = mask[static_cast<std::size_t>(v * kChunkSize + u)];
                        if (!seed.Valid)
                        {
                            ++u;
                            continue;
                        }

                        int width = 1;
                        while (u + width < kChunkSize &&
                               mask[static_cast<std::size_t>(v * kChunkSize + u + width)] == seed)
                        {
                            ++width;
                        }

                        int height = 1;
                        bool canExtend = true;
                        while (v + height < kChunkSize && canExtend)
                        {
                            for (int k = 0; k < width; ++k)
                            {
                                if (!(mask[static_cast<std::size_t>((v + height) * kChunkSize + u + k)] == seed))
                                {
                                    canExtend = false;
                                    break;
                                }
                            }
                            if (canExtend)
                                ++height;
                        }

                        EmitQuad(mesh, axis, positiveFace, planeCoord, u, v, width, height, seed.Material, seed.AoMask);

                        for (int dy = 0; dy < height; ++dy)
                        {
                            for (int dx = 0; dx < width; ++dx)
                            {
                                mask[static_cast<std::size_t>((v + dy) * kChunkSize + u + dx)].Valid = false;
                            }
                        }

                        u += width;
                    }
                }
            }
        }
    }

    return mesh;
}

MeshComparisonStats CompareChunkMeshing(const VoxelChunk& chunk, const VoxelChunkNeighbors* neighbors)
{
    const VoxelMesh naive = MeshChunkNaive(chunk, neighbors);
    const VoxelMesh greedy = MeshChunkGreedy(chunk, neighbors);

    MeshComparisonStats stats;
    stats.NaiveQuads = naive.CountQuads();
    stats.GreedyQuads = greedy.CountQuads();
    stats.NaiveSurfaceArea = naive.ComputeSurfaceArea();
    stats.GreedySurfaceArea = greedy.ComputeSurfaceArea();
    if (stats.NaiveQuads > 0)
    {
        stats.ReductionPercent = 100.0f * (1.0f - static_cast<float>(stats.GreedyQuads) / static_cast<float>(stats.NaiveQuads));
    }
    return stats;
}

VoxelChunk GenerateTerrainChunk(VoxelChunkCoord coord, std::uint32_t seed)
{
    VoxelChunk chunk(coord);
    const int baseWorldX = coord.X * kChunkSize;
    const int baseWorldY = coord.Y * kChunkSize;
    const int baseWorldZ = coord.Z * kChunkSize;

    for (int z = 0; z < kChunkSize; ++z)
    {
        for (int x = 0; x < kChunkSize; ++x)
        {
            const float wx = static_cast<float>(baseWorldX + x);
            const float wz = static_cast<float>(baseWorldZ + z);

            const float elevation = Fbm2D(wx * 0.032f, wz * 0.032f, seed, 4);
            const float detail = ValueNoise2D(wx * 0.09f, wz * 0.09f, seed ^ 0x5A5AA5A5u);
            const int surfaceY = 2 + static_cast<int>(std::round(elevation * 10.0f + detail * 2.5f));

            for (int y = 0; y < kChunkSize; ++y)
            {
                const int wy = baseWorldY + y;
                if (wy > surfaceY)
                    continue;

                if (wy == surfaceY)
                {
                    if (wy >= 12)
                        chunk.Set(x, y, z, kMaterialSnow);
                    else if (wy <= 4)
                        chunk.Set(x, y, z, kMaterialSand);
                    else
                        chunk.Set(x, y, z, kMaterialTurf);
                }
                else if (wy >= surfaceY - 2)
                {
                    chunk.Set(x, y, z, kMaterialSoil);
                }
                else
                {
                    chunk.Set(x, y, z, kMaterialStone);
                }
            }
        }
    }

    // Place a deterministic emissive beacon voxel near high ground for lighting previews.
    const std::uint32_t markerHash = Hash2D(coord.X, coord.Z, seed ^ 0x12345678u);
    const int mx = static_cast<int>((markerHash >> 0) & 7u) + 4;
    const int mz = static_cast<int>((markerHash >> 3) & 7u) + 4;
    for (int y = kChunkSize - 2; y >= 0; --y)
    {
        if (chunk.Get(mx, y, mz) != kMaterialAir)
        {
            chunk.Set(mx, y + 1, mz, kMaterialEmissive);
            break;
        }
    }

    return chunk;
}

void ChunkStreamingConfig::Sanitize()
{
    LoadRadius = std::clamp(LoadRadius, 0, 8);
    UnloadHysteresis = std::clamp(UnloadHysteresis, 0, 6);
    MaxChunksPerFrame = std::clamp<std::size_t>(MaxChunksPerFrame, 1, 64);
    MaxCachedChunks = std::clamp<std::size_t>(MaxCachedChunks, 1, 2048);
}

ChunkStreamer::ChunkStreamer(ChunkStreamingConfig config)
    : m_Config(config)
{
    m_Config.Sanitize();
}

void ChunkStreamer::SetConfig(const ChunkStreamingConfig& config)
{
    m_Config = config;
    m_Config.Sanitize();
}

void ChunkStreamer::Reset(std::uint32_t seed)
{
    m_Config.Seed = seed;
    Clear();
}

void ChunkStreamer::Clear()
{
    m_Chunks.clear();
    m_LruOrder.clear();
    m_PendingQueue.clear();
    m_BuiltLastFrame = 0;
    m_UnloadedLastFrame = 0;
}

VoxelChunkCoord ChunkStreamer::WorldToChunkCoord(const Mathematics::Vector3& worldPos) noexcept
{
    const float invSize = 1.0f / static_cast<float>(kChunkSize);
    return {
        static_cast<std::int32_t>(std::floor(worldPos.x * invSize)),
        static_cast<std::int32_t>(std::floor(worldPos.y * invSize)),
        static_cast<std::int32_t>(std::floor(worldPos.z * invSize))
    };
}

void ChunkStreamer::TouchLru(Entry& entry)
{
    m_LruOrder.splice(m_LruOrder.begin(), m_LruOrder, entry.LruIterator);
    entry.LruIterator = m_LruOrder.begin();
}

void ChunkStreamer::EnforceCacheCap()
{
    while (m_Chunks.size() > m_Config.MaxCachedChunks && !m_LruOrder.empty())
    {
        const VoxelChunkCoord oldest = m_LruOrder.back();
        m_LruOrder.pop_back();
        if (m_Chunks.erase(oldest) > 0)
            ++m_UnloadedLastFrame;
    }
}

void ChunkStreamer::Update(const Mathematics::Vector3& cameraWorldPos)
{
    m_BuiltLastFrame = 0;
    m_UnloadedLastFrame = 0;

    const VoxelChunkCoord center = WorldToChunkCoord(cameraWorldPos);
    m_LastCenterChunk = center;

    const int unloadRadius = m_Config.LoadRadius + m_Config.UnloadHysteresis;

    // 1. Unload chunks strictly beyond load radius + hysteresis.
    for (auto it = m_Chunks.begin(); it != m_Chunks.end();)
    {
        if (ChebyshevDistance(it->first, center) > unloadRadius)
        {
            m_LruOrder.erase(it->second.LruIterator);
            it = m_Chunks.erase(it);
            ++m_UnloadedLastFrame;
        }
        else
        {
            if (ChebyshevDistance(it->first, center) <= m_Config.LoadRadius)
                TouchLru(it->second);
            ++it;
        }
    }

    // 2. Rebuild pending list for missing chunks within LoadRadius, sorted nearest-first.
    m_PendingQueue.clear();
    for (int dz = -m_Config.LoadRadius; dz <= m_Config.LoadRadius; ++dz)
    {
        for (int dx = -m_Config.LoadRadius; dx <= m_Config.LoadRadius; ++dx)
        {
            const VoxelChunkCoord coord{center.X + dx, 0, center.Z + dz};
            if (m_Chunks.find(coord) == m_Chunks.end())
                m_PendingQueue.push_back(coord);
        }
    }

    std::sort(m_PendingQueue.begin(), m_PendingQueue.end(),
              [&center](const VoxelChunkCoord& a, const VoxelChunkCoord& b) {
                  const int dax = a.X - center.X;
                  const int daz = a.Z - center.Z;
                  const int dbx = b.X - center.X;
                  const int dbz = b.Z - center.Z;
                  const int distA = dax * dax + daz * daz;
                  const int distB = dbx * dbx + dbz * dbz;
                  if (distA != distB)
                      return distA < distB;
                  return a < b;
              });

    // 3. Build up to MaxChunksPerFrame chunks.
    const std::size_t buildCount = std::min(m_Config.MaxChunksPerFrame, m_PendingQueue.size());
    for (std::size_t i = 0; i < buildCount; ++i)
    {
        const VoxelChunkCoord coord = m_PendingQueue[i];
        VoxelChunk generated = GenerateTerrainChunk(coord, m_Config.Seed);
        m_LruOrder.push_front(coord);
        m_Chunks.emplace(coord, Entry{std::move(generated), m_LruOrder.begin()});
        ++m_BuiltLastFrame;
    }
    m_PendingQueue.erase(m_PendingQueue.begin(), m_PendingQueue.begin() + static_cast<std::ptrdiff_t>(buildCount));

    // 4. Enforce LRU cache capacity.
    EnforceCacheCap();
}

const VoxelChunk* ChunkStreamer::GetChunk(VoxelChunkCoord coord) const
{
    const auto it = m_Chunks.find(coord);
    return it != m_Chunks.end() ? &it->second.Chunk : nullptr;
}

std::vector<VoxelChunkCoord> ChunkStreamer::GetLoadedCoords() const
{
    std::vector<VoxelChunkCoord> coords;
    coords.reserve(m_Chunks.size());
    for (const auto& [coord, entry] : m_Chunks)
    {
        (void)entry;
        coords.push_back(coord);
    }
    std::sort(coords.begin(), coords.end());
    return coords;
}

} // namespace GameEngine::VoxelWorld
