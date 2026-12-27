#include "PixelAndTileSceneBuilder.h"

#include "AssetCore/AssetTypes.h"
#include "Assets/AssetRegistry.h"
#include "Assets/MaterialAsset.h"
#include "Components/Hierarchy.h"
#include "Components/Name.h"
#include "Components/Rendering/LocalBounds.h"
#include "Components/Rendering/MeshRenderer.h"
#include "Components/Rendering/Sprite2D.h"
#include "ECS/ECSTemplates.h"
#include "ECS/Entity.h"
#include "ECS/World.h"
#include "ECS/WorldTemplateImplementations.inl"
#include "Image/Decode.h"
#include "Image/Encode.h"
#include "Mathematics/Quaternion.h"
#include "Rendering/Materials/MaterialDocument.h"
#include "Scene/PrefabAuthoring.h"

#include <nlohmann/json.hpp>

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <cstring>
#include <fstream>
#include <iomanip>
#include <limits>
#include <numbers>
#include <sstream>

namespace GameEngine::PixelAndTileTools
{
namespace
{

constexpr float kPi = std::numbers::pi_v<float>;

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

std::string MakePbrMaterialJson(const std::string& name,
                                float r, float g, float b,
                                float roughness, float metallic,
                                const std::string& albedoTexName = {},
                                const GUID& albedoTexGuid = {})
{
    MaterialDocument doc = MaterialDocument::CreateDefaultPBR(name);
    doc.properties["baseColor"] = std::vector<float>{r, g, b, 1.0f};
    doc.properties["roughness"] = roughness;
    doc.properties["metallic"] = metallic;
    if (!albedoTexName.empty())
    {
        doc.texturePaths["albedoMap"] = albedoTexName;
        doc.textures["albedoMap"] = albedoTexGuid.IsNull() ? albedoTexName : albedoTexGuid.ToString();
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
    return GUID::Derive(GUID::Null(), "pixel-and-tile-tools:" + path.generic_string());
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
    mr.modelAssetGuid.Set(assetGuid);
    if (!materialOverride.IsNull())
        mr.materialAssetGuid.Set(materialOverride);
    world.AddComponentImmediate<Components::MeshRenderer>(entity, mr);
    world.AddComponentImmediate<Components::LocalBounds>(entity, fallbackBounds);
    return entity;
}

struct ObjWriter
{
    std::ostringstream Vertices;
    std::ostringstream Uvs;
    std::ostringstream Normals;
    std::ostringstream Faces;
    std::uint32_t VertexCount = 0;
    std::size_t TriangleCount = 0;
    Mathematics::Vector3 MinPt{
        std::numeric_limits<float>::max(),
        std::numeric_limits<float>::max(),
        std::numeric_limits<float>::max()};
    Mathematics::Vector3 MaxPt{
        std::numeric_limits<float>::lowest(),
        std::numeric_limits<float>::lowest(),
        std::numeric_limits<float>::lowest()};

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
                 const Mathematics::Vector3& n)
    {
        const std::uint32_t base = VertexCount + 1u;
        const Mathematics::Vector3 pts[4] = {p0, p1, p2, p3};
        const float us[4] = {0.0f, 1.0f, 1.0f, 0.0f};
        const float vs[4] = {0.0f, 0.0f, 1.0f, 1.0f};
        for (int i = 0; i < 4; ++i)
        {
            ExpandBounds(MinPt, MaxPt, pts[i]);
            Vertices << "v " << pts[i].x << " " << pts[i].y << " " << -pts[i].z << "\n";
            Uvs << "vt " << us[i] << " " << (1.0f - vs[i]) << "\n";
            Normals << "vn " << n.x << " " << n.y << " " << -n.z << "\n";
        }
        Faces << "f " << base << "/" << base << "/" << base << " "
              << (base + 2u) << "/" << (base + 2u) << "/" << (base + 2u) << " "
              << (base + 1u) << "/" << (base + 1u) << "/" << (base + 1u) << "\n";
        Faces << "f " << base << "/" << base << "/" << base << " "
              << (base + 3u) << "/" << (base + 3u) << "/" << (base + 3u) << " "
              << (base + 2u) << "/" << (base + 2u) << "/" << (base + 2u) << "\n";
        VertexCount += 4u;
        TriangleCount += 2u;
    }

    void AddBox(float cx, float cy, float cz, float hx, float hy, float hz)
    {
        const float x0 = cx - hx, x1 = cx + hx;
        const float y0 = cy - hy, y1 = cy + hy;
        const float z0 = cz - hz, z1 = cz + hz;
        AddQuad({x0, y1, z0}, {x1, y1, z0}, {x1, y1, z1}, {x0, y1, z1}, {0.0f, 1.0f, 0.0f});
        AddQuad({x0, y0, z1}, {x1, y0, z1}, {x1, y0, z0}, {x0, y0, z0}, {0.0f, -1.0f, 0.0f});
        AddQuad({x0, y0, z1}, {x0, y1, z1}, {x0, y1, z0}, {x0, y0, z0}, {-1.0f, 0.0f, 0.0f});
        AddQuad({x1, y0, z0}, {x1, y1, z0}, {x1, y1, z1}, {x1, y0, z1}, {1.0f, 0.0f, 0.0f});
        AddQuad({x0, y0, z0}, {x0, y1, z0}, {x1, y1, z0}, {x1, y0, z0}, {0.0f, 0.0f, -1.0f});
        AddQuad({x1, y0, z1}, {x1, y1, z1}, {x0, y1, z1}, {x0, y0, z1}, {0.0f, 0.0f, 1.0f});
    }

    void AddHexPrism(float cx, float cz, float radius, float height, bool pointyTop)
    {
        const float angleOffset = pointyTop ? (kPi / 6.0f) : 0.0f;
        std::array<Mathematics::Vector3, 6> top;
        std::array<Mathematics::Vector3, 6> bot;
        for (int i = 0; i < 6; ++i)
        {
            const float a = angleOffset + (static_cast<float>(i) * kPi / 3.0f);
            const float x = cx + std::cos(a) * radius;
            const float z = cz + std::sin(a) * radius;
            top[static_cast<std::size_t>(i)] = {x, height, z};
            bot[static_cast<std::size_t>(i)] = {x, 0.0f, z};
        }

        // Top fan
        const std::uint32_t centerIdx = VertexCount + 1u;
        ExpandBounds(MinPt, MaxPt, {cx, height, cz});
        Vertices << "v " << cx << " " << height << " " << -cz << "\n";
        Uvs << "vt 0.5 0.5\n";
        Normals << "vn 0 1 0\n";
        ++VertexCount;
        for (int i = 0; i < 6; ++i)
        {
            const auto& p = top[static_cast<std::size_t>(i)];
            ExpandBounds(MinPt, MaxPt, p);
            Vertices << "v " << p.x << " " << p.y << " " << -p.z << "\n";
            Uvs << "vt " << (0.5f + 0.5f * std::cos(angleOffset + i * kPi / 3.0f))
                << " " << (0.5f + 0.5f * std::sin(angleOffset + i * kPi / 3.0f)) << "\n";
            Normals << "vn 0 1 0\n";
            ++VertexCount;
        }
        for (int i = 0; i < 6; ++i)
        {
            const std::uint32_t i1 = centerIdx + 1u + static_cast<std::uint32_t>(i);
            const std::uint32_t i2 = centerIdx + 1u + static_cast<std::uint32_t>((i + 1) % 6);
            Faces << "f " << centerIdx << "/" << centerIdx << "/" << centerIdx << " "
                  << i1 << "/" << i1 << "/" << i1 << " "
                  << i2 << "/" << i2 << "/" << i2 << "\n";
            ++TriangleCount;
        }

        // Side faces
        for (int i = 0; i < 6; ++i)
        {
            const auto& b0 = bot[static_cast<std::size_t>(i)];
            const auto& b1 = bot[static_cast<std::size_t>((i + 1) % 6)];
            const auto& t0 = top[static_cast<std::size_t>(i)];
            const auto& t1 = top[static_cast<std::size_t>((i + 1) % 6)];
            Mathematics::Vector3 n((b0.x + b1.x) * 0.5f - cx, 0.0f, (b0.z + b1.z) * 0.5f - cz);
            const float len = n.Length();
            if (len > 1e-5f)
                n = n * (1.0f / len);
            AddQuad(b0, b1, t1, t0, n);
        }
    }

    std::string Finish(const std::string& objectName, const std::string& materialName) const
    {
        return "o " + objectName + "\nusemtl " + materialName + "\n" +
               Vertices.str() + Uvs.str() + Normals.str() + Faces.str();
    }
};

bool TryLoadTextureRgba(AssetRegistry* registry,
                        const GUID& textureGuid,
                        std::uint32_t& outWidth,
                        std::uint32_t& outHeight,
                        std::vector<std::uint8_t>& outRgba,
                        std::filesystem::path& outPath)
{
    if (!registry || textureGuid.IsNull())
        return false;
    AssetMetadata meta{};
    if (!registry->TryGetAssetMetadata(textureGuid, meta) || meta.Path.empty())
        return false;
    std::ifstream in(meta.Path, std::ios::binary | std::ios::ate);
    if (!in.is_open())
        return false;
    const auto sz = in.tellg();
    if (sz <= 0)
        return false;
    std::vector<std::uint8_t> bytes(static_cast<std::size_t>(sz));
    in.seekg(0);
    if (!in.read(reinterpret_cast<char*>(bytes.data()), sz))
        return false;
    const Image::Image8 decoded = Image::Decode8(bytes, meta.Path.string(), Image::DecodeChannels::Rgba);
    if (!decoded.Valid || decoded.Width == 0 || decoded.Height == 0)
        return false;
    outWidth = decoded.Width;
    outHeight = decoded.Height;
    outRgba.assign(decoded.Pixels.begin(), decoded.Pixels.end());
    outPath = meta.Path;
    return true;
}

} // namespace

void PixelAndTileToolSettings::Sanitize()
{
    HexSize = std::clamp(std::isfinite(HexSize) ? HexSize : 28.0f, 4.0f, 128.0f);
    HexSpiralRadius = std::clamp(HexSpiralRadius, 0, 12);
    DiamondTileWidth = std::clamp(std::isfinite(DiamondTileWidth) ? DiamondTileWidth : 64.0f, 8.0f, 256.0f);
    DiamondTileHeight = std::clamp(std::isfinite(DiamondTileHeight) ? DiamondTileHeight : 32.0f, 4.0f, 128.0f);
    AlphaThreshold = std::clamp(AlphaThreshold, 1, 255);
    MeshPaddingPixels = std::clamp(std::isfinite(MeshPaddingPixels) ? MeshPaddingPixels : 0.5f, 0.0f, 8.0f);
    MeshSimplifyEpsilon = std::clamp(std::isfinite(MeshSimplifyEpsilon) ? MeshSimplifyEpsilon : 1.0f, 0.0f, 8.0f);
    SkinSmoothIterations = std::clamp(SkinSmoothIterations, 0, 12);
    SkinPruneThreshold = std::clamp(std::isfinite(SkinPruneThreshold) ? SkinPruneThreshold : 0.02f, 0.0f, 0.4f);
    AutomapSeed = std::clamp(AutomapSeed, 0, 99999);
    AutomapProbability = std::clamp(std::isfinite(AutomapProbability) ? AutomapProbability : 0.85f, 0.0f, 1.0f);
}

const char* TileBoardModeLabel(TileBoardMode mode)
{
    switch (mode)
    {
    case TileBoardMode::AutomappedGrid: return "Automapped Tile Grid";
    case TileBoardMode::HexSpiralBoard: return "Hex Spiral Board";
    }
    return "Automapped Tile Grid";
}

void PixelAndTileSceneOverrides::Sanitize()
{
    if (!std::isfinite(TileWorldSize))
        TileWorldSize = 1.0f;
    TileWorldSize = std::clamp(TileWorldSize, 0.25f, 8.0f);
    if (!std::isfinite(TileElevation))
        TileElevation = 0.25f;
    TileElevation = std::clamp(TileElevation, 0.05f, 4.0f);
}

TileMapDocument BuildSampleTileMapDocument()
{
    TileMapDocument map(10, 8);
    TileGridLayer& terrain = map.AddOrGetLayer("Terrain", 0);
    map.AddOrGetLayer("Edge", kEmptyTileId);
    map.AddOrGetLayer("Props", kEmptyTileId);

    for (int y = 2; y <= 5; ++y)
    {
        for (int x = 2; x <= 7; ++x)
            terrain.Set(x, y, 1);
    }
    return map;
}

std::vector<AutomapRule> BuildSampleAutomapRules(float probability, bool scatter)
{
    AutomapRule northShore;
    northShore.Name = "North Shore Trim";
    northShore.Priority = 10;
    northShore.Probability = 1.0f;
    northShore.Conditions = {
        {"Terrain", {0, 0}, TilePredicateOp::AnyOf, {1}},
        {"Terrain", {0, -1}, TilePredicateOp::NoneOf, {1}},
    };
    northShore.Outputs = {
        {"Edge", {0, 0}, 10, false, 1.0f},
    };

    AutomapRule grassTuft;
    grassTuft.Name = "Interior Prop Scatter";
    grassTuft.Priority = 5;
    grassTuft.Probability = probability;
    grassTuft.Conditions = {
        {"Terrain", {0, 0}, TilePredicateOp::AnyOf, {1}},
        {"Terrain", {0, -1}, TilePredicateOp::AnyOf, {1}},
    };
    grassTuft.Outputs = {
        {"Props", {0, 0}, 20, scatter, 2.0f},
        {"Props", {0, 0}, 21, scatter, 1.0f},
    };

    return {northShore, grassTuft};
}

PixelAndTileSpawnReport ExportAndSpawnSpriteAutoMesh(
    ECS::World& world,
    const PixelCanvas& canvas,
    const PixelAndTileToolSettings& rawSettings,
    const PixelAndTileSceneOverrides& rawOverrides,
    const std::filesystem::path& outputAssetDir,
    const RegisterAssetsFn& registerAssets,
    AssetRegistry* registry,
    const Components::Transform& rootTransform)
{
    PixelAndTileToolSettings settings = rawSettings;
    settings.Sanitize();
    PixelAndTileSceneOverrides overrides = rawOverrides;
    overrides.Sanitize();

    PixelAndTileSpawnReport report;
    std::error_code ec;
    std::filesystem::create_directories(outputAssetDir, ec);
    std::vector<std::filesystem::path> filesToRegister;

    std::uint32_t frameW = static_cast<std::uint32_t>(std::max(1, canvas.Width()));
    std::uint32_t frameH = static_cast<std::uint32_t>(std::max(1, canvas.Height()));
    std::vector<std::uint8_t> alphaMask;
    std::filesystem::path texPath;
    GUID texGuid{};

    std::vector<std::uint8_t> loadedRgba;
    if (TryLoadTextureRgba(registry, overrides.SourceSpriteTexture, frameW, frameH, loadedRgba, texPath))
    {
        texGuid = overrides.SourceSpriteTexture;
        alphaMask.resize(static_cast<std::size_t>(frameW) * frameH, 0u);
        for (std::size_t i = 0; i < alphaMask.size(); ++i)
            alphaMask[i] = loadedRgba[i * 4u + 3u];
    }
    else
    {
        const std::size_t frameCount = std::max<std::size_t>(1u, canvas.FrameCount());
        const std::uint32_t sheetW = frameW * static_cast<std::uint32_t>(frameCount);
        std::vector<std::uint8_t> sheetRgba(static_cast<std::size_t>(sheetW) * frameH * 4u, 0u);
        for (std::size_t f = 0; f < frameCount; ++f)
        {
            for (std::uint32_t y = 0; y < frameH; ++y)
            {
                for (std::uint32_t x = 0; x < frameW; ++x)
                {
                    const Rgba8 px = canvas.ResolvePixelRgba(f, static_cast<int>(x), static_cast<int>(y));
                    const std::size_t dst =
                        (static_cast<std::size_t>(y) * sheetW + f * frameW + x) * 4u;
                    sheetRgba[dst + 0u] = px.R;
                    sheetRgba[dst + 1u] = px.G;
                    sheetRgba[dst + 2u] = px.B;
                    sheetRgba[dst + 3u] = px.A;
                }
            }
        }
        texPath = outputAssetDir / "pixel_spritesheet.png";
        if (Image::WritePngFile(texPath, sheetRgba, sheetW, frameH))
            filesToRegister.push_back(texPath);
        texGuid = ResolveOrDeriveGuid(registry, texPath);
        alphaMask = canvas.ExtractAlphaMask(canvas.ActiveFrameIndex());
    }

    const SpriteImageView view{frameW, frameH, alphaMask};
    const AutoMeshSettings meshSettings{
        static_cast<std::uint8_t>(settings.AlphaThreshold),
        settings.MeshPaddingPixels,
        settings.MeshSimplifyEpsilon,
        false};
    const SpriteTriangleMesh mesh = BuildSpriteAutoMesh(view, meshSettings);
    report.MeshVertices = mesh.Vertices.size();
    report.MeshTriangles = mesh.TriangleCount();

    const float fw = static_cast<float>(frameW);
    const float fh = static_cast<float>(frameH);
    const std::array<BoneSegment2D, 2> bones = {
        BoneSegment2D{0, {fw * 0.5f, fh * 0.2f}, {fw * 0.5f, fh * 0.5f}, 0.0f},
        BoneSegment2D{1, {fw * 0.5f, fh * 0.5f}, {fw * 0.5f, fh * 0.8f}, 0.0f},
    };
    const SkinWeightSettings weightSettings{
        2.0f, 0.25f, settings.SkinPruneThreshold, settings.SkinSmoothIterations, 0.35f};
    const std::vector<SkinWeightEntry> weights = ComputeBoneSkinWeights(mesh, bones, weightSettings);

    nlohmann::json weightsJson;
    weightsJson["width"] = frameW;
    weightsJson["height"] = frameH;
    weightsJson["vertices"] = nlohmann::json::array();
    for (std::size_t i = 0; i < mesh.Vertices.size(); ++i)
    {
        const SkinWeightEntry& w = weights[i];
        weightsJson["vertices"].push_back({
            {"pos", {mesh.Vertices[i].Position.x, mesh.Vertices[i].Position.y}},
            {"uv", {mesh.Vertices[i].Uv.x, mesh.Vertices[i].Uv.y}},
            {"bones", {w.BoneIndices[0], w.BoneIndices[1], w.BoneIndices[2], w.BoneIndices[3]}},
            {"weights", {w.Weights[0], w.Weights[1], w.Weights[2], w.Weights[3]}},
        });
    }
    const std::filesystem::path weightsPath = outputAssetDir / "sprite_skin_weights.json";
    if (WriteTextFile(weightsPath, weightsJson.dump(2) + "\n"))
        filesToRegister.push_back(weightsPath);

    const std::filesystem::path objPath = outputAssetDir / "sprite_automesh.obj";
    const std::filesystem::path matPath = outputAssetDir / "sprite_automesh.mat";
    Mathematics::Vector3 minPt(std::numeric_limits<float>::max(),
                               std::numeric_limits<float>::max(),
                               std::numeric_limits<float>::max());
    Mathematics::Vector3 maxPt(std::numeric_limits<float>::lowest(),
                               std::numeric_limits<float>::lowest(),
                               std::numeric_limits<float>::lowest());
    if (mesh.IsValid())
    {
        std::ostringstream v, vt, vn, f;
        v << std::fixed << std::setprecision(4);
        vt << std::fixed << std::setprecision(4);
        const float pxToWorld = 0.1f * overrides.TileWorldSize;
        for (const SpriteMeshVertex& mv : mesh.Vertices)
        {
            const float x = (mv.Position.x - fw * 0.5f) * pxToWorld;
            const float y = (fh - mv.Position.y) * pxToWorld;
            ExpandBounds(minPt, maxPt, {x, y, 0.0f});
            v << "v " << x << " " << y << " 0.0\n";
            vt << "vt " << mv.Uv.x << " " << (1.0f - mv.Uv.y) << "\n";
            vn << "vn 0 0 -1\n";
        }
        for (std::size_t i = 0; i + 2u < mesh.Indices.size(); i += 3u)
        {
            const std::uint32_t i0 = mesh.Indices[i] + 1u;
            const std::uint32_t i1 = mesh.Indices[i + 1u] + 1u;
            const std::uint32_t i2 = mesh.Indices[i + 2u] + 1u;
            f << "f " << i0 << "/" << i0 << "/" << i0 << " "
              << i1 << "/" << i1 << "/" << i1 << " "
              << i2 << "/" << i2 << "/" << i2 << "\n";
        }
        const std::string objText = "o SpriteAutoMesh\nusemtl SpriteAutoMeshMat\n" +
                                    v.str() + vt.str() + vn.str() + f.str();
        if (WriteTextFile(objPath, objText))
            filesToRegister.push_back(objPath);
    }

    if (overrides.TileMaterialAsset.IsNull() &&
        WriteTextFile(matPath, MakePbrMaterialJson("SpriteAutoMeshMat", 1.0f, 1.0f, 1.0f, 0.85f, 0.0f,
                                                   texPath.filename().string(), texGuid)))
        filesToRegister.push_back(matPath);

    if (!filesToRegister.empty())
    {
        if (registerAssets)
            registerAssets(filesToRegister);
        report.WrittenFiles = std::move(filesToRegister);
    }

    const ECS::EntityHandle root = CreateGroupEntity(world, {}, "PixelSprite_AutoMesh", 0, rootTransform);
    report.RootEntity = root;
    report.EntitiesSpawned = 1;

    if (mesh.IsValid())
    {
        const GUID matGuid = !overrides.TileMaterialAsset.IsNull()
            ? overrides.TileMaterialAsset
            : ResolveOrDeriveGuid(registry, matPath);
        SpawnModelOrPrefab(world, registry, root, "AutoMesh_3D", 0,
                           ResolveOrDeriveGuid(registry, objPath), matGuid, {}, MakeBounds(minPt, maxPt));
        ++report.EntitiesSpawned;
    }

    const Components::Transform spriteXf = Components::Transform::FromTRS(
        Mathematics::WorldPosition::FromVector3(Mathematics::Vector3(2.2f * overrides.TileWorldSize, 0.8f * overrides.TileWorldSize, 0.0f)),
        Mathematics::Quaternion::Identity(),
        Mathematics::Vector3(1.0f, 1.0f, 1.0f));
    const ECS::EntityHandle spriteEntity = CreateGroupEntity(world, root, "Sprite_2D", 1, spriteXf);
    Components::Sprite2D sp{};
    sp.Texture.Set(texGuid);
    sp.PixelsPerUnit = 16.0f / overrides.TileWorldSize;
    sp.U1 = overrides.SourceSpriteTexture.IsNull()
        ? (1.0f / static_cast<float>(std::max<std::size_t>(1u, canvas.FrameCount())))
        : 1.0f;
    world.AddComponentImmediate<Components::Sprite2D>(spriteEntity, sp);
    ++report.EntitiesSpawned;

    std::ostringstream s;
    s << "Exported sprite sheet & auto-mesh (" << report.MeshVertices << " verts, "
      << report.MeshTriangles << " tris)";
    report.Summary = s.str();
    return report;
}

PixelAndTileSpawnReport SpawnTilemapInWorld(
    ECS::World& world,
    const PixelAndTileToolSettings& rawSettings,
    const PixelAndTileSceneOverrides& rawOverrides,
    const std::filesystem::path& outputAssetDir,
    const RegisterAssetsFn& registerAssets,
    AssetRegistry* registry,
    const Components::Transform& rootTransform)
{
    PixelAndTileToolSettings settings = rawSettings;
    settings.Sanitize();
    PixelAndTileSceneOverrides overrides = rawOverrides;
    overrides.Sanitize();

    PixelAndTileSpawnReport report;
    std::error_code ec;
    std::filesystem::create_directories(outputAssetDir, ec);
    std::vector<std::filesystem::path> filesToRegister;

    const float size = overrides.TileWorldSize;
    const float elev = overrides.TileElevation;
    const Components::LocalBounds tileBounds = MakeBounds({-size * 0.5f, 0.0f, -size * 0.5f},
                                                          {size * 0.5f, elev, size * 0.5f});

    if (overrides.BoardMode == TileBoardMode::HexSpiralBoard)
    {
        const int radius = std::clamp(settings.HexSpiralRadius, 0, 8);
        const std::vector<HexCube> cells = HexSpiral({0, 0, 0}, radius);
        const bool pointyTop = (settings.Orientation == HexOrientation::PointyTop);
        const HexGridLayout layout{settings.Orientation, {size, size}, {0.0f, 0.0f}};

        const ECS::EntityHandle root = CreateGroupEntity(world, {}, "HexBoard_Spiral", 0, rootTransform);
        report.RootEntity = root;
        report.EntitiesSpawned = 1;

        if (!overrides.TerrainTileAsset.IsNull())
        {
            for (std::size_t i = 0; i < cells.size(); ++i)
            {
                const Mathematics::Vector2 p = HexToPixel(cells[i].ToAxial(), layout);
                const Components::Transform xf = Components::Transform::FromTRS(
                    Mathematics::WorldPosition::FromVector3(Mathematics::Vector3(p.x, 0.0f, p.y)),
                    Mathematics::Quaternion::Identity(),
                    Mathematics::Vector3(1.0f, 1.0f, 1.0f));
                SpawnModelOrPrefab(world, registry, root, "Hex_" + std::to_string(i), static_cast<int32_t>(i),
                                   overrides.TerrainTileAsset, overrides.TileMaterialAsset, xf, tileBounds);
                ++report.TilesSpawned;
                ++report.EntitiesSpawned;
            }
        }
        else
        {
            ObjWriter obj;
            for (const HexCube& cell : cells)
            {
                const Mathematics::Vector2 p = HexToPixel(cell.ToAxial(), layout);
                obj.AddHexPrism(p.x, p.y, size * 0.94f, elev, pointyTop);
                ++report.TilesSpawned;
            }
            const std::filesystem::path objPath = outputAssetDir / "hex_spiral_board.obj";
            const std::filesystem::path matPath = outputAssetDir / "hex_tile.mat";
            if (WriteTextFile(objPath, obj.Finish("HexSpiralBoard", "HexTileMat")))
                filesToRegister.push_back(objPath);
            if (overrides.TileMaterialAsset.IsNull() &&
                WriteTextFile(matPath, MakePbrMaterialJson("HexTileMat", 0.30f, 0.62f, 0.52f, 0.72f, 0.05f)))
                filesToRegister.push_back(matPath);

            const GUID matGuid = !overrides.TileMaterialAsset.IsNull()
                ? overrides.TileMaterialAsset
                : ResolveOrDeriveGuid(registry, matPath);
            SpawnModelOrPrefab(world, registry, root, "HexBoard_Mesh", 0,
                               ResolveOrDeriveGuid(registry, objPath), matGuid, {}, MakeBounds(obj.MinPt, obj.MaxPt));
            report.MeshTriangles = obj.TriangleCount;
            ++report.EntitiesSpawned;
        }

        if (!filesToRegister.empty())
        {
            if (registerAssets)
                registerAssets(filesToRegister);
            report.WrittenFiles = std::move(filesToRegister);
        }

        report.Summary = "Spawned hex spiral board (" + std::to_string(report.TilesSpawned) + " hex tiles)";
        return report;
    }

    // AutomappedGrid mode
    TileMapDocument map = BuildSampleTileMapDocument();
    const std::vector<AutomapRule> rules =
        BuildSampleAutomapRules(settings.AutomapProbability, settings.AutomapEnableScatter);
    const CompiledRuleSet compiled = CompileAutomapRules(rules, map);
    const AutomapRunSettings runSettings{
        static_cast<std::uint64_t>(std::max(0, settings.AutomapSeed)),
        true,
        true,
        settings.AutomapEnableScatter};
    (void)ApplyAutomapRules(map, compiled, runSettings);

    const ECS::EntityHandle root = CreateGroupEntity(world, {}, "Tilemap_Automapped", 0, rootTransform);
    report.RootEntity = root;
    report.EntitiesSpawned = 1;

    const float halfW = static_cast<float>(map.Width()) * 0.5f * size;
    const float halfH = static_cast<float>(map.Height()) * 0.5f * size;

    auto buildLayer = [&](const std::string& layerName,
                          const GUID& overrideAsset,
                          const char* objFile,
                          const char* matFile,
                          const char* matName,
                          float yBase,
                          float height,
                          float boxHalfScale,
                          float r, float g, float b,
                          int32_t order) {
        const TileGridLayer* layer = map.FindLayer(layerName);
        if (!layer)
            return;

        std::vector<Mathematics::Vector3> positions;
        for (int y = 0; y < layer->Height(); ++y)
        {
            for (int x = 0; x < layer->Width(); ++x)
            {
                const TileId id = layer->Get(x, y);
                if (id != kEmptyTileId && id != 0)
                {
                    positions.emplace_back(
                        (static_cast<float>(x) + 0.5f) * size - halfW,
                        yBase,
                        (static_cast<float>(y) + 0.5f) * size - halfH);
                }
            }
        }
        if (positions.empty())
            return;

        const ECS::EntityHandle group = CreateGroupEntity(world, root, layerName, order);
        ++report.EntitiesSpawned;

        if (!overrideAsset.IsNull())
        {
            for (std::size_t i = 0; i < positions.size(); ++i)
            {
                const Components::Transform xf = Components::Transform::FromTRS(
                    Mathematics::WorldPosition::FromVector3(positions[i]),
                    Mathematics::Quaternion::Identity(),
                    Mathematics::Vector3(1.0f, 1.0f, 1.0f));
                SpawnModelOrPrefab(world, registry, group, layerName + "_" + std::to_string(i),
                                   static_cast<int32_t>(i), overrideAsset, overrides.TileMaterialAsset, xf, tileBounds);
                ++report.TilesSpawned;
                ++report.EntitiesSpawned;
            }
        }
        else
        {
            ObjWriter obj;
            const float hs = size * 0.5f * boxHalfScale;
            for (const Mathematics::Vector3& p : positions)
            {
                obj.AddBox(p.x, p.y + height * 0.5f, p.z, hs, height * 0.5f, hs);
                ++report.TilesSpawned;
            }
            const std::filesystem::path objPath = outputAssetDir / objFile;
            const std::filesystem::path matPath = outputAssetDir / matFile;
            if (WriteTextFile(objPath, obj.Finish(layerName, matName)))
                filesToRegister.push_back(objPath);
            if (overrides.TileMaterialAsset.IsNull() &&
                WriteTextFile(matPath, MakePbrMaterialJson(matName, r, g, b, 0.78f, 0.0f)))
                filesToRegister.push_back(matPath);

            const GUID matGuid = !overrides.TileMaterialAsset.IsNull()
                ? overrides.TileMaterialAsset
                : ResolveOrDeriveGuid(registry, matPath);
            SpawnModelOrPrefab(world, registry, group, layerName + "_Mesh", 0,
                               ResolveOrDeriveGuid(registry, objPath), matGuid, {}, MakeBounds(obj.MinPt, obj.MaxPt));
            report.MeshTriangles += obj.TriangleCount;
            ++report.EntitiesSpawned;
        }
    };

    buildLayer("Terrain", overrides.TerrainTileAsset, "tilemap_terrain.obj", "tilemap_terrain.mat", "TerrainMat",
               0.0f, elev, 0.98f, 0.34f, 0.62f, 0.30f, 0);
    buildLayer("Edge", overrides.EdgeTileAsset, "tilemap_edge.obj", "tilemap_edge.mat", "EdgeMat",
               elev, elev * 0.6f, 0.92f, 0.76f, 0.68f, 0.44f, 1);
    buildLayer("Props", overrides.PropTileAsset, "tilemap_props.obj", "tilemap_props.mat", "PropsMat",
               elev, elev * 1.4f, 0.32f, 0.42f, 0.74f, 0.86f, 2);

    if (!filesToRegister.empty())
    {
        if (registerAssets)
            registerAssets(filesToRegister);
        report.WrittenFiles = std::move(filesToRegister);
    }

    report.Summary = "Spawned automapped tilemap (" + std::to_string(report.TilesSpawned) + " tiles)";
    return report;
}

} // namespace GameEngine::PixelAndTileTools
