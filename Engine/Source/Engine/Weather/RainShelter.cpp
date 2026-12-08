#include "Engine/Weather/RainShelter.h"

#include "Assets/ModelAsset.h"
#include "Components/Rendering/MeshRenderer.h"
#include "Components/Transform.h"
#include "Core/Engine.h"
#include "ECS/ECSTemplates.h"
#include "Engine/Rendering/ModelRenderSetup.h"
#include "Engine/Rendering/PrimitiveGenerator.h"
#include "Engine/Rendering/RenderServices.h"
#include "Mathematics/Geometry.h"

#include <algorithm>
#include <cmath>
#include <limits>
#include <numeric>
#include <vector>

namespace GameEngine::Engine
{
namespace
{
using Mathematics::Matrix4x4;
using Mathematics::Vector3;
using Renderer::PrimitiveGenerator;

struct RainMesh
{
    uint32 Owner;
    SharedPtr<const Mesh> Geometry;
    Matrix4x4 Transform;

    bool operator==(const RainMesh& other) const
    {
        return Owner == other.Owner && Geometry == other.Geometry && Transform.GetGLM() == other.Transform.GetGLM();
    }
};

SharedPtr<const Mesh> FindRainMesh(const Components::MeshRenderer& renderer, Renderer::RenderServices* services)
{
    const GUID model = renderer.modelAssetGuid.ToGuid();
    // A flat subdivision grid and a single quad have the same overhead silhouette.
    if (model == PrimitiveGenerator::PlaneGuid() || model == PrimitiveGenerator::GroundGuid())
        return SharedPtr<const Mesh>({}, PrimitiveGenerator::CachedMeshByGuid(PrimitiveGenerator::PlaneSpriteUvGuid()));
    if (services)
    {
        const auto& registry = services->GetMeshGPURegistry();
        Rendering::MeshGPURegistry::TableScope scope(registry);
        const auto* entry = Renderer::FindRendererMeshEntry(registry, renderer);
        if (entry && entry->cpuMesh)
            return entry->cpuMesh;
    }
    if (const auto* primitive = PrimitiveGenerator::CachedMeshByGuid(model))
        return SharedPtr<const Mesh>({}, primitive);
    auto* assets = EngineCore::GetInstance().TryGetAssetManager();
    const auto asset = assets ? assets->GetAsset(model) : nullptr;
    const auto* imported = dynamic_cast<const ModelAsset*>(asset.get());
    if (!imported || !imported->IsLoaded())
        return nullptr;
    const uint32 index = Renderer::ResolveSubmeshIndex(model, *imported, renderer);
    return index < imported->GetMeshCount() ? SharedPtr<const Mesh>(asset, &imported->GetMesh(index)) : nullptr;
}

using RainAxis = std::array<float, kRainMapSize>;

// Spend samples where geometry lives. A distant object or a large ground
// plane must not collapse a small nearby canopy into one world-sized cell.
void BuildAxis(std::vector<float>& edges, RainAxis& axis)
{
    std::sort(edges.begin(), edges.end());
    edges.erase(std::unique(edges.begin(), edges.end()), edges.end());
    while (edges.size() <= kRainMapSize)
    {
        size_t widest = 0;
        for (size_t i = 1; i + 1 < edges.size(); ++i)
            if (edges[i + 1] - edges[i] > edges[widest + 1] - edges[widest])
                widest = i;
        const float middle = std::midpoint(edges[widest], edges[widest + 1]);
        if (middle == edges[widest] || middle == edges[widest + 1])
            break;
        edges.insert(edges.begin() + widest + 1, middle);
    }
    for (size_t i = 0; i < axis.size(); ++i)
        axis[i] = edges[i * (edges.size() - 1) / axis.size()];
}

int CellAt(const RainAxis& axis, float coordinate)
{
    return std::max(0, static_cast<int>(std::upper_bound(axis.begin(), axis.end(), coordinate) - axis.begin()) - 1);
}

RainAxis CellCenters(const RainAxis& axis, float last)
{
    RainAxis centers;
    for (size_t i = 0; i < axis.size(); ++i)
        centers[i] = std::midpoint(axis[i], i + 1 == axis.size() ? last : axis[i + 1]);
    return centers;
}

struct HeightRaster
{
    RainShelterField& Field;
    std::array<float, kRainMapCells> Top;
    RainAxis X, Z; // world coordinates at the centers of the map cells

    void Sample(uint32 cell, uint32 owner, float height)
    {
        float& top = Top[cell];
        float& below = Field.Below[cell];
        if (height > top)
        {
            if (owner != Field.Owners[cell])
                below = top;
            Field.Owners[cell] = owner;
            top = height;
        }
        else if (owner != Field.Owners[cell])
            below = std::max(below, height);
    }

    void Triangle(uint32 owner, Vector3 a, Vector3 b, Vector3 c)
    {
        const float bx = b.x - a.x, bz = b.z - a.z;
        const float cx = c.x - a.x, cz = c.z - a.z;
        const float determinant = bx * cz - bz * cx;
        if (std::abs(determinant) < 1e-10f)
            return;
        const int x0 = static_cast<int>(std::lower_bound(X.begin(), X.end(), std::min({a.x, b.x, c.x})) - X.begin());
        const int x1 = static_cast<int>(std::upper_bound(X.begin(), X.end(), std::max({a.x, b.x, c.x})) - X.begin());
        const int z0 = static_cast<int>(std::lower_bound(Z.begin(), Z.end(), std::min({a.z, b.z, c.z})) - Z.begin());
        const int z1 = static_cast<int>(std::upper_bound(Z.begin(), Z.end(), std::max({a.z, b.z, c.z})) - Z.begin());
        for (int z = z0; z < z1; ++z)
            for (int x = x0; x < x1; ++x)
            {
                const float dx = X[x] - a.x, dz = Z[z] - a.z;
                const float u = (dx * cz - dz * cx) / determinant;
                const float v = (bx * dz - bz * dx) / determinant;
                if (u >= 0 && v >= 0 && u + v <= 1)
                    Sample(z * kRainMapSize + x, owner, a.y + u * (b.y - a.y) + v * (c.y - a.y));
            }
    }
};

Vector3 VertexPosition(const RainMesh& source, uint32 index)
{
    const auto& p = source.Geometry->Vertices[index].Position;
    return source.Transform.TransformPoint({p[0], p[1], p[2]});
}

void BuildMap(RainShelterField& field, const std::vector<RainMesh>& meshes)
{
    field.Map = {};
    if (meshes.empty())
        return;
    auto bounds = Mathematics::AABB::Empty();
    std::vector<float> columns, rows;
    for (const auto& source : meshes)
    {
        const auto& mesh = *source.Geometry;
        const auto& lo = mesh.MinBounds;
        const auto& hi = mesh.MaxBounds;
        auto local = Mathematics::AABB::Empty();
        for (uint32 corner = 0; corner < 8; ++corner)
        {
            const Vector3 p = source.Transform.TransformPoint({corner & 1 ? hi[0] : lo[0],
                corner & 2 ? hi[1] : lo[1], corner & 4 ? hi[2] : lo[2]});
            for (int axis = 0; axis < 3; ++axis)
            {
                local.min[axis] = std::min(local.min[axis], p[axis]);
                local.max[axis] = std::max(local.max[axis], p[axis]);
            }
        }
        for (int axis = 0; axis < 3; ++axis)
        {
            bounds.min[axis] = std::min(bounds.min[axis], local.min[axis]);
            bounds.max[axis] = std::max(bounds.max[axis], local.max[axis]);
        }
        for (int sample = 0; sample <= 8; ++sample)
        {
            columns.push_back(std::lerp(local.min.x, local.max.x, sample / 8.0f));
            rows.push_back(std::lerp(local.min.z, local.max.z, sample / 8.0f));
        }
    }
    const Vector3 span = bounds.max - bounds.min;
    if (span.x <= 0 || span.z <= 0)
        return;
    field.Map.Footprint = {bounds.min.x, bounds.min.z, bounds.max.x, bounds.max.z};
    const float step = std::max(span.y / 65534.0f, 0.00001f);
    field.Map.Elevation = {bounds.min.y, step, 0, 0};
    BuildAxis(columns, field.Map.Columns);
    BuildAxis(rows, field.Map.Rows);
    HeightRaster raster{field, {}, CellCenters(field.Map.Columns, bounds.max.x), CellCenters(field.Map.Rows, bounds.max.z)};
    raster.Top.fill(-std::numeric_limits<float>::infinity());
    field.Below.fill(-std::numeric_limits<float>::infinity());
    field.Owners.fill(0);
    for (const auto& source : meshes)
    {
        const auto& indices = source.Geometry->Indices;
        const auto count = source.Geometry->Vertices.size();
        for (size_t i = 0; i + 2 < indices.size(); i += 3)
            if (indices[i] < count && indices[i + 1] < count && indices[i + 2] < count)
                raster.Triangle(source.Owner, VertexPosition(source, indices[i]), VertexPosition(source, indices[i+1]),
                                VertexPosition(source, indices[i+2]));
    }
    for (uint32 i = 0; i < kRainMapCells; ++i)
    {
        if (!std::isfinite(raster.Top[i]))
            continue;
        const uint32 code = 1u + static_cast<uint32>(std::clamp((raster.Top[i] - bounds.min.y) / step, 0.f, 65534.f));
        field.Map.Heights[i / 2] |= code << (16 * (i % 2));
    }
}
}

bool RainShelterField::Covers(const Mathematics::Vector3& point, uint32 ignoreEntity) const
{
    if (point.x < Map.Footprint.x || point.z < Map.Footprint.y || point.x >= Map.Footprint.z || point.z >= Map.Footprint.w)
        return false;
    const uint32 cell = CellAt(Map.Rows, point.z) * kRainMapSize + CellAt(Map.Columns, point.x);
    if (ignoreEntity != 0 && Owners[cell] == ignoreEntity)
        return Below[cell] > point.y + 0.001f;
    const uint32 code = (Map.Heights[cell / 2] >> (16 * (cell % 2))) & 65535u;
    return code && Map.Elevation.x + (code - 1) * Map.Elevation.y > point.y + 0.001f;
}

const RainShelterField& CollectRainShelters(ECS::World& world)
{
    // Physics-free hosts can always resolve primitives. Imported models enter the
    // map when their resident mesh arrives, including reimports and generated meshes.
    struct Cache
    {
        uint64 World = 0, MeshRevision = 0;
        size_t Structure = 0;
        ECS::ChangeGate Gate;
        bool PendingMesh = false;
        std::vector<RainMesh> Sources, Previous;
        RainShelterField Field;
    };
    static thread_local Cache cache;
    auto* services = EngineCore::GetInstance().GetRenderServices();
    const uint64 revision = services ? services->GetMeshGPURegistry().GetContentRevision() : 0;
    const auto structure = world.GetStructuralChangeVersion();
    const auto version = world.GetGlobalSystemVersion();
    if (cache.World == world.GetWorldId() && cache.Structure == structure && cache.MeshRevision == revision &&
        !cache.PendingMesh && ECS::ChangeFilter::Enabled())
    {
        bool changed = false;
        auto poses = world.Query<ECS::Read<Components::MeshRenderer>, ECS::Read<Components::WorldTransform>>();
        poses.Changed<Components::MeshRenderer, Components::WorldTransform>(cache.Gate);
        poses.BatchEach([&changed](const Components::MeshRenderer*, const Components::WorldTransform*, size_t)
        {
            changed = true;
        });
        if (!changed)
            return cache.Field;
    }
    cache.Gate.LastRunVersion = version;
    cache.Structure = structure;
    cache.PendingMesh = false;
    cache.Sources.clear();
    auto& sources = cache.Sources;
    world.Query<ECS::Read<Components::MeshRenderer>, ECS::Read<Components::WorldTransform>>().Each(
        [&](ECS::EntityHandle entity, const Components::MeshRenderer& renderer, const Components::WorldTransform& pose)
        {
            if (auto mesh = FindRainMesh(renderer, services))
                sources.push_back({entity.id, std::move(mesh), pose.ToMatrix4x4(pose.GetPosition() - Mathematics::WorldPosition{})});
            else if (!renderer.modelAssetGuid.IsNull())
                cache.PendingMesh = true;
        });
    if (cache.World != world.GetWorldId() || cache.MeshRevision != revision || sources != cache.Previous)
    {
        BuildMap(cache.Field, sources);
        cache.Previous.swap(sources);
        cache.World = world.GetWorldId();
        cache.MeshRevision = revision;
    }
    sources.clear();
    return cache.Field;
}
}
