#include "VoxelWorldMeshBuilder.h"

#include "VoxelChunk.h"

#include "Assets/ModelAsset.h"
#include "Types/Fnv1a.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <limits>
#include <vector>

namespace GameEngine::VoxelWorld
{
namespace
{

std::uint32_t Hash3D(std::int32_t x, std::int32_t y, std::int32_t z, std::uint32_t seed) noexcept
{
    std::uint32_t h = static_cast<std::uint32_t>(x) * 374761393u +
                      static_cast<std::uint32_t>(y) * 668265263u +
                      static_cast<std::uint32_t>(z) * 2147483647u +
                      seed * 2246822519u;
    h = (h ^ (h >> 13u)) * 1274126177u;
    return h ^ (h >> 16u);
}

float ToUnitFloat(std::uint32_t h) noexcept
{
    return static_cast<float>(h & 0x00FFFFFFu) / static_cast<float>(0x01000000u);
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

    const float n00 = ToUnitFloat(Hash3D(ix, 0, iz, seed));
    const float n10 = ToUnitFloat(Hash3D(ix + 1, 0, iz, seed));
    const float n01 = ToUnitFloat(Hash3D(ix, 0, iz + 1, seed));
    const float n11 = ToUnitFloat(Hash3D(ix + 1, 0, iz + 1, seed));

    const float nx0 = n00 + (n10 - n00) * sx;
    const float nx1 = n01 + (n11 - n01) * sx;
    return nx0 + (nx1 - nx0) * sz;
}

float ValueNoise3D(float x, float y, float z, std::uint32_t seed) noexcept
{
    const float fx = std::floor(x);
    const float fy = std::floor(y);
    const float fz = std::floor(z);
    const std::int32_t ix = static_cast<std::int32_t>(fx);
    const std::int32_t iy = static_cast<std::int32_t>(fy);
    const std::int32_t iz = static_cast<std::int32_t>(fz);

    const float tx = x - fx;
    const float ty = y - fy;
    const float tz = z - fz;
    const float sx = tx * tx * (3.0f - 2.0f * tx);
    const float sy = ty * ty * (3.0f - 2.0f * ty);
    const float sz = tz * tz * (3.0f - 2.0f * tz);

    const float c000 = ToUnitFloat(Hash3D(ix, iy, iz, seed));
    const float c100 = ToUnitFloat(Hash3D(ix + 1, iy, iz, seed));
    const float c010 = ToUnitFloat(Hash3D(ix, iy + 1, iz, seed));
    const float c110 = ToUnitFloat(Hash3D(ix + 1, iy + 1, iz, seed));
    const float c001 = ToUnitFloat(Hash3D(ix, iy, iz + 1, seed));
    const float c101 = ToUnitFloat(Hash3D(ix + 1, iy, iz + 1, seed));
    const float c011 = ToUnitFloat(Hash3D(ix, iy + 1, iz + 1, seed));
    const float c111 = ToUnitFloat(Hash3D(ix + 1, iy + 1, iz + 1, seed));

    const float x00 = c000 + (c100 - c000) * sx;
    const float x10 = c010 + (c110 - c010) * sx;
    const float x01 = c001 + (c101 - c001) * sx;
    const float x11 = c011 + (c111 - c011) * sx;

    const float y0 = x00 + (x10 - x00) * sy;
    const float y1 = x01 + (x11 - x01) * sy;
    return y0 + (y1 - y0) * sz;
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

float Fbm3D(float x, float y, float z, std::uint32_t seed, int octaves) noexcept
{
    float sum = 0.0f;
    float amp = 0.5f;
    float freq = 1.0f;
    float norm = 0.0f;
    for (int i = 0; i < octaves; ++i)
    {
        sum += ValueNoise3D(x * freq, y * freq, z * freq, seed + static_cast<std::uint32_t>(i * 131)) * amp;
        norm += amp;
        amp *= 0.5f;
        freq *= 2.01f;
    }
    return norm > 0.0f ? (sum / norm) : 0.0f;
}

std::array<float, 3> MaterialLinearRgb(VoxelMaterialId material) noexcept
{
    switch (material)
    {
    case kMaterialStone:
        return {0.42f, 0.43f, 0.46f};
    case kMaterialSoil:
        return {0.36f, 0.25f, 0.16f};
    case kMaterialTurf:
        return {0.30f, 0.56f, 0.24f};
    case kMaterialSand:
        return {0.76f, 0.67f, 0.44f};
    case kMaterialSnow:
        return {0.88f, 0.91f, 0.95f};
    case kMaterialEmissive:
        return {0.95f, 0.72f, 0.28f};
    default:
        return {0.70f, 0.70f, 0.70f};
    }
}

void PresetMaterialDefaults(Components::VoxelTerrainPreset preset,
                            Mathematics::Vector4& outBaseColor,
                            float& outRoughness,
                            float& outMetallic) noexcept
{
    switch (preset)
    {
    case Components::VoxelTerrainPreset::Hills:
        outBaseColor = Mathematics::Vector4(0.42f, 0.60f, 0.34f, 1.0f);
        outRoughness = 0.82f;
        outMetallic = 0.0f;
        return;
    case Components::VoxelTerrainPreset::Caves:
        outBaseColor = Mathematics::Vector4(0.44f, 0.45f, 0.48f, 1.0f);
        outRoughness = 0.88f;
        outMetallic = 0.02f;
        return;
    case Components::VoxelTerrainPreset::Terrace:
        outBaseColor = Mathematics::Vector4(0.70f, 0.55f, 0.38f, 1.0f);
        outRoughness = 0.85f;
        outMetallic = 0.0f;
        return;
    case Components::VoxelTerrainPreset::Islands:
        outBaseColor = Mathematics::Vector4(0.46f, 0.63f, 0.45f, 1.0f);
        outRoughness = 0.78f;
        outMetallic = 0.0f;
        return;
    }
    outBaseColor = Mathematics::Vector4(0.42f, 0.60f, 0.34f, 1.0f);
    outRoughness = 0.82f;
    outMetallic = 0.0f;
}

void ComputeTangentForNormal(const Mathematics::Vector3& normal, float outTangent[4]) noexcept
{
    if (std::abs(normal.x) > 0.5f)
    {
        outTangent[0] = 0.0f;
        outTangent[1] = 0.0f;
        outTangent[2] = (normal.x > 0.0f) ? -1.0f : 1.0f;
        outTangent[3] = 1.0f;
    }
    else if (std::abs(normal.y) > 0.5f)
    {
        outTangent[0] = 1.0f;
        outTangent[1] = 0.0f;
        outTangent[2] = 0.0f;
        outTangent[3] = (normal.y > 0.0f) ? 1.0f : -1.0f;
    }
    else
    {
        outTangent[0] = (normal.z > 0.0f) ? 1.0f : -1.0f;
        outTangent[1] = 0.0f;
        outTangent[2] = 0.0f;
        outTangent[3] = 1.0f;
    }
}

void PopulateVolumeChunks(const Components::VoxelWorldVolume& volume,
                          int chunksX,
                          int chunksY,
                          int chunksZ,
                          std::vector<VoxelChunk>& outChunks)
{
    const int width = volume.Width;
    const int height = volume.Height;
    const int depth = volume.Depth;
    const std::uint32_t seed = static_cast<std::uint32_t>(volume.Seed);
    const float threshold = volume.SurfaceThreshold;

    const auto chunkIndex = [chunksX, chunksY](int cx, int cy, int cz) noexcept -> std::size_t {
        return static_cast<std::size_t>(cx + cy * chunksX + cz * chunksX * chunksY);
    };

    outChunks.resize(static_cast<std::size_t>(chunksX * chunksY * chunksZ));
    for (int cz = 0; cz < chunksZ; ++cz)
    {
        for (int cy = 0; cy < chunksY; ++cy)
        {
            for (int cx = 0; cx < chunksX; ++cx)
            {
                VoxelChunk& chunk = outChunks[chunkIndex(cx, cy, cz)];
                chunk = VoxelChunk({cx, cy, cz});
            }
        }
    }

    if (volume.TerrainPreset == Components::VoxelTerrainPreset::Hills)
    {
        // Reuse the package's existing deterministic terrain chunk generator for column heights,
        // then scale vertically to the requested volume height and surface threshold.
        for (int cz = 0; cz < chunksZ; ++cz)
        {
            for (int cx = 0; cx < chunksX; ++cx)
            {
                const VoxelChunk baseChunk = GenerateTerrainChunk({cx, 0, cz}, seed);
                const float heightScale = static_cast<float>(height) / static_cast<float>(kChunkSize);
                const int thresholdShift = static_cast<int>(std::round((0.45f - threshold) * static_cast<float>(height) * 0.45f));

                for (int lz = 0; lz < kChunkSize; ++lz)
                {
                    const int wz = cz * kChunkSize + lz;
                    if (wz >= depth)
                        continue;

                    for (int lx = 0; lx < kChunkSize; ++lx)
                    {
                        const int wx = cx * kChunkSize + lx;
                        if (wx >= width)
                            continue;

                        int baseSurface = 0;
                        bool hasBeacon = false;
                        for (int ly = kChunkSize - 1; ly >= 0; --ly)
                        {
                            const VoxelMaterialId mat = baseChunk.Get(lx, ly, lz);
                            if (mat == kMaterialEmissive)
                            {
                                hasBeacon = true;
                                continue;
                            }
                            if (mat != kMaterialAir)
                            {
                                baseSurface = ly;
                                break;
                            }
                        }

                        const int surfaceY = std::clamp(
                            static_cast<int>(std::round(static_cast<float>(baseSurface) * heightScale)) + thresholdShift,
                            1,
                            height - 2);

                        for (int wy = 0; wy <= surfaceY; ++wy)
                        {
                            VoxelMaterialId mat = kMaterialStone;
                            if (wy == surfaceY)
                            {
                                if (wy >= static_cast<int>(static_cast<float>(height) * 0.78f))
                                    mat = kMaterialSnow;
                                else if (wy <= std::max(2, height / 6))
                                    mat = kMaterialSand;
                                else
                                    mat = kMaterialTurf;
                            }
                            else if (wy >= surfaceY - 2)
                            {
                                mat = kMaterialSoil;
                            }

                            const int cy = wy / kChunkSize;
                            const int ly = wy % kChunkSize;
                            outChunks[chunkIndex(cx, cy, cz)].Set(lx, ly, lz, mat);
                        }

                        if (hasBeacon && surfaceY + 1 < height)
                        {
                            const int by = surfaceY + 1;
                            outChunks[chunkIndex(cx, by / kChunkSize, cz)].Set(lx, by % kChunkSize, lz, kMaterialEmissive);
                        }
                    }
                }
            }
        }
        return;
    }

    const float halfW = static_cast<float>(width) * 0.5f;
    const float halfH = static_cast<float>(height) * 0.5f;
    const float halfD = static_cast<float>(depth) * 0.5f;

    for (int wz = 0; wz < depth; ++wz)
    {
        const int cz = wz / kChunkSize;
        const int lz = wz % kChunkSize;
        for (int wy = 0; wy < height; ++wy)
        {
            const int cy = wy / kChunkSize;
            const int ly = wy % kChunkSize;
            for (int wx = 0; wx < width; ++wx)
            {
                const int cx = wx / kChunkSize;
                const int lx = wx % kChunkSize;
                VoxelMaterialId mat = kMaterialAir;

                if (volume.TerrainPreset == Components::VoxelTerrainPreset::Caves)
                {
                    if (wy == 0)
                    {
                        mat = kMaterialStone;
                    }
                    else
                    {
                        const float n = Fbm3D(static_cast<float>(wx) * 0.085f,
                                              static_cast<float>(wy) * 0.095f,
                                              static_cast<float>(wz) * 0.085f,
                                              seed, 3);
                        const float yNorm = static_cast<float>(wy) / static_cast<float>(std::max(1, height - 1));
                        const float density = n + (0.35f - yNorm) * 0.45f;
                        if (density >= threshold)
                        {
                            mat = (wy >= height - 2) ? kMaterialSoil : kMaterialStone;
                        }
                    }
                }
                else if (volume.TerrainPreset == Components::VoxelTerrainPreset::Terrace)
                {
                    const float hNoise = Fbm2D(static_cast<float>(wx) * 0.045f,
                                               static_cast<float>(wz) * 0.045f,
                                               seed, 4);
                    const float biased = std::clamp(hNoise + (0.45f - threshold) * 0.5f, 0.0f, 1.0f);
                    constexpr int kSteps = 5;
                    const int stepIndex = std::clamp(static_cast<int>(std::floor(biased * static_cast<float>(kSteps))), 0, kSteps - 1);
                    const int surfaceY = 2 + (stepIndex * std::max(1, height - 4)) / std::max(1, kSteps - 1);
                    if (wy <= surfaceY)
                    {
                        if (wy == surfaceY)
                            mat = (stepIndex >= kSteps - 1) ? kMaterialSnow : ((stepIndex == 0) ? kMaterialSand : kMaterialTurf);
                        else if (wy >= surfaceY - 1)
                            mat = kMaterialSoil;
                        else
                            mat = kMaterialStone;
                    }
                }
                else if (volume.TerrainPreset == Components::VoxelTerrainPreset::Islands)
                {
                    const float nx = (static_cast<float>(wx) + 0.5f - halfW) / std::max(1.0f, halfW);
                    const float ny = (static_cast<float>(wy) + 0.5f - halfH) / std::max(1.0f, halfH);
                    const float nz = (static_cast<float>(wz) + 0.5f - halfD) / std::max(1.0f, halfD);
                    const float radial = std::sqrt(nx * nx + nz * nz);
                    const float n = Fbm3D(static_cast<float>(wx) * 0.075f,
                                          static_cast<float>(wy) * 0.085f,
                                          static_cast<float>(wz) * 0.075f,
                                          seed, 3);
                    // Tapered underside + flat-ish upper cap inside the volume bounds.
                    const float capBias = (ny > 0.15f) ? (0.15f - ny) * 1.4f : (ny + 0.15f) * 0.65f;
                    const float density = (1.0f - radial) * 0.72f + n * 0.55f + capBias;
                    if (density >= threshold + 0.25f)
                    {
                        mat = (ny > 0.08f) ? kMaterialTurf : kMaterialStone;
                    }
                }

                if (mat != kMaterialAir)
                    outChunks[chunkIndex(cx, cy, cz)].Set(lx, ly, lz, mat);
            }
        }
    }

    // Upgrade exposed island top voxels to turf with soil underneath for cleaner layering.
    if (volume.TerrainPreset == Components::VoxelTerrainPreset::Islands)
    {
        for (int wz = 0; wz < depth; ++wz)
        {
            const int cz = wz / kChunkSize;
            const int lz = wz % kChunkSize;
            for (int wx = 0; wx < width; ++wx)
            {
                const int cx = wx / kChunkSize;
                const int lx = wx % kChunkSize;
                for (int wy = height - 1; wy >= 0; --wy)
                {
                    const int cy = wy / kChunkSize;
                    const int ly = wy % kChunkSize;
                    VoxelChunk& chunk = outChunks[chunkIndex(cx, cy, cz)];
                    if (chunk.Get(lx, ly, lz) == kMaterialAir)
                        continue;

                    const bool airAbove = (wy + 1 >= height) ||
                        (outChunks[chunkIndex(cx, (wy + 1) / kChunkSize, cz)].Get(lx, (wy + 1) % kChunkSize, lz) == kMaterialAir);
                    if (airAbove)
                    {
                        chunk.Set(lx, ly, lz, kMaterialTurf);
                        if (wy > 0)
                        {
                            VoxelChunk& below = outChunks[chunkIndex(cx, (wy - 1) / kChunkSize, cz)];
                            if (below.Get(lx, (wy - 1) % kChunkSize, lz) != kMaterialAir)
                                below.Set(lx, (wy - 1) % kChunkSize, lz, kMaterialSoil);
                        }
                    }
                }
            }
        }
    }
}

} // namespace

std::uint64_t ComputeVoxelWorldVolumeRevision(const Components::VoxelWorldVolume& volume) noexcept
{
    Components::VoxelWorldVolume sanitized = volume;
    Components::SanitizeVoxelWorldVolume(sanitized);

    std::uint64_t hash = Hashing::kFnv1a64OffsetBasis;
    hash = Hashing::Fnv1a64Value(hash, sanitized.Seed);
    hash = Hashing::Fnv1a64Value(hash, sanitized.Width);
    hash = Hashing::Fnv1a64Value(hash, sanitized.Height);
    hash = Hashing::Fnv1a64Value(hash, sanitized.Depth);
    hash = Hashing::Fnv1a64Value(hash, sanitized.VoxelScale);
    hash = Hashing::Fnv1a64Value(hash, sanitized.SurfaceThreshold);
    hash = Hashing::Fnv1a64Value(hash, sanitized.TerrainPreset);
    hash = Hashing::Fnv1a64Value(hash, sanitized.GreedyMeshing);
    hash = Hashing::Fnv1a64Value(hash, sanitized.GenerateCollider);
    return (hash == 0u) ? 1u : hash;
}

VoxelWorldMeshOutput BuildVoxelWorldMesh(const Components::VoxelWorldVolume& volume)
{
    Components::VoxelWorldVolume sanitized = volume;
    Components::SanitizeVoxelWorldVolume(sanitized);

    VoxelWorldMeshOutput output{};
    PresetMaterialDefaults(sanitized.TerrainPreset, output.BaseColor, output.Roughness, output.Metallic);
    output.Revision = ComputeVoxelWorldVolumeRevision(sanitized);

    const int chunksX = (sanitized.Width + kChunkSize - 1) / kChunkSize;
    const int chunksY = (sanitized.Height + kChunkSize - 1) / kChunkSize;
    const int chunksZ = (sanitized.Depth + kChunkSize - 1) / kChunkSize;

    std::vector<VoxelChunk> chunks;
    PopulateVolumeChunks(sanitized, chunksX, chunksY, chunksZ, chunks);

    const auto chunkPtr = [&](int cx, int cy, int cz) noexcept -> const VoxelChunk* {
        if (cx < 0 || cx >= chunksX || cy < 0 || cy >= chunksY || cz < 0 || cz >= chunksZ)
            return nullptr;
        return &chunks[static_cast<std::size_t>(cx + cy * chunksX + cz * chunksX * chunksY)];
    };

    auto mesh = std::make_shared<Mesh>();
    mesh->Name = "VoxelWorldVolume";
    mesh->PrimitiveTopology = MeshPrimitiveTopology::Triangles;

    const float scale = sanitized.VoxelScale;
    const float centerOffsetX = -static_cast<float>(sanitized.Width) * 0.5f;
    const float centerOffsetZ = -static_cast<float>(sanitized.Depth) * 0.5f;

    float minX = std::numeric_limits<float>::max();
    float minY = std::numeric_limits<float>::max();
    float minZ = std::numeric_limits<float>::max();
    float maxX = std::numeric_limits<float>::lowest();
    float maxY = std::numeric_limits<float>::lowest();
    float maxZ = std::numeric_limits<float>::lowest();

    for (int cz = 0; cz < chunksZ; ++cz)
    {
        for (int cy = 0; cy < chunksY; ++cy)
        {
            for (int cx = 0; cx < chunksX; ++cx)
            {
                const VoxelChunk* chunk = chunkPtr(cx, cy, cz);
                if (!chunk || chunk->CountSolid() == 0u)
                    continue;

                VoxelChunkNeighbors neighbors{};
                neighbors.NegX = chunkPtr(cx - 1, cy, cz);
                neighbors.PosX = chunkPtr(cx + 1, cy, cz);
                neighbors.NegY = chunkPtr(cx, cy - 1, cz);
                neighbors.PosY = chunkPtr(cx, cy + 1, cz);
                neighbors.NegZ = chunkPtr(cx, cy, cz - 1);
                neighbors.PosZ = chunkPtr(cx, cy, cz + 1);

                const VoxelMesh localMesh = sanitized.GreedyMeshing
                    ? MeshChunkGreedy(*chunk, &neighbors)
                    : MeshChunkNaive(*chunk, &neighbors);
                if (localMesh.Vertices.empty() || localMesh.Indices.empty())
                    continue;

                const std::uint32_t baseVertex = static_cast<std::uint32_t>(mesh->Vertices.size());
                mesh->Vertices.reserve(mesh->Vertices.size() + localMesh.Vertices.size());
                mesh->Color0.reserve(mesh->Color0.size() + localMesh.Vertices.size() * 4u);
                mesh->Indices.reserve(mesh->Indices.size() + localMesh.Indices.size());

                const float chunkOriginX = static_cast<float>(cx * kChunkSize) + centerOffsetX;
                const float chunkOriginY = static_cast<float>(cy * kChunkSize);
                const float chunkOriginZ = static_cast<float>(cz * kChunkSize) + centerOffsetZ;

                for (const VoxelVertex& src : localMesh.Vertices)
                {
                    Vertex dst{};
                    dst.Position[0] = (chunkOriginX + src.Position.x) * scale;
                    dst.Position[1] = (chunkOriginY + src.Position.y) * scale;
                    dst.Position[2] = (chunkOriginZ + src.Position.z) * scale;
                    dst.Normal[0] = src.Normal.x;
                    dst.Normal[1] = src.Normal.y;
                    dst.Normal[2] = src.Normal.z;
                    dst.TexCoords[0] = src.U;
                    dst.TexCoords[1] = src.V;
                    ComputeTangentForNormal(src.Normal, dst.Tangent);
                    mesh->Vertices.push_back(dst);

                    const std::array<float, 3> rgb = MaterialLinearRgb(src.Material);
                    const float aoFactor = 0.55f + 0.45f * (static_cast<float>(std::min<std::uint8_t>(src.AmbientOcclusion, 3u)) / 3.0f);
                    mesh->Color0.push_back(std::clamp(rgb[0] * aoFactor, 0.0f, 1.0f));
                    mesh->Color0.push_back(std::clamp(rgb[1] * aoFactor, 0.0f, 1.0f));
                    mesh->Color0.push_back(std::clamp(rgb[2] * aoFactor, 0.0f, 1.0f));
                    mesh->Color0.push_back(1.0f);

                    minX = std::min(minX, dst.Position[0]);
                    minY = std::min(minY, dst.Position[1]);
                    minZ = std::min(minZ, dst.Position[2]);
                    maxX = std::max(maxX, dst.Position[0]);
                    maxY = std::max(maxY, dst.Position[1]);
                    maxZ = std::max(maxZ, dst.Position[2]);
                }

                for (const std::uint32_t idx : localMesh.Indices)
                    mesh->Indices.push_back(baseVertex + idx);
            }
        }
    }

    if (!mesh->Vertices.empty())
    {
        mesh->MinBounds[0] = minX;
        mesh->MinBounds[1] = minY;
        mesh->MinBounds[2] = minZ;
        mesh->MaxBounds[0] = maxX;
        mesh->MaxBounds[1] = maxY;
        mesh->MaxBounds[2] = maxZ;
    }

    output.CpuMesh = std::move(mesh);
    return output;
}

} // namespace GameEngine::VoxelWorld
