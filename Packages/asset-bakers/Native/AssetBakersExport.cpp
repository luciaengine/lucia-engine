#include "AssetBakersExport.h"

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
#include "Image/Encode.h"
#include "Mathematics/Quaternion.h"
#include "Rendering/Materials/MaterialDocument.h"
#include "Scene/PrefabAuthoring.h"

#include <nlohmann/json.hpp>

#include <algorithm>
#include <array>
#include <cctype>
#include <cmath>
#include <cstdint>
#include <cstring>
#include <fstream>
#include <iomanip>
#include <limits>
#include <numbers>
#include <sstream>
#include <unordered_map>

namespace GameEngine::AssetBakers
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

std::uint8_t LinearToSrgbByte(float v)
{
    v = std::clamp(std::isfinite(v) ? v : 0.0f, 0.0f, 1.0f);
    const float srgb = (v <= 0.0031308f) ? (v * 12.92f) : (1.055f * std::pow(v, 1.0f / 2.4f) - 0.055f);
    return static_cast<std::uint8_t>(std::clamp(static_cast<int>(srgb * 255.0f + 0.5f), 0, 255));
}

std::uint8_t LinearByte(float v)
{
    v = std::clamp(std::isfinite(v) ? v : 0.0f, 0.0f, 1.0f);
    return static_cast<std::uint8_t>(std::clamp(static_cast<int>(v * 255.0f + 0.5f), 0, 255));
}

bool WriteImageBufferPng(const ImageBuffer& img, const std::filesystem::path& path, bool encodeSrgb)
{
    if (!img.IsValid())
        return false;
    std::error_code ec;
    std::filesystem::create_directories(path.parent_path(), ec);
    std::vector<std::uint8_t> rgba(static_cast<std::size_t>(img.Width) * img.Height * 4u, 255u);
    for (std::size_t i = 0; i < img.Pixels.size(); ++i)
    {
        const ColorLinear& c = img.Pixels[i];
        rgba[i * 4u + 0u] = encodeSrgb ? LinearToSrgbByte(c.r) : LinearByte(c.r);
        rgba[i * 4u + 1u] = encodeSrgb ? LinearToSrgbByte(c.g) : LinearByte(c.g);
        rgba[i * 4u + 2u] = encodeSrgb ? LinearToSrgbByte(c.b) : LinearByte(c.b);
        rgba[i * 4u + 3u] = LinearByte(c.a);
    }
    return Image::WritePngFile(path, rgba, img.Width, img.Height);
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
    return GUID::Derive(GUID::Null(), "asset-bakers:" + path.generic_string());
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

Components::LocalBounds ComputeMeshBounds(const MeshData& mesh)
{
    Mathematics::Vector3 minPt(std::numeric_limits<float>::max(),
                               std::numeric_limits<float>::max(),
                               std::numeric_limits<float>::max());
    Mathematics::Vector3 maxPt(std::numeric_limits<float>::lowest(),
                               std::numeric_limits<float>::lowest(),
                               std::numeric_limits<float>::lowest());
    for (const Mathematics::Vector3& p : mesh.Positions)
        ExpandBounds(minPt, maxPt, p);
    return MakeBounds(minPt, maxPt);
}

std::string WriteMeshDataToObjString(const MeshData& mesh,
                                     const std::string& objectName,
                                     const std::string& materialName)
{
    std::ostringstream v, vt, vn, f;
    v << std::fixed << std::setprecision(4);
    vt << std::fixed << std::setprecision(4);
    vn << std::fixed << std::setprecision(4);

    for (std::size_t i = 0; i < mesh.Positions.size(); ++i)
    {
        const Mathematics::Vector3& p = mesh.Positions[i];
        const Mathematics::Vector3 n = (i < mesh.Normals.size())
            ? mesh.Normals[i]
            : Mathematics::Vector3(0.0f, 1.0f, 0.0f);
        const Mathematics::Vector2 uv = (i < mesh.TexCoords.size())
            ? mesh.TexCoords[i]
            : Mathematics::Vector2(0.0f, 0.0f);
        // Match engine OBJ importer Z-flip convention.
        v << "v " << p.x << " " << p.y << " " << -p.z << "\n";
        vt << "vt " << uv.x << " " << (1.0f - uv.y) << "\n";
        vn << "vn " << n.x << " " << n.y << " " << -n.z << "\n";
    }
    for (std::size_t i = 0; i + 2u < mesh.Indices.size(); i += 3u)
    {
        const std::uint32_t i0 = mesh.Indices[i] + 1u;
        const std::uint32_t i1 = mesh.Indices[i + 1u] + 1u;
        const std::uint32_t i2 = mesh.Indices[i + 2u] + 1u;
        f << "f " << i0 << "/" << i0 << "/" << i0 << " "
          << i2 << "/" << i2 << "/" << i2 << " "
          << i1 << "/" << i1 << "/" << i1 << "\n";
    }
    return "o " + objectName + "\nusemtl " + materialName + "\n" +
           v.str() + vt.str() + vn.str() + f.str();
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

std::string SanitizeFileToken(const std::string& raw)
{
    std::string out;
    out.reserve(raw.size());
    for (char c : raw)
    {
        if (std::isalnum(static_cast<unsigned char>(c)) || c == '_' || c == '-')
            out.push_back(static_cast<char>(std::tolower(static_cast<unsigned char>(c))));
        else if (c == ' ')
            out.push_back('_');
    }
    return out.empty() ? "item" : out;
}

Mathematics::Quaternion RotationFromUpToAxis(const Mathematics::Vector3& axis)
{
    Mathematics::Vector3 target = axis;
    const float len = target.Length();
    if (len <= 1e-5f)
        return Mathematics::Quaternion::Identity();
    target = target * (1.0f / len);
    const Mathematics::Vector3 up(0.0f, 1.0f, 0.0f);
    const float d = std::clamp(Mathematics::Vector3::Dot(up, target), -1.0f, 1.0f);
    if (d > 0.9999f)
        return Mathematics::Quaternion::Identity();
    if (d < -0.9999f)
        return Mathematics::Quaternion::FromAxisAngle(Mathematics::Vector3(1.0f, 0.0f, 0.0f), kPi);
    Mathematics::Vector3 cross = Mathematics::Vector3::Cross(up, target);
    const float clen = cross.Length();
    if (clen <= 1e-5f)
        return Mathematics::Quaternion::Identity();
    cross = cross * (1.0f / clen);
    return Mathematics::Quaternion::FromAxisAngle(cross, std::acos(d));
}

MeshData BuildAnalyticPrimitiveMesh(const FittedPrimitive& p)
{
    switch (p.Type)
    {
    case PrimitiveType::Plane:
        return MakeUnitPlaneMesh(2);
    case PrimitiveType::Sphere:
        return MakeSphereMesh(std::max(0.1f, p.Radius), 14, 20);
    case PrimitiveType::Cylinder:
        return MakeCylinderMesh(std::max(0.05f, p.Radius), std::max(0.2f, p.Radius * 2.5f), 20, true);
    case PrimitiveType::Cone:
    {
        const float halfAngle = std::clamp(p.HalfAngleRadians, 0.08f, 1.35f);
        const float height = 1.6f;
        const float radius = std::clamp(std::tan(halfAngle) * height, 0.1f, 3.0f);
        return MakeConeMesh(radius, height, 20, true);
    }
    case PrimitiveType::Torus:
        return MakeTorusMesh(std::max(0.15f, p.Radius), std::max(0.04f, p.SecondaryRadius), 24, 14);
    case PrimitiveType::Unknown:
        break;
    }
    return MakeBoxMesh(0.5f, 0.5f, 0.5f);
}

std::array<float, 3> PrimitiveColor(PrimitiveType type)
{
    switch (type)
    {
    case PrimitiveType::Plane: return {0.32f, 0.65f, 0.90f};
    case PrimitiveType::Sphere: return {0.92f, 0.56f, 0.28f};
    case PrimitiveType::Cylinder: return {0.34f, 0.78f, 0.54f};
    case PrimitiveType::Cone: return {0.86f, 0.42f, 0.76f};
    case PrimitiveType::Torus: return {0.94f, 0.80f, 0.30f};
    case PrimitiveType::Unknown: break;
    }
    return {0.72f, 0.72f, 0.72f};
}

} // namespace

const char* BakerSampleMeshLabel(BakerSampleMesh sample)
{
    switch (sample)
    {
    case BakerSampleMesh::CreaseCorner: return "Crease Corner";
    case BakerSampleMesh::Torus: return "Torus";
    case BakerSampleMesh::Cylinder: return "Cylinder";
    case BakerSampleMesh::Sphere: return "Sphere";
    case BakerSampleMesh::Cone: return "Cone";
    case BakerSampleMesh::Box: return "Box";
    }
    return "Crease Corner";
}

MeshData BuildSampleMesh(BakerSampleMesh sample)
{
    switch (sample)
    {
    case BakerSampleMesh::CreaseCorner: return MakeCreaseCornerMesh();
    case BakerSampleMesh::Torus: return MakeTorusMesh(1.0f, 0.32f, 28, 16);
    case BakerSampleMesh::Cylinder: return MakeCylinderMesh(0.75f, 1.8f, 24, true);
    case BakerSampleMesh::Sphere: return MakeSphereMesh(1.0f, 16, 24);
    case BakerSampleMesh::Cone: return MakeConeMesh(0.8f, 1.6f, 24, true);
    case BakerSampleMesh::Box: return MakeBoxMesh(1.2f, 0.9f, 1.5f);
    }
    return MakeCreaseCornerMesh();
}

void AssetBakerIoSettings::Sanitize()
{
    ExportResolution = std::clamp(ExportResolution, 32, 512);
}

bool TryLoadMeshDataFromObjFile(const std::filesystem::path& objPath, MeshData& outMesh)
{
    std::ifstream in(objPath);
    if (!in.is_open())
        return false;

    std::vector<Mathematics::Vector3> rawPos;
    std::vector<Mathematics::Vector3> rawNorm;
    std::vector<Mathematics::Vector2> rawUv;
    MeshData built;
    std::unordered_map<std::string, std::uint32_t> dedup;

    auto resolveIndex = [](const std::string& token, std::size_t count) -> int {
        if (token.empty())
            return -1;
        const int idx = std::stoi(token);
        if (idx > 0 && static_cast<std::size_t>(idx) <= count)
            return idx - 1;
        if (idx < 0 && static_cast<std::size_t>(-idx) <= count)
            return static_cast<int>(count) + idx;
        return -1;
    };

    std::string line;
    while (std::getline(in, line))
    {
        if (line.empty() || line[0] == '#')
            continue;
        std::istringstream ss(line);
        std::string head;
        ss >> head;
        if (head == "v")
        {
            float x = 0, y = 0, z = 0;
            if (ss >> x >> y >> z)
                rawPos.emplace_back(x, y, -z);
        }
        else if (head == "vt")
        {
            float u = 0, v = 0;
            if (ss >> u >> v)
                rawUv.emplace_back(u, 1.0f - v);
        }
        else if (head == "vn")
        {
            float x = 0, y = 0, z = 0;
            if (ss >> x >> y >> z)
                rawNorm.emplace_back(x, y, -z);
        }
        else if (head == "f")
        {
            std::vector<std::uint32_t> poly;
            std::string tok;
            while (ss >> tok)
            {
                const auto it = dedup.find(tok);
                if (it != dedup.end())
                {
                    poly.push_back(it->second);
                    continue;
                }
                const std::size_t s1 = tok.find('/');
                const std::size_t s2 = (s1 != std::string::npos) ? tok.find('/', s1 + 1u) : std::string::npos;
                const std::string pStr = tok.substr(0u, s1);
                const std::string tStr = (s1 != std::string::npos)
                    ? tok.substr(s1 + 1u, (s2 == std::string::npos) ? std::string::npos : (s2 - s1 - 1u))
                    : "";
                const std::string nStr = (s2 != std::string::npos) ? tok.substr(s2 + 1u) : "";

                const int pi = resolveIndex(pStr, rawPos.size());
                if (pi < 0)
                    continue;
                const int ti = resolveIndex(tStr, rawUv.size());
                const int ni = resolveIndex(nStr, rawNorm.size());

                const std::uint32_t newIdx = static_cast<std::uint32_t>(built.Positions.size());
                built.Positions.push_back(rawPos[static_cast<std::size_t>(pi)]);
                built.TexCoords.push_back(ti >= 0 ? rawUv[static_cast<std::size_t>(ti)] : Mathematics::Vector2(0.0f, 0.0f));
                if (ni >= 0)
                    built.Normals.push_back(rawNorm[static_cast<std::size_t>(ni)]);
                else
                    built.Normals.emplace_back(0.0f, 1.0f, 0.0f);
                dedup.emplace(tok, newIdx);
                poly.push_back(newIdx);
            }
            for (std::size_t i = 1u; i + 1u < poly.size(); ++i)
            {
                built.Indices.push_back(poly[0]);
                built.Indices.push_back(poly[i + 1u]);
                built.Indices.push_back(poly[i]);
            }
        }
    }

    if (!built.IsValid())
        return false;
    built.ComputeVertexNormalsIfMissing();
    built.Sanitize();
    outMesh = std::move(built);
    return true;
}

bool TryResolveSourceMesh(AssetRegistry* registry, const GUID& modelGuid, MeshData& outMesh)
{
    if (!registry || modelGuid.IsNull())
        return false;
    AssetMetadata meta{};
    if (!registry->TryGetAssetMetadata(modelGuid, meta) || meta.Path.empty())
        return false;
    std::filesystem::path fullPath = meta.Path;
    if (fullPath.extension() != ".obj" && fullPath.extension() != ".OBJ")
        return false;
    return TryLoadMeshDataFromObjFile(fullPath, outMesh);
}

AssetBakerExportReport RunAssetBakerAndExport(
    ECS::World* world,
    const AssetBakersSettings& rawSettings,
    const AssetBakerIoSettings& rawIo,
    const std::filesystem::path& outputAssetDir,
    const RegisterAssetsFn& registerAssets,
    AssetRegistry* registry,
    const MeshData* explicitMesh,
    const Components::Transform& rootTransform)
{
    AssetBakersSettings settings = rawSettings;
    settings.Sanitize();
    AssetBakerIoSettings io = rawIo;
    io.Sanitize();

    AssetBakerExportReport report;
    std::error_code ec;
    std::filesystem::create_directories(outputAssetDir, ec);
    std::vector<std::filesystem::path> filesToRegister;

    MeshData sourceMesh;
    std::string sampleLabel = SanitizeFileToken(BakerSampleMeshLabel(io.SampleMesh));
    if (explicitMesh && explicitMesh->IsValid())
    {
        sourceMesh = *explicitMesh;
        sampleLabel = "source_model";
    }
    else if (TryResolveSourceMesh(registry, io.SourceModelAsset, sourceMesh))
    {
        sampleLabel = "source_model";
    }
    else
    {
        sourceMesh = BuildSampleMesh(io.SampleMesh);
    }

    const bool canSpawn = (world != nullptr && io.SpawnInScene);

    if (settings.Mode == BakerMode::MeshTextureBaking)
    {
        MeshBakeParams p = settings.MeshBake;
        p.AtlasWidth = static_cast<std::uint32_t>(io.ExportResolution);
        p.AtlasHeight = static_cast<std::uint32_t>(io.ExportResolution);
        const MeshBakeResult baked = BakeMeshTextures(sourceMesh, p);

        const std::filesystem::path aoPath = outputAssetDir / "mesh_ao.png";
        const std::filesystem::path curvPath = outputAssetDir / "mesh_curvature.png";
        const std::filesystem::path albedoPath = outputAssetDir / "mesh_albedo.png";
        const std::filesystem::path emisPath = outputAssetDir / "mesh_emission.png";
        if (WriteImageBufferPng(baked.AmbientOcclusion, aoPath, false))
        {
            filesToRegister.push_back(aoPath);
            ++report.TexturesWritten;
        }
        if (WriteImageBufferPng(baked.Curvature, curvPath, false))
        {
            filesToRegister.push_back(curvPath);
            ++report.TexturesWritten;
        }
        if (WriteImageBufferPng(baked.Albedo, albedoPath, true))
        {
            filesToRegister.push_back(albedoPath);
            ++report.TexturesWritten;
        }
        if (WriteImageBufferPng(baked.Emission, emisPath, true))
        {
            filesToRegister.push_back(emisPath);
            ++report.TexturesWritten;
        }

        const std::filesystem::path objPath = outputAssetDir / "baked_source.obj";
        const std::filesystem::path matPath = outputAssetDir / "baked_mesh.mat";
        const bool useAlbedo = p.BakeAlbedo && std::filesystem::exists(albedoPath);
        const std::filesystem::path boundTex = useAlbedo ? albedoPath : aoPath;
        const GUID texGuid = ResolveOrDeriveGuid(registry, boundTex);

        if (WriteTextFile(objPath, WriteMeshDataToObjString(sourceMesh, "BakedMesh", "BakedMeshMat")))
            filesToRegister.push_back(objPath);
        if (io.MaterialOverrideAsset.IsNull() &&
            WriteTextFile(matPath, MakePbrMaterialJson("BakedMeshMat", 1.0f, 1.0f, 1.0f, 0.72f, 0.0f,
                                                       boundTex.filename().string(), texGuid)))
            filesToRegister.push_back(matPath);

        if (canSpawn)
        {
            const GUID modelGuid = !io.ReplacementPrimitiveAsset.IsNull()
                ? io.ReplacementPrimitiveAsset
                : ResolveOrDeriveGuid(registry, objPath);
            const GUID matGuid = !io.MaterialOverrideAsset.IsNull()
                ? io.MaterialOverrideAsset
                : ResolveOrDeriveGuid(registry, matPath);
            report.RootEntity = SpawnModelOrPrefab(*world, registry, {}, "BakedMesh_" + sampleLabel, 0,
                                                   modelGuid, matGuid, rootTransform, ComputeMeshBounds(sourceMesh));
            report.EntitiesSpawned = 1;
        }

        std::ostringstream s;
        s << "Baked " << io.ExportResolution << "x" << io.ExportResolution << " ("
          << report.TexturesWritten << " PNGs, mean AO " << std::fixed << std::setprecision(2) << baked.MeanAo << ")";
        report.Summary = s.str();
    }
    else if (settings.Mode == BakerMode::MultiviewTextureBaking)
    {
        MultiviewBakeParams p = settings.MultiviewBake;
        p.AtlasWidth = static_cast<std::uint32_t>(io.ExportResolution);
        p.AtlasHeight = static_cast<std::uint32_t>(io.ExportResolution);

        const std::uint32_t viewRes = std::clamp(static_cast<std::uint32_t>(io.ExportResolution / 2), 32u, 128u);
        const std::vector<CameraView> views = {
            RenderSyntheticCameraView(sourceMesh, {0.0f, 0.0f, 3.2f}, {0.0f, 0.0f, 0.0f}, viewRes, viewRes, ColorLinear(0.86f, 0.44f, 0.36f, 1.0f)),
            RenderSyntheticCameraView(sourceMesh, {0.0f, 0.0f, -3.2f}, {0.0f, 0.0f, 0.0f}, viewRes, viewRes, ColorLinear(0.36f, 0.62f, 0.88f, 1.0f)),
            RenderSyntheticCameraView(sourceMesh, {3.2f, 0.0f, 0.0f}, {0.0f, 0.0f, 0.0f}, viewRes, viewRes, ColorLinear(0.42f, 0.82f, 0.56f, 1.0f)),
            RenderSyntheticCameraView(sourceMesh, {-3.2f, 0.0f, 0.0f}, {0.0f, 0.0f, 0.0f}, viewRes, viewRes, ColorLinear(0.88f, 0.78f, 0.34f, 1.0f)),
            RenderSyntheticCameraView(sourceMesh, {0.0f, 3.2f, 0.2f}, {0.0f, 0.0f, 0.0f}, viewRes, viewRes, ColorLinear(0.82f, 0.82f, 0.90f, 1.0f)),
            RenderSyntheticCameraView(sourceMesh, {0.0f, -3.2f, 0.2f}, {0.0f, 0.0f, 0.0f}, viewRes, viewRes, ColorLinear(0.48f, 0.42f, 0.56f, 1.0f)),
        };
        const MultiviewBakeResult baked = BakeMultiviewTextures(sourceMesh, views, p);

        const std::filesystem::path texPath = outputAssetDir / "multiview_albedo.png";
        const std::filesystem::path objPath = outputAssetDir / "multiview_mesh.obj";
        const std::filesystem::path matPath = outputAssetDir / "multiview_baked.mat";
        if (WriteImageBufferPng(baked.Albedo, texPath, true))
        {
            filesToRegister.push_back(texPath);
            ++report.TexturesWritten;
        }
        if (WriteTextFile(objPath, WriteMeshDataToObjString(sourceMesh, "MultiviewBaked", "MultiviewMat")))
            filesToRegister.push_back(objPath);
        const GUID texGuid = ResolveOrDeriveGuid(registry, texPath);
        if (io.MaterialOverrideAsset.IsNull() &&
            WriteTextFile(matPath, MakePbrMaterialJson("MultiviewMat", 1.0f, 1.0f, 1.0f, 0.68f, 0.0f,
                                                       texPath.filename().string(), texGuid)))
            filesToRegister.push_back(matPath);

        if (canSpawn)
        {
            const GUID modelGuid = !io.ReplacementPrimitiveAsset.IsNull()
                ? io.ReplacementPrimitiveAsset
                : ResolveOrDeriveGuid(registry, objPath);
            const GUID matGuid = !io.MaterialOverrideAsset.IsNull()
                ? io.MaterialOverrideAsset
                : ResolveOrDeriveGuid(registry, matPath);
            report.RootEntity = SpawnModelOrPrefab(*world, registry, {}, "MultiviewBaked_" + sampleLabel, 0,
                                                   modelGuid, matGuid, rootTransform, ComputeMeshBounds(sourceMesh));
            report.EntitiesSpawned = 1;
        }

        std::ostringstream s;
        s << "Multiview baked " << io.ExportResolution << "x" << io.ExportResolution
          << " (" << baked.DirectObservedTexels << " direct, " << baked.InpaintedTexels << " inpainted)";
        report.Summary = s.str();
    }
    else if (settings.Mode == BakerMode::LayeredArtAutoRigging)
    {
        const std::vector<ArtLayer> layers = MakeSampleLayeredCharacter();
        const RigPlan plan = BuildLayeredArtRigPlan(layers, settings.AutoRig);

        nlohmann::json j;
        j["totalLayers"] = plan.TotalLayerCount;
        j["matchedLayers"] = plan.MatchedLayerCount;
        j["bones"] = nlohmann::json::array();
        for (const RigBone& b : plan.Bones)
        {
            j["bones"].push_back({
                {"id", b.Id},
                {"name", b.Name},
                {"parentId", b.ParentId},
                {"part", SemanticPartLabel(b.Part)},
                {"side", BodySideLabel(b.Side)},
                {"pivot", {b.Pivot.x, b.Pivot.y}},
                {"tip", {b.Tip.x, b.Tip.y}},
                {"length", b.Length},
                {"restAngleRad", b.RestAngleRadians},
            });
        }
        j["bindings"] = nlohmann::json::array();
        for (const LayerBinding& lb : plan.LayerBindings)
        {
            j["bindings"].push_back({
                {"layerIndex", lb.LayerIndex},
                {"layerName", lb.LayerName},
                {"boneId", lb.BoneId},
                {"localOffset", {lb.LocalOffset.x, lb.LocalOffset.y}},
                {"drawOrderIndex", lb.DrawOrderIndex},
            });
        }
        j["drawOrder"] = plan.DrawOrder;

        const std::filesystem::path jsonPath = outputAssetDir / "rig_plan.json";
        if (WriteTextFile(jsonPath, j.dump(2) + "\n"))
        {
            filesToRegister.push_back(jsonPath);
            ++report.JsonFilesWritten;
        }

        std::uint32_t compW = 0;
        std::uint32_t compH = 0;
        std::vector<std::filesystem::path> layerPaths(layers.size());
        for (std::size_t i = 0; i < layers.size(); ++i)
        {
            const ArtLayer& layer = layers[i];
            compW = std::max(compW, layer.Width);
            compH = std::max(compH, layer.Height);
            const std::filesystem::path lp = outputAssetDir / ("layer_" + SanitizeFileToken(layer.Name) + ".png");
            if (layer.IsValid() && Image::WritePngFile(lp, layer.Rgba, layer.Width, layer.Height))
            {
                layerPaths[i] = lp;
                filesToRegister.push_back(lp);
                ++report.TexturesWritten;
            }
        }

        if (compW > 0 && compH > 0)
        {
            std::vector<std::uint8_t> comp(static_cast<std::size_t>(compW) * compH * 4u, 0u);
            for (const std::uint32_t idx : plan.DrawOrder)
            {
                if (idx >= layers.size() || !layers[idx].IsValid())
                    continue;
                const ArtLayer& l = layers[idx];
                for (std::uint32_t y = 0; y < l.Height; ++y)
                {
                    for (std::uint32_t x = 0; x < l.Width; ++x)
                    {
                        const std::size_t si = (static_cast<std::size_t>(y) * l.Width + x) * 4u;
                        const float sa = static_cast<float>(l.Rgba[si + 3u]) / 255.0f;
                        if (sa <= 0.0f)
                            continue;
                        const std::size_t di = (static_cast<std::size_t>(y) * compW + x) * 4u;
                        const float da = static_cast<float>(comp[di + 3u]) / 255.0f;
                        const float outA = sa + da * (1.0f - sa);
                        for (int c = 0; c < 3; ++c)
                        {
                            const float sc = static_cast<float>(l.Rgba[si + c]);
                            const float dc = static_cast<float>(comp[di + c]);
                            comp[di + c] = static_cast<std::uint8_t>(std::clamp((sc * sa + dc * da * (1.0f - sa)) / std::max(outA, 1e-5f), 0.0f, 255.0f));
                        }
                        comp[di + 3u] = static_cast<std::uint8_t>(std::clamp(outA * 255.0f, 0.0f, 255.0f));
                    }
                }
            }
            const std::filesystem::path compPath = outputAssetDir / "character_composite.png";
            if (Image::WritePngFile(compPath, comp, compW, compH))
            {
                filesToRegister.push_back(compPath);
                ++report.TexturesWritten;
            }
        }

        if (canSpawn)
        {
            const ECS::EntityHandle root = CreateGroupEntity(*world, {}, "AutoRig_Character", 0, rootTransform);
            report.RootEntity = root;
            report.EntitiesSpawned = 1;

            std::unordered_map<std::int32_t, ECS::EntityHandle> boneEntities;
            std::unordered_map<std::int32_t, Mathematics::Vector2> bonePivots;
            constexpr float kPxToWorld = 0.03f;

            for (const RigBone& bone : plan.Bones)
            {
                Mathematics::Vector2 rel = bone.Pivot;
                ECS::EntityHandle parent = root;
                if (bone.ParentId >= 0)
                {
                    if (const auto pit = boneEntities.find(bone.ParentId); pit != boneEntities.end())
                        parent = pit->second;
                    if (const auto pvit = bonePivots.find(bone.ParentId); pvit != bonePivots.end())
                        rel = bone.Pivot - pvit->second;
                }
                const Components::Transform boneXf = Components::Transform::FromTRS(
                    Mathematics::WorldPosition::FromVector3(Mathematics::Vector3(rel.x * kPxToWorld, rel.y * kPxToWorld, 0.0f)),
                    Mathematics::Quaternion::Identity(),
                    Mathematics::Vector3(1.0f, 1.0f, 1.0f));
                const ECS::EntityHandle be = CreateGroupEntity(*world, parent, "Bone_" + bone.Name, bone.Id, boneXf);
                if (!io.ReplacementPrimitiveAsset.IsNull())
                {
                    SpawnModelOrPrefab(*world, registry, be, "Marker_" + bone.Name, 0,
                                       io.ReplacementPrimitiveAsset, io.MaterialOverrideAsset,
                                       {}, MakeBounds({-0.1f, -0.1f, -0.1f}, {0.1f, 0.1f, 0.1f}));
                    ++report.EntitiesSpawned;
                }
                boneEntities.emplace(bone.Id, be);
                bonePivots.emplace(bone.Id, bone.Pivot);
                ++report.EntitiesSpawned;
            }

            for (const LayerBinding& lb : plan.LayerBindings)
            {
                if (lb.LayerIndex >= layerPaths.size() || layerPaths[lb.LayerIndex].empty())
                    continue;
                ECS::EntityHandle parent = root;
                if (const auto bit = boneEntities.find(lb.BoneId); bit != boneEntities.end())
                    parent = bit->second;
                const ECS::EntityHandle se = CreateGroupEntity(*world, parent, "Layer_" + lb.LayerName,
                                                               static_cast<int32_t>(lb.DrawOrderIndex));
                Components::Sprite2D sp{};
                sp.Texture.Set(ResolveOrDeriveGuid(registry, layerPaths[lb.LayerIndex]));
                sp.PixelsPerUnit = 32.0f;
                world->AddComponentImmediate<Components::Sprite2D>(se, sp);
                ++report.EntitiesSpawned;
            }
        }

        std::ostringstream s;
        s << "Auto-rig exported " << plan.Bones.size() << " bone(s), "
          << report.TexturesWritten << " PNG(s), and rig_plan.json";
        report.Summary = s.str();
    }
    else // CadPrimitiveFitting
    {
        const CadFitResult fit = FitCadPrimitives(sourceMesh, settings.CadFit);
        nlohmann::json j;
        j["totalRmsError"] = fit.TotalRmsError;
        j["totalCoveragePercent"] = fit.TotalCoveragePercent;
        j["absoluteTolerance"] = fit.AbsoluteTolerance;
        j["primitives"] = nlohmann::json::array();
        for (const FittedPrimitive& p : fit.Primitives)
        {
            j["primitives"].push_back({
                {"type", PrimitiveTypeLabel(p.Type)},
                {"origin", {p.Origin.x, p.Origin.y, p.Origin.z}},
                {"axis", {p.Axis.x, p.Axis.y, p.Axis.z}},
                {"radius", p.Radius},
                {"secondaryRadius", p.SecondaryRadius},
                {"halfAngleRadians", p.HalfAngleRadians},
                {"rmsError", p.RmsError},
                {"coveragePercent", p.CoveragePercent},
            });
        }

        const std::filesystem::path jsonPath = outputAssetDir / "cad_fit_report.json";
        if (WriteTextFile(jsonPath, j.dump(2) + "\n"))
        {
            filesToRegister.push_back(jsonPath);
            ++report.JsonFilesWritten;
        }

        if (canSpawn)
        {
            const ECS::EntityHandle root = CreateGroupEntity(*world, {}, "CadFitted_" + sampleLabel, 0, rootTransform);
            report.RootEntity = root;
            report.EntitiesSpawned = 1;

            for (std::size_t i = 0; i < fit.Primitives.size(); ++i)
            {
                const FittedPrimitive& prim = fit.Primitives[i];
                const std::string label = std::string(PrimitiveTypeLabel(prim.Type)) + "_" + std::to_string(i);
                const MeshData primMesh = BuildAnalyticPrimitiveMesh(prim);
                const std::filesystem::path objPath = outputAssetDir / ("cad_prim_" + std::to_string(i) + ".obj");
                const std::filesystem::path matPath = outputAssetDir / ("cad_prim_" + std::to_string(i) + ".mat");
                const auto rgb = PrimitiveColor(prim.Type);
                if (io.ReplacementPrimitiveAsset.IsNull() &&
                    WriteTextFile(objPath, WriteMeshDataToObjString(primMesh, label, label + "Mat")))
                    filesToRegister.push_back(objPath);
                if (io.MaterialOverrideAsset.IsNull() &&
                    WriteTextFile(matPath, MakePbrMaterialJson(label + "Mat", rgb[0], rgb[1], rgb[2], 0.45f, 0.15f)))
                    filesToRegister.push_back(matPath);

                const GUID modelGuid = !io.ReplacementPrimitiveAsset.IsNull()
                    ? io.ReplacementPrimitiveAsset
                    : ResolveOrDeriveGuid(registry, objPath);
                const GUID matGuid = !io.MaterialOverrideAsset.IsNull()
                    ? io.MaterialOverrideAsset
                    : ResolveOrDeriveGuid(registry, matPath);
                const Components::Transform xf = Components::Transform::FromTRS(
                    Mathematics::WorldPosition::FromVector3(prim.Origin),
                    RotationFromUpToAxis(prim.Axis),
                    Mathematics::Vector3(1.0f, 1.0f, 1.0f));
                SpawnModelOrPrefab(*world, registry, root, label, static_cast<int32_t>(i),
                                   modelGuid, matGuid, xf, ComputeMeshBounds(primMesh));
                ++report.EntitiesSpawned;
            }
        }

        std::ostringstream s;
        s << "Fitted " << fit.Primitives.size() << " primitive(s) ("
          << std::fixed << std::setprecision(1) << fit.TotalCoveragePercent << "% coverage)";
        report.Summary = s.str();
    }

    if (!filesToRegister.empty())
    {
        if (registerAssets)
            registerAssets(filesToRegister);
        report.WrittenFiles = std::move(filesToRegister);
    }

    return report;
}

} // namespace GameEngine::AssetBakers
