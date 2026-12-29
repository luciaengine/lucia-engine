#include "GroundsJsMeshBuilder.h"

#include "Assets/ModelAsset.h"
#include "GroundsJsCatalog.h"
#include "Types/Fnv1a.h"

#include <algorithm>
#include <cmath>
#include <cstring>
#include <limits>
#include <vector>

namespace GameEngine::GroundsJs
{
namespace
{

uint64_t HashFloatBits(uint64_t h, float v)
{
    uint32_t bits = 0u;
    std::memcpy(&bits, &v, sizeof(bits));
    return Hashing::HashCombine(h, bits);
}

int32_t ResolveMeshGrid(int32_t requested, QualityTier quality)
{
    int32_t base = std::clamp(requested, 32, 256);
    if (quality == QualityTier::Low)
        base = std::min(base, 48);
    else if (quality == QualityTier::Medium)
        base = std::min(base, 96);
    return std::max(16, base);
}

void ComputeMaterialResponse(const GroundSurfaceDescriptor& desc,
                             float wetness,
                             float wear,
                             Mathematics::Vector4& outColor,
                             float& outRoughness,
                             float& outMetallic)
{
    const float w = std::clamp(wetness, 0.0f, 1.0f);
    const float wr = std::clamp(wear, 0.0f, 1.0f);
    // Wet darkening proportional to surface porosity (matching GroundsJS pores field).
    const float darken = 1.0f - (0.48f * w * desc.WetDarkeningPores);
    const float wearLift = 1.0f + 0.14f * wr * (desc.Hard ? 1.0f : -0.45f);
    const float scale = std::clamp(darken * wearLift, 0.25f, 1.25f);
    outColor = Mathematics::Vector4(
        std::clamp(desc.BaseColorLinear[0] * scale, 0.0f, 1.0f),
        std::clamp(desc.BaseColorLinear[1] * scale, 0.0f, 1.0f),
        std::clamp(desc.BaseColorLinear[2] * scale, 0.0f, 1.0f),
        1.0f);
    const float wetRough = desc.Roughness * (1.0f - 0.65f * w) + 0.08f * w;
    outRoughness = std::clamp(wetRough + (desc.Hard ? -0.06f * wr : 0.05f * wr), 0.04f, 1.0f);
    outMetallic = std::clamp(desc.Metallic, 0.0f, 1.0f);
}

void PopulateGridMesh(Mesh& mesh,
                      Mathematics::BoundingBox& outBounds,
                      float sizeX,
                      float sizeZ,
                      int32_t segX,
                      int32_t segZ,
                      const auto& sampleHeight)
{
    const int32_t cols = segX + 1;
    const int32_t rows = segZ + 1;
    const float halfX = sizeX * 0.5f;
    const float halfZ = sizeZ * 0.5f;
    const float dx = sizeX / static_cast<float>(segX);
    const float dz = sizeZ / static_cast<float>(segZ);

    std::vector<float> heights(static_cast<std::size_t>(cols) * static_cast<std::size_t>(rows), 0.0f);
    float minY = std::numeric_limits<float>::infinity();
    float maxY = -std::numeric_limits<float>::infinity();

    for (int32_t j = 0; j < rows; ++j)
    {
        const float z = -halfZ + static_cast<float>(j) * dz;
        for (int32_t i = 0; i < cols; ++i)
        {
            const float x = -halfX + static_cast<float>(i) * dx;
            const float y = sampleHeight(x, z);
            heights[static_cast<std::size_t>(j * cols + i)] = y;
            minY = std::min(minY, y);
            maxY = std::max(maxY, y);
        }
    }

    if (!std::isfinite(minY) || !std::isfinite(maxY))
    {
        minY = 0.0f;
        maxY = 0.0f;
    }

    mesh.Vertices.clear();
    mesh.Vertices.reserve(heights.size());
    mesh.Indices.clear();
    mesh.Indices.reserve(static_cast<std::size_t>(segX) * static_cast<std::size_t>(segZ) * 6u);

    auto heightAt = [&](int32_t i, int32_t j) -> float {
        const int32_t ci = std::clamp(i, 0, segX);
        const int32_t cj = std::clamp(j, 0, segZ);
        return heights[static_cast<std::size_t>(cj * cols + ci)];
    };

    for (int32_t j = 0; j < rows; ++j)
    {
        const float z = -halfZ + static_cast<float>(j) * dz;
        const float v = static_cast<float>(j) / static_cast<float>(segZ);
        for (int32_t i = 0; i < cols; ++i)
        {
            const float x = -halfX + static_cast<float>(i) * dx;
            const float u = static_cast<float>(i) / static_cast<float>(segX);
            const float y = heights[static_cast<std::size_t>(j * cols + i)];

            const float hxL = heightAt(i - 1, j);
            const float hxR = heightAt(i + 1, j);
            const float hzB = heightAt(i, j - 1);
            const float hzF = heightAt(i, j + 1);
            const float stepX = (i == 0 || i == segX) ? dx : (2.0f * dx);
            const float stepZ = (j == 0 || j == segZ) ? dz : (2.0f * dz);

            float nx = (hxL - hxR) / std::max(1e-5f, stepX);
            float ny = 1.0f;
            float nz = (hzB - hzF) / std::max(1e-5f, stepZ);
            const float nLen = std::sqrt(nx * nx + ny * ny + nz * nz);
            if (nLen > 1e-6f)
            {
                nx /= nLen;
                ny /= nLen;
                nz /= nLen;
            }

            // Orthonormal tangent aligned with +X
            float tx = 1.0f;
            float ty = -nx / std::max(0.15f, ny);
            float tz = 0.0f;
            const float tLen = std::sqrt(tx * tx + ty * ty + tz * tz);
            if (tLen > 1e-6f)
            {
                tx /= tLen;
                ty /= tLen;
            }

            Vertex vert{};
            vert.Position[0] = x;
            vert.Position[1] = y;
            vert.Position[2] = z;
            vert.Normal[0] = nx;
            vert.Normal[1] = ny;
            vert.Normal[2] = nz;
            vert.TexCoords[0] = u * (sizeX * 0.5f);
            vert.TexCoords[1] = v * (sizeZ * 0.5f);
            vert.Tangent[0] = tx;
            vert.Tangent[1] = ty;
            vert.Tangent[2] = tz;
            vert.Tangent[3] = 1.0f;
            mesh.Vertices.push_back(vert);
        }
    }

    // Match GroundsJS diagonal orientation: (i+1, j) to (i, j+1).
    for (int32_t j = 0; j < segZ; ++j)
    {
        for (int32_t i = 0; i < segX; ++i)
        {
            const uint32_t a = static_cast<uint32_t>(j * cols + i);
            const uint32_t b = a + 1u;
            const uint32_t c = a + static_cast<uint32_t>(cols);
            const uint32_t d = c + 1u;

            mesh.Indices.push_back(a);
            mesh.Indices.push_back(c);
            mesh.Indices.push_back(b);

            mesh.Indices.push_back(b);
            mesh.Indices.push_back(c);
            mesh.Indices.push_back(d);
        }
    }

    const Mathematics::Vector3 minPt(-halfX, minY - 0.02f, -halfZ);
    const Mathematics::Vector3 maxPt(halfX, maxY + 0.02f, halfZ);
    outBounds.center = (minPt + maxPt) * 0.5f;
    outBounds.halfExtents = (maxPt - minPt) * 0.5f;
}

void ApplyPreviewStamps(GroundsDeformationField& field,
                        const Components::GroundsSurface& comp)
{
    const float halfSpan = std::min(comp.SizeX, comp.SizeZ) * 0.34f;
    if (comp.PreviewFootprints)
    {
        const int steps = std::max(4, std::min(12, static_cast<int>(halfSpan * 3.0f)));
        for (int s = 0; s < steps; ++s)
        {
            const float t = (steps > 1) ? (static_cast<float>(s) / static_cast<float>(steps - 1)) : 0.5f;
            const float side = (s & 1) ? 1.0f : -1.0f;
            StampMark mark{};
            mark.X = -0.35f + side * 0.14f + 0.08f * std::sin(t * 3.14159f);
            mark.Z = halfSpan - t * (halfSpan * 2.0f);
            mark.DirX = 0.05f;
            mark.DirZ = -1.0f;
            mark.Kind = StampKind::Foot;
            mark.Side = side;
            mark.Pressure = 0.88f + 0.10f * (s & 1);
            mark.Impact = 0.25f;
            field.Stamp(mark);
        }
    }

    if (comp.PreviewRuts)
    {
        const float gaugeHalf = 0.69f;
        for (float side : {-1.0f, 1.0f})
        {
            StampMark rut{};
            rut.FromX = side * gaugeHalf;
            rut.FromZ = halfSpan;
            rut.X = side * gaugeHalf + 0.18f;
            rut.Z = -halfSpan;
            rut.HasSweep = true;
            rut.DirX = 0.06f;
            rut.DirZ = -1.0f;
            rut.Kind = StampKind::Tyre;
            rut.Pressure = 0.92f;
            rut.Slip = 0.12f;
            rut.Travel = halfSpan * 2.0f;
            field.Stamp(rut);
        }
    }

    if (comp.PreviewFootprints || comp.PreviewRuts)
        field.Step(0.35f);
}

} // namespace

uint64_t HashGroundsSurface(const Components::GroundsSurface& comp)
{
    uint64_t h = 0xcbf29ce484222325ull;
    h = Hashing::HashCombine(h, comp.Seed);
    h = Hashing::HashCombine(h, comp.Surface);
    h = Hashing::HashCombine(h, comp.Reactive);
    h = Hashing::HashCombine(h, comp.Quality);
    h = Hashing::HashCombine(h, comp.ReactiveEnabled ? 1u : 0u);
    h = Hashing::HashCombine(h, comp.PreviewFootprints ? 1u : 0u);
    h = Hashing::HashCombine(h, comp.PreviewRuts ? 1u : 0u);
    h = Hashing::HashCombine(h, comp.CastsShadows ? 1u : 0u);
    h = Hashing::HashCombine(h, comp.DoubleSided ? 1u : 0u);
    h = HashFloatBits(h, comp.SizeX);
    h = HashFloatBits(h, comp.SizeZ);
    h = Hashing::HashCombine(h, static_cast<uint32_t>(comp.Resolution));
    h = HashFloatBits(h, comp.Depth);
    h = HashFloatBits(h, comp.Relief);
    h = HashFloatBits(h, comp.Wetness);
    h = HashFloatBits(h, comp.Wear);
    h = HashFloatBits(h, comp.Snowfall);
    h = HashFloatBits(h, comp.Wind);
    h = Hashing::HashCombine(h, comp.Revision);
    return h;
}

GroundsSurfaceCpuMesh BuildGroundsSurfaceMesh(const Components::GroundsSurface& comp)
{
    Components::GroundsSurface clean = comp;
    SanitizeGroundsSurfaceComponent(clean);

    const GroundSurfaceDescriptor& desc = GetGroundSurface(clean.Surface);
    const QualityTier quality = static_cast<QualityTier>(clean.Quality);
    const int32_t seg = ResolveMeshGrid(clean.Resolution, quality);

    GroundsSurfaceCpuMesh out{};
    out.CpuMesh = std::make_shared<Mesh>();
    out.Revision = HashGroundsSurface(clean);
    ComputeMaterialResponse(desc, clean.Wetness, clean.Wear, out.BaseColor, out.Roughness, out.Metallic);

    if (clean.ReactiveEnabled)
    {
        GroundsDeformationConfig cfg{};
        cfg.Material = static_cast<ReactiveMaterial>(clean.Reactive);
        cfg.Size = std::max(clean.SizeX, clean.SizeZ);
        cfg.Depth = clean.Depth;
        cfg.Relief = clean.Relief;
        cfg.Seed = clean.Seed;
        cfg.Resolution = std::max(64, std::min(192, (seg / 32) * 32));
        cfg.Snowfall = clean.Snowfall;
        cfg.Wind = clean.Wind;
        cfg.HeightFn = [id = desc.Id, seed = clean.Seed](float x, float z) {
            return EvaluateStaticSurfaceSwell(id, x, z, seed);
        };

        GroundsDeformationField field(cfg);
        ApplyPreviewStamps(field, clean);

        PopulateGridMesh(*out.CpuMesh, out.LocalBounds, clean.SizeX, clean.SizeZ, seg, seg,
                         [&field](float x, float z) { return field.At(x, z); });
    }
    else
    {
        PopulateGridMesh(*out.CpuMesh, out.LocalBounds, clean.SizeX, clean.SizeZ, seg, seg,
                         [id = desc.Id, seed = clean.Seed, relief = clean.Relief](float x, float z) {
                             return EvaluateStaticSurfaceSwell(id, x, z, seed) * relief;
                         });
    }

    return out;
}

GroundsSurfaceCpuMesh BuildGroundsMeshFromField(const GroundsDeformationField& field,
                                                const GroundSurfaceDescriptor& surfaceDesc,
                                                float wetness,
                                                float wear,
                                                int32_t gridResolution)
{
    const int32_t seg = std::clamp(gridResolution, 16, 256);
    const float size = field.GetSize();

    GroundsSurfaceCpuMesh out{};
    out.CpuMesh = std::make_shared<Mesh>();
    out.Revision = field.GetStats().Revision;
    ComputeMaterialResponse(surfaceDesc, wetness, wear, out.BaseColor, out.Roughness, out.Metallic);

    PopulateGridMesh(*out.CpuMesh, out.LocalBounds, size, size, seg, seg,
                     [&field](float x, float z) { return field.At(x, z); });
    return out;
}

} // namespace GameEngine::GroundsJs
