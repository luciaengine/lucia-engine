#include "ProcgenCitiesSceneBuilder.h"

#include "CityTextures.h"
#include "AssetCore/AssetTypes.h"
#include "Assets/AssetRegistry.h"
#include "Assets/MaterialAsset.h"
#include "Assets/LodAssetSettings.h"
#include "Components/Hierarchy.h"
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
                                const std::string& texture = {}, const GUID& textureId = {})
{
    MaterialDocument doc = MaterialDocument::CreateDefaultPBR(name);
    doc.properties["baseColor"] = std::vector<float>{r, g, b, 1.0f};
    doc.properties["roughness"] = roughness;
    doc.properties["metallic"] = metallic;
    if (!texture.empty())
    {
        doc.texturePaths["albedoMap"] = texture;
        doc.textures["albedoMap"] = textureId.IsNull() ? texture : textureId.ToString();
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

    void Face(Mathematics::Vector3 a, Mathematics::Vector3 b, Mathematics::Vector3 c, Mathematics::Vector3 d)
    {
        for (const auto& point : {a, b, c, d})
            ExpandBounds(Min, Max, point);
        const auto normal = Mathematics::Vector3::Cross(b - a, c - a).NormalizeOr({0, 1, 0});
        Writer.AddQuad(a, b, c, d, normal, 0, 0, 1, 1);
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
            ExpandBounds(mesh.Min, mesh.Max, {v.x, elevation, v.y});
            writer.Vertices << "v " << v.x << " " << elevation << " " << v.y << "\n";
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
    // Layers beyond the run-off give low cameras a horizon even on a flat standalone deck.
    constexpr int kSectors = 128;
    auto vertex = [radius](int index, int ring) {
        const float angle = (index % kSectors) * (2.0f * std::numbers::pi_v<float> / kSectors);
        const float phase = angle * 5 + ring * 0.7f;
        const float ridge = 0.56f + 0.21f * std::sin(phase) + 0.11f * std::cos(angle * 13 + ring) +
                            0.07f * std::sin(29 * angle + ring);
        const float distance = radius + 64.0f + ring * 24.0f + ridge * 14.0f;
        const float height = ring == 0 ? -0.5f : ridge * (ring == 3 ? 33.0f : ring * 17.0f);
        return Mathematics::Vector3(std::cos(angle) * distance, height, std::sin(angle) * distance);
    };
    for (int ring = 0; ring < 6; ++ring)
    {
        for (int i = 0; i < kSectors; ++i)
            ridges.Face(vertex(i, ring), vertex(i + 1, ring), vertex(i + 1, ring + 1), vertex(i, ring + 1));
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

            if (settings.Circuit == CircuitStyle::RaceTrack && side > 0.0f && index >= 14 && index < 43)
            {
                auto section = [&](StreetMesh& mesh, float d1, float y1, float d2, float y2) {
                    const auto p = lift(outerA + a.CircuitRight * d1, y1);
                    const auto q = lift(outerB + b.CircuitRight * d1, y1);
                    const auto r = lift(outerB + b.CircuitRight * d2, y2);
                    const auto s = lift(outerA + a.CircuitRight * d2, y2);
                    mesh.Face(p, q, r, s);
                    mesh.Face(s, r, q, p);
                };
                section(steel, 6, 0, 6, 1.4f);
                for (int step = 0; step < 10; ++step)
                {
                    const float height = 1.4f + step * 0.46f;
                    auto& seats = index % 7 == 0 ? steel : ((index / 7 + step / 3) % 2 == 0 ? red : white);
                    section(seats, 6 + step, height, 7 + step, height);
                    section(seats, 7 + step, height, 7 + step, height + 0.46f);
                }
                section(steel, 16, 0, 16, 6);
                if (index % 2 == 0)
                    steel.Ring(outerA + a.CircuitRight * 15, 5.4f, 9.0f, 0.14f, 0.14f);
                section(steel, 5, 10, 17, 8.6f);
                section(red, 5, 9.55f, 5, 10);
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
        if (index == 32)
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
                                               [](const RoadNode& node) { return node.Elevation == 0.0f; }))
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
        const Mathematics::Vector3 aL(start.x - startRight.x * halfW, a.Elevation + lift, start.y - startRight.y * halfW);
        const Mathematics::Vector3 aR(start.x + startRight.x * halfW, a.Elevation + lift, start.y + startRight.y * halfW);
        const Mathematics::Vector3 bR(end.x + endRight.x * halfW, b.Elevation + lift, end.y + endRight.y * halfW);
        const Mathematics::Vector3 bL(end.x - endRight.x * halfW, b.Elevation + lift, end.y - endRight.y * halfW);

        ExpandBounds(outMin, outMax, aL);
        ExpandBounds(outMin, outMax, aR);
        ExpandBounds(outMin, outMax, bR);
        ExpandBounds(outMin, outMax, bL);

        writer.AddQuad(aR, aL, bL, bR, Mathematics::Vector3(0.0f, 1.0f, 0.0f),
                       0.0f, 0.0f, 1.0f, std::max(1.0f, std::round(length / 6.0f)));
    }

    return writer.Finish("CityRoads", "city_road");
}

std::string BuildBuildingObj(
    const GeneratedBuilding& building,
    const Mathematics::Vector2& pivotXZ,
    Mathematics::Vector3& outMin,
    Mathematics::Vector3& outMax,
    bool useAtlas)
{
    outMin = Mathematics::Vector3(std::numeric_limits<float>::max(),
                                  std::numeric_limits<float>::max(),
                                  std::numeric_limits<float>::max());
    outMax = Mathematics::Vector3(std::numeric_limits<float>::lowest(),
                                  std::numeric_limits<float>::lowest(),
                                  std::numeric_limits<float>::lowest());

    std::ostringstream ss;
    ss << std::fixed << std::setprecision(4);
    ss << "o Building_" << building.Id << "\n";
    ss << "usemtl building\n";

    for (const Mathematics::Vector3& pos : building.Mesh.Positions)
    {
        const Mathematics::Vector3 local(pos.x - pivotXZ.x, pos.y, pos.z - pivotXZ.y);
        ExpandBounds(outMin, outMax, local);
        ss << "v " << local.x << " " << local.y << " " << local.z << "\n";
    }
    // Each facade quad is two independent triangles in bottom-left, top-left, top-right order.
    static constexpr int kU[] = {0, 0, 1, 0, 1, 1};
    static constexpr int kV[] = {1, 0, 0, 1, 0, 1};
    for (std::size_t i = 0; i < building.Mesh.Positions.size(); ++i)
    {
        if (!useAtlas)
        {
            const auto& p = building.Mesh.Positions[i];
            ss << "vt " << (p.x - pivotXZ.x) * 0.2f << " " << 1.0f - p.y * 0.2f << "\n";
            continue;
        }
        int tile = 0;
        switch (building.Mesh.TriangleTags[i / 3])
        {
        case MeshPartTag::Reveal: tile = 1; break;
        case MeshPartTag::Mullion: tile = 2; break;
        case MeshPartTag::Door: tile = 3; break;
        case MeshPartTag::Window: tile = 4 + static_cast<int>((building.Id + i / 6) % 4); break;
        default: break;
        }
        if (tile == 0)
        {
            const auto finish = building.Mesh.TriangleTags[i / 3] == MeshPartTag::Roof ? 0u : building.Id % 4;
            ss << "vt " << (finish % 2 + 0.5f) / 8.0f << " " << (finish / 2 + 0.5f) / 4.0f << "\n";
            continue;
        }
        const float u = (tile % 4 + 0.05f + 0.9f * kU[i % 6]) / 4.0f;
        const float v = (tile / 4 + 0.05f + 0.9f * kV[i % 6]) / 2.0f;
        ss << "vt " << u << " " << v << "\n";
    }
    for (const Mathematics::Vector3& n : building.Mesh.Normals)
    {
        ss << "vn " << n.x << " " << n.y << " " << n.z << "\n";
    }
    for (std::size_t i = 0; i + 2 < building.Mesh.Indices.size(); i += 3)
    {
        const std::uint32_t a = building.Mesh.Indices[i] + 1u;
        const std::uint32_t b = building.Mesh.Indices[i + 1] + 1u;
        const std::uint32_t c = building.Mesh.Indices[i + 2] + 1u;
        ss << "f " << a << "/" << a << "/" << a << " "
           << b << "/" << b << "/" << b << " "
           << c << "/" << c << "/" << c << "\n";
    }
    return ss.str();
}

CitySceneSpawnReport SpawnCityInWorld(
    ECS::World& world,
    const CitySettings& rawSettings,
    const CitySceneOverrides& rawOverrides,
    const std::filesystem::path& outputAssetDir,
    const RegisterAssetsFn& registerAssets,
    AssetRegistry* registry,
    const Components::Transform& rootTransform,
    const TerrainQuery& terrain)
{
    CitySettings settings = rawSettings;
    settings.Sanitize();
    CitySceneOverrides overrides = rawOverrides;
    overrides.Sanitize();

    CitySceneSpawnReport report{};
    if (settings.RaceCircuit && settings.Track.Count && !terrain)
    {
        const auto error = CheckTrack(EditableTrack(settings), settings);
        if (!error.empty())
        {
            report.Summary = error;
            return report;
        }
    }
    const CityGenerationResult result = GenerateCityPipeline(settings, terrain);

    std::string seedPrefix = "city_" + std::to_string(settings.Seed);
    if (settings.RaceCircuit && settings.Track.Count && !terrain)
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
        }
        seedPrefix += "_track_" + std::to_string(hash);
    }
    std::error_code ec;
    std::filesystem::create_directories(outputAssetDir, ec);

    // Register the atlas before serializing its material so the binding uses the project GUID.
    const auto facade = outputAssetDir / "city_facades.png";
    const auto surfacePath = outputAssetDir / (seedPrefix + "_road.png");
    if (!WriteFacadeAtlas(facade) || !WriteRoadSurface(surfacePath, settings.Surface, settings.Wear, settings.Seed))
    {
        report.Summary = "Could not write city textures. Check the generated asset folder.";
        return report;
    }
    report.WrittenFiles = {facade, surfacePath};
    if (registerAssets)
        registerAssets(report.WrittenFiles);
    const GUID facadeId = registry ? registry->GetAssetGUID(facade) : GUID::Null();
    const GUID surfaceId = registry ? registry->GetAssetGUID(surfacePath) : GUID::Null();
    if (registry && (facadeId.IsNull() || surfaceId.IsNull()))
    {
        report.Summary = "City texture import failed. Check the asset log before generating again.";
        return report;
    }
    const auto groundMatPath = outputAssetDir / (seedPrefix + "_ground.material");
    if (WriteTextFile(groundMatPath, MakePbrMaterialJson("City Ground", 0.19f, 0.31f, 0.16f, 0.95f, 0.0f)))
        report.WrittenFiles.push_back(groundMatPath);
    const auto roadMatPath = outputAssetDir / (seedPrefix + "_road.material");
    const auto commMatPath = outputAssetDir / "city_commercial.material";
    const auto resMatPath = outputAssetDir / "city_residential.material";
    const auto parkMatPath = outputAssetDir / "city_park.material";
    const float roughness = settings.Surface == RoadSurface::Race ? 0.69f : 0.85f + 0.1f * settings.Wear;
    if (!WriteTextFile(roadMatPath, MakePbrMaterialJson(kRoadSurfaceNames[static_cast<std::size_t>(settings.Surface)],
                       1.0f, 1.0f, 1.0f, roughness, 0.0f, surfacePath.filename().string(), surfaceId)))
    {
        report.Summary = "Could not write the road material.";
        return report;
    }
    report.WrittenFiles.push_back(roadMatPath);
    if (WriteTextFile(commMatPath, MakePbrMaterialJson("City Commercial", 0.49f, 0.54f, 0.60f, 0.45f, 0.15f, facade.filename().string(), facadeId)))
        report.WrittenFiles.push_back(commMatPath);
    if (WriteTextFile(resMatPath, MakePbrMaterialJson("City Residential", 0.79f, 0.70f, 0.61f, 0.78f, 0.0f, facade.filename().string(), facadeId)))
        report.WrittenFiles.push_back(resMatPath);
    if (WriteTextFile(parkMatPath, MakePbrMaterialJson("City Park", 0.29f, 0.48f, 0.30f, 0.90f, 0.0f)))
        report.WrittenFiles.push_back(parkMatPath);

    Trackside verge;
    StreetMesh paving, trunks, trees, markings, curbs, steel, ridges, wheat;
    std::vector<std::pair<Mathematics::Vector2, Mathematics::Vector2>> rails;
    Mathematics::Vector3 roadMin{}, roadMax{};
    const auto roadsObjPath = outputAssetDir / (seedPrefix + "_roads.obj");
    if (!result.Roads.Segments.empty())
    {
        std::string roadObj;
        if (terrain)
            roadObj = BuildRoadNetworkObj(result.Roads, settings.Lanes, roadMin, roadMax);
        else
        {
            StreetMesh surface;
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

    if (!terrain)
    {
        BuildStreetDetails(result, settings, overrides.ParkPropAsset.IsNull(), paving, trunks, trees);
        if (settings.RaceCircuit)
        {
            BuildCircuitDetails(result, settings, overrides, verge, markings, curbs, steel, trunks, trees, wheat, rails);
            float radius = 0;
            for (const auto& node : result.Roads.Nodes)
                radius = std::max(radius, Length2(node.Position));
            BuildBackdrop(ridges, radius);
        }
        auto writeDetail = [&](StreetMesh& mesh, const std::string& name, float r, float g, float b) {
            if (!mesh.Writer.VertexCount)
                return true;
            mesh.Model = outputAssetDir / (seedPrefix + "_" + name + ".obj");
            mesh.Material = outputAssetDir / (seedPrefix + "_" + name + ".material");
            if (!WriteTextFile(mesh.Model, mesh.Writer.Finish(name, "city_" + name)) ||
                !WriteTextFile(mesh.Material, MakePbrMaterialJson(name, r, g, b, 0.88f, 0.0f)))
                return false;
            report.WrittenFiles.push_back(mesh.Model);
            report.WrittenFiles.push_back(mesh.Material);
            return true;
        };
        if (!writeDetail(markings, "markings", 0.92f, 0.92f, 0.86f) ||
            !writeDetail(curbs, "curbs", 0.92f, 0.07f, 0.025f) ||
            !writeDetail(ridges, "foothills", 0.14f, 0.23f, 0.21f) ||
            !writeDetail(steel, "steel", 0.12f, 0.15f, 0.18f) ||
            !writeDetail(paving, "sidewalks", 0.54f, 0.53f, 0.49f) ||
            !writeDetail(trunks, "trunks", 0.24f, 0.13f, 0.07f) ||
            !writeDetail(verge.Stones, "stones", 0.36f, 0.34f, 0.29f) ||
            !writeDetail(verge.Leaves, "leaves", 0.62f, 0.31f, 0.065f) ||
            !writeDetail(verge.Grass, "grass", 0.24f, 0.43f, 0.105f) ||
            !writeDetail(wheat, "harvest", 0.8f, 0.55f, 0.16f) ||
            !writeDetail(trees, "trees", 0.09f, settings.Circuit == CircuitStyle::Forest ? 0.23f : 0.36f, 0.15f))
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
            if (!building.Mesh.IsValid() || !WriteTextFile(pb.ObjPath, BuildBuildingObj(building, pb.PivotXZ, bMin, bMax, overrides.BuildingMaterialAsset.IsNull())))
                continue;
            report.WrittenFiles.push_back(pb.ObjPath);
            pb.Bounds = MakeBounds(bMin, bMax);
        }
        pendingBuildings.push_back(std::move(pb));
    }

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

    // 3. Create scene hierarchy.
    report.RootEntity = CreateGroupEntity(world, {}, "Procgen City", 0, rootTransform);
    const ECS::EntityHandle roadsGroup = CreateGroupEntity(world, report.RootEntity, "Roads", 0);
    const ECS::EntityHandle buildingsGroup = CreateGroupEntity(world, report.RootEntity, "Buildings", 1);
    const ECS::EntityHandle parksGroup = CreateGroupEntity(world, report.RootEntity, "Parks", 2);

    if (report.RoadSegmentsBuilt > 0)
    {
        if (!terrain)
        {
            // One continuous static deck avoids wheel impacts at ribbon boundaries.
            const float size = 2.0f * (std::max({std::abs(roadMin.x), std::abs(roadMin.z),
                                                  std::abs(roadMax.x), std::abs(roadMax.z)}) + 95.0f);
            const auto deck = Components::Transform::FromTRS(
                Mathematics::WorldPosition::FromVector3({0.0f, -0.5f, 0.0f}),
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
    spawnDetail(markings, "Road markings", roadsGroup, 3);
    spawnDetail(curbs, "Circuit curbs", roadsGroup, 4);
    spawnDetail(ridges, "Foothills", parksGroup, -1);
    spawnDetail(steel, "Rails and streetlights", roadsGroup, 5);
    spawnDetail(paving, "Sidewalks and paths", roadsGroup, 2);
    spawnDetail(trunks, "Tree trunks", parksGroup, 0);
    spawnDetail(wheat, "Harvest fields", parksGroup, -2);
    spawnDetail(trees, "Tree canopies", parksGroup, 1);

    if (settings.RaceCircuit && !terrain)
    {
        const auto group = CreateGroupEntity(world, report.RootEntity, "Trackside", 3);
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
                    Mathematics::WorldPosition::FromVector3({item.Position.x, 0, item.Position.y}),
                    Mathematics::Quaternion::FromAxisAngle({0, 1, 0}, item.Yaw),
                    {item.Scale, item.Scale, item.Scale});
                SpawnModelOrPrefab(world, registry, layer, kNames[i], order++, overrides.VergeAssets[i], {}, xf,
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
            const auto transform = Components::Transform::FromTRS(
                Mathematics::WorldPosition::FromVector3({mid.x, 0.43f, mid.y}),
                Mathematics::Quaternion::FromAxisAngle({0, 1, 0}, std::atan2(delta.x, delta.y)), {1, 1, 1});
            AddStaticBox(world, CreateGroupEntity(world, barriers, "Guardrail", order++, transform),
                         {0.09f, 0.43f, Length2(delta) * 0.5f + 0.02f});
        }
    }

    int32_t buildingOrder = 0;
    for (const PendingBuilding& pb : pendingBuildings)
    {
        const std::string zoneName = std::string(ZoneTypeLabel(pb.Building->Zone));
        const std::string label = "Building_" + zoneName + "_" + std::to_string(pb.Building->Id);
        const auto pos = Mathematics::WorldPosition::FromVector3(
            Mathematics::Vector3(pb.PivotXZ.x, 0.0f, pb.PivotXZ.y));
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
                Mathematics::Vector3(block.Centroid.x, kParkHeight * 0.5f, block.Centroid.y)),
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
                    Mathematics::Vector3(block.Centroid.x, kParkHeight, block.Centroid.y)),
                Mathematics::Quaternion::Identity(),
                Mathematics::Vector3(overrides.ReplacementScale, overrides.ReplacementScale, overrides.ReplacementScale));
            SpawnModelOrPrefab(world, registry, parksGroup,
                               "ParkProp_" + std::to_string(block.Id), parkOrder++,
                               overrides.ParkPropAsset, {}, propXf, unitBounds);
        }
        ++report.ParksSpawned;
    }

    if (settings.TrackOnly())
        report.Summary = "Created a closed course with a timing gantry, markers and safety barriers.";
    else
        report.Summary = "Created city: " + std::to_string(report.RoadSegmentsBuilt) + " roads, " +
                     std::to_string(report.BuildingsSpawned) + " buildings (" +
                     std::to_string(report.ReplacedBuildingsSpawned) + " replaced), " +
                     std::to_string(report.ParksSpawned) + " parks.";
    return report;
}

} // namespace GameEngine::ProcgenCities
