#include "SpecialtyShowcaseSceneBuilder.h"

#include "AssetCore/AssetTypes.h"
#include "Assets/AssetRegistry.h"
#include "Assets/MaterialAsset.h"
#include "Components/Hierarchy.h"
#include "Components/Name.h"
#include "Components/Rendering/Camera.h"
#include "Components/Rendering/Light.h"
#include "Components/Rendering/LocalBounds.h"
#include "Components/Rendering/MeshRenderer.h"
#include "Components/Rendering/Sprite2D.h"
#include "ECS/ECSTemplates.h"
#include "ECS/Entity.h"
#include "ECS/World.h"
#include "ECS/WorldTemplateImplementations.inl"
#include "GameplaySystemsAndTools.h"
#include "Image/Encode.h"
#include "Mathematics/Quaternion.h"
#include "MediaAndSprites.h"
#include "OpticalAndSpectral.h"
#include "PhysicsCameraAndGeometry.h"
#include "Rendering/Materials/MaterialDocument.h"
#include "Scene/PrefabAuthoring.h"
#include "SpecialtyShowcaseCatalog.h"

#include <nlohmann/json.hpp>

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstring>
#include <fstream>
#include <iomanip>
#include <limits>
#include <numbers>
#include <sstream>

namespace GameEngine::SpecialtyShowcase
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

std::string CleanSlug(const char* slug)
{
    std::string out;
    if (!slug)
        return "demo";
    for (const char* p = slug; *p != '\0'; ++p)
    {
        if (*p == '/' || *p == '\\' || *p == ' ')
        {
            if (!out.empty() && out.back() != '_')
                out.push_back('_');
        }
        else
        {
            out.push_back(*p);
        }
    }
    return out.empty() ? "demo" : out;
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

std::uint8_t ToSrgbByte(float v)
{
    v = std::clamp(std::isfinite(v) ? v : 0.0f, 0.0f, 1.0f);
    const float s = (v <= 0.0031308f) ? (v * 12.92f) : (1.055f * std::pow(v, 1.0f / 2.4f) - 0.055f);
    return static_cast<std::uint8_t>(std::clamp(static_cast<int>(s * 255.0f + 0.5f), 0, 255));
}

bool WriteSimpleImagePng(const SimpleImage& img, const std::filesystem::path& path)
{
    if (!img.IsValid())
        return false;
    std::error_code ec;
    std::filesystem::create_directories(path.parent_path(), ec);
    std::vector<std::uint8_t> rgba(static_cast<std::size_t>(img.Width) * img.Height * 4u, 255u);
    for (std::size_t i = 0; i < img.Pixels.size(); ++i)
    {
        rgba[i * 4u + 0u] = ToSrgbByte(img.Pixels[i].r);
        rgba[i * 4u + 1u] = ToSrgbByte(img.Pixels[i].g);
        rgba[i * 4u + 2u] = ToSrgbByte(img.Pixels[i].b);
        rgba[i * 4u + 3u] = static_cast<std::uint8_t>(
            std::clamp(static_cast<int>(img.Pixels[i].a * 255.0f + 0.5f), 0, 255));
    }
    return Image::WritePngFile(path, rgba, static_cast<std::uint32_t>(img.Width),
                               static_cast<std::uint32_t>(img.Height));
}

std::string MakePbrMaterialJson(const std::string& name,
                                float r, float g, float b,
                                float roughness, float metallic,
                                bool emissive = false,
                                float emissiveLum = 12.0f,
                                const std::string& albedoTexName = {},
                                const GUID& albedoTexGuid = {})
{
    MaterialDocument doc = MaterialDocument::CreateDefaultPBR(name);
    doc.properties["baseColor"] = std::vector<float>{r, g, b, 1.0f};
    doc.properties["roughness"] = roughness;
    doc.properties["metallic"] = metallic;
    if (emissive)
    {
        doc.properties["emissive"] = std::vector<float>{r, g, b};
        doc.properties["emissionLuminance"] = emissiveLum;
    }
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
    return GUID::Derive(GUID::Null(), "specialty-showcase:" + path.generic_string());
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

    void AddQuad(const Mathematics::Vector3& p0, const Mathematics::Vector3& p1,
                 const Mathematics::Vector3& p2, const Mathematics::Vector3& p3,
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

    void AddRing(float innerR, float outerR, float y, int segs)
    {
        for (int i = 0; i < segs; ++i)
        {
            const float a0 = (static_cast<float>(i) / segs) * 2.0f * kPi;
            const float a1 = (static_cast<float>(i + 1) / segs) * 2.0f * kPi;
            const float c0 = std::cos(a0), s0 = std::sin(a0);
            const float c1 = std::cos(a1), s1 = std::sin(a1);
            AddQuad({c0 * innerR, y, s0 * innerR},
                    {c0 * outerR, y, s0 * outerR},
                    {c1 * outerR, y, s1 * outerR},
                    {c1 * innerR, y, s1 * innerR},
                    {0.0f, 1.0f, 0.0f});
        }
    }

    void AddSphere(float cx, float cy, float cz, float r, int stacks, int slices)
    {
        for (int st = 0; st < stacks; ++st)
        {
            const float p0 = (static_cast<float>(st) / stacks) * kPi;
            const float p1 = (static_cast<float>(st + 1) / stacks) * kPi;
            for (int sl = 0; sl < slices; ++sl)
            {
                const float t0 = (static_cast<float>(sl) / slices) * 2.0f * kPi;
                const float t1 = (static_cast<float>(sl + 1) / slices) * 2.0f * kPi;
                auto pt = [&](float phi, float theta) {
                    return Mathematics::Vector3(
                        cx + r * std::sin(phi) * std::cos(theta),
                        cy + r * std::cos(phi),
                        cz + r * std::sin(phi) * std::sin(theta));
                };
                const auto v0 = pt(p0, t0), v1 = pt(p0, t1), v2 = pt(p1, t1), v3 = pt(p1, t0);
                Mathematics::Vector3 n = (v0 + v1 + v2 + v3) * 0.25f - Mathematics::Vector3(cx, cy, cz);
                const float len = n.Length();
                if (len > 1e-5f) n = n * (1.0f / len);
                AddQuad(v0, v1, v2, v3, n);
            }
        }
    }

    std::string Finish(const std::string& objName, const std::string& matName) const
    {
        return "o " + objName + "\nusemtl " + matName + "\n" +
               Vertices.str() + Uvs.str() + Normals.str() + Faces.str();
    }
};

SimpleImage MakeCircleSprite(int size, float radius)
{
    SimpleImage img(size, size, ColorLinear(0.0f, 0.0f, 0.0f, 0.0f));
    const float c = 0.5f * static_cast<float>(size - 1);
    for (int y = 0; y < size; ++y)
    {
        for (int x = 0; x < size; ++x)
        {
            if (std::hypot(static_cast<float>(x) - c, static_cast<float>(y) - c) <= radius)
                img.At(x, y) = ColorLinear(0.45f, 0.78f, 0.96f, 1.0f);
        }
    }
    return img;
}

std::array<float, 3> CategoryAccent(ShowcaseCategory cat)
{
    switch (cat)
    {
    case ShowcaseCategory::OpticalAndSpectral: return {0.36f, 0.68f, 0.96f};
    case ShowcaseCategory::MediaAndSprites: return {0.92f, 0.52f, 0.78f};
    case ShowcaseCategory::PhysicsCameraAndGeometry: return {0.42f, 0.84f, 0.54f};
    case ShowcaseCategory::GameplaySystemsAndTools: return {0.96f, 0.72f, 0.30f};
    case ShowcaseCategory::All: break;
    }
    return {0.7f, 0.7f, 0.7f};
}

} // namespace

void ShowcaseSceneOverrides::Sanitize()
{
    if (!std::isfinite(DemoScale))
        DemoScale = 1.0f;
    DemoScale = std::clamp(DemoScale, 0.25f, 4.0f);
}

ShowcaseSceneSpawnReport SpawnShowcaseDemoInWorld(
    ECS::World& world,
    int catalogIndex,
    const ShowcaseSceneOverrides& rawOverrides,
    const std::filesystem::path& outputAssetDir,
    const RegisterAssetsFn& registerAssets,
    AssetRegistry* registry,
    const Components::Transform& rootTransform)
{
    const auto& catalog = GetShowcaseCatalog();
    ShowcaseSceneSpawnReport report;
    if (catalog.empty())
        return report;

    ShowcaseSceneOverrides overrides = rawOverrides;
    overrides.Sanitize();

    const int safeIdx = std::clamp(catalogIndex, 0, static_cast<int>(catalog.size()) - 1);
    const ShowcaseModuleDescriptor& mod = catalog[static_cast<std::size_t>(safeIdx)];
    const std::string slug = CleanSlug(mod.Slug);
    report.ModuleIndex = mod.Index;
    report.Slug = slug;

    const std::filesystem::path demoDir = outputAssetDir / slug;
    std::error_code ec;
    std::filesystem::create_directories(demoDir, ec);
    std::vector<std::filesystem::path> filesToRegister;

    const ShowcaseCheckResult check = mod.RunDemo ? mod.RunDemo() : ShowcaseCheckResult{false, "Missing demo runner"};
    nlohmann::json repJson;
    repJson["index"] = mod.Index;
    repJson["slug"] = mod.Slug;
    repJson["displayName"] = mod.DisplayName;
    repJson["category"] = ShowcaseCategoryLabel(mod.Category);
    repJson["description"] = mod.Description;
    repJson["passed"] = check.Passed;
    repJson["summary"] = check.Summary;
    const std::filesystem::path repPath = demoDir / (slug + "_report.json");
    if (WriteTextFile(repPath, repJson.dump(2) + "\n"))
        filesToRegister.push_back(repPath);

    const float s = overrides.DemoScale;
    const ECS::EntityHandle root = CreateGroupEntity(world, {}, "Showcase_" + slug, 0, rootTransform);
    report.RootEntity = root;
    report.EntitiesSpawned = 1;

    auto spawnMesh = [&](const std::string& name, const std::string& objFile, const std::string& matFile,
                         const ObjWriter& obj, const std::string& matJson,
                         const Components::Transform& xf, bool allowHeroOverride, int32_t order) -> ECS::EntityHandle {
        const std::filesystem::path op = demoDir / objFile;
        const std::filesystem::path mp = demoDir / matFile;
        if (WriteTextFile(op, obj.Finish(name, name + "Mat")))
            filesToRegister.push_back(op);
        const GUID matOverride = allowHeroOverride ? overrides.SurfaceMaterialAsset : GUID::Null();
        if (matOverride.IsNull() && WriteTextFile(mp, matJson))
            filesToRegister.push_back(mp);
        const GUID modelGuid = (allowHeroOverride && !overrides.SubjectAsset.IsNull())
            ? overrides.SubjectAsset
            : ResolveOrDeriveGuid(registry, op);
        const GUID matGuid = !matOverride.IsNull() ? matOverride : ResolveOrDeriveGuid(registry, mp);
        ++report.EntitiesSpawned;
        return SpawnModelOrPrefab(world, registry, root, name, order, modelGuid, matGuid, xf,
                                  MakeBounds(obj.MinPt, obj.MaxPt));
    };

    // Always spawn a subtle pedestal so every showcase module stands grounded in the viewport.
    {
        ObjWriter ped;
        ped.AddBox(0.0f, -0.1f * s, 0.0f, 1.8f * s, 0.1f * s, 1.8f * s);
        spawnMesh("Pedestal", "pedestal.obj", "pedestal.mat", ped,
                  MakePbrMaterialJson("PedestalMat", 0.22f, 0.24f, 0.28f, 0.78f, 0.08f),
                  {}, false, 0);
    }

    const auto accent = CategoryAccent(mod.Category);
    const std::string baseSlug = mod.Slug ? std::string(mod.Slug) : "";

    auto spawnTexturedCard = [&](const std::string& name, const std::string& pngName,
                                 const SimpleImage& img, bool emissive, bool addSprite2D) {
        const std::filesystem::path pngPath = demoDir / pngName;
        if (WriteSimpleImagePng(img, pngPath))
            filesToRegister.push_back(pngPath);
        const GUID texGuid = ResolveOrDeriveGuid(registry, pngPath);
        ObjWriter card;
        card.AddBox(0.0f, 1.2f * s, 0.0f, 1.2f * s, 1.2f * s, 0.04f * s);
        spawnMesh(name, name + ".obj", name + ".mat", card,
                  MakePbrMaterialJson(name + "Mat", 1.0f, 1.0f, 1.0f, 0.55f, 0.0f,
                                      emissive, 2.5f, pngName, texGuid),
                  {}, true, 1);
        if (addSprite2D)
        {
            const ECS::EntityHandle se = CreateGroupEntity(
                world, root, name + "_Sprite2D", 2,
                Components::Transform::FromTRS(
                    Mathematics::WorldPosition::FromVector3(Mathematics::Vector3(2.2f * s, 1.1f * s, 0.0f)),
                    Mathematics::Quaternion::Identity(),
                    Mathematics::Vector3(1.0f, 1.0f, 1.0f)));
            Components::Sprite2D sp{};
            sp.Texture.Set(texGuid);
            sp.PixelsPerUnit = 16.0f / s;
            world.AddComponentImmediate<Components::Sprite2D>(se, sp);
            ++report.EntitiesSpawned;
        }
    };

    if (baseSlug == "/black-hole-lensing")
    {
        BlackHoleLensingParams p;
        const auto res = EvaluateBlackHoleLensing(p);
        ObjWriter core;
        core.AddSphere(0.0f, 1.4f * s, 0.0f, 0.6f * s, 12, 18);
        spawnMesh("EventHorizon", "bh_core.obj", "bh_core.mat", core,
                  MakePbrMaterialJson("EventHorizonMat", 0.02f, 0.02f, 0.03f, 0.95f, 0.0f),
                  {}, true, 1);
        ObjWriter disk;
        disk.AddRing(0.8f * s, 2.0f * s, 0.0f, 28);
        const Components::Transform diskXf = Components::Transform::FromTRS(
            Mathematics::WorldPosition::FromVector3(Mathematics::Vector3(0.0f, 1.4f * s, 0.0f)),
            Mathematics::Quaternion::FromAxisAngle(Mathematics::Vector3(1.0f, 0.0f, 0.0f), 0.28f),
            Mathematics::Vector3(1.0f, 1.0f, 1.0f));
        spawnMesh("AccretionDisk", "bh_disk.obj", "bh_disk.mat", disk,
                  MakePbrMaterialJson("AccretionDiskMat",
                                      std::max(0.2f, res.DiskColor.r),
                                      std::max(0.15f, res.DiskColor.g),
                                      std::max(0.05f, res.DiskColor.b),
                                      0.3f, 0.0f, true, 18.0f),
                  diskXf, false, 2);
    }
    else if (baseSlug == "/procedural-nebula-skies")
    {
        SimpleImage img(32, 32);
        for (int y = 0; y < 32; ++y)
        {
            for (int x = 0; x < 32; ++x)
            {
                NebulaSkyParams np;
                np.RayDirection = Mathematics::Vector3(
                    (static_cast<float>(x) / 31.0f) * 2.0f - 1.0f,
                    (static_cast<float>(y) / 31.0f) * 2.0f - 1.0f, 0.8f);
                np.VolumeSteps = 6;
                img.At(x, y) = EvaluateNebulaSky(np).Radiance;
            }
        }
        spawnTexturedCard("NebulaBackdrop", "nebula.png", img, true, false);
    }
    else if (baseSlug == "/caustic-photon-mapping")
    {
        CausticPhotonParams cp;
        cp.GridResolution = 32;
        cp.PhotonGridSide = 24;
        const auto res = EvaluateCausticPhotonMap(cp);
        SimpleImage img(res.GridResolution, res.GridResolution);
        const float denom = std::max(0.001f, res.PeakIrradiance);
        for (int y = 0; y < res.GridResolution; ++y)
        {
            for (int x = 0; x < res.GridResolution; ++x)
            {
                const float v = res.Irradiance[static_cast<std::size_t>(y * res.GridResolution + x)] / denom;
                img.At(x, y) = ColorLinear(v * 0.45f, v * 0.85f, v, 1.0f);
            }
        }
        spawnTexturedCard("CausticMap", "caustics.png", img, true, false);
    }
    else if (baseSlug == "/silhouette-voxel-carving")
    {
        const int res = 8;
        std::vector<std::uint8_t> mask(static_cast<std::size_t>(res * res), 0u);
        for (int a = 2; a < 6; ++a)
            for (int b = 2; b < 6; ++b)
                mask[static_cast<std::size_t>(a * res + b)] = 1u;
        const auto carved = CarveVoxelsFromSilhouettes(res, mask, mask, mask);
        ObjWriter voxels;
        const float step = 0.25f * s;
        const float half = step * 0.46f;
        for (int z = 0; z < res; ++z)
        {
            for (int y = 0; y < res; ++y)
            {
                for (int x = 0; x < res; ++x)
                {
                    if (carved.Occupancy[static_cast<std::size_t>((z * res + y) * res + x)] != 0u)
                        voxels.AddBox((x - res * 0.5f) * step, (y + 0.5f) * step, (z - res * 0.5f) * step,
                                      half, half, half);
                }
            }
        }
        spawnMesh("CarvedVoxels", "carved_voxels.obj", "carved_voxels.mat", voxels,
                  MakePbrMaterialJson("CarvedVoxelsMat", accent[0], accent[1], accent[2], 0.5f, 0.1f),
                  {}, true, 1);
    }
    else if (baseSlug == "/slab-split-grid-solving")
    {
        const auto grid = SolveSlabSplitGrid({-1.5f * s, -1.5f * s, 3.0f * s, 3.0f * s}, {2.0f, 1.0f, 1.0f, 3.0f}, 0.08f * s);
        for (std::size_t i = 0; i < grid.Cells.size(); ++i)
        {
            const Rect2D& r = grid.Cells[i];
            ObjWriter slab;
            slab.AddBox(r.X + r.Width * 0.5f, 0.18f * s, r.Y + r.Height * 0.5f,
                        r.Width * 0.48f, 0.18f * s, r.Height * 0.48f);
            const float shade = 0.35f + 0.15f * static_cast<float>(i % 4);
            spawnMesh("Slab_" + std::to_string(i), "slab_" + std::to_string(i) + ".obj",
                      "slab_" + std::to_string(i) + ".mat", slab,
                      MakePbrMaterialJson("SlabMat", accent[0] * shade, accent[1], accent[2], 0.55f, 0.1f),
                      {}, i == 0u, static_cast<int32_t>(i + 1u));
        }
    }
    else if (baseSlug == "/physarum-slime-mold")
    {
        const auto sim = SimulatePhysarumSlimeMold({});
        SimpleImage img(sim.GridSize, sim.GridSize);
        const float denom = std::max(0.001f, sim.MaxTrail);
        for (int y = 0; y < sim.GridSize; ++y)
        {
            for (int x = 0; x < sim.GridSize; ++x)
            {
                const float v = sim.TrailMap[static_cast<std::size_t>(y * sim.GridSize + x)] / denom;
                img.At(x, y) = ColorLinear(v * 0.9f, v * 0.8f, v * 0.2f, 1.0f);
            }
        }
        spawnTexturedCard("PhysarumTrail", "physarum_trail.png", img, true, false);
    }
    else if (baseSlug == "/procedural-pixel-creatures")
    {
        const auto creature = SynthesizePixelCreature({});
        spawnTexturedCard("PixelCreature", "pixel_creature.png", creature.Sprite, false, true);
    }
    else if (baseSlug == "/procedural-reef-organisms")
    {
        const auto reef = GenerateReefOrganism(2025u, 3, 8);
        ObjWriter coral;
        for (const BranchSegment3D& br : reef.CoralBranches)
        {
            const Mathematics::Vector3 mid = (br.Start + br.End) * 0.5f * (2.5f * s);
            const float rad = std::max(0.04f, br.StartRadius * 2.5f * s);
            const float len = std::max(0.08f, (br.End - br.Start).Length() * 1.25f * s);
            coral.AddBox(mid.x, std::max(0.05f, mid.y + 0.1f * s), mid.z, rad, len, rad);
        }
        spawnMesh("CoralReef", "coral_reef.obj", "coral_reef.mat", coral,
                  MakePbrMaterialJson("CoralReefMat", 0.92f, 0.44f, 0.52f, 0.65f, 0.0f),
                  {}, true, 1);
    }
    else if (baseSlug == "/sprite-stacking-renderer")
    {
        std::vector<SimpleImage> slices(6, MakeCircleSprite(18, 5.5f));
        const auto res = RenderSpriteStack(slices, {28, 28, 0.7f, 1.0f, 0.55f});
        spawnTexturedCard("SpriteStack", "sprite_stack.png", res.Output, false, true);
    }
    else if (baseSlug == "/video-scan-processor")
    {
        SimpleImage grad(24, 24);
        for (int y = 0; y < 24; ++y)
            for (int x = 0; x < 24; ++x)
                grad.At(x, y) = ColorLinear(x / 23.0f, y / 23.0f, 0.6f, 1.0f);
        const auto res = ProcessVideoScanlinePass(grad, grad, {});
        spawnTexturedCard("VideoScan", "video_scan.png", res.Output, true, false);
    }
    else if (baseSlug == "/timber-joinery-cutting")
    {
        const auto cut = GenerateTimberJoineryCut({JoineryKind::MortiseAndTenon});
        ObjWriter beam;
        for (const Aabb3D& box : cut.RemainingSubBoxes)
        {
            const Mathematics::Vector3 c = (box.Min + box.Max) * 0.5f * (4.0f * s);
            const Mathematics::Vector3 h = (box.Max - box.Min) * 0.5f * (4.0f * s);
            beam.AddBox(c.x, c.y + 0.6f * s, c.z, std::max(0.02f, h.x), std::max(0.02f, h.y), std::max(0.02f, h.z));
        }
        if (beam.VertexCount == 0u)
            beam.AddBox(0.0f, 0.6f * s, 0.0f, 0.8f * s, 0.3f * s, 0.3f * s);
        spawnMesh("TimberJoinery", "timber_joinery.obj", "timber_joinery.mat", beam,
                  MakePbrMaterialJson("TimberMat", 0.68f, 0.46f, 0.26f, 0.78f, 0.0f),
                  {}, true, 1);
    }
    else if (baseSlug == "/terrain-aware-ski-camera" || baseSlug == "/named-camera-views" || baseSlug == "/free-camera-override")
    {
        ObjWriter marker;
        marker.AddBox(0.0f, 0.5f * s, 0.0f, 0.4f * s, 0.5f * s, 0.4f * s);
        spawnMesh("CameraTarget", "camera_target.obj", "camera_target.mat", marker,
                  MakePbrMaterialJson("CameraTargetMat", accent[0], accent[1], accent[2], 0.45f, 0.1f),
                  {}, true, 1);
        const ECS::EntityHandle ce = CreateGroupEntity(
            world, root, "ShowcaseCameraRig", 2,
            Components::Transform::FromTRS(
                Mathematics::WorldPosition::FromVector3(Mathematics::Vector3(0.0f, 2.2f * s, -4.5f * s)),
                Mathematics::Quaternion::Identity(),
                Mathematics::Vector3(1.0f, 1.0f, 1.0f)));
        Components::Camera cam{};
        cam.FovY = 55.0f;
        world.AddComponentImmediate<Components::Camera>(ce, cam);
        ++report.EntitiesSpawned;
    }
    else
    {
        // Grounded 3D hero primitive + showcase light tuned to the module's category.
        ObjWriter hero;
        if (mod.Category == ShowcaseCategory::OpticalAndSpectral)
            hero.AddSphere(0.0f, 1.0f * s, 0.0f, 0.72f * s, 12, 18);
        else
            hero.AddBox(0.0f, 0.75f * s, 0.0f, 0.65f * s, 0.75f * s, 0.65f * s);
        spawnMesh("HeroSubject", "hero_subject.obj", "hero_subject.mat", hero,
                  MakePbrMaterialJson("HeroSubjectMat", accent[0], accent[1], accent[2], 0.35f, 0.25f),
                  {}, true, 1);

        if (mod.Category == ShowcaseCategory::OpticalAndSpectral)
        {
            const ECS::EntityHandle le = CreateGroupEntity(
                world, root, "ShowcaseLight", 2,
                Components::Transform::FromTRS(
                    Mathematics::WorldPosition::FromVector3(Mathematics::Vector3(1.8f * s, 2.6f * s, -1.6f * s)),
                    Mathematics::Quaternion::Identity(),
                    Mathematics::Vector3(1.0f, 1.0f, 1.0f)));
            Components::Light light{};
            light.Type = Components::LightType::Point;
            light.Color[0] = accent[0];
            light.Color[1] = accent[1];
            light.Color[2] = accent[2];
            light.Intensity = 12.0f * s;
            light.Range = 10.0f * s;
            world.AddComponentImmediate<Components::Light>(le, light);
            ++report.EntitiesSpawned;
        }
    }

    if (!filesToRegister.empty())
    {
        if (registerAssets)
            registerAssets(filesToRegister);
        report.WrittenFiles = std::move(filesToRegister);
    }

    report.Summary = "Spawned " + std::string(mod.DisplayName) + " (" +
                     std::to_string(report.EntitiesSpawned) + " entities, " +
                     (check.Passed ? "PASS" : "FAIL") + ")";
    return report;
}

} // namespace GameEngine::SpecialtyShowcase
