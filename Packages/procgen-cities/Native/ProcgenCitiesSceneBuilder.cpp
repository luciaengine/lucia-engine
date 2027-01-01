#include "ProcgenCitiesSceneBuilder.h"

#include "CityTextures.h"
#include "AssetCore/AssetTypes.h"
#include "Assets/AssetRegistry.h"
#include "Assets/MaterialAsset.h"
#include "Assets/LodAssetSettings.h"
#include "Components/Hierarchy.h"
#include "Components/HierarchyQueries.h"
#include "Components/Name.h"
#include "Components/Rendering/LocalBounds.h"
#include "Components/Rendering/MeshRenderer.h"
#include "Core/Engine.h"
#include "ECS/ECSTemplates.h"
#include "ECS/World.h"
#include "ECS/WorldTemplateImplementations.inl"
#include "Engine/Rendering/PrimitiveGenerator.h"
#include "Mathematics/Interpolation.h"
#include "Mathematics/Quaternion.h"
#include "PhysicsECS/Components/BoxColliderShape.h"
#include "PhysicsECS/Components/PhysicsBody.h"
#include "Rendering/Materials/MaterialDocument.h"
#include "Scene/PrefabAuthoring.h"
#include "Components/Spline/SplineComponent.h"
#include "Components/Terrain/TerrainModifierEffects.h"
#include "Components/Terrain/TerrainModifierVolume.h"
#include "SplineECS/SplineService.h"
#include "Terrain/Heightfield.h"
#include "TerrainECS/SurfaceHeightQuery.h"
#include "TerrainECS/TerrainRoutePolyline.h"
#include "Types/Fnv1a.h"

#include <clipper2/clipper.h>
#include <clipper2/clipper.triangulation.h>
#include <nlohmann/json.hpp>

#include <algorithm>
#include <cmath>
#include <cstring>
#include <fstream>
#include <iomanip>
#include <limits>
#include <numbers>
#include <sstream>
#include <unordered_map>

namespace GameEngine::ProcgenCities
{
struct CourseTerrainSnapshot
{
    ECS::EntityHandle Terrain;
    Mathematics::WorldPosition Origin;
    Mathematics::Vector3 Forward;
    Terrain::HeightfieldData Field;
    float Radius = 0;

    float Height(Mathematics::Vector2 p) const
    {
        if (std::abs(p.x) > Radius || std::abs(p.y) > Radius)
            return std::numeric_limits<float>::quiet_NaN();
        return Field.SampleBilinear(0.5f + p.x / (2 * Radius), 0.5f + p.y / (2 * Radius));
    }
};

TerrainQuery OriginalCourseTerrain(const std::shared_ptr<const CourseTerrainSnapshot>& snapshot)
{
    if (!snapshot)
        return {};
    return [snapshot](Mathematics::Vector2 p) { return TerrainSample{snapshot->Height(p), 0}; };
}

namespace
{

constexpr float kRoadThickness = 0.015f;
constexpr float kParkHeight = 0.12f;

Components::Name MakeName(const std::string& text)
{
    Components::Name name{};
    std::strncpy(name.value, text.c_str(), sizeof(name.value) - 1u);
    return name;
}

bool WriteTextFile(const std::filesystem::path& path, const std::string& text)
{
    std::error_code ec;
    std::filesystem::create_directories(path.parent_path(), ec);
    std::ofstream out(path, std::ios::binary | std::ios::trunc);
    if (!out.is_open())
        return false;
    out.write(text.data(), static_cast<std::streamsize>(text.size()));
    return out.good();
}

std::string MakePbrMaterialJson(const std::string& name, float r, float g, float b, float roughness, float metallic,
                                const std::string& texture = {}, const GUID& textureId = {},
                                const std::string& normalTex = {}, const GUID& normalId = {},
                                const std::string& roughnessTex = {}, const GUID& roughnessId = {})
{
    MaterialDocument doc = MaterialDocument::CreateDefaultPBR(name);
    doc.properties["baseColor"] = std::vector<float>{r, g, b, 1.0f};
    doc.properties["roughness"] = roughness;
    doc.properties["metallic"] = metallic;
    if (name == "reflectors")
    {
        doc.properties["emissive"] = std::vector<float>{r, g, b};
        doc.properties["emissionLuminance"] = 230.0f;
        doc.properties["emissiveExposureWeight"] = 0.0f;
    }
    if (!texture.empty())
    {
        doc.texturePaths["albedoMap"] = texture;
        doc.textures["albedoMap"] = textureId.IsNull() ? texture : textureId.ToString();
    }
    if (!normalTex.empty())
    {
        doc.texturePaths["normalMap"] = normalTex;
        doc.textures["normalMap"] = normalId.IsNull() ? normalTex : normalId.ToString();
    }
    if (!roughnessTex.empty())
    {
        doc.texturePaths["roughnessMap"] = roughnessTex;
        doc.textures["roughnessMap"] = roughnessId.IsNull() ? roughnessTex : roughnessId.ToString();
    }
    return SerializeMaterialDocument(doc).dump(2) + "\n";
}

GUID ResolveOrDeriveGuid(AssetRegistry* registry, const std::filesystem::path& path)
{
    if (registry)
    {
        const GUID existing = registry->GetAssetGUID(path);
        if (!existing.IsNull())
            return existing;
    }
    return GUID::Derive(GUID::Null(), "procgen-cities:" + path.generic_string());
}

void ExpandBounds(Mathematics::Vector3& minPt, Mathematics::Vector3& maxPt, const Mathematics::Vector3& p)
{
    minPt.x = std::min(minPt.x, p.x);
    minPt.y = std::min(minPt.y, p.y);
    minPt.z = std::min(minPt.z, p.z);
    maxPt.x = std::max(maxPt.x, p.x);
    maxPt.y = std::max(maxPt.y, p.y);
    maxPt.z = std::max(maxPt.z, p.z);
}

Components::LocalBounds MakeBounds(const Mathematics::Vector3& minPt, const Mathematics::Vector3& maxPt)
{
    Components::LocalBounds bounds{};
    if (minPt.x <= maxPt.x)
    {
        bounds.Box.center = (minPt + maxPt) * 0.5f;
        bounds.Box.halfExtents = (maxPt - minPt) * 0.5f;
    }
    else
    {
        bounds.Box.halfExtents = Mathematics::Vector3(0.5f, 0.5f, 0.5f);
    }
    return bounds;
}

ECS::EntityHandle CreateGroupEntity(ECS::World& world,
                                    ECS::EntityHandle parent,
                                    const std::string& label,
                                    int32_t order,
                                    const Components::Transform& transform = {})
{
    const ECS::EntityHandle entity = world.CreateEntity();
    world.AddComponentImmediate<Components::Name>(entity, MakeName(label));
    world.AddComponentImmediate<Components::Transform>(entity, transform);
    world.AddComponentImmediate<Components::HierarchyOrder>(entity, Components::HierarchyOrder{order});
    if (parent.IsValid() && world.IsValid(parent))
        world.AddComponentImmediate<Components::Parent>(entity, Components::Parent{parent});
    return entity;
}

bool IsPrefabAsset(AssetRegistry* registry, const GUID& guid)
{
    if (!registry || guid.IsNull())
        return false;
    AssetMetadata meta{};
    return registry->TryGetAssetMetadata(guid, meta) && meta.Type == AssetType::Prefab;
}

ECS::EntityHandle SpawnModelOrPrefab(ECS::World& world,
                                     AssetRegistry* registry,
                                     ECS::EntityHandle parent,
                                     const std::string& label,
                                     int32_t order,
                                     const GUID& assetGuid,
                                     const GUID& materialOverride,
                                     const Components::Transform& transform,
                                     const Components::LocalBounds& fallbackBounds)
{
    if (IsPrefabAsset(registry, assetGuid))
    {
        const ECS::EntityHandle placed = Scene::PlacePrefab(world, assetGuid, transform, parent);
        if (placed.IsValid() && world.IsValid(placed))
        {
            world.AddComponentImmediate(placed, MakeName(label));
            world.AddComponentImmediate(placed, Components::HierarchyOrder{order});
            return placed;
        }
    }

    const ECS::EntityHandle entity = CreateGroupEntity(world, parent, label, order, transform);
    Components::MeshRenderer mr{};
    if (Engine::Renderer::PrimitiveGenerator::IsPrimitive(assetGuid))
        mr = Engine::Renderer::PrimitiveGenerator::MakePrimitiveMeshRenderer(
            EngineCore::GetInstance().GetRenderServices(), assetGuid, materialOverride);
    else
        mr.modelAssetGuid.Set(assetGuid);
    if (!materialOverride.IsNull())
        mr.materialAssetGuid.Set(materialOverride);
    world.AddComponentImmediate<Components::MeshRenderer>(entity, mr);
    world.AddComponentImmediate<Components::LocalBounds>(entity, fallbackBounds);
    return entity;
}

void AddStaticBox(ECS::World& world, ECS::EntityHandle entity, const Mathematics::Vector3& halfExtents,
                  const Physics::PhysicsMaterial& material = {})
{
    Components::PhysicsBody body{};
    body.motionType = Physics::MotionType::Static;
    body.material = material;
    Components::PhysicsCollider collider{};
    collider.layer = Physics::Layers::Static;
    world.AddComponentImmediate(entity, body);
    world.AddComponentImmediate(entity, collider);
    world.AddComponentImmediate(entity, Components::BoxColliderShape{halfExtents.x, halfExtents.y, halfExtents.z});
}

struct ObjWriter
{
    std::ostringstream Vertices;
    std::ostringstream Uvs;
    std::ostringstream Normals;
    std::ostringstream Faces;
    std::uint32_t VertexCount = 0;

    ObjWriter()
    {
        Vertices << std::fixed << std::setprecision(4);
        Uvs << std::fixed << std::setprecision(4);
        Normals << std::fixed << std::setprecision(4);
    }

    void AddQuad(const Mathematics::Vector3& p0,
                 const Mathematics::Vector3& p1,
                 const Mathematics::Vector3& p2,
                 const Mathematics::Vector3& p3,
                 const Mathematics::Vector3& n,
                 float u0, float v0, float u1, float v1)
    {
        // The project OBJ loader preserves coordinates and UVs as written.
        const std::uint32_t base = VertexCount + 1u;
        const Mathematics::Vector3 pts[4] = {p0, p1, p2, p3};
        const float us[4] = {u0, u1, u1, u0};
        const float vs[4] = {v0, v0, v1, v1};
        for (int i = 0; i < 4; ++i)
        {
            Vertices << "v " << pts[i].x << " " << pts[i].y << " " << pts[i].z << "\n";
            Uvs << "vt " << us[i] << " " << (1.0f - vs[i]) << "\n";
            Normals << "vn " << n.x << " " << n.y << " " << n.z << "\n";
        }
        Faces << "f " << base << "/" << base << "/" << base << " "
              << (base + 1u) << "/" << (base + 1u) << "/" << (base + 1u) << " "
              << (base + 2u) << "/" << (base + 2u) << "/" << (base + 2u) << "\n";
        Faces << "f " << base << "/" << base << "/" << base << " "
              << (base + 2u) << "/" << (base + 2u) << "/" << (base + 2u) << " "
              << (base + 3u) << "/" << (base + 3u) << "/" << (base + 3u) << "\n";
        VertexCount += 4u;
    }

    void AddQuadWorldUv(const Mathematics::Vector3& p0,
                        const Mathematics::Vector3& p1,
                        const Mathematics::Vector3& p2,
                        const Mathematics::Vector3& p3,
                        const Mathematics::Vector3& n,
                        float uvScale)
    {
        Mathematics::Vector3 uAxis = (p1 - p0).NormalizeOr(Mathematics::Vector3(1.0f, 0.0f, 0.0f));
        Mathematics::Vector3 vAxis = Mathematics::Vector3::Cross(n, uAxis).NormalizeOr(Mathematics::Vector3(0.0f, 1.0f, 0.0f));
        if (std::abs(n.y) < 0.7f)
        {
            uAxis = Mathematics::Vector3(-n.z, 0.0f, n.x).NormalizeOr(Mathematics::Vector3(1.0f, 0.0f, 0.0f));
            vAxis = Mathematics::Vector3::Cross(n, uAxis).NormalizeOr(Mathematics::Vector3(0.0f, 1.0f, 0.0f));
            if (vAxis.y < 0.0f)
                vAxis = vAxis * -1.0f;
        }
        auto emitVertex = [&](const Mathematics::Vector3& p) {
            const float u = Mathematics::Vector3::Dot(p - p0, uAxis) * uvScale;
            const float v = Mathematics::Vector3::Dot(p - p0, vAxis) * uvScale;
            Vertices << "v " << p.x << " " << p.y << " " << p.z << "\n";
            Uvs << "vt " << u << " " << (1.0f - v) << "\n";
            Normals << "vn " << n.x << " " << n.y << " " << n.z << "\n";
        };

        const std::uint32_t base = VertexCount + 1u;
        const bool isTri = (p3 - p2).Length() < 1e-4f;
        if (isTri)
        {
            emitVertex(p0);
            emitVertex(p1);
            emitVertex(p2);
            Faces << "f " << base << "/" << base << "/" << base << " "
                  << (base + 1u) << "/" << (base + 1u) << "/" << (base + 1u) << " "
                  << (base + 2u) << "/" << (base + 2u) << "/" << (base + 2u) << "\n";
            VertexCount += 3u;
            return;
        }
        emitVertex(p0);
        emitVertex(p1);
        emitVertex(p2);
        emitVertex(p3);
        Faces << "f " << base << "/" << base << "/" << base << " "
              << (base + 1u) << "/" << (base + 1u) << "/" << (base + 1u) << " "
              << (base + 2u) << "/" << (base + 2u) << "/" << (base + 2u) << "\n";
        Faces << "f " << base << "/" << base << "/" << base << " "
              << (base + 2u) << "/" << (base + 2u) << "/" << (base + 2u) << " "
              << (base + 3u) << "/" << (base + 3u) << "/" << (base + 3u) << "\n";
        VertexCount += 4u;
    }

    std::string Finish(const std::string& objectName, const std::string& materialName) const
    {
        return "o " + objectName + "\nusemtl " + materialName + "\n" +
               Vertices.str() + Uvs.str() + Normals.str() + Faces.str();
    }
};

float ParkSize(const CityBlock& block)
{
    if (!PointInPolygon(block.InsetBoundary, block.Centroid))
        return 0.0f;
    float clearance = std::numeric_limits<float>::max();
    auto start = block.InsetBoundary.back();
    for (const auto& end : block.InsetBoundary)
    {
        const auto edge = end - start;
        const float lengthSquared = Dot2(edge, edge);
        const float t = lengthSquared > 0.0f ? Math::Clamp01(Dot2(block.Centroid - start, edge) / lengthSquared) : 0.0f;
        clearance = std::min(clearance, Length2(block.Centroid - (start + edge * t)));
        start = end;
    }
    return clearance * 1.4f;
}

// Batch street furniture by finish. Decorative meshes never interrupt the driving collider.
struct StreetMesh
{
    ObjWriter Writer;
    static constexpr float kLimit = std::numeric_limits<float>::max();
    Mathematics::Vector3 Min{kLimit, kLimit, kLimit};
    Mathematics::Vector3 Max{-kLimit, -kLimit, -kLimit};
    std::filesystem::path Model;
    std::filesystem::path Material;

    std::function<float(Mathematics::Vector2)> Height;

    void Face(Mathematics::Vector3 a, Mathematics::Vector3 b, Mathematics::Vector3 c, Mathematics::Vector3 d,
              float uvScale = kBuildingWallUvScale)
    {
        if (Height)
            for (auto* point : {&a, &b, &c, &d})
                point->y += Height({point->x, point->z});
        for (const auto& point : {a, b, c, d})
            ExpandBounds(Min, Max, point);
        const auto normal = Mathematics::Vector3::Cross(b - a, c - a).NormalizeOr({0, 1, 0});
        Writer.AddQuadWorldUv(a, b, c, d, normal, uvScale);
    }

    void Strip(Mathematics::Vector2 a, Mathematics::Vector2 b, Mathematics::Vector2 offset, float y)
    {
        const auto c = b + offset;
        const auto d = a + offset;
        Face({a.x, y, a.y}, {d.x, y, d.y}, {c.x, y, c.y}, {b.x, y, b.y});

    }

    // A forest contains thousands of tiers. Share the rim between adjacent faces and
    // use a single tip and underside instead of exporting two strips of separate quads.
    void PineTier(Mathematics::Vector2 center, float bottom, float top, float radius)
    {
        if (Height)
        {
            const float ground = Height(center);
            bottom += ground;
            top += ground;
        }
        constexpr std::uint32_t kSides = 6;
        const auto first = Writer.VertexCount + 1;
        auto vertex = [&](float dx, float dz, float height, Mathematics::Vector3 normal) {
            const Mathematics::Vector3 p(center.x + dx, height, center.y + dz);
            ExpandBounds(Min, Max, p);
            Writer.Vertices << "v " << p.x << " " << p.y << " " << p.z << "\n";
            Writer.Normals << "vn " << normal.x << " " << normal.y << " " << normal.z << "\n";
            Writer.Uvs << "vt 0 0\n";
            ++Writer.VertexCount;
        };
        for (std::uint32_t i = 0; i < kSides; ++i)
        {
            const float angle = i * (2 * std::numbers::pi_v<float> / kSides);
            const float x = std::cos(angle), z = std::sin(angle);
            const Mathematics::Vector3 normal(x, radius / (top - bottom), z);
            vertex(radius * x, radius * z, bottom, normal.NormalizeOr({0, 1, 0}));
        }
        const auto tip = first + kSides;
        const auto underside = tip + 1;
        vertex(0, 0, top, {0, 1, 0});
        vertex(0, 0, bottom - radius * 0.14f, {0, -1, 0});
        auto corner = [&](std::uint32_t v, std::uint32_t normal) {
            Writer.Faces << " " << v << "/" << v << "/" << normal;
        };
        for (std::uint32_t i = 0; i < kSides; ++i)
        {
            const auto a = first + i, b = first + (i + 1) % kSides;
            Writer.Faces << "f";
            corner(a, a);
            corner(tip, tip);
            corner(b, b);
            Writer.Faces << "\nf";
            corner(a, underside);
            corner(b, underside);
            corner(underside, underside);
            Writer.Faces << "\n";
        }
    }

    void Ring(Mathematics::Vector2 center, float bottom, float top, float lower, float upper)
    {
        auto point = [center](int side, float height, float radius) {
            const float angle = static_cast<float>(side % 8) * (std::numbers::pi_v<float> / 4.0f);
            return Mathematics::Vector3(center.x + radius * std::cos(angle), height, center.y + radius * std::sin(angle));
        };
        for (int i = 0; i < 8; ++i)
            Face(point(i, bottom, lower), point(i, top, upper), point(i + 1, top, upper), point(i + 1, bottom, lower));
    }
};

float RoadHalfWidth(RoadTier tier, const LaneGraphParams& lanes)
{
    const bool highway = tier == RoadTier::Highway;
    return std::max(highway ? 4.5f : 2.75f, lanes.LaneWidth *
        (highway ? lanes.HighwayLanesPerDirection : lanes.LocalLanesPerDirection));
}

// The same section is used by pavement, collision, earthworks and the terrain modifier.
struct CourseSurface
{
    using Point = Mathematics::Vector2;
    const RoadGraph& Graph;
    const CitySettings& Settings;
    float Half;
    float District;
    TerrainECS::RoutePolyline Bed;
    std::vector<const RoadSegment*> Loop;
    std::vector<const RoadSegment*> Approaches;

    CourseSurface(const RoadGraph& graph, const CitySettings& settings)
        : Graph(graph), Settings(settings), Half(RoadHalfWidth(RoadTier::Highway, settings.Lanes)),
          District(settings.TrackOnly() || graph.Nodes.empty() ? 0.0f : graph.Nodes.front().Elevation)
    {
        std::vector<TerrainECS::RouteStation> stations;
        for (const auto& road : graph.Segments)
        {
            if (!road.Circuit)
            {
                if (LengthSquared2(graph.Nodes[road.EndNode].CircuitRight) > 0)
                    Approaches.push_back(&road);
                continue;
            }
            const auto& a = graph.Nodes[road.StartNode];
            Loop.push_back(&road);
            stations.push_back({a.Position.x, a.Position.y, a.Elevation - std::abs(a.CrossSlope) * (Half + 2) - 0.55f,
                                Half + 3.0f});
        }
        if (!stations.empty())
        {
            stations.push_back(stations.front());
            TerrainECS::BuildRoutePolyline(std::move(stations), settings.CutFalloff, Bed);
        }
    }

    float Pavement(Point point) const
    {
        float nearest = (Half + 25) * (Half + 25);
        float y = District;
        for (const auto* road : Loop)
        {
            const auto& a = Graph.Nodes[road->StartNode];
            const auto& b = Graph.Nodes[road->EndNode];
            const auto edge = b.Position - a.Position;
            const float t = Math::Clamp01(Dot2(point - a.Position, edge) / std::max(0.001f, LengthSquared2(edge)));
            const auto offset = point - (a.Position + edge * t);
            const float d = LengthSquared2(offset);
            if (d >= nearest)
                continue;
            nearest = d;
            const auto normal = Mathematics::Lerp(a.CircuitRight, b.CircuitRight, t);
            y = std::lerp(a.Elevation, b.Elevation, t) + Dot2(offset, normal) * std::lerp(a.CrossSlope, b.CrossSlope, t);
        }
        return y;
    }

    float Ground(Point p, float natural) const
    {
        const auto sample = TerrainECS::ClosestStationXZ(Bed, p.x, p.y);
        const float u = Math::Clamp01(-sample.DistanceFromEdge() / Settings.CutFalloff);
        const float ground = std::lerp(sample.Height, natural, u * u * (3 - 2 * u));
        if (Settings.TrackOnly())
            return ground;
        float clearance = Length2(p) - Settings.Roads.WorldRadius;
        for (const auto* road : Approaches)
        {
            const auto a = Graph.Nodes[road->StartNode].Position;
            const auto line = Graph.Nodes[road->EndNode].Position - a;
            const float t = Math::Clamp01(Dot2(p - a, line) / std::max(LengthSquared2(line), 0.001f));
            clearance = std::min(clearance, Length2(p - a - line * t) - Half - 2);
        }
        const float fade = Math::Clamp01(clearance / 8);
        return std::lerp(District - 0.08f, ground, fade);
    }
};

void BuildCourseGround(const CourseSurface& surface, StreetMesh& earth)
{
    float radius = 0;
    for (const auto& node : surface.Graph.Nodes)
        radius = std::max(radius, Length2(node.Position));
    const float limit = radius + 100.0f;
    const float span = 2.0f * limit;
    const int cells = std::clamp(static_cast<int>(std::ceil(span / 2.5f)), 80, 220);
    const int stride = cells + 1;
    const float step = span / static_cast<float>(cells);

    std::vector<float> heights(static_cast<std::size_t>(stride) * stride, 0.0f);
    for (int iz = 0; iz <= cells; ++iz)
    {
        const float z = -limit + static_cast<float>(iz) * step;
        for (int ix = 0; ix <= cells; ++ix)
        {
            const float x = -limit + static_cast<float>(ix) * step;
            const float y = surface.Settings.Terrain == TrackTerrain::Hills ? RidgeHeight({x, z}) : 0.0f;
            const float fade = Math::Clamp01((std::hypot(x, z) - radius - 25.0f) / 34.0f);
            heights[static_cast<std::size_t>(iz) * stride + ix] = std::lerp(surface.Ground({x, z}, y), -1.0f, fade);
        }
    }

    auto& writer = earth.Writer;
    const std::uint32_t base = writer.VertexCount + 1u;
    constexpr float kTerrainUvScale = 0.08f;
    for (int iz = 0; iz <= cells; ++iz)
    {
        const float z = -limit + static_cast<float>(iz) * step;
        const int zPrev = std::max(iz - 1, 0);
        const int zNext = std::min(iz + 1, cells);
        const float spanZ = static_cast<float>(zNext - zPrev) * step;
        for (int ix = 0; ix <= cells; ++ix)
        {
            const float x = -limit + static_cast<float>(ix) * step;
            const int xPrev = std::max(ix - 1, 0);
            const int xNext = std::min(ix + 1, cells);
            const float spanX = static_cast<float>(xNext - xPrev) * step;
            const float h = heights[static_cast<std::size_t>(iz) * stride + ix];
            const float dx = heights[static_cast<std::size_t>(iz) * stride + xNext] -
                             heights[static_cast<std::size_t>(iz) * stride + xPrev];
            const float dz = heights[static_cast<std::size_t>(zNext) * stride + ix] -
                             heights[static_cast<std::size_t>(zPrev) * stride + ix];
            const Mathematics::Vector3 p(x, h, z);
            const Mathematics::Vector3 n =
                Mathematics::Vector3(-dx / spanX, 1.0f, -dz / spanZ).NormalizeOr({0.0f, 1.0f, 0.0f});
            ExpandBounds(earth.Min, earth.Max, p);
            writer.Vertices << "v " << p.x << " " << p.y << " " << p.z << "\n";
            writer.Uvs << "vt " << x * kTerrainUvScale << " " << z * kTerrainUvScale << "\n";
            writer.Normals << "vn " << n.x << " " << n.y << " " << n.z << "\n";
            ++writer.VertexCount;
        }
    }
    for (int iz = 0; iz < cells; ++iz)
    {
        for (int ix = 0; ix < cells; ++ix)
        {
            const std::uint32_t v00 = base + static_cast<std::uint32_t>(iz * stride + ix);
            const std::uint32_t v10 = v00 + 1u;
            const std::uint32_t v01 = v00 + static_cast<std::uint32_t>(stride);
            const std::uint32_t v11 = v01 + 1u;
            writer.Faces << "f " << v00 << "/" << v00 << "/" << v00 << " "
                         << v01 << "/" << v01 << "/" << v01 << " "
                         << v11 << "/" << v11 << "/" << v11 << "\n";
            writer.Faces << "f " << v00 << "/" << v00 << "/" << v00 << " "
                         << v11 << "/" << v11 << "/" << v11 << " "
                         << v10 << "/" << v10 << "/" << v10 << "\n";
        }
    }
}

void BuildCourseSections(const CourseSurface& surface, StreetMesh& shoulders, StreetMesh& lining,
                         StreetMesh& cover, StreetMesh& reflectors)
{
    const auto& loop = surface.Loop;
    const float half = surface.Half;
    for (std::size_t i = 0; i < loop.size(); ++i)
    {
        const auto& road = *loop[i];
        const auto& a = surface.Graph.Nodes[road.StartNode];
        const auto& b = surface.Graph.Nodes[road.EndNode];
        auto section = [](const RoadNode& n, float side, float lift) {
            const auto p = n.Position + n.CircuitRight * side;
            return Mathematics::Vector3(p.x, n.Elevation + side * n.CrossSlope + lift, p.y);
        };
        auto skin = [&](StreetMesh& mesh, float x, float y, float u, float v) {
            const auto p = section(a, x, y), q = section(b, x, y);
            const auto r = section(b, u, v), s = section(a, u, v);
            mesh.Face(p, q, r, s);
            mesh.Face(s, r, q, p);
        };
        for (float side : {-1.0f, 1.0f})
        {
            const float edge = side * (half + 1.7f);
            skin(shoulders, side * half, 0, edge, 0);
            skin(shoulders, edge, 0, side * (half + 3.0f), -1.0f - half * 0.45f);
        }
        if (!road.Tunnel)
            continue;

        // A cut-and-cover tunnel restores the ridge above the excavated road bed.
        const bool entrance = !loop[(i + loop.size() - 1) % loop.size()]->Tunnel;
        const bool exit = !loop[(i + 1) % loop.size()]->Tunnel;
        const float span = half + 2.0f;
        for (float side : {-1.0f, 1.0f})
        {
            const float wall = span * side;
            skin(lining, wall, -1.2f, wall, 5.3f);
            skin(reflectors, wall - side * 0.025f, 1.25f, wall - side * 0.025f, 1.42f);
            if (i % 2 == 0)
                skin(reflectors, side * (half - 0.4f), 5.24f, side * (half + 0.15f), 5.24f);
            const float outside = side * (span + surface.Settings.CutFalloff + 2.0f);
            const auto lower = [&](const RoadNode& n) {
                return section(n, outside, -outside * n.CrossSlope - 3.0f);
            };
            const auto p = section(a, wall, 6), q = section(b, wall, 6);
            cover.Face(p, lower(a), lower(b), q);
            cover.Face(q, lower(b), lower(a), p);
            // Close each portal against the embankment, including the downhill side.
            auto wing = [&](const RoadNode& n) {
                const auto top = section(n, wall, 6);
                const auto base = section(n, wall, -2);
                const auto end = section(n, outside, -6);
                lining.Face(top, lower(n), end, base);
                lining.Face(base, end, lower(n), top);
            };
            if (entrance)
                wing(a);
            if (exit)
                wing(b);
        }
        for (int step = 0; step < 12; ++step)
        {
            auto arch = [&](int k) {
                const float t = k / 6.0f - 1.0f;
                return Mathematics::Vector2(t * span, 5.3f + 1.6f * (1 - t * t));
            };
            const auto p = arch(step), q = arch(step + 1);
            skin(lining, p.x, p.y, q.x, q.y);
            auto top = [&](const RoadNode& n, Mathematics::Vector2 v) {
                const float f = v.x / span;
                return section(n, v.x, v.y + 0.7f + std::max(0.0f, n.CutDepth - 7.6f) * (1 - f * f));
            };
            cover.Face(top(a, p), top(b, p), top(b, q), top(a, q));
            auto portal = [&](const RoadNode& n) {
                const auto l = section(n, p.x, p.y), r = section(n, q.x, q.y);
                lining.Face(l, r, top(n, q), top(n, p));
                lining.Face(r, l, top(n, p), top(n, q));
            };
            if (entrance)
                portal(a);
            if (exit)
                portal(b);
        }
    }
}

Components::Transform RoadFrame(const RoadNode& a, const RoadNode& b, float offset)
{
    const auto delta = b.Position - a.Position;
    const auto mid = (a.Position + b.Position) * 0.5f;
    const float bank = (a.CrossSlope + b.CrossSlope) * 0.5f;
    using Q = Mathematics::Quaternion;
    const auto rotation = Q::FromAxisAngle({0, 1, 0}, std::atan2(delta.x, delta.y)) *
                          Q::FromAxisAngle({1, 0, 0}, -std::atan2(b.Elevation - a.Elevation, Length2(delta))) *
                          Q::FromAxisAngle({0, 0, 1}, std::atan(bank));
    const auto center = Mathematics::Vector3(mid.x, (a.Elevation + b.Elevation) * 0.5f, mid.y) +
                        rotation.Rotate({0, offset, 0});
    return Components::Transform::FromTRS(Mathematics::WorldPosition::FromVector3(center), rotation, {1, 1, 1});
}

void AddCourseCut(ECS::World& world, ECS::EntityHandle parent, const CourseSurface& surface)
{
    auto& service = SplineECS::SplineService::Get();
    const auto handle = service.CreateSpline(Spline::SplineType::Linear, true);
    auto* spline = service.GetSplineData(handle);
    const auto& stations = surface.Bed.Stations;
    for (std::size_t i = 0; i + 1 < stations.size(); ++i)
    {
        const auto& s = stations[i];
        spline->AddPoint({s.X, s.Y, s.Z}, s.HalfWidth);
    }
    service.RebuildCache(handle);
    const auto entity = CreateGroupEntity(world, parent, "Road cut", 8);
    Components::SplineComponent path{};
    path.SplineDataIndex = handle.Index();
    path.SplineDataGeneration = handle.Generation();
    world.AddComponentImmediate(entity, path);
    Components::TerrainModifierVolume volume{};
    volume.Shape = Components::TerrainVolumeShape::SplinePath;
    volume.Falloff = surface.Settings.CutFalloff;
    volume.Priority = 1100;
    world.AddComponentImmediate(entity, volume);
    world.AddComponentImmediate(entity, Components::TerrainFlattenEffect{});
    if (!surface.Settings.TrackOnly())
    {
        const auto district = CreateGroupEntity(world, parent, "District grading", 9,
            Components::Transform::FromTRS(Mathematics::WorldPosition::FromVector3({0, surface.District - 0.08f, 0}),
                                           Mathematics::Quaternion::Identity(), {1, 1, 1}));
        volume.Shape = Components::TerrainVolumeShape::Circle;
        volume.Radius = surface.Settings.Roads.WorldRadius;
        volume.Falloff = 8;
        volume.Priority = 1090;
        world.AddComponentImmediate(district, volume);
        world.AddComponentImmediate(district, Components::TerrainFlattenEffect{});
        volume.Shape = Components::TerrainVolumeShape::Rectangle;
        volume.RectHalfX = surface.Half + 2;
        for (const auto* road : surface.Approaches)
        {
            const auto& a = surface.Graph.Nodes[road->StartNode];
            const auto& b = surface.Graph.Nodes[road->EndNode];
            volume.RectHalfZ = Distance2(a.Position, b.Position) * 0.5f;
            const auto feeder = CreateGroupEntity(world, district, "Approach grade", 0,
                RoadFrame(a, b, -surface.District));
            world.AddComponentImmediate(feeder, volume);
            world.AddComponentImmediate(feeder, Components::TerrainFlattenEffect{});
        }
    }
}

void AddCourseColliders(ECS::World& world, ECS::EntityHandle parent, const CourseSurface& surface)
{
    const auto group = CreateGroupEntity(world, parent, "Driving surface", 1);
    Physics::PhysicsMaterial asphalt{};
    asphalt.friction = 1.0f;
    int order = 0;
    for (const auto* road : surface.Approaches)
    {
        const auto& a = surface.Graph.Nodes[road->StartNode];
        const auto& b = surface.Graph.Nodes[road->EndNode];
        AddStaticBox(world, CreateGroupEntity(world, group, "Approach", order++, RoadFrame(a, b, -0.18f)),
                     {surface.Half, 0.18f, Distance2(a.Position, b.Position) * 0.5f}, asphalt);
    }
    for (const auto* road : surface.Loop)
    {
        const auto& a = surface.Graph.Nodes[road->StartNode];
        const auto& b = surface.Graph.Nodes[road->EndNode];
        const float rise = b.Elevation - a.Elevation;
        const float length = Distance2(a.Position, b.Position);
        const auto transform = RoadFrame(a, b, -0.18f);
        const float width = surface.Half + 1.5f;
        const float overlap = width * Length2(a.CircuitRight - b.CircuitRight) * 0.65f + 0.06f;
        AddStaticBox(world, CreateGroupEntity(world, group, "Road section", order++, transform),
                     {width, 0.18f, std::hypot(length, rise) * 0.5f + overlap}, asphalt);
    }
}


namespace Clip = Clipper2Lib;
constexpr double kUnits = 1000.0; // Integer millimeters for pavement booleans.

Clip::Paths64 Offset(const Clip::Paths64& paths, double meters)
{
    return Clip::InflatePaths(paths, meters * kUnits, Clip::JoinType::Round, Clip::EndType::Polygon, 2.0, 35.0);
}

Mathematics::Vector2 PlanPoint(const Clip::Point64& point)
{
    return {static_cast<float>(point.x / kUnits), static_cast<float>(point.y / kUnits)};
}

bool FillSurface(StreetMesh& mesh, const Clip::Paths64& paths, float elevation)
{
    Clip::Paths64 faces;
    if (Clip::Triangulate(paths, faces) != Clip::TriangulateResult::success)
        return false;
    auto& writer = mesh.Writer;
    for (const auto& face : faces)
    {
        const auto first = writer.VertexCount + 1;
        const bool reverse = Clip::IsPositive(face);
        for (int corner = 0; corner < 3; ++corner)
        {
            const auto v = PlanPoint(face[reverse ? 2 - corner : corner]);
            const float height = elevation + (mesh.Height ? mesh.Height(v) : 0.0f);
            ExpandBounds(mesh.Min, mesh.Max, {v.x, height, v.y});
            writer.Vertices << "v " << v.x << " " << height << " " << v.y << "\n";
            writer.Uvs << "vt " << v.x * 0.25f << " " << v.y * 0.25f << "\n";
            writer.Normals << "vn 0 1 0\n";
            ++writer.VertexCount;
        }
        writer.Faces << "f";
        for (auto index = first; index < first + 3; ++index)
            writer.Faces << " " << index << "/" << index << "/" << index;
        writer.Faces << "\n";
    }
    return true;
}

bool BuildPavement(const RoadGraph& graph, const LaneGraphParams& lanes, StreetMesh& asphalt,
                   StreetMesh* sidewalks, StreetMesh* markings, float sidewalkWidth)
{
    // Round end caps include cul-de-sacs. Closing the union rounds the reentrant corners
    // of T, four-way and oblique junctions without overlapping ribbons at different heights.
    Clip::Paths64 streets;
    for (auto tier : {RoadTier::Highway, RoadTier::Local})
    {
        Clip::Paths64 lines;
        for (const auto& segment : graph.Segments)
        {
            if (segment.Tier != tier || segment.StartNode >= graph.Nodes.size() || segment.EndNode >= graph.Nodes.size())
                continue;
            const auto a = graph.Nodes[segment.StartNode].Position;
            const auto b = graph.Nodes[segment.EndNode].Position;
            lines.push_back({Clip::Point64(a.x * kUnits, a.y * kUnits), Clip::Point64(b.x * kUnits, b.y * kUnits)});
        }
        const auto ribbons = Clip::InflatePaths(lines, RoadHalfWidth(tier, lanes) * kUnits,
                                                Clip::JoinType::Round, Clip::EndType::Round, 2.0, 28.0);
        streets.insert(streets.end(), ribbons.begin(), ribbons.end());
    }
    constexpr auto fill = Clip::FillRule::NonZero;
    const auto joined = Clip::Union(streets, fill);
    const auto outline = Clip::Union(Clip::SimplifyPaths(Offset(Offset(joined, 2.0), -2.0), 18.0), fill);
    if (!FillSurface(asphalt, outline, kRoadThickness))
        return false;
    if (sidewalks && sidewalkWidth > 0.05f)
    {
        const auto outside = Offset(outline, sidewalkWidth);
        if (!FillSurface(*sidewalks, Clip::Difference(outside, outline, fill), 0.09f))
            return false;
        for (const auto& loop : outline)
        {
            auto a = PlanPoint(loop.back());
            for (const auto& vertex : loop)
            {
                const auto b = PlanPoint(vertex);
                sidewalks->Face({b.x, 0, b.y}, {b.x, 0.09f, b.y}, {a.x, 0.09f, a.y}, {a.x, 0, a.y});
                a = b;
            }
        }
    }
    if (markings)
    {
        const auto stripe = Clip::Difference(Offset(outline, -0.24), Offset(outline, -0.41), fill);
        if (!FillSurface(*markings, stripe, 0.029f))
            return false;
    }
    return true;
}

void PaintApproaches(const CityGenerationResult& city, const LaneGraphParams& lanes,
                     StreetMesh& paint, StreetMesh& steel)
{
    const auto& graph = city.Roads;
    std::vector<float> clearance(graph.Nodes.size());
    for (const auto& node : graph.Nodes)
    {
        if (!node.IsIntersection)
            continue;
        for (auto id : node.SegmentIds)
            clearance[node.Id] = std::max(clearance[node.Id], RoadHalfWidth(graph.Segments[id].Tier, lanes) + 1.0f);
    }
    for (const auto& segment : graph.Segments)
    {
        if (segment.Circuit)
            continue;
        const auto& a = graph.Nodes[segment.StartNode];
        const auto& b = graph.Nodes[segment.EndNode];
        const float length = Distance2(a.Position, b.Position);
        if (length < 0.1f)
            continue;
        const auto along = (b.Position - a.Position) / length;
        const auto across = PerpLeft(along);
        const float half = RoadHalfWidth(segment.Tier, lanes);
        const float from = clearance[a.Id];
        const float to = length - clearance[b.Id];
        if (to <= from)
            continue;
        const float crossing = lanes.CrosswalkWidth;
        const bool room = to - from > crossing * 2.0f + 1.5f;
        const float start = from + (room && a.IsIntersection ? crossing + 0.6f : 0.0f);
        const float end = to - (room && b.IsIntersection ? crossing + 0.6f : 0.0f);
        const int tracks = segment.Tier == RoadTier::Highway ? lanes.HighwayLanesPerDirection : lanes.LocalLanesPerDirection;
        for (int lane = 1 - tracks; lane < tracks; ++lane)
        {
            const auto base = a.Position + across * (lanes.LaneWidth * lane - 0.065f);
            for (float distance = start; distance + 0.65f < end; distance += 5.0f)
                paint.Strip(base + along * distance, base + along * std::min(distance + 2.2f, end), across * 0.13f, 0.028f);
        }
        if (!room)
            continue;
        for (bool reverse : {false, true})
        {
            const auto& node = reverse ? b : a;
            if (!node.IsIntersection || Length2(node.CircuitRight) > 0.0f)
                continue;
            const float edge = reverse ? to - crossing : from;
            for (float lateral = -half + 0.65f; lateral + 0.4f < half - 0.45f; lateral += 0.85f)
            {
                const auto origin = a.Position + along * edge + across * lateral;
                paint.Strip(origin, origin + along * crossing, across * 0.4f, 0.032f);
            }
            // Stagger lamps on the sidewalk beyond the crossing, outside the turning envelope.
            if (segment.Tier == RoadTier::Highway)
            {
                const auto curb = across * (reverse ? -1.0f : 1.0f);
                const auto pole = a.Position + along * (edge + crossing * 0.5f) + curb * (half + 0.55f);
                steel.Ring(pole, 0, 0.55f, 0.16f, 0.12f);
                steel.Ring(pole, 0.55f, 5.2f, 0.085f, 0.055f);
                const auto bulb = pole - curb * 1.0f;
                steel.Face({pole.x, 5.2f, pole.y}, {bulb.x, 5.42f, bulb.y},
                           {bulb.x, 5.33f, bulb.y}, {pole.x, 5.11f, pole.y});
                steel.Face({pole.x, 5.11f, pole.y}, {bulb.x, 5.33f, bulb.y},
                           {bulb.x, 5.42f, bulb.y}, {pole.x, 5.2f, pole.y});
                steel.Ring(bulb, 5.28f, 5.42f, 0.3f, 0.12f);
                paint.Ring(bulb, 5.19f, 5.28f, 0.05f, 0.28f);
            }
            const float stop = reverse ? edge - 0.48f : edge + crossing + 0.24f;
            const auto base = a.Position + along * stop + across * (reverse == lanes.RightHandTraffic ? -half + 0.5f : 0.0f);
            paint.Strip(base, base + along * 0.24f, across * (half - 0.5f), 0.032f);
        }
    }
}

void BuildBackdrop(StreetMesh& ridges, float radius)
{
    // Shared-vertex horizon rings with smooth averaged normals.
    constexpr int kSectors = 128;
    constexpr int kRings = 7;
    std::vector<Mathematics::Vector3> positions(static_cast<std::size_t>(kRings) * kSectors);
    std::vector<Mathematics::Vector3> normals(positions.size(), Mathematics::Vector3(0.0f, 0.0f, 0.0f));
    auto idx = [](int ring, int sector) {
        return static_cast<std::size_t>(ring) * kSectors + ((sector % kSectors + kSectors) % kSectors);
    };
    for (int ring = 0; ring < kRings; ++ring)
    {
        for (int i = 0; i < kSectors; ++i)
        {
            const float angle = i * (2.0f * std::numbers::pi_v<float> / kSectors);
            const float phase = angle * 5 + ring * 0.7f;
            const float ridge = 0.56f + 0.21f * std::sin(phase) + 0.11f * std::cos(angle * 13 + ring) +
                                0.07f * std::sin(29 * angle + ring);
            const float distance = radius + 64.0f + ring * 24.0f + ridge * 14.0f;
            const float height = ring == 0 ? -0.5f : ridge * (ring == 3 ? 33.0f : ring * 17.0f);
            positions[idx(ring, i)] = Mathematics::Vector3(std::cos(angle) * distance, height, std::sin(angle) * distance);
        }
    }
    auto accumulateTri = [&](std::size_t i0, std::size_t i1, std::size_t i2) {
        const Mathematics::Vector3 fn =
            Mathematics::Vector3::Cross(positions[i1] - positions[i0], positions[i2] - positions[i0]);
        normals[i0] = normals[i0] + fn;
        normals[i1] = normals[i1] + fn;
        normals[i2] = normals[i2] + fn;
    };
    for (int ring = 0; ring < kRings - 1; ++ring)
    {
        for (int i = 0; i < kSectors; ++i)
        {
            const std::size_t v00 = idx(ring, i);
            const std::size_t v10 = idx(ring, i + 1);
            const std::size_t v11 = idx(ring + 1, i + 1);
            const std::size_t v01 = idx(ring + 1, i);
            accumulateTri(v00, v10, v11);
            accumulateTri(v00, v11, v01);
        }
    }
    auto& writer = ridges.Writer;
    const std::uint32_t base = writer.VertexCount + 1u;
    for (std::size_t k = 0; k < positions.size(); ++k)
    {
        const auto& p = positions[k];
        const Mathematics::Vector3 n = normals[k].NormalizeOr({0.0f, 1.0f, 0.0f});
        ExpandBounds(ridges.Min, ridges.Max, p);
        writer.Vertices << "v " << p.x << " " << p.y << " " << p.z << "\n";
        writer.Uvs << "vt " << p.x * 0.04f << " " << p.z * 0.04f << "\n";
        writer.Normals << "vn " << n.x << " " << n.y << " " << n.z << "\n";
        ++writer.VertexCount;
    }
    for (int ring = 0; ring < kRings - 1; ++ring)
    {
        for (int i = 0; i < kSectors; ++i)
        {
            const std::uint32_t v00 = base + static_cast<std::uint32_t>(idx(ring, i));
            const std::uint32_t v10 = base + static_cast<std::uint32_t>(idx(ring, i + 1));
            const std::uint32_t v11 = base + static_cast<std::uint32_t>(idx(ring + 1, i + 1));
            const std::uint32_t v01 = base + static_cast<std::uint32_t>(idx(ring + 1, i));
            writer.Faces << "f " << v00 << "/" << v00 << "/" << v00 << " "
                         << v10 << "/" << v10 << "/" << v10 << " "
                         << v11 << "/" << v11 << "/" << v11 << "\n";
            writer.Faces << "f " << v00 << "/" << v00 << "/" << v00 << " "
                         << v11 << "/" << v11 << "/" << v11 << " "
                         << v01 << "/" << v01 << "/" << v01 << "\n";
        }
    }
}

void PlantTree(StreetMesh& trunks, StreetMesh& trees, Mathematics::Vector2 base, float radius, float crown)
{
    trunks.Ring(base, 0.0f, crown + 0.4f, 0.16f, 0.10f);
    auto canopy = [&](Mathematics::Vector2 center, float bottom, float r) {
        trees.Ring(center, bottom, bottom + r * 0.39f, r * 0.09f, r);
        trees.Ring(center, bottom + r * 0.39f, bottom + r * 1.24f, r, r * 0.76f);
        trees.Ring(center, bottom + r * 1.24f, bottom + r * 1.57f, r * 0.76f, 0.01f);
    };
    canopy(base, crown, radius * 0.83f);
    for (int lobe = 0; lobe < 3; ++lobe)
    {
        const float angle = crown * 4.0f + lobe * 2.0944f;
        const Mathematics::Vector2 dir(std::cos(angle), std::sin(angle));
        canopy(base + dir * (0.53f * radius), crown + lobe * radius * 0.18f, radius * (0.57f - lobe * 0.05f));
    }
}

struct Trackside
{
    StreetMesh Stones, Leaves, Grass;
    struct Instance
    {
        Mathematics::Vector2 Position;
        float Yaw;
        float Scale;
    };
    std::array<std::vector<Instance>, kVergeLayers> Replacements;

    void Scatter(VergeLayer layer, Mathematics::Vector2 base, DeterministicRng& rng)
    {
        using Point = Mathematics::Vector2;
        const bool grass = layer == VergeLayer::Grass;
        const int count = layer == VergeLayer::Stones ? 3 : grass ? 32 : 20;
        for (int i = 0; i < count; ++i)
        {
            const float angle = rng.Range(0.0f, 2.0f * std::numbers::pi_v<float>);
            const Point along(std::cos(angle), std::sin(angle));
            const Point p = base + along * rng.Range(0.0f, grass ? 1.24f : 0.86f);
            if (layer == VergeLayer::Stones)
            {
                const float r = rng.Range(0.13f, i == 0 ? 0.88f : 0.39f);
                const float h = r * rng.Range(0.45f, 1.4f);
                Stones.Ring(p, -0.07f, h * 0.58f, r, r * 0.8f);
                Stones.Ring(p, h * 0.58f, h, r * 0.8f, r * 0.48f);
                Stones.Ring(p, h, h + 0.03f, r * 0.48f, 0.001f);
                continue;
            }

            const auto across = PerpLeft(along) * (grass ? 0.068f : 0.085f);
            const auto tip = p + along * rng.Range(0.13f, 0.26f);
            const float y = grass ? 0.0f : rng.Range(0.018f, 0.036f);
            const float height = grass ? rng.Range(0.23f, 0.78f) : y + 0.015f;
            const Mathematics::Vector3 a(p.x - across.x, y, p.y - across.y);
            const Mathematics::Vector3 b(p.x + across.x, y, p.y + across.y);
            const Mathematics::Vector3 c(tip.x + across.x * 0.2f, height, tip.y + across.y * 0.2f);
            const Mathematics::Vector3 d(tip.x - across.x * 0.2f, height, tip.y - across.y * 0.2f);
            auto& mesh = grass ? Grass : Leaves;
            mesh.Face(a, b, c, d);
            if (grass)
                mesh.Face(d, c, b, a);
        }
    }
};

void BuildCircuitDetails(const CityGenerationResult& city, const CitySettings& settings,
                         const CitySceneOverrides& overrides, Trackside& verge, StreetMesh& white,
                         StreetMesh& red, StreetMesh& steel, StreetMesh& trunks, StreetMesh& trees,
                         StreetMesh& wheat, std::vector<std::pair<Mathematics::Vector2, Mathematics::Vector2>>& rails)
{
    using Point = Mathematics::Vector2;
    const auto& graph = city.Roads;
    const float half = RoadHalfWidth(RoadTier::Highway, settings.Lanes);
    auto lift = [](Point p, float y) { return Mathematics::Vector3(p.x, y, p.y); };
    auto wall = [&](StreetMesh& mesh, Point a, Point b, float bottom, float top) {
        mesh.Face(lift(a, bottom), lift(a, top), lift(b, top), lift(b, bottom));
        mesh.Face(lift(b, bottom), lift(b, top), lift(a, top), lift(a, bottom));
    };

    // Leave room around each feeder street, including oblique approaches.
    auto clear = [&](Point p, float gap, bool includeCircuit) {
        for (const auto& road : graph.Segments)
        {
            if (road.Circuit && !includeCircuit)
                continue;
            const auto start = graph.Nodes[road.StartNode].Position;
            const auto edge = graph.Nodes[road.EndNode].Position - start;
            const float lengthSquared = LengthSquared2(edge);
            if (lengthSquared < 0.001f)
                continue;
            const auto foot = start + edge * Math::Clamp01(Dot2(p - start, edge) / lengthSquared);
            if (Distance2(p, foot) < RoadHalfWidth(road.Tier, settings.Lanes) + gap)
                return false;
        }
        return true;
    };
    auto available = [&](Point p, float gap) {
        if ((!settings.TrackOnly() && Length2(p) < settings.Roads.WorldRadius) || !clear(p, gap, true))
            return false;
        for (const auto& lot : city.BlocksAndLots.Lots)
        {
            const auto& box = lot.Footprint;
            const auto delta = p - box.Center;
            if (std::abs(Dot2(delta, box.AxisU)) < box.HalfWidth + gap &&
                std::abs(Dot2(delta, box.AxisV)) < box.HalfDepth + gap)
                return false;
        }
        return true;
    };
    auto replaced = [&](std::size_t layer, Point base, DeterministicRng variation) {
        if (overrides.VergeAssets[layer].IsNull())
            return false;
        verge.Replacements[layer].push_back({base, variation.Range(-3.14f, 3.14f),
                                              overrides.VergeScale * variation.Range(0.8f, 1.2f)});
        return true;
    };
    const bool forest = settings.Circuit == CircuitStyle::Forest;
    const bool rural = forest || settings.Circuit == CircuitStyle::Countryside;
    std::size_t index = 0;
    for (const auto& segment : graph.Segments)
    {
        if (!segment.Circuit)
            continue;
        const auto& a = graph.Nodes[segment.StartNode];
        const auto& b = graph.Nodes[segment.EndNode];
        const auto tangent = NormalizeOr2(b.Position - a.Position, {0, 1});
        const float turn = Cross2(a.CircuitRight, b.CircuitRight);
        for (float side : {-1.0f, 1.0f})
        {
            const auto outerA = a.Position + a.CircuitRight * (side * half);
            const auto outerB = b.Position + b.CircuitRight * (side * half);
            if (!clear(outerA, 2.5f, false) || !clear(outerB, 2.5f, false))
                continue;
            const auto railA = outerA + a.CircuitRight * (side * 1.42f);
            const auto railB = outerB + b.CircuitRight * (side * 1.42f);
            // Shared section endpoints keep the curb continuous through changes in radius.
            const auto mid = (outerA + outerB) * 0.5f;
            const auto innerA = outerA + a.CircuitRight * (side * 0.87f);
            const auto innerB = outerB + b.CircuitRight * (side * 0.87f);
            const auto innerMid = (innerA + innerB) * 0.5f;
            auto stripe = [&](StreetMesh& mesh, Point p, Point q, Point r, Point s) {
                if (side > 0.0f)
                    mesh.Face(lift(p, 0.105f), lift(q, 0.105f), lift(r, 0.105f), lift(s, 0.105f));
                else
                    mesh.Face(lift(s, 0.105f), lift(r, 0.105f), lift(q, 0.105f), lift(p, 0.105f));
            };
            if (!rural && std::abs(turn) > 0.019f)
            {
                stripe(red, outerA, mid, innerMid, innerA);
                stripe(white, mid, outerB, innerB, innerMid);
            }
            rails.emplace_back(railA, railB);
            auto& barrier = rural ? trunks : steel;
            barrier.Ring(railA, 0.0f, 0.87f, 0.085f, 0.085f);
            wall(barrier, railA, railB, 0.25f, 0.49f);
            wall(barrier, railA, railB, 0.57f, 0.83f);

            if (turn * side > 0.042f && index % 3 == 0)
            {
                // The arrow points toward the inside of the upcoming turn.
                const auto base = railA - a.CircuitRight * (side * 0.08f);
                steel.Ring(railA, 0.8f, 1.65f, 0.055f, 0.055f);
                wall(red, railA - tangent * 0.8f, railA + tangent * 0.8f, 1.2f, 2.5f);
                const auto tail = base - tangent * 0.47f;
                const auto head = base + tangent * 0.48f;
                auto arrow = [&](float y) {
                    const auto p = lift(tail, y);
                    const auto q = lift(tail + tangent * 0.48f, y);
                    const auto r = lift(head, 1.85f);
                    const auto t = lift(head - tangent * 0.48f, 1.85f);
                    white.Face(p, q, r, t);
                    white.Face(t, r, q, p);
                };
                arrow(1.32f);
                arrow(2.38f);
            }

            if (!segment.Tunnel && settings.Circuit == CircuitStyle::RaceTrack && side > 0.0f && index >= 14 && index < 43)
            {
                auto section = [&](StreetMesh& mesh, float d1, float y1, float d2, float y2) {
                    const auto p = lift(outerA + a.CircuitRight * d1, y1);
                    const auto q = lift(outerB + b.CircuitRight * d1, y1);
                    const auto r = lift(outerB + b.CircuitRight * d2, y2);
                    const auto s = lift(outerA + a.CircuitRight * d2, y2);
                    mesh.Face(p, q, r, s);
                    mesh.Face(s, r, q, p);
                };
                section(steel, 6.0f, 0.0f, 6.0f, 1.4f);
                for (int step = 0; step < 10; ++step)
                {
                    const float height = 1.4f + static_cast<float>(step) * 0.46f;
                    auto& seats = index % 7 == 0 ? steel : ((index / 7 + step / 3) % 2 == 0 ? red : white);
                    section(seats, static_cast<float>(6 + step), height, static_cast<float>(7 + step), height);
                    section(seats, static_cast<float>(7 + step), height, static_cast<float>(7 + step), height + 0.46f);
                }
                section(steel, 16.0f, 0.0f, 16.0f, 6.0f);
                if (index % 2 == 0)
                    steel.Ring(outerA + a.CircuitRight * 15, 5.4f, 9.0f, 0.14f, 0.14f);
                section(steel, 5.0f, 10.0f, 17.0f, 8.6f);
                section(red, 5.0f, 9.55f, 5.0f, 10.0f);
                continue;
            }

            if (settings.Circuit == CircuitStyle::Countryside)
            {
                const auto fenceA = outerA + a.CircuitRight * (side * 6.5f);
                const auto fenceB = outerB + b.CircuitRight * (side * 6.5f);
                trunks.Ring(fenceA, 0, 1.38f, 0.1f, 0.08f);
                wall(trunks, fenceA, fenceB, 0.5f, 0.65f);
                wall(trunks, fenceA, fenceB, 1.02f, 1.17f);
                if (side < 0 && index % 18 < 12)
                {
                    const auto fieldA = fenceA - a.CircuitRight * 2.0f;
                    const auto fieldB = fenceB - b.CircuitRight * 2.0f;
                    stripe(wheat, fieldA, fieldB, fieldB - b.CircuitRight * 21, fieldA - a.CircuitRight * 21);
                    if (index % 4 == 0)
                    {
                        const auto bale = fieldA - a.CircuitRight * 9.0f;
                        wheat.Ring(bale, 0, 1.8f, 1.35f, 1.26f);
                        wheat.Ring(bale, 1.8f, 1.9f, 1.26f, 0.02f);
                        trunks.Ring(bale, 0.7f, 0.8f, 1.36f, 1.36f);
                    }
                    continue;
                }
            }

            if (settings.Circuit == CircuitStyle::RaceTrack && side > 0.0f && index >= 13 && index <= 43)
                continue;

            // A stable stream per site keeps other layers fixed when one model or slider changes.
            const auto seed = settings.Seed ^ (index * 0x91E10DA5ull) ^ (side > 0 ? 0x7C225u : 0u);
            for (std::size_t layer = 1; layer < kVergeLayers; ++layer)
            {
                DeterministicRng scatter(seed + layer);
                if (scatter.NextFloat01() >= settings.Coverage[layer])
                    continue;
                const auto base = outerA + a.CircuitRight * (side * (settings.VergeOffset + scatter.Range(4.0f, 5.4f))) +
                                  tangent * scatter.Range(-1.6f, 1.6f);
                if (available(base, 3.8f) && !replaced(layer, base, scatter))
                    verge.Scatter(static_cast<VergeLayer>(layer), base, scatter);
            }

            // Break the tree line into groves and leave sight lines to the city.
            for (int row = 0; row < (side > 0.0f || forest ? 5 : 2); ++row)
            {
                DeterministicRng rng(seed + 12 + row);
                const float grove = 0.65f + 0.3f * std::sin(0.15f * index + row * 0.7f);
                if ((!forest && index % 2 != 0) || rng.NextFloat01() >= settings.Coverage[0] * (forest ? 0.86f : grove))
                    continue;
                const auto base = outerA + a.CircuitRight * (side * (settings.VergeOffset + 8.5f + row * 7.5f + rng.Range(-2, 2))) +
                                  tangent * rng.Range(-2.2f, 2.2f);
                if (available(base, 5.5f) && !replaced(0, base, rng))
                {
                    const float radius = rng.Range(1.4f, 3.8f);
                    if (forest)
                    {
                        const float height = rng.Range(8.0f, 17.0f);
                        trunks.Ring(base, 0, height * 0.68f, 0.24f, 0.1f);
                        const int tiers = rng.RangeInt(4, 6);
                        const float step = height * 0.72f / tiers;
                        for (int tier = 0; tier < tiers; ++tier)
                        {
                            const float bottom = height * 0.12f + tier * step;
                            const float span = radius * (1.0f - 0.72f * tier / tiers);
                            const auto center = base + Point(rng.Range(-0.2f, 0.2f), rng.Range(-0.2f, 0.2f));
                            trees.PineTier(center, bottom, bottom + 2.1f * step, span);
                        }
                    }
                    else
                        PlantTree(trunks, trees, base, radius, rng.Range(1.6f, 3.6f));
                }
            }
        }

        // Place the timing gantry away from the four junctions.
        if (index == 32 && !segment.Tunnel)
        {
            const auto right = PerpRight(tangent);
            const auto leftPost = a.Position - right * (half + 1.35f);
            const auto rightPost = a.Position + right * (half + 1.35f);
            for (const auto& post : {leftPost, rightPost})
                steel.Ring(post, 0.0f, 6.4f, 0.24f, 0.18f);
            wall(steel, leftPost, rightPost, 5.2f, 6.5f);
            const float cell = (half - 0.45f) / 12.0f;
            for (int i = -12; i < 12; ++i)
            {
                const auto p = a.Position + right * (cell * i);
                const auto q = p + right * cell;
                for (int row = 0; row < 2; ++row)
                {
                    auto& tile = (i + row) % 2 == 0 ? white : steel;
                    const auto offset = tangent * (cell * row);
                    tile.Strip(p + offset, q + offset, tangent * cell, 0.041f);
                    if ((i + row) % 2 == 0)
                        wall(white, p - tangent * 0.06f, q - tangent * 0.06f, 5.32f + row * 0.52f, 5.84f + row * 0.52f);
                }
            }
        }
        if (!rural && index >= 21 && index < 32 && index % 2 == 1)
        {
            const auto right = PerpRight(tangent);
            for (float lane : {-1.0f, 1.0f})
            {
                const auto p = a.Position + right * (lane * half * 0.43f - 1.25f) + tangent * lane;
                const auto q = p + right * 2.5f;
                white.Strip(p, q, tangent * 0.16f, 0.04f);
                for (const auto& edge : {p, q})
                    white.Strip(edge - tangent * 1.1f, edge, right * -0.13f, 0.04f);
            }
        }
        ++index;
    }
}

void PlantHouse(StreetMesh& walls, StreetMesh& roofs, Mathematics::Vector2 center,
                float yaw, float halfW, float halfD, float wallH, float roofH)
{
    const float c = std::cos(yaw);
    const float s = std::sin(yaw);
    auto local = [&](float x, float y, float z) {
        return Mathematics::Vector3(center.x + x * c - z * s, y, center.y + x * s + z * c);
    };
    const auto b00 = local(-halfW, 0.0f, -halfD);
    const auto b10 = local(halfW, 0.0f, -halfD);
    const auto b11 = local(halfW, 0.0f, halfD);
    const auto b01 = local(-halfW, 0.0f, halfD);
    const auto t00 = local(-halfW, wallH, -halfD);
    const auto t10 = local(halfW, wallH, -halfD);
    const auto t11 = local(halfW, wallH, halfD);
    const auto t01 = local(-halfW, wallH, halfD);
    const auto e00 = local(-halfW - 0.25f, wallH, -halfD - 0.25f);
    const auto e10 = local(halfW + 0.25f, wallH, -halfD - 0.25f);
    const auto e11 = local(halfW + 0.25f, wallH, halfD + 0.25f);
    const auto e01 = local(-halfW - 0.25f, wallH, halfD + 0.25f);
    const auto r0 = local(-halfW - 0.25f, wallH + roofH, 0.0f);
    const auto r1 = local(halfW + 0.25f, wallH + roofH, 0.0f);
    const auto g0 = local(-halfW, wallH + roofH, 0.0f);
    const auto g1 = local(halfW, wallH + roofH, 0.0f);

    walls.Face(b01, b11, t11, t01);
    walls.Face(b10, b00, t00, t10);
    walls.Face(b11, b10, t10, t11);
    walls.Face(b00, b01, t01, t00);
    // Gable ends
    walls.Face(t11, t10, g1, g1);
    walls.Face(t00, t01, g0, g0);
    // Sloped pitched roof
    roofs.Face(e01, e11, r1, r0);
    roofs.Face(e10, e00, r0, r1);
}

void BuildCityScenery(const CityGenerationResult& city, const CitySettings& settings,
                      const CitySceneOverrides& overrides, Trackside& verge,
                      StreetMesh& trunks, StreetMesh& trees,
                      StreetMesh& houses, StreetMesh& roofs)
{
    using Point = Mathematics::Vector2;
    const auto& graph = city.Roads;

    auto clearOfRoads = [&](Point p, float gap) {
        for (const auto& road : graph.Segments)
        {
            if (road.StartNode >= graph.Nodes.size() || road.EndNode >= graph.Nodes.size())
                continue;
            const auto start = graph.Nodes[road.StartNode].Position;
            const auto edge = graph.Nodes[road.EndNode].Position - start;
            const float lenSq = LengthSquared2(edge);
            if (lenSq < 0.001f)
                continue;
            const auto foot = start + edge * Math::Clamp01(Dot2(p - start, edge) / lenSq);
            if (Distance2(p, foot) < RoadHalfWidth(road.Tier, settings.Lanes) + gap)
                return false;
        }
        return true;
    };

    auto clearOfLots = [&](Point p, float gap) {
        for (const auto& lot : city.BlocksAndLots.Lots)
        {
            const auto& box = lot.Footprint;
            const auto delta = p - box.Center;
            if (std::abs(Dot2(delta, box.AxisU)) < box.HalfWidth + gap &&
                std::abs(Dot2(delta, box.AxisV)) < box.HalfDepth + gap)
                return false;
        }
        return true;
    };

    auto replaced = [&](std::size_t layer, Point base, DeterministicRng variation) {
        if (overrides.VergeAssets[layer].IsNull())
            return false;
        verge.Replacements[layer].push_back({base, variation.Range(-3.14f, 3.14f),
                                             overrides.VergeScale * variation.Range(0.8f, 1.2f)});
        return true;
    };

    // 1. Park blocks: trees, stones, leaf litter, grass, and occasional park gazebo/cottage.
    for (const auto& block : city.BlocksAndLots.Blocks)
    {
        if (block.Zone != ZoneType::Park)
            continue;
        const float size = ParkSize(block);
        if (size < 3.0f)
            continue;
        const std::uint64_t parkSeed = settings.Seed ^ (static_cast<std::uint64_t>(block.Id + 1u) * 0x9E3779B9u);
        for (std::size_t layer = 0; layer < kVergeLayers; ++layer)
        {
            if (settings.Coverage[layer] <= 0.001f)
                continue;
            const int sites = (layer == 0) ? 4 : 6;
            for (int i = 0; i < sites; ++i)
            {
                DeterministicRng rng(parkSeed + static_cast<std::uint64_t>(layer * 97u + i * 13u));
                if (rng.NextFloat01() >= settings.Coverage[layer])
                    continue;
                const float angle = rng.Range(0.0f, 2.0f * std::numbers::pi_v<float>);
                const float dist = rng.Range(size * 0.14f, size * 0.42f);
                const Point base = block.Centroid + Point(std::cos(angle), std::sin(angle)) * dist;
                if (!clearOfRoads(base, 3.8f))
                    continue;
                if (!replaced(layer, base, rng))
                {
                    if (layer == 0)
                        PlantTree(trunks, trees, base, std::clamp(size * 0.16f, 1.1f, 2.6f) * rng.Range(0.75f, 1.05f),
                                  rng.Range(1.8f, 3.0f));
                    else
                        verge.Scatter(static_cast<VergeLayer>(layer), base, rng);
                }
            }
        }
    }

    // 2. Street verges and block setbacks: scatter stones, leaf litter, grass, trees, and small houses.
    for (std::size_t i = 0; i < graph.Segments.size(); ++i)
    {
        const auto& seg = graph.Segments[i];
        if (seg.StartNode >= graph.Nodes.size() || seg.EndNode >= graph.Nodes.size())
            continue;
        const auto& a = graph.Nodes[seg.StartNode];
        const auto& b = graph.Nodes[seg.EndNode];
        const float len = Distance2(a.Position, b.Position);
        if (len < 10.0f)
            continue;
        const Point tangent = (b.Position - a.Position) / len;
        const Point right = PerpRight(tangent);
        const float roadHalf = RoadHalfWidth(seg.Tier, settings.Lanes);
        const int samples = std::clamp(static_cast<int>(len / 14.0f), 1, 4);

        for (int s = 0; s < samples; ++s)
        {
            const float t = (static_cast<float>(s) + 0.5f) / static_cast<float>(samples);
            const Point mid = a.Position + (b.Position - a.Position) * t;
            const float side = ((i + s) % 2 == 0) ? 1.0f : -1.0f;
            const std::uint64_t siteSeed = settings.Seed ^ (i * 0x91E10DA5ull) ^ (static_cast<std::uint64_t>(s + 1) * 0x7C225u);

            // Trees, stones, leaf litter, grass (independent RNG stream per layer).
            for (std::size_t layer = 0; layer < kVergeLayers; ++layer)
            {
                if (settings.Coverage[layer] <= 0.001f)
                    continue;
                DeterministicRng rng(siteSeed + layer * 31u + 7u);
                if (rng.NextFloat01() >= settings.Coverage[layer])
                    continue;
                const float setback = (layer == 0) ? rng.Range(4.8f, 6.8f) : rng.Range(4.0f, 5.8f);
                const Point base = mid + right * (side * (roadHalf + setback + settings.VergeOffset)) +
                                   tangent * rng.Range(-2.2f, 2.2f);
                if (!clearOfRoads(base, 3.8f) || !clearOfLots(base, 1.8f))
                    continue;
                if (!replaced(layer, base, rng))
                {
                    if (layer == 0)
                        PlantTree(trunks, trees, base, rng.Range(1.4f, 2.9f), rng.Range(1.7f, 3.2f));
                    else
                        verge.Scatter(static_cast<VergeLayer>(layer), base, rng);
                }
            }

            // Starter pitched-roof houses in clear block setbacks / fringe verges
            if (overrides.ResidentialBuildingAsset.IsNull())
            {
                DeterministicRng hrng(siteSeed + 503u);
                if (hrng.NextFloat01() < 0.35f)
                {
                    const Point base = mid + right * (side * (roadHalf + 8.5f + settings.VergeOffset)) +
                                       tangent * hrng.Range(-2.5f, 2.5f);
                    if (clearOfRoads(base, 5.2f) && clearOfLots(base, 3.8f))
                    {
                        const float yaw = std::atan2(tangent.y, tangent.x);
                        PlantHouse(houses, roofs, base, yaw,
                                   hrng.Range(2.4f, 3.4f), hrng.Range(2.0f, 2.8f),
                                   hrng.Range(2.6f, 3.8f), hrng.Range(1.4f, 2.2f));
                    }
                }
            }
        }
    }
}

void BuildStreetDetails(const CityGenerationResult& city, const CitySettings& settings, bool plantParks,
                        StreetMesh& paving, StreetMesh& trunks, StreetMesh& trees)
{
    for (const auto& block : city.BlocksAndLots.Blocks)
    {
        if (block.Zone != ZoneType::Park)
            continue;
        const float size = ParkSize(block);
        if (size < 4.0f)
            continue;
        const auto center = block.Centroid;
        const float half = size * 0.5f;
        paving.Strip(center + Mathematics::Vector2(-half, -0.5f), center + Mathematics::Vector2(half, -0.5f),
                     {0, 1}, kParkHeight + 0.012f);
        paving.Strip(center + Mathematics::Vector2(0.5f, -half), center + Mathematics::Vector2(0.5f, half),
                     {-1, 0}, kParkHeight + 0.018f);
        if (!plantParks)
            continue;
        DeterministicRng rng(settings.Seed ^ block.Id);
        for (float x : {-0.25f, 0.25f})
        {
            for (float z : {-0.25f, 0.25f})
            {
                const auto base = center + Mathematics::Vector2(x, z) * size;
                const float radius = std::min(2.3f, size * 0.19f) * rng.Range(0.72f, 1.0f);
                const float crown = 1.9f + rng.Range(0.1f, 0.8f);
                PlantTree(trunks, trees, base, radius, crown);
            }
        }
    }
}

} // namespace

void CitySceneOverrides::Sanitize()
{
    VergeScale = ClampFinite(VergeScale, 0.1f, 5.0f, 1.0f);
    ReplacementScale = ClampFinite(ReplacementScale, 0.1f, 5.0f, 1.0f);
    MaxBuildings = std::clamp(MaxBuildings, 10, 200);
}

std::string BuildRoadNetworkObj(
    const RoadGraph& roads,
    const LaneGraphParams& lanes,
    Mathematics::Vector3& outMin,
    Mathematics::Vector3& outMax)
{
    if (!roads.Segments.empty() && std::all_of(roads.Nodes.begin(), roads.Nodes.end(),
                                               [](const RoadNode& node) { return node.Elevation == 0.0f && node.CrossSlope == 0.0f; }))
    {
        StreetMesh surface;
        if (BuildPavement(roads, lanes, surface, nullptr, nullptr, 0.0f))
        {
            outMin = surface.Min;
            outMax = surface.Max;
            return surface.Writer.Finish("CityRoads", "city_road");
        }
    }

    outMin = Mathematics::Vector3(std::numeric_limits<float>::max(),
                                  std::numeric_limits<float>::max(),
                                  std::numeric_limits<float>::max());
    outMax = Mathematics::Vector3(std::numeric_limits<float>::lowest(),
                                  std::numeric_limits<float>::lowest(),
                                  std::numeric_limits<float>::lowest());

    std::unordered_map<std::uint32_t, const RoadNode*> nodeMap;
    nodeMap.reserve(roads.Nodes.size());
    for (const RoadNode& node : roads.Nodes)
        nodeMap.emplace(node.Id, &node);

    ObjWriter writer;
    for (const RoadSegment& seg : roads.Segments)
    {
        const auto sIt = nodeMap.find(seg.StartNode);
        const auto eIt = nodeMap.find(seg.EndNode);
        if (sIt == nodeMap.end() || eIt == nodeMap.end())
            continue;
        const RoadNode& a = *sIt->second;
        const RoadNode& b = *eIt->second;
        const Mathematics::Vector2 delta = b.Position - a.Position;
        const float length = Length2(delta);
        if (length < 0.05f)
            continue;

        const Mathematics::Vector2 dir = delta / length;
        const Mathematics::Vector2 right = PerpRight(dir);
        const int lanesPerSide = (seg.Tier == RoadTier::Highway)
                                     ? std::max(1, lanes.HighwayLanesPerDirection)
                                     : std::max(1, lanes.LocalLanesPerDirection);
        const float width = std::max(seg.Tier == RoadTier::Highway ? 9.0f : 5.5f,
                                     static_cast<float>(lanesPerSide * 2) * lanes.LaneWidth);
        const float halfW = width * 0.5f;

        const auto startRight = seg.Circuit ? a.CircuitRight : right;
        const auto endRight = seg.Circuit ? b.CircuitRight : right;
        // Extend ordinary ribbons under the adjoining cross street to close wedge gaps.
        const float overlap = seg.Circuit ? 0.0f : std::min(halfW * 0.4f, length * 0.25f);
        const auto start = a.Position - dir * overlap;
        const auto end = b.Position + dir * overlap;
        const float lift = kRoadThickness + (seg.Circuit ? 0.006f : seg.Tier == RoadTier::Highway ? 0.003f : 0.0f);
        const Mathematics::Vector3 aL(start.x - startRight.x * halfW, a.Elevation + lift - halfW * a.CrossSlope, start.y - startRight.y * halfW);
        const Mathematics::Vector3 aR(start.x + startRight.x * halfW, a.Elevation + lift + halfW * a.CrossSlope, start.y + startRight.y * halfW);
        const Mathematics::Vector3 bR(end.x + endRight.x * halfW, b.Elevation + lift + halfW * b.CrossSlope, end.y + endRight.y * halfW);
        const Mathematics::Vector3 bL(end.x - endRight.x * halfW, b.Elevation + lift - halfW * b.CrossSlope, end.y - endRight.y * halfW);

        ExpandBounds(outMin, outMax, aL);
        ExpandBounds(outMin, outMax, aR);
        ExpandBounds(outMin, outMax, bR);
        ExpandBounds(outMin, outMax, bL);

        writer.AddQuad(aR, aL, bL, bR, Mathematics::Vector3::Cross(aL - aR, bR - aR).NormalizeOr({0, 1, 0}),
                       0.0f, 0.0f, 1.0f, std::max(1.0f, std::round(length / 6.0f)));
    }

    return writer.Finish("CityRoads", "city_road");
}

void ComputePlanarBuildingUv(const Mathematics::Vector3& localPos,
                             const Mathematics::Vector3& normal,
                             MeshPartTag tag,
                             float& outU,
                             float& outV)
{
    const bool isRoof = (tag == MeshPartTag::Roof);
    const float scale = isRoof ? kBuildingRoofUvScale : kBuildingWallUvScale;
    if (std::abs(normal.y) > 0.75f)
    {
        outU = localPos.x * scale;
        outV = localPos.z * scale;
    }
    else if (isRoof)
    {
        const Mathematics::Vector3 t =
            Mathematics::Vector3(-normal.z, 0.0f, normal.x).NormalizeOr({1.0f, 0.0f, 0.0f});
        const Mathematics::Vector3 b =
            Mathematics::Vector3::Cross(normal, t).NormalizeOr({0.0f, 1.0f, 0.0f});
        outU = Mathematics::Vector3::Dot(localPos, t) * scale;
        outV = Mathematics::Vector3::Dot(localPos, b) * scale;
    }
    else
    {
        const Mathematics::Vector3 t =
            Mathematics::Vector3(-normal.z, 0.0f, normal.x).NormalizeOr({1.0f, 0.0f, 0.0f});
        outU = Mathematics::Vector3::Dot(localPos, t) * scale;
        outV = 1.0f - localPos.y * scale;
    }
}

void AppendBuildingTrianglesByTag(StreetMesh& dest,
                                  const GeneratedBuilding& building,
                                  float yOffset,
                                  auto&& predicate)
{
    const std::size_t triCount = building.Mesh.Indices.size() / 3u;
    auto& writer = dest.Writer;
    for (std::size_t t = 0; t < triCount; ++t)
    {
        const MeshPartTag tag = t < building.Mesh.TriangleTags.size()
                                    ? building.Mesh.TriangleTags[t]
                                    : MeshPartTag::Wall;
        if (!predicate(tag))
            continue;
        const std::uint32_t first = writer.VertexCount + 1u;
        for (std::size_t c = 0; c < 3u; ++c)
        {
            const std::uint32_t srcIdx = building.Mesh.Indices[t * 3u + c];
            const Mathematics::Vector3& srcPos = building.Mesh.Positions[srcIdx];
            const Mathematics::Vector3 p(srcPos.x, srcPos.y + yOffset, srcPos.z);
            const Mathematics::Vector3& n = building.Mesh.Normals[srcIdx];
            float u = 0.0f, v = 0.0f;
            ComputePlanarBuildingUv(p, n, tag, u, v);
            ExpandBounds(dest.Min, dest.Max, p);
            writer.Vertices << "v " << p.x << " " << p.y << " " << p.z << "\n";
            writer.Uvs << "vt " << u << " " << v << "\n";
            writer.Normals << "vn " << n.x << " " << n.y << " " << n.z << "\n";
            ++writer.VertexCount;
        }
        writer.Faces << "f " << first << "/" << first << "/" << first << " "
                     << (first + 1u) << "/" << (first + 1u) << "/" << (first + 1u) << " "
                     << (first + 2u) << "/" << (first + 2u) << "/" << (first + 2u) << "\n";
    }
}

GUID DefaultPropMaterial(const GUID& assetGuid, const CityDefaultAssets& defaults)
{
    if (assetGuid.IsNull())
        return GUID::Null();
    if (assetGuid == defaults.TreeProp)
        return defaults.FoliageMaterial;
    if (assetGuid == defaults.StoneProp)
        return defaults.StoneMaterial;
    if (assetGuid == defaults.LeafLitterProp)
        return defaults.LeavesMaterial;
    if (assetGuid == defaults.GrassProp)
        return defaults.GrassMaterial;
    if (assetGuid == defaults.HouseProp)
        return defaults.BuildingMaterial;
    return GUID::Null();
}

std::string BuildBuildingObj(
    const GeneratedBuilding& building,
    const Mathematics::Vector2& pivotXZ,
    Mathematics::Vector3& outMin,
    Mathematics::Vector3& outMax,
    bool useAtlas,
    bool includeRoof,
    bool includeOpenings)
{
    outMin = Mathematics::Vector3(std::numeric_limits<float>::max(),
                                  std::numeric_limits<float>::max(),
                                  std::numeric_limits<float>::max());
    outMax = Mathematics::Vector3(std::numeric_limits<float>::lowest(),
                                  std::numeric_limits<float>::lowest(),
                                  std::numeric_limits<float>::lowest());

    std::ostringstream verts;
    std::ostringstream uvs;
    std::ostringstream norms;
    std::ostringstream faces;
    verts << std::fixed << std::setprecision(4);
    uvs << std::fixed << std::setprecision(4);
    norms << std::fixed << std::setprecision(4);

    // Each facade quad is two independent triangles in bottom-left, top-left, top-right order.
    static constexpr int kU[] = {0, 0, 1, 0, 1, 1};
    static constexpr int kV[] = {1, 0, 0, 1, 0, 1};
    const std::size_t triCount = building.Mesh.Indices.size() / 3u;
    std::uint32_t outVert = 0u;
    for (std::size_t t = 0; t < triCount; ++t)
    {
        const MeshPartTag tag = t < building.Mesh.TriangleTags.size()
                                    ? building.Mesh.TriangleTags[t]
                                    : MeshPartTag::Wall;
        if (tag == MeshPartTag::Roof && !includeRoof)
            continue;
        if (!includeOpenings &&
            (tag == MeshPartTag::Window || tag == MeshPartTag::Door ||
             tag == MeshPartTag::Reveal || tag == MeshPartTag::Mullion))
            continue;

        const std::uint32_t first = outVert + 1u;
        for (std::size_t c = 0; c < 3u; ++c)
        {
            const std::uint32_t srcIdx = building.Mesh.Indices[t * 3u + c];
            const Mathematics::Vector3& pos = building.Mesh.Positions[srcIdx];
            const Mathematics::Vector3 local(pos.x - pivotXZ.x, pos.y, pos.z - pivotXZ.y);
            const Mathematics::Vector3& n = building.Mesh.Normals[srcIdx];
            ExpandBounds(outMin, outMax, local);
            verts << "v " << local.x << " " << local.y << " " << local.z << "\n";
            norms << "vn " << n.x << " " << n.y << " " << n.z << "\n";

            if (!useAtlas)
            {
                float u = 0.0f, v = 0.0f;
                ComputePlanarBuildingUv(local, n, tag, u, v);
                uvs << "vt " << u << " " << v << "\n";
            }
            else
            {
                int tile = 0;
                switch (tag)
                {
                case MeshPartTag::Reveal: tile = 1; break;
                case MeshPartTag::Mullion: tile = 2; break;
                case MeshPartTag::Door: tile = 3; break;
                case MeshPartTag::Window: tile = 4 + static_cast<int>((building.Id + srcIdx / 6) % 4); break;
                default: break;
                }
                if (tile == 0)
                {
                    const auto finish = tag == MeshPartTag::Roof ? 0u : building.Id % 4;
                    uvs << "vt " << (finish % 2 + 0.5f) / 8.0f << " " << (finish / 2 + 0.5f) / 4.0f << "\n";
                }
                else
                {
                    const float u = (tile % 4 + 0.05f + 0.9f * kU[srcIdx % 6]) / 4.0f;
                    const float v = (tile / 4 + 0.05f + 0.9f * kV[srcIdx % 6]) / 2.0f;
                    uvs << "vt " << u << " " << v << "\n";
                }
            }
            ++outVert;
        }
        faces << "f " << first << "/" << first << "/" << first << " "
              << (first + 1u) << "/" << (first + 1u) << "/" << (first + 1u) << " "
              << (first + 2u) << "/" << (first + 2u) << "/" << (first + 2u) << "\n";
    }

    return "o Building_" + std::to_string(building.Id) + "\nusemtl building\n" +
           verts.str() + uvs.str() + norms.str() + faces.str();
}

CityDefaultAssets EnsureCityDefaultAssets(
    const std::filesystem::path& defaultsDir,
    const RegisterAssetsFn& registerAssets,
    AssetRegistry* registry,
    std::uint32_t textureSize,
    std::uint32_t seed)
{
    CityDefaultAssets out{};
    std::error_code ec;
    std::filesystem::create_directories(defaultsDir, ec);

    const std::filesystem::path stampPath = defaultsDir / ".defaults_v2";
    const bool refreshDefaults = !std::filesystem::is_regular_file(stampPath, ec);

    // 1. Seamless PBR albedo/normal/roughness maps via Engine/Modules/ProceduralMaterial.
    CityDefaultTextureSets texSets{};
    WriteCityDefaultTextures(defaultsDir, textureSize, seed, texSets, refreshDefaults);
    out.WrittenFiles.insert(out.WrittenFiles.end(), texSets.WrittenFiles.begin(), texSets.WrittenFiles.end());

    // 2. Starter procedural prop OBJs (regenerated once when cache version stamp updates).
    auto writePropIfMissing = [&](const std::string& filename, const std::string& objName,
                                  const std::string& matName, auto builder) -> std::filesystem::path {
        const std::filesystem::path path = defaultsDir / filename;
        if (refreshDefaults || !std::filesystem::is_regular_file(path, ec))
        {
            StreetMesh mesh;
            builder(mesh);
            if (mesh.Writer.VertexCount > 0 && WriteTextFile(path, mesh.Writer.Finish(objName, matName)))
                out.WrittenFiles.push_back(path);
        }
        return path;
    };

    const auto treeObj = writePropIfMissing("default_tree.obj", "DefaultTree", "default_tree",
        [](StreetMesh& m) {
            StreetMesh canopy;
            PlantTree(m, canopy, {0.0f, 0.0f}, 1.8f, 2.2f);
            m.Writer.Vertices << canopy.Writer.Vertices.str();
            m.Writer.Uvs << canopy.Writer.Uvs.str();
            m.Writer.Normals << canopy.Writer.Normals.str();
            // Append canopy faces shifted by trunk vertex count
            std::istringstream faceIn(canopy.Writer.Faces.str());
            std::string line;
            while (std::getline(faceIn, line))
            {
                if (line.rfind("f ", 0) != 0)
                    continue;
                std::istringstream row(line.substr(2));
                std::string tok;
                m.Writer.Faces << "f";
                while (row >> tok)
                {
                    const auto slash = tok.find('/');
                    const auto idx = static_cast<std::uint32_t>(std::stoul(tok.substr(0, slash))) + m.Writer.VertexCount;
                    m.Writer.Faces << " " << idx << "/" << idx << "/" << idx;
                }
                m.Writer.Faces << "\n";
            }
            m.Writer.VertexCount += canopy.Writer.VertexCount;
        });

    const auto stoneObj = writePropIfMissing("default_stone.obj", "DefaultStone", "default_stone",
        [](StreetMesh& m) {
            Trackside temp;
            DeterministicRng rng(101u);
            temp.Scatter(VergeLayer::Stones, {0.0f, 0.0f}, rng);
            m.Writer.Vertices << temp.Stones.Writer.Vertices.str();
            m.Writer.Uvs << temp.Stones.Writer.Uvs.str();
            m.Writer.Normals << temp.Stones.Writer.Normals.str();
            m.Writer.Faces << temp.Stones.Writer.Faces.str();
            m.Writer.VertexCount = temp.Stones.Writer.VertexCount;
        });

    const auto leavesObj = writePropIfMissing("default_leaves.obj", "DefaultLeaves", "default_leaves",
        [](StreetMesh& m) {
            Trackside temp;
            DeterministicRng rng(202u);
            temp.Scatter(VergeLayer::Leaves, {0.0f, 0.0f}, rng);
            m.Writer.Vertices << temp.Leaves.Writer.Vertices.str();
            m.Writer.Uvs << temp.Leaves.Writer.Uvs.str();
            m.Writer.Normals << temp.Leaves.Writer.Normals.str();
            m.Writer.Faces << temp.Leaves.Writer.Faces.str();
            m.Writer.VertexCount = temp.Leaves.Writer.VertexCount;
        });

    const auto grassObj = writePropIfMissing("default_grass.obj", "DefaultGrass", "default_grass",
        [](StreetMesh& m) {
            Trackside temp;
            DeterministicRng rng(303u);
            temp.Scatter(VergeLayer::Grass, {0.0f, 0.0f}, rng);
            m.Writer.Vertices << temp.Grass.Writer.Vertices.str();
            m.Writer.Uvs << temp.Grass.Writer.Uvs.str();
            m.Writer.Normals << temp.Grass.Writer.Normals.str();
            m.Writer.Faces << temp.Grass.Writer.Faces.str();
            m.Writer.VertexCount = temp.Grass.Writer.VertexCount;
        });

    const auto houseObj = writePropIfMissing("default_house.obj", "DefaultHouse", "default_house",
        [](StreetMesh& m) {
            StreetMesh roof;
            PlantHouse(m, roof, {0.0f, 0.0f}, 0.0f, 2.8f, 2.2f, 3.0f, 1.8f);
            m.Writer.Vertices << roof.Writer.Vertices.str();
            m.Writer.Uvs << roof.Writer.Uvs.str();
            m.Writer.Normals << roof.Writer.Normals.str();
            std::istringstream faceIn(roof.Writer.Faces.str());
            std::string line;
            while (std::getline(faceIn, line))
            {
                if (line.rfind("f ", 0) != 0)
                    continue;
                std::istringstream row(line.substr(2));
                std::string tok;
                m.Writer.Faces << "f";
                while (row >> tok)
                {
                    const auto slash = tok.find('/');
                    const auto idx = static_cast<std::uint32_t>(std::stoul(tok.substr(0, slash))) + m.Writer.VertexCount;
                    m.Writer.Faces << " " << idx << "/" << idx << "/" << idx;
                }
                m.Writer.Faces << "\n";
            }
            m.Writer.VertexCount += roof.Writer.VertexCount;
        });

    // Register textures & prop OBJs first so `.material` files bind real GUIDs.
    if (registerAssets && !out.WrittenFiles.empty())
        registerAssets(out.WrittenFiles);

    std::vector<std::filesystem::path> newMats;
    auto writeMatIfMissing = [&](const std::string& filename, const std::string& label,
                                 float r, float g, float b, float roughness,
                                 const PbrTextureSetPaths& set) -> std::filesystem::path {
        const std::filesystem::path path = defaultsDir / filename;
        if (refreshDefaults || !std::filesystem::is_regular_file(path, ec))
        {
            const GUID albId = registry ? registry->GetAssetGUID(set.AlbedoPath) : GUID::Null();
            const GUID nrmId = registry ? registry->GetAssetGUID(set.NormalPath) : GUID::Null();
            const GUID rghId = registry ? registry->GetAssetGUID(set.RoughnessPath) : GUID::Null();
            const std::string json = MakePbrMaterialJson(
                label, r, g, b, roughness, 0.0f,
                set.AlbedoPath.filename().string(), albId,
                set.NormalPath.filename().string(), nrmId,
                set.RoughnessPath.filename().string(), rghId);
            if (WriteTextFile(path, json))
            {
                out.WrittenFiles.push_back(path);
                newMats.push_back(path);
            }
        }
        return path;
    };

    const auto roadMat = writeMatIfMissing("default_road.material", "City Default Road", 1.0f, 1.0f, 1.0f, 0.85f, texSets.Road);
    const auto bldgMat = writeMatIfMissing("default_building.material", "City Default Building", 1.0f, 1.0f, 1.0f, 0.84f, texSets.Building);
    const auto commMat = writeMatIfMissing("default_commercial.material", "City Default Commercial", 1.0f, 1.0f, 1.0f, 0.72f, texSets.Commercial);
    const auto roofMat = writeMatIfMissing("default_roof.material", "City Default Roof", 1.0f, 1.0f, 1.0f, 0.82f, texSets.Roof);
    const auto walkMat = writeMatIfMissing("default_sidewalk.material", "City Default Sidewalk", 1.0f, 1.0f, 1.0f, 0.85f, texSets.Sidewalk);
    const auto grassMat = writeMatIfMissing("default_grass.material", "City Default Grass", 1.0f, 1.0f, 1.0f, 0.90f, texSets.Grass);
    const auto stoneMat = writeMatIfMissing("default_stone.material", "City Default Stone", 1.0f, 1.0f, 1.0f, 0.90f, texSets.Stone);
    const auto barkMat = writeMatIfMissing("default_bark.material", "City Default Bark", 1.0f, 1.0f, 1.0f, 0.88f, texSets.Bark);
    const auto foliageMat = writeMatIfMissing("default_foliage.material", "City Default Foliage", 1.0f, 1.0f, 1.0f, 0.86f, texSets.Foliage);
    const auto leavesMat = writeMatIfMissing("default_leaves.material", "City Default Leaves", 1.0f, 1.0f, 1.0f, 0.88f, texSets.Leaves);

    if (registerAssets && !newMats.empty())
        registerAssets(newMats);

    if (refreshDefaults)
        WriteTextFile(stampPath, "2\n");

    out.RoadMaterial = ResolveOrDeriveGuid(registry, roadMat);
    out.BuildingMaterial = ResolveOrDeriveGuid(registry, bldgMat);
    out.CommercialMaterial = ResolveOrDeriveGuid(registry, commMat);
    out.RoofMaterial = ResolveOrDeriveGuid(registry, roofMat);
    out.SidewalkMaterial = ResolveOrDeriveGuid(registry, walkMat);
    out.GrassMaterial = ResolveOrDeriveGuid(registry, grassMat);
    out.StoneMaterial = ResolveOrDeriveGuid(registry, stoneMat);
    out.BarkMaterial = ResolveOrDeriveGuid(registry, barkMat);
    out.FoliageMaterial = ResolveOrDeriveGuid(registry, foliageMat);
    out.LeavesMaterial = ResolveOrDeriveGuid(registry, leavesMat);
    out.TreeProp = ResolveOrDeriveGuid(registry, treeObj);
    out.StoneProp = ResolveOrDeriveGuid(registry, stoneObj);
    out.LeafLitterProp = ResolveOrDeriveGuid(registry, leavesObj);
    out.GrassProp = ResolveOrDeriveGuid(registry, grassObj);
    out.HouseProp = ResolveOrDeriveGuid(registry, houseObj);
    return out;
}

CitySceneSpawnReport SpawnCityInWorld(
    ECS::World& world,
    const CitySettings& rawSettings,
    const CitySceneOverrides& rawOverrides,
    const std::filesystem::path& outputAssetDir,
    const RegisterAssetsFn& registerAssets,
    AssetRegistry* registry,
    const Components::Transform& rootTransform,
    const TerrainQuery& terrain,
    ECS::EntityHandle existingRoot)
{
    CitySettings settings = rawSettings;
    settings.Sanitize();
    CitySceneOverrides overrides = rawOverrides;
    overrides.Sanitize();

    CitySceneSpawnReport report{};
    if (settings.RaceCircuit && settings.Track.Count)
    {
        const auto error = CheckTrack(EditableTrack(settings), settings);
        if (!error.empty())
        {
            report.Summary = error;
            return report;
        }
    }
    const bool scene = settings.RaceCircuit && settings.Terrain == TrackTerrain::Scene && !terrain;
    const bool graded = settings.RaceCircuit &&
        (terrain || settings.Terrain != TrackTerrain::Flat || settings.BankDegrees > 0);
    TerrainQuery heights = terrain;
    bool missing = false;

    if (scene)
    {
        const auto origin = rootTransform.GetPosition();
        const auto source = TerrainECS::FindSurfaceHeightTerrain(world, origin);
        const auto query = TerrainECS::SurfaceHeightQueryOf(source);
        if (!query.IsValid() || query.IsSpherical() || !SplineECS::SplineService::TryGet())
        {
            report.Summary = "Place the course origin on a loaded planar terrain or choose Hills.";
            return report;
        }
        const auto rotation = rootTransform.GetRotation();
        if ((rootTransform.GetScale() - Mathematics::Vector3(1, 1, 1)).Length() > 0.001f ||
            rotation.Rotate({0, 1, 0}).y < 0.99999f)
        {
            report.Summary = "Use an upright, unscaled course root for terrain grading.";
            return report;
        }
        RoadGraph layout;
        AddRaceCircuit(layout, settings);
        float radius = 0.0f;
        for (const auto& node : layout.Nodes)
            radius = std::max({radius, std::abs(node.Position.x), std::abs(node.Position.y)});
        // Leave enough margin for shoulder falloff and scenery. Bound the snapshot even
        // for very large sketches. It belongs to the undo command, never the scene.
        radius = std::ceil((radius + 80.0f) / 64) * 64;
        const auto forward = rotation.Rotate({0, 0, 1});
        auto previous = overrides.OriginalTerrain;
        if (previous && (previous->Terrain != source.Entity || previous->Origin != origin ||
                         (previous->Forward - forward).Length() > 0.00001f))
            previous.reset();
        if (previous && previous->Radius >= radius)
            report.OriginalTerrain = previous;
        else
        {
            auto snapshot = std::make_shared<CourseTerrainSnapshot>();
            snapshot->Terrain = source.Entity;
            snapshot->Origin = origin;
            snapshot->Forward = forward;
            snapshot->Radius = radius;
            const auto cells = static_cast<uint32>(std::min(1024.0f, radius));
            snapshot->Field.Resize(cells + 1, cells + 1);
            for (uint32 z = 0; z <= cells; ++z)
            {
                for (uint32 x = 0; x <= cells; ++x)
                {
                    const Mathematics::Vector2 p(x * (2 * radius / cells) - radius, z * (2 * radius / cells) - radius);
                    float y = previous ? previous->Height(p) : std::numeric_limits<float>::quiet_NaN();
                    if (!std::isfinite(y))
                    {
                        TerrainECS::SurfaceHeightSample sample{};
                        if (query.SampleHeight(origin + rotation.Rotate({p.x, 0, p.y}),
                                               TerrainECS::SurfaceHeightPolicy::RequireFinest, sample))
                            y = static_cast<float>(sample.Height - origin.Y);
                    }
                    snapshot->Field.SetSample(x, z, y);
                }
            }
            report.OriginalTerrain = snapshot;
        }
        heights = [&, snapshot = report.OriginalTerrain](Mathematics::Vector2 p) {
            const float height = snapshot->Height(p);
            if (!std::isfinite(height))
            {
                missing = true;
                return TerrainSample{};
            }
            return TerrainSample{height, 0};
        };
    }
    const CityGenerationResult result = GenerateCityPipeline(settings, heights);
    if (missing)
    {
        report.Summary = "Course outside loaded terrain. Reduce Course Size or load the full area.";
        return report;
    }
    const CourseSurface course(result.Roads, settings);
    const float district = course.District;
    const float baseY = (!graded && !terrain) ? (district + kGroundClearance) : district;
    auto pavementHeight = [&](Mathematics::Vector2 p) { return course.Pavement(p); };
    auto groundHeight = [&](Mathematics::Vector2 p) {
        if (!graded)
            return 0.0f;
        const float y = heights ? heights(p).Height : settings.Terrain == TrackTerrain::Hills ? RidgeHeight(p) : 0.0f;
        return course.Ground(p, y);
    };

    std::string seedPrefix = "city_" + std::to_string(settings.Seed);
    if (settings.RaceCircuit && (settings.Track.Count || graded))
    {
        // Keep earlier meshes intact when two sketches share a preset and seed.
        auto hash = Hashing::Fnv1a64Value(Hashing::kFnv1a64OffsetBasis, settings.Plan);
        for (const auto& road : result.Roads.Segments)
        {
            if (!road.Circuit)
                continue;
            const auto& point = result.Roads.Nodes[road.StartNode].Position;
            hash = Hashing::Fnv1a64Value(hash, point.x);
            hash = Hashing::Fnv1a64Value(hash, point.y);
            if (graded)
            {
                const auto& node = result.Roads.Nodes[road.StartNode];
                hash = Hashing::Fnv1a64Value(hash, node.Elevation);
                hash = Hashing::Fnv1a64Value(hash, node.CrossSlope);
                hash = Hashing::Fnv1a64Value(hash, node.CutDepth);
                hash = Hashing::Fnv1a64Value(hash, road.Tunnel);
            }
        }
        if (graded)
        {
            hash = Hashing::Fnv1a64Value(hash, settings.CutFalloff);
            hash = Hashing::Fnv1a64Value(hash, settings.Terrain);
            hash = Hashing::Fnv1a64Value(hash, settings.Lanes.LaneWidth);
            hash = Hashing::Fnv1a64Value(hash, settings.Lanes.HighwayLanesPerDirection);
        }
        seedPrefix += "_track_" + std::to_string(hash);
    }
    std::error_code ec;
    std::filesystem::create_directories(outputAssetDir, ec);

    // Cache seamless PBR default maps under Defaults/ (skips regenerating existing files).
    const auto defaultsDir = outputAssetDir / "Defaults";
    const CityDefaultAssets defaultAssets = EnsureCityDefaultAssets(defaultsDir, registerAssets, registry);
    report.WrittenFiles.insert(report.WrittenFiles.end(),
                               defaultAssets.WrittenFiles.begin(),
                               defaultAssets.WrittenFiles.end());

    // Register the atlas before serializing its material so the binding uses the project GUID.
    const auto facade = outputAssetDir / "city_facades.png";
    const auto surfacePath = outputAssetDir / (seedPrefix + "_road.png");
    if (!WriteFacadeAtlas(facade) || !WriteRoadSurface(surfacePath, settings.Surface, settings.Wear, settings.Seed))
    {
        report.Summary = "Could not write city textures. Check the generated asset folder.";
        return report;
    }
    const std::vector<std::filesystem::path> coreTexFiles = {facade, surfacePath};
    report.WrittenFiles.push_back(facade);
    report.WrittenFiles.push_back(surfacePath);
    if (registerAssets)
        registerAssets(coreTexFiles);
    const GUID facadeId = registry ? registry->GetAssetGUID(facade) : GUID::Null();
    const GUID surfaceId = registry ? registry->GetAssetGUID(surfacePath) : GUID::Null();
    if (registry && (facadeId.IsNull() || surfaceId.IsNull()))
    {
        report.Summary = "City texture import failed. Check the asset log before generating again.";
        return report;
    }
    auto defaultTexRef = [&](const char* stem, const char* kind, GUID& outId) -> std::string {
        const std::string file = std::string(stem) + "_" + kind + ".png";
        const std::filesystem::path full = defaultsDir / file;
        outId = registry ? registry->GetAssetGUID(full) : GUID::Null();
        return "Defaults/" + file;
    };
    auto makeDefaultMatJson = [&](const std::string& label, float r, float g, float b,
                                  float roughness, float metallic, const char* stem) {
        GUID albId{}, nrmId{}, rghId{};
        const std::string alb = defaultTexRef(stem, "albedo", albId);
        const std::string nrm = defaultTexRef(stem, "normal", nrmId);
        const std::string rgh = defaultTexRef(stem, "roughness", rghId);
        return MakePbrMaterialJson(label, r, g, b, roughness, metallic, alb, albId, nrm, nrmId, rgh, rghId);
    };

    const auto groundMatPath = outputAssetDir / (seedPrefix + "_ground.material");
    if (WriteTextFile(groundMatPath, makeDefaultMatJson("City Ground", 0.78f, 0.86f, 0.72f, 0.92f, 0.0f, "default_grass")))
        report.WrittenFiles.push_back(groundMatPath);
    const auto roadMatPath = outputAssetDir / (seedPrefix + "_road.material");
    const auto commMatPath = outputAssetDir / "city_commercial.material";
    const auto resMatPath = outputAssetDir / "city_residential.material";
    const auto parkMatPath = outputAssetDir / "city_park.material";
    const auto winMatPath = outputAssetDir / "city_windows.material";
    const auto trimMatPath = outputAssetDir / "city_trim.material";
    const float roughness = settings.Surface == RoadSurface::Race ? 0.69f : 0.85f + 0.1f * settings.Wear;
    GUID roadNrmId{}, roadRghId{}, bldgNrmId{}, bldgRghId{};
    const std::string roadNrm = defaultTexRef("default_road", "normal", roadNrmId);
    const std::string roadRgh = defaultTexRef("default_road", "roughness", roadRghId);
    const std::string bldgNrm = defaultTexRef("default_building", "normal", bldgNrmId);
    const std::string bldgRgh = defaultTexRef("default_building", "roughness", bldgRghId);
    if (!WriteTextFile(roadMatPath, MakePbrMaterialJson(kRoadSurfaceNames[static_cast<std::size_t>(settings.Surface)],
                       1.0f, 1.0f, 1.0f, roughness, 0.0f,
                       surfacePath.filename().string(), surfaceId,
                       roadNrm, roadNrmId,
                       roadRgh, roadRghId)))
    {
        report.Summary = "Could not write the road material.";
        return report;
    }
    report.WrittenFiles.push_back(roadMatPath);
    if (WriteTextFile(commMatPath, MakePbrMaterialJson("City Commercial", 0.49f, 0.54f, 0.60f, 0.45f, 0.15f,
                      facade.filename().string(), facadeId,
                      bldgNrm, bldgNrmId,
                      bldgRgh, bldgRghId)))
        report.WrittenFiles.push_back(commMatPath);
    if (WriteTextFile(resMatPath, MakePbrMaterialJson("City Residential", 0.79f, 0.70f, 0.61f, 0.78f, 0.0f,
                      facade.filename().string(), facadeId,
                      bldgNrm, bldgNrmId,
                      bldgRgh, bldgRghId)))
        report.WrittenFiles.push_back(resMatPath);
    if (WriteTextFile(parkMatPath, makeDefaultMatJson("City Park", 0.88f, 0.96f, 0.82f, 0.90f, 0.0f, "default_grass")))
        report.WrittenFiles.push_back(parkMatPath);
    if (WriteTextFile(winMatPath, MakePbrMaterialJson("City Windows", 0.14f, 0.22f, 0.30f, 0.10f, 0.25f)))
        report.WrittenFiles.push_back(winMatPath);
    if (WriteTextFile(trimMatPath, MakePbrMaterialJson("City Trim", 0.20f, 0.22f, 0.25f, 0.55f, 0.15f)))
        report.WrittenFiles.push_back(trimMatPath);

    Trackside verge;
    StreetMesh paving, trunks, trees, markings, curbs, steel, ridges, wheat, houses, roofs;
    StreetMesh shoulders, lining, cover, reflectors, earth;
    if (graded)
    {
        for (auto* mesh : {&paving, &markings, &curbs, &steel})
            mesh->Height = pavementHeight;
        for (auto* mesh : {&trees, &trunks, &verge.Stones, &verge.Grass, &verge.Leaves, &wheat})
            mesh->Height = groundHeight;
    }
    else if (!terrain)
    {
        auto flatHeight = [baseY](Mathematics::Vector2) { return baseY; };
        for (auto* mesh : {&paving, &markings, &curbs, &steel, &trees, &trunks,
                           &houses, &roofs, &verge.Stones, &verge.Grass, &verge.Leaves, &wheat})
            mesh->Height = flatHeight;
    }
    std::vector<std::pair<Mathematics::Vector2, Mathematics::Vector2>> rails;
    Mathematics::Vector3 roadMin{}, roadMax{};
    const auto roadsObjPath = outputAssetDir / (seedPrefix + "_roads.obj");
    if (!result.Roads.Segments.empty())
    {
        std::string roadObj;
        if ((terrain && !settings.RaceCircuit) || (graded && settings.TrackOnly()))
        {
            roadObj = BuildRoadNetworkObj(result.Roads, settings.Lanes, roadMin, roadMax);
            if (graded)
            {
                for (const auto* road : course.Loop)
                {
                    const auto& a = result.Roads.Nodes[road->StartNode];
                    const auto& b = result.Roads.Nodes[road->EndNode];
                    for (float side : {-1.0f, 1.0f})
                    {
                        const auto point = [&](const RoadNode& n, float inset) {
                            const auto p = n.Position + n.CircuitRight * (side * (course.Half - inset));
                            return Mathematics::Vector3(p.x, 0.046f, p.y);
                        };
                        const float l = side > 0 ? 0.38f : 0.2f;
                        const float r = 0.58f - l;
                        markings.Face(point(a, r), point(a, l), point(b, l), point(b, r));
                    }
                }
            }
        }
        else
        {
            StreetMesh surface;
            if (graded)
                surface.Height = pavementHeight;
            else if (!terrain)
                surface.Height = [baseY](Mathematics::Vector2) { return baseY; };
            const float pavement = settings.Circuit == CircuitStyle::Forest ||
                                    settings.Circuit == CircuitStyle::Countryside ? 0.45f : 1.65f;
            if (!BuildPavement(result.Roads, settings.Lanes, surface, &paving, &markings, pavement))
            {
                report.Summary = "Could not mesh the street plan. Adjust spacing or the snap radius.";
                return report;
            }
            roadMin = surface.Min;
            roadMax = surface.Max;
            roadObj = surface.Writer.Finish("CityRoads", "city_road");
            PaintApproaches(result, settings.Lanes, markings, steel);
        }
        if (WriteTextFile(roadsObjPath, roadObj))
        {
            report.WrittenFiles.push_back(roadsObjPath);
            report.RoadSegmentsBuilt = static_cast<int>(result.Roads.Segments.size());
        }
    }

    if (!terrain || graded)
    {
        BuildStreetDetails(result, settings, overrides.ParkPropAsset.IsNull(), paving, trunks, trees);
        if (settings.RaceCircuit)
        {
            BuildCircuitDetails(result, settings, overrides, verge, markings, curbs, steel, trunks, trees, wheat, rails);
            float radius = 0;
            for (const auto& node : result.Roads.Nodes)
                radius = std::max(radius, Length2(node.Position));
            if (graded)
            {
                BuildCourseSections(course, shoulders, lining, cover, reflectors);
                if (!heights)
                    BuildCourseGround(course, earth);
            }
            if (!heights)
                BuildBackdrop(ridges, radius);
        }
        else
        {
            BuildCityScenery(result, settings, overrides, verge, trunks, trees, houses, roofs);
        }
        auto writeDetail = [&](StreetMesh& mesh, const std::string& name, float r, float g, float b,
                               const char* pbrStem = nullptr) {
            if (!mesh.Writer.VertexCount)
                return true;
            mesh.Model = outputAssetDir / (seedPrefix + "_" + name + ".obj");
            mesh.Material = outputAssetDir / (seedPrefix + "_" + name + ".material");
            const std::string matJson = pbrStem
                ? makeDefaultMatJson(name, r, g, b, 0.88f, 0.0f, pbrStem)
                : MakePbrMaterialJson(name, r, g, b, 0.88f, 0.0f);
            if (!WriteTextFile(mesh.Model, mesh.Writer.Finish(name, "city_" + name)) ||
                !WriteTextFile(mesh.Material, matJson))
                return false;
            report.WrittenFiles.push_back(mesh.Model);
            report.WrittenFiles.push_back(mesh.Material);
            return true;
        };
        if (!writeDetail(markings, "markings", 0.92f, 0.92f, 0.86f) ||
            !writeDetail(earth, "landscape", 0.78f, 0.88f, 0.72f, "default_grass") ||
            !writeDetail(cover, "ridge", 0.76f, 0.84f, 0.70f, "default_grass") ||
            !writeDetail(shoulders, "shoulders", 0.32f, 0.32f, 0.3f) ||
            !writeDetail(lining, "tunnels", 0.46f, 0.46f, 0.43f) ||
            !writeDetail(reflectors, "reflectors", 1.0f, 0.79f, 0.33f) ||
            !writeDetail(curbs, "curbs", 0.92f, 0.07f, 0.025f) ||
            !writeDetail(ridges, "foothills", 0.14f, 0.23f, 0.21f) ||
            !writeDetail(steel, "steel", 0.12f, 0.15f, 0.18f) ||
            !writeDetail(paving, "sidewalks", 1.0f, 1.0f, 1.0f, "default_sidewalk") ||
            !writeDetail(trunks, "trunks", 1.0f, 1.0f, 1.0f, "default_bark") ||
            !writeDetail(verge.Stones, "stones", 1.0f, 1.0f, 1.0f, "default_stone") ||
            !writeDetail(verge.Leaves, "leaves", 1.0f, 1.0f, 1.0f, "default_leaves") ||
            !writeDetail(verge.Grass, "grass", 0.92f, 0.96f, 0.88f, "default_grass") ||
            !writeDetail(wheat, "harvest", 0.8f, 0.55f, 0.16f) ||
            !writeDetail(houses, "houses", 1.0f, 1.0f, 1.0f, "default_building") ||
            !writeDetail(roofs, "roofs", 1.0f, 1.0f, 1.0f, "default_roof") ||
            !writeDetail(trees, "trees", settings.Circuit == CircuitStyle::Forest ? 0.78f : 1.0f, 1.0f, 0.90f, "default_foliage"))
        {
            report.Summary = "Could not write streetscape assets.";
            return report;
        }
    }

    // 2. Map lot ids for building pivot and frontage yaw.
    std::unordered_map<std::uint32_t, const BuildingLot*> lotMap;
    lotMap.reserve(result.BlocksAndLots.Lots.size());
    for (const BuildingLot& lot : result.BlocksAndLots.Lots)
        lotMap.emplace(lot.Id, &lot);

    struct PendingBuilding
    {
        const GeneratedBuilding* Building = nullptr;
        Mathematics::Vector2 PivotXZ{};
        float YawRad = 0.0f;
        bool Replaced = false;
        GUID ReplacementAsset{};
        std::filesystem::path ObjPath;
        Components::LocalBounds Bounds{};
    };
    std::vector<PendingBuilding> pendingBuildings;
    const std::size_t buildingLimit = std::min<std::size_t>(result.Buildings.size(), static_cast<std::size_t>(overrides.MaxBuildings));
    pendingBuildings.reserve(buildingLimit);

    StreetMesh buildingRoofs, buildingWindows, buildingTrim;
    const bool useAtlas = overrides.BuildingMaterialAsset.IsNull();
    for (std::size_t i = 0; i < buildingLimit; ++i)
    {
        const GeneratedBuilding& building = result.Buildings[i];
        PendingBuilding pb{};
        pb.Building = &building;
        if (const auto lotIt = lotMap.find(building.LotId); lotIt != lotMap.end())
        {
            pb.PivotXZ = lotIt->second->Footprint.Center;
            pb.YawRad = lotIt->second->FrontageAngleRadians;
        }
        else if (!building.Mesh.Positions.empty())
        {
            Mathematics::Vector3 sum(0.0f, 0.0f, 0.0f);
            for (const auto& p : building.Mesh.Positions)
                sum = sum + p;
            sum = sum / static_cast<float>(building.Mesh.Positions.size());
            pb.PivotXZ = Mathematics::Vector2(sum.x, sum.z);
        }

        const GUID overrideAsset = (building.Zone == ZoneType::Commercial)
                                       ? overrides.CommercialBuildingAsset
                                       : overrides.ResidentialBuildingAsset;
        if (!overrideAsset.IsNull())
        {
            pb.Replaced = true;
            pb.ReplacementAsset = overrideAsset;
            pb.Bounds.Box.halfExtents = Mathematics::Vector3(4.0f, building.TotalHeight * 0.5f, 4.0f);
            pb.Bounds.Box.center = Mathematics::Vector3(0.0f, building.TotalHeight * 0.5f, 0.0f);
        }
        else
        {
            Mathematics::Vector3 bMin{}, bMax{};
            pb.ObjPath = outputAssetDir / (seedPrefix + "_bldg_" + std::to_string(building.Id) + ".obj");
            if (!building.Mesh.IsValid() ||
                !WriteTextFile(pb.ObjPath,
                               BuildBuildingObj(building, pb.PivotXZ, bMin, bMax,
                                                useAtlas, /*includeRoof=*/false, /*includeOpenings=*/useAtlas)))
                continue;
            report.WrittenFiles.push_back(pb.ObjPath);
            pb.Bounds = MakeBounds(bMin, bMax);

            AppendBuildingTrianglesByTag(buildingRoofs, building, baseY,
                                         [](MeshPartTag tag) { return tag == MeshPartTag::Roof; });
            if (!useAtlas)
            {
                AppendBuildingTrianglesByTag(buildingWindows, building, baseY,
                                             [](MeshPartTag tag) { return tag == MeshPartTag::Window; });
                AppendBuildingTrianglesByTag(buildingTrim, building, baseY,
                                             [](MeshPartTag tag) {
                                                 return tag == MeshPartTag::Reveal ||
                                                        tag == MeshPartTag::Mullion ||
                                                        tag == MeshPartTag::Door;
                                             });
            }
        }
        pendingBuildings.push_back(std::move(pb));
    }

    auto writeBatchedPart = [&](StreetMesh& mesh, const std::string& suffix, const char* objName) {
        if (!mesh.Writer.VertexCount)
            return;
        mesh.Model = outputAssetDir / (seedPrefix + "_" + suffix + ".obj");
        if (WriteTextFile(mesh.Model, mesh.Writer.Finish(objName, objName)))
            report.WrittenFiles.push_back(mesh.Model);
    };
    writeBatchedPart(buildingRoofs, "building_roofs", "BuildingRoofs");
    writeBatchedPart(buildingWindows, "building_windows", "BuildingWindows");
    writeBatchedPart(buildingTrim, "building_trim", "BuildingTrim");

    if (registerAssets && !report.WrittenFiles.empty())
        registerAssets(report.WrittenFiles);

    // Simplifying the narrow window reveals can collapse the wall across an opening.
    // Preserve explicit import choices when regenerating a building.
    if (registry)
    {
        for (const auto& building : pendingBuildings)
        {
            if (building.Replaced || !LodAssetSettings::Load(*registry, building.ObjPath).UseGlobal)
                continue;
            registry->SetMetaValue(building.ObjPath, LodAssetSettings::kGenerateKey, "0");
            registry->SetMetaValue(building.ObjPath, LodAssetSettings::kUseGlobalKey, "0");
        }
    }

    const GUID roadMatGuid = !overrides.RoadMaterialAsset.IsNull()
                                 ? overrides.RoadMaterialAsset
                                 : ResolveOrDeriveGuid(registry, roadMatPath);
    const GUID commMatGuid = !overrides.BuildingMaterialAsset.IsNull()
                                 ? overrides.BuildingMaterialAsset
                                 : ResolveOrDeriveGuid(registry, commMatPath);
    const GUID resMatGuid = !overrides.BuildingMaterialAsset.IsNull()
                                ? overrides.BuildingMaterialAsset
                                : ResolveOrDeriveGuid(registry, resMatPath);
    const GUID parkMatGuid = ResolveOrDeriveGuid(registry, parkMatPath);

    report.RoadMaterialUsed = roadMatGuid;
    report.CommercialMaterialUsed = commMatGuid;
    report.BuildingMaterialUsed = resMatGuid;

    // 3. Create or update scene hierarchy.
    if (existingRoot.IsValid() && world.IsValid(existingRoot))
    {
        std::vector<ECS::EntityHandle> oldChildren;
        Components::ChildrenOf(world, existingRoot, oldChildren);
        for (const ECS::EntityHandle child : oldChildren)
            Components::DestroySubtree(world, child);
        report.RootEntity = existingRoot;
    }
    else
    {
        report.RootEntity = CreateGroupEntity(world, {}, "Procgen City", 0, rootTransform);
    }
    const ECS::EntityHandle roadsGroup = CreateGroupEntity(world, report.RootEntity, "Roads", 0);
    const ECS::EntityHandle buildingsGroup = CreateGroupEntity(world, report.RootEntity, "Buildings", 1);
    const ECS::EntityHandle parksGroup = CreateGroupEntity(world, report.RootEntity, "Parks", 2);

    if (report.RoadSegmentsBuilt > 0)
    {
        if (graded)
        {
            AddCourseColliders(world, roadsGroup, course);
            if (scene)
                AddCourseCut(world, roadsGroup, course);
        }
        if (!terrain && (!graded || !settings.TrackOnly()))
        {
            // One continuous static deck avoids wheel impacts at ribbon boundaries.
            const float size = graded ? settings.Roads.WorldRadius * 1.5f : 2.0f * (std::max({std::abs(roadMin.x), std::abs(roadMin.z),
                                                  std::abs(roadMax.x), std::abs(roadMax.z)}) + 95.0f);
            const auto deck = Components::Transform::FromTRS(
                Mathematics::WorldPosition::FromVector3({0.0f, baseY - 0.5f, 0.0f}),
                Mathematics::Quaternion::Identity(), {size, 1.0f, size});
            const auto ground = SpawnModelOrPrefab(world, registry, roadsGroup, "Driving Surface", 1,
                Engine::Renderer::PrimitiveGenerator::CubeGuid(), ResolveOrDeriveGuid(registry, groundMatPath),
                deck, MakeBounds({-0.5f, -0.5f, -0.5f}, {0.5f, 0.5f, 0.5f}));
            // Use dry asphalt grip across the continuous circuit deck, including junctions.
            Physics::PhysicsMaterial surface{};
            if (settings.RaceCircuit)
                surface.friction = 1.0f;
            AddStaticBox(world, ground, {0.5f, 0.5f, 0.5f}, surface);
        }
        const GUID roadMeshGuid = ResolveOrDeriveGuid(registry, roadsObjPath);
        Components::Transform xf{};
        SpawnModelOrPrefab(world, registry, roadsGroup, "City_Roads", 0, roadMeshGuid, roadMatGuid,
                           xf, MakeBounds(roadMin, roadMax));
    }

    auto spawnDetail = [&](const StreetMesh& mesh, const char* label, ECS::EntityHandle parent, int order) {
        if (!mesh.Model.empty())
            SpawnModelOrPrefab(world, registry, parent, label, order, ResolveOrDeriveGuid(registry, mesh.Model),
                               ResolveOrDeriveGuid(registry, mesh.Material), {}, MakeBounds(mesh.Min, mesh.Max));
    };
    spawnDetail(earth, "Graded landscape", parksGroup, -3);
    spawnDetail(cover, "Tunnel cover", roadsGroup, 10);
    spawnDetail(lining, "Tunnel portals and lining", roadsGroup, 11);
    spawnDetail(shoulders, "Road shoulders", roadsGroup, 12);
    spawnDetail(reflectors, "Tunnel reflectors", roadsGroup, 13);
    spawnDetail(markings, "Road markings", roadsGroup, 3);
    spawnDetail(curbs, "Circuit curbs", roadsGroup, 4);
    spawnDetail(ridges, "Foothills", parksGroup, -1);
    spawnDetail(steel, "Rails and streetlights", roadsGroup, 5);
    spawnDetail(paving, "Sidewalks and paths", roadsGroup, 2);
    spawnDetail(trunks, "Tree trunks", parksGroup, 0);
    spawnDetail(wheat, "Harvest fields", parksGroup, -2);
    spawnDetail(trees, "Tree canopies", parksGroup, 1);
    spawnDetail(houses, "Starter houses", parksGroup, 2);
    spawnDetail(roofs, "Starter house roofs", parksGroup, 3);

    const bool hasAnyScenery =
        !verge.Stones.Model.empty() || !verge.Leaves.Model.empty() || !verge.Grass.Model.empty() ||
        std::any_of(verge.Replacements.begin(), verge.Replacements.end(),
                    [](const auto& list) { return !list.empty(); });
    if (settings.RaceCircuit || hasAnyScenery)
    {
        const auto group = CreateGroupEntity(world, report.RootEntity,
                                             settings.RaceCircuit ? "Trackside" : "Scenery", 3);
        spawnDetail(verge.Stones, "Stones", group, 0);
        spawnDetail(verge.Leaves, "Leaf litter", group, 1);
        spawnDetail(verge.Grass, "Grass", group, 2);
        constexpr const char* kNames[] = {"Trees", "Stones", "Leaf litter", "Grass"};
        for (std::size_t i = 0; i < kVergeLayers; ++i)
        {
            if (verge.Replacements[i].empty())
                continue;
            const auto layer = CreateGroupEntity(world, group, kNames[i], static_cast<int>(i + 3));
            int order = 0;
            for (const auto& item : verge.Replacements[i])
            {
                const auto xf = Components::Transform::FromTRS(
                    Mathematics::WorldPosition::FromVector3({item.Position.x, graded ? groundHeight(item.Position) : baseY, item.Position.y}),
                    Mathematics::Quaternion::FromAxisAngle({0, 1, 0}, item.Yaw),
                    {item.Scale, item.Scale, item.Scale});
                SpawnModelOrPrefab(world, registry, layer, kNames[i], order++, overrides.VergeAssets[i],
                                   DefaultPropMaterial(overrides.VergeAssets[i], defaultAssets), xf,
                                   MakeBounds({-0.5f, 0, -0.5f}, {0.5f, 1, 0.5f}));
            }
        }
    }

    if (!rails.empty())
    {
        const auto barriers = CreateGroupEntity(world, roadsGroup, "Safety barrier collision", 6);
        int order = 0;
        for (const auto& [a, b] : rails)
        {
            const auto delta = b - a;
            const auto mid = (a + b) * 0.5f;
            const float ay = graded ? pavementHeight(a) : 0;
            const float by = graded ? pavementHeight(b) : 0;
            const auto rotation = Mathematics::Quaternion::FromAxisAngle({0, 1, 0}, std::atan2(delta.x, delta.y)) *
                                  Mathematics::Quaternion::FromAxisAngle({1, 0, 0}, -std::atan2(by - ay, Length2(delta)));
            const auto transform = Components::Transform::FromTRS(
                Mathematics::WorldPosition::FromVector3({mid.x, 0.43f + (ay + by) * 0.5f, mid.y}),
                rotation, {1, 1, 1});
            AddStaticBox(world, CreateGroupEntity(world, barriers, "Guardrail", order++, transform),
                         {0.09f, 0.43f, std::hypot(Length2(delta), by - ay) * 0.5f + 0.02f});
        }
    }

    int32_t buildingOrder = 0;
    for (const PendingBuilding& pb : pendingBuildings)
    {
        const std::string zoneName = std::string(ZoneTypeLabel(pb.Building->Zone));
        const std::string label = "Building_" + zoneName + "_" + std::to_string(pb.Building->Id);
        const auto pos = Mathematics::WorldPosition::FromVector3(
            Mathematics::Vector3(pb.PivotXZ.x, baseY, pb.PivotXZ.y));
        if (pb.Replaced)
        {
            const Components::Transform xf = Components::Transform::FromTRS(
                pos,
                Mathematics::Quaternion::FromAxisAngle(Mathematics::Vector3(0.0f, 1.0f, 0.0f), pb.YawRad),
                Mathematics::Vector3(overrides.ReplacementScale, overrides.ReplacementScale, overrides.ReplacementScale));
            SpawnModelOrPrefab(world, registry, buildingsGroup, label, buildingOrder++,
                               pb.ReplacementAsset, overrides.BuildingMaterialAsset, xf, pb.Bounds);
            ++report.ReplacedBuildingsSpawned;
        }
        else
        {
            const Components::Transform xf = Components::Transform::FromTRS(
                pos, Mathematics::Quaternion::Identity(), Mathematics::Vector3(1.0f, 1.0f, 1.0f));
            const GUID meshGuid = ResolveOrDeriveGuid(registry, pb.ObjPath);
            const GUID matGuid = (pb.Building->Zone == ZoneType::Commercial) ? commMatGuid : resMatGuid;
            const auto entity = SpawnModelOrPrefab(world, registry, buildingsGroup, label, buildingOrder++,
                                                   meshGuid, matGuid, xf, pb.Bounds);
            const auto& footprint = pb.Building->Floors.front().Footprint;
            const float halfHeight = pb.Building->TotalHeight * 0.5f;
            const auto box = Components::Transform::FromTRS(
                Mathematics::WorldPosition::FromVector3({0.0f, halfHeight, 0.0f}),
                Mathematics::Quaternion::FromAxisAngle({0.0f, 1.0f, 0.0f}, -pb.YawRad), {1.0f, 1.0f, 1.0f});
            AddStaticBox(world, CreateGroupEntity(world, entity, "Building Collision", 0, box),
                         {footprint.HalfWidth, halfHeight, footprint.HalfDepth});
        }
        ++report.BuildingsSpawned;
    }

    if (!buildingRoofs.Model.empty())
        SpawnModelOrPrefab(world, registry, buildingsGroup, "Building roofs", buildingOrder++,
                           ResolveOrDeriveGuid(registry, buildingRoofs.Model),
                           defaultAssets.RoofMaterial, {}, MakeBounds(buildingRoofs.Min, buildingRoofs.Max));
    if (!buildingWindows.Model.empty())
        SpawnModelOrPrefab(world, registry, buildingsGroup, "Building windows", buildingOrder++,
                           ResolveOrDeriveGuid(registry, buildingWindows.Model),
                           ResolveOrDeriveGuid(registry, winMatPath), {}, MakeBounds(buildingWindows.Min, buildingWindows.Max));
    if (!buildingTrim.Model.empty())
        SpawnModelOrPrefab(world, registry, buildingsGroup, "Building trim", buildingOrder++,
                           ResolveOrDeriveGuid(registry, buildingTrim.Model),
                           ResolveOrDeriveGuid(registry, trimMatPath), {}, MakeBounds(buildingTrim.Min, buildingTrim.Max));

    int32_t parkOrder = 2;
    for (const CityBlock& block : result.BlocksAndLots.Blocks)
    {
        if (block.Zone != ZoneType::Park || block.InsetBoundary.empty())
            continue;
        const float size = ParkSize(block);
        if (size < 0.5f)
            continue;
        const Components::Transform parkXf = Components::Transform::FromTRS(
            Mathematics::WorldPosition::FromVector3(
                Mathematics::Vector3(block.Centroid.x, baseY + kParkHeight * 0.5f, block.Centroid.y)),
            Mathematics::Quaternion::Identity(),
            Mathematics::Vector3(size, kParkHeight, size));
        Components::LocalBounds unitBounds{};
        unitBounds.Box.halfExtents = Mathematics::Vector3(0.5f, 0.5f, 0.5f);
        SpawnModelOrPrefab(world, registry, parksGroup,
                           "Park_" + std::to_string(block.Id), parkOrder++,
                           Engine::Renderer::PrimitiveGenerator::CubeGuid(), parkMatGuid,
                           parkXf, unitBounds);

        if (!overrides.ParkPropAsset.IsNull())
        {
            const Components::Transform propXf = Components::Transform::FromTRS(
                Mathematics::WorldPosition::FromVector3(
                    Mathematics::Vector3(block.Centroid.x, baseY + kParkHeight, block.Centroid.y)),
                Mathematics::Quaternion::Identity(),
                Mathematics::Vector3(overrides.ReplacementScale, overrides.ReplacementScale, overrides.ReplacementScale));
            SpawnModelOrPrefab(world, registry, parksGroup,
                               "ParkProp_" + std::to_string(block.Id), parkOrder++,
                               overrides.ParkPropAsset,
                               DefaultPropMaterial(overrides.ParkPropAsset, defaultAssets),
                               propXf, unitBounds);
        }
        ++report.ParksSpawned;
    }

    if (graded)
    {
        const auto spans = std::count_if(course.Loop.begin(), course.Loop.end(), [](const auto* road) { return road->Tunnel; });
        report.Summary = spans ? "Created a graded circuit with tunnels." : "Created a graded circuit.";
    }
    else if (settings.TrackOnly())
        report.Summary = "Created a closed course with a timing gantry, markers and safety barriers.";
    else
        report.Summary = "Created city: " + std::to_string(report.RoadSegmentsBuilt) + " roads, " +
                     std::to_string(report.BuildingsSpawned) + " buildings (" +
                     std::to_string(report.ReplacedBuildingsSpawned) + " replaced), " +
                     std::to_string(report.ParksSpawned) + " parks.";
    return report;
}

} // namespace GameEngine::ProcgenCities
