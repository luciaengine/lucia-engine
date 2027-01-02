#include "KimodoDemoSpawner.h"

#include "KimodoMotionComponent.h"

#include "Assets/AssetManager.h"
#include "Assets/AssetRegistry.h"
#include "Assets/MaterialAsset.h"
#include "Components/Animation/SkeletonRef.h"
#include "Components/Hierarchy.h"
#include "Components/Name.h"
#include "Components/Rendering/LocalBounds.h"
#include "Components/Rendering/MeshRenderer.h"
#include "Components/Rendering/MorphTargetWeights.h"
#include "Components/Transform.h"
#include "Core/Engine.h"
#include "ECS/Component/ComponentFactory.h"
#include "ECS/Component/ComponentRegistry.h"
#include "ECS/ECSTemplates.h"
#include "ECS/World.h"
#include "ECS/WorldTemplateImplementations.inl"
#include "ECSModules/Rendering/SkeletonStore.h"
#include "Editor/Registries/EditorSceneCommands.h"
#include "Mathematics/Quaternion.h"
#include "Mathematics/WorldPosition.h"
#include "Rendering/Materials/MaterialDocument.h"

#include <nlohmann/json.hpp>

#include <algorithm>
#include <array>
#include <cmath>
#include <filesystem>
#include <fstream>
#include <iomanip>
#include <limits>
#include <sstream>
#include <string_view>

namespace GameEngine::KimodoMotion
{
namespace
{

using Mathematics::Quaternion;
using Mathematics::Vector3;

struct BoxObjWriter
{
    std::ostringstream Vertices;
    std::ostringstream Uvs;
    std::ostringstream Normals;
    std::ostringstream Faces;
    std::uint32_t VertexCount = 0u;
    Vector3 MinPt{std::numeric_limits<float>::max(), std::numeric_limits<float>::max(), std::numeric_limits<float>::max()};
    Vector3 MaxPt{std::numeric_limits<float>::lowest(), std::numeric_limits<float>::lowest(), std::numeric_limits<float>::lowest()};

    BoxObjWriter()
    {
        Vertices << std::fixed << std::setprecision(4);
        Uvs << std::fixed << std::setprecision(4);
        Normals << std::fixed << std::setprecision(4);
    }

    void AddQuad(const Vector3& p0, const Vector3& p1, const Vector3& p2, const Vector3& p3, const Vector3& n)
    {
        const std::uint32_t base = VertexCount + 1u;
        const Vector3 pts[4] = {p0, p1, p2, p3};
        const float us[4] = {0.0f, 1.0f, 1.0f, 0.0f};
        const float vs[4] = {0.0f, 0.0f, 1.0f, 1.0f};
        for (int i = 0; i < 4; ++i)
        {
            MinPt.x = std::min(MinPt.x, pts[i].x);
            MinPt.y = std::min(MinPt.y, pts[i].y);
            MinPt.z = std::min(MinPt.z, pts[i].z);
            MaxPt.x = std::max(MaxPt.x, pts[i].x);
            MaxPt.y = std::max(MaxPt.y, pts[i].y);
            MaxPt.z = std::max(MaxPt.z, pts[i].z);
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

    std::string Finish(const std::string& objName, const std::string& matName) const
    {
        return "o " + objName + "\nusemtl " + matName + "\n" +
               Vertices.str() + Uvs.str() + Normals.str() + Faces.str();
    }
};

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

std::string MakeMaterialJson(const std::string& name, float r, float g, float b, float roughness, float metallic)
{
    MaterialDocument doc = MaterialDocument::CreateDefaultPBR(name);
    doc.properties["baseColor"] = std::vector<float>{r, g, b, 1.0f};
    doc.properties["roughness"] = roughness;
    doc.properties["metallic"] = metallic;
    return SerializeMaterialDocument(doc).dump(2) + "\n";
}

GUID EnsureAssetGuid(AssetRegistry* registry, const std::filesystem::path& path)
{
    if (registry)
    {
        const GUID existing = registry->GetAssetGUID(path);
        if (!existing.IsNull())
            return existing;
    }
    return GUID::Derive(GUID::Null(), "kimodo-motion:" + path.generic_string());
}

struct PartAssetSet
{
    GUID UnitBoxGuid{};
    GUID StageMatGuid{};
    std::array<GUID, 5> AccentMats{};
};

PartAssetSet EnsureDemoAssets(const std::filesystem::path& outDir, AssetRegistry* registry)
{
    PartAssetSet set;
    std::vector<std::filesystem::path> files;

    const std::filesystem::path boxPath = outDir / "UnitBox.obj";
    if (!std::filesystem::exists(boxPath))
    {
        BoxObjWriter writer;
        writer.AddBox(0.0f, 0.0f, 0.0f, 0.5f, 0.5f, 0.5f);
        if (WriteTextFile(boxPath, writer.Finish("UnitBox", "Mat")))
            files.push_back(boxPath);
    }

    const std::filesystem::path stageMatPath = outDir / "StageSlate.mat";
    if (!std::filesystem::exists(stageMatPath))
    {
        if (WriteTextFile(stageMatPath, MakeMaterialJson("StageSlate", 0.16f, 0.19f, 0.23f, 0.72f, 0.12f)))
            files.push_back(stageMatPath);
    }

    struct MatDef { const char* Name; float R; float G; float B; };
    constexpr std::array<MatDef, 5> kMatDefs = {{
        {"AjianMotionMat", 0.94f, 0.58f, 0.34f},
        {"NekoAnimatorMat", 0.72f, 0.52f, 0.96f},
        {"CrayonHumansMat", 0.95f, 0.80f, 0.34f},
        {"KimodoMotionMat", 0.36f, 0.76f, 0.92f},
        {"Audio2FaceMat", 0.44f, 0.88f, 0.58f},
    }};
    std::array<std::filesystem::path, 5> matPaths{};
    for (size_t i = 0u; i < kMatDefs.size(); ++i)
    {
        matPaths[i] = outDir / (std::string(kMatDefs[i].Name) + ".mat");
        if (!std::filesystem::exists(matPaths[i]))
        {
            if (WriteTextFile(matPaths[i], MakeMaterialJson(kMatDefs[i].Name, kMatDefs[i].R, kMatDefs[i].G, kMatDefs[i].B, 0.45f, 0.15f)))
                files.push_back(matPaths[i]);
        }
    }

    if (!files.empty())
        Editor::EditorSceneCommands::Get().RegisterImportedAssets(files);

    set.UnitBoxGuid = EnsureAssetGuid(registry, boxPath);
    set.StageMatGuid = EnsureAssetGuid(registry, stageMatPath);
    for (size_t i = 0u; i < 5u; ++i)
        set.AccentMats[i] = EnsureAssetGuid(registry, matPaths[i]);
    return set;
}

Components::LocalBounds BoxBounds(const Vector3& halfExtents)
{
    Components::LocalBounds bounds{};
    bounds.Box.center = Vector3(0.0f, 0.0f, 0.0f);
    bounds.Box.halfExtents = halfExtents;
    return bounds;
}

ECS::EntityHandle CreateMeshPart(ECS::World& world,
                                 ECS::EntityHandle parent,
                                 const std::string& label,
                                 int32_t order,
                                 const Vector3& localPos,
                                 const Vector3& visualOffset,
                                 const Vector3& boxScale,
                                 const GUID& boxGuid,
                                 const GUID& matGuid)
{
    const ECS::EntityHandle joint = world.CreateEntity();
    world.AddComponentImmediate<Components::Name>(joint, Components::MakeName(label));
    world.AddComponentImmediate<Components::Transform>(
        joint,
        Components::Transform::FromTRS(
            Mathematics::WorldPosition::FromVector3(localPos),
            Quaternion::Identity(),
            Vector3(1.0f, 1.0f, 1.0f)));
    world.AddComponentImmediate<Components::HierarchyOrder>(joint, Components::HierarchyOrder{order});
    world.AddComponentImmediate<Components::Parent>(joint, Components::Parent{parent});

    const ECS::EntityHandle mesh = world.CreateEntity();
    world.AddComponentImmediate<Components::Name>(mesh, Components::MakeName(label + "_Mesh"));
    world.AddComponentImmediate<Components::Transform>(
        mesh,
        Components::Transform::FromTRS(
            Mathematics::WorldPosition::FromVector3(visualOffset),
            Quaternion::Identity(),
            boxScale));
    world.AddComponentImmediate<Components::HierarchyOrder>(mesh, Components::HierarchyOrder{0});
    world.AddComponentImmediate<Components::Parent>(mesh, Components::Parent{joint});
    if (!boxGuid.IsNull())
    {
        Components::MeshRenderer mr{};
        mr.modelAssetGuid.Set(boxGuid);
        if (!matGuid.IsNull())
            mr.materialAssetGuid.Set(matGuid);
        world.AddComponentImmediate<Components::MeshRenderer>(mesh, mr);
        world.AddComponentImmediate<Components::LocalBounds>(mesh, BoxBounds(Vector3(0.5f, 0.5f, 0.5f)));
    }
    return joint;
}

uint32 AttachKimodoSkeletonRef(ECS::World& world,
                               ECS::EntityHandle root,
                               KimodoSkeletonKind kind,
                               bool core30Only)
{
    auto& store = Engine::Renderer::SkeletonStore::Instance();
    Animation::SkeletonData data;
    BuildKimodoSkeletonData(kind, core30Only, data);
    const uint32 skelId = store.CreateSkeleton(data.BoneCount);
    if (Animation::SkeletonData* dst = store.Get(skelId))
    {
        *dst = std::move(data);
        store.SkeletonWritten(skelId);
    }
    const uint32 runtimeId = store.CreateRuntime(skelId);
    Components::SkeletonRef skelRef{};
    skelRef.skeletonId = skelId;
    skelRef.runtimeId = runtimeId;
    skelRef.runtimeGeneration = store.GetRuntimeGeneration(runtimeId);
    skelRef.ownerMode = Components::SkeletonInstanceOwner::Self;
    world.AddComponentImmediate<Components::SkeletonRef>(root, skelRef);
    return skelId;
}

ECS::EntityHandle BuildArticulatedHumanoid(ECS::World& world,
                                           const std::string& rootName,
                                           const Vector3& position,
                                           const PartAssetSet& assets,
                                           const GUID& bodyMatGuid,
                                           KimodoSkeletonKind kind,
                                           bool core30Only)
{
    const float s = (kind == KimodoSkeletonKind::G1) ? 0.80f : 1.0f;
    const ECS::EntityHandle root = world.CreateEntity();
    world.AddComponentImmediate<Components::Name>(root, Components::MakeName(rootName));
    world.AddComponentImmediate<Components::Transform>(
        root,
        Components::Transform::FromTRS(
            Mathematics::WorldPosition::FromVector3(position),
            Quaternion::Identity(),
            Vector3(1.0f, 1.0f, 1.0f)));

    AttachKimodoSkeletonRef(world, root, kind, core30Only);

    const ECS::EntityHandle hips = CreateMeshPart(
        world, root, "Hips", 0, {0.0f, 0.96f * s, 0.0f}, {0.0f, 0.0f, 0.0f},
        {0.26f * s, 0.14f * s, 0.16f * s}, assets.UnitBoxGuid, bodyMatGuid);
    const ECS::EntityHandle spine = CreateMeshPart(
        world, hips, "Spine", 1, {0.0f, 0.10f * s, 0.0f}, {0.0f, 0.06f * s, 0.0f},
        {0.24f * s, 0.14f * s, 0.15f * s}, assets.UnitBoxGuid, bodyMatGuid);
    const ECS::EntityHandle chest = CreateMeshPart(
        world, spine, "Chest", 2, {0.0f, 0.13f * s, 0.0f}, {0.0f, 0.08f * s, 0.0f},
        {0.31f * s, 0.22f * s, 0.18f * s}, assets.UnitBoxGuid, bodyMatGuid);
    const ECS::EntityHandle neck = CreateMeshPart(
        world, chest, "Neck", 3, {0.0f, 0.22f * s, 0.0f}, {0.0f, 0.04f * s, 0.0f},
        {0.10f * s, 0.09f * s, 0.10f * s}, assets.UnitBoxGuid, bodyMatGuid);
    const ECS::EntityHandle head = CreateMeshPart(
        world, neck, "Head", 4, {0.0f, 0.10f * s, 0.0f}, {0.0f, 0.08f * s, 0.0f},
        {0.20f * s, 0.22f * s, 0.21f * s}, assets.UnitBoxGuid, bodyMatGuid);
    (void)head;

    const ECS::EntityHandle lUpArm = CreateMeshPart(
        world, chest, "LeftUpperArm", 5, {-0.20f * s, 0.15f * s, 0.0f}, {-0.14f * s, 0.0f, 0.0f},
        {0.26f * s, 0.08f * s, 0.08f * s}, assets.UnitBoxGuid, bodyMatGuid);
    const ECS::EntityHandle lLoArm = CreateMeshPart(
        world, lUpArm, "LeftLowerArm", 0, {-0.28f * s, 0.0f, 0.0f}, {-0.12f * s, 0.0f, 0.0f},
        {0.24f * s, 0.07f * s, 0.07f * s}, assets.UnitBoxGuid, bodyMatGuid);
    CreateMeshPart(world, lLoArm, "LeftHand", 0, {-0.25f * s, 0.0f, 0.0f}, {-0.05f * s, 0.0f, 0.0f},
                   {0.10f * s, 0.06f * s, 0.08f * s}, assets.UnitBoxGuid, bodyMatGuid);

    const ECS::EntityHandle rUpArm = CreateMeshPart(
        world, chest, "RightUpperArm", 6, {0.20f * s, 0.15f * s, 0.0f}, {0.14f * s, 0.0f, 0.0f},
        {0.26f * s, 0.08f * s, 0.08f * s}, assets.UnitBoxGuid, bodyMatGuid);
    const ECS::EntityHandle rLoArm = CreateMeshPart(
        world, rUpArm, "RightLowerArm", 0, {0.28f * s, 0.0f, 0.0f}, {0.12f * s, 0.0f, 0.0f},
        {0.24f * s, 0.07f * s, 0.07f * s}, assets.UnitBoxGuid, bodyMatGuid);
    CreateMeshPart(world, rLoArm, "RightHand", 0, {0.25f * s, 0.0f, 0.0f}, {0.05f * s, 0.0f, 0.0f},
                   {0.10f * s, 0.06f * s, 0.08f * s}, assets.UnitBoxGuid, bodyMatGuid);

    const ECS::EntityHandle lUpLeg = CreateMeshPart(
        world, hips, "LeftUpperLeg", 7, {-0.10f * s, -0.04f * s, 0.0f}, {0.0f, -0.22f * s, 0.0f},
        {0.11f * s, 0.42f * s, 0.11f * s}, assets.UnitBoxGuid, bodyMatGuid);
    const ECS::EntityHandle lLoLeg = CreateMeshPart(
        world, lUpLeg, "LeftLowerLeg", 0, {0.0f, -0.44f * s, 0.0f}, {0.0f, -0.20f * s, 0.0f},
        {0.09f * s, 0.40f * s, 0.09f * s}, assets.UnitBoxGuid, bodyMatGuid);
    CreateMeshPart(world, lLoLeg, "LeftFoot", 0, {0.0f, -0.42f * s, 0.0f}, {0.0f, -0.03f * s, 0.06f * s},
                   {0.10f * s, 0.07f * s, 0.22f * s}, assets.UnitBoxGuid, bodyMatGuid);

    const ECS::EntityHandle rUpLeg = CreateMeshPart(
        world, hips, "RightUpperLeg", 8, {0.10f * s, -0.04f * s, 0.0f}, {0.0f, -0.22f * s, 0.0f},
        {0.11f * s, 0.42f * s, 0.11f * s}, assets.UnitBoxGuid, bodyMatGuid);
    const ECS::EntityHandle rLoLeg = CreateMeshPart(
        world, rUpLeg, "RightLowerLeg", 0, {0.0f, -0.44f * s, 0.0f}, {0.0f, -0.20f * s, 0.0f},
        {0.09f * s, 0.40f * s, 0.09f * s}, assets.UnitBoxGuid, bodyMatGuid);
    CreateMeshPart(world, rLoLeg, "RightFoot", 0, {0.0f, -0.42f * s, 0.0f}, {0.0f, -0.03f * s, 0.06f * s},
                   {0.10f * s, 0.07f * s, 0.22f * s}, assets.UnitBoxGuid, bodyMatGuid);

    return root;
}

ECS::ComponentTypeId ResolveComponentId(std::string_view name)
{
    const std::string exact(name);
    if (const ECS::ComponentTypeId id = ECS::ComponentRegistry::GetComponentTypeId(exact); id != 0u)
        return id;
    return ECS::ComponentRegistry::FindByName(name);
}

} // namespace

KimodoSpawnReport SpawnKimodoDemoHumanoid(ECS::World& world,
                                          const Vector3& position,
                                          KimodoSkeletonKind kind,
                                          bool core30Only,
                                          const std::string& prompt)
{
    KimodoSpawnReport report;
    auto& am = EngineCore::GetInstance().GetAssetManager();
    const std::filesystem::path outDir = am.GetAssetRoot() / "Generated" / "KimodoMotion";
    const PartAssetSet assets = EnsureDemoAssets(outDir, &am.GetRegistry());

    const std::string label = (kind == KimodoSkeletonKind::G1) ? "Kimodo_G1_Humanoid" : "Kimodo_SOMA_Humanoid";
    const ECS::EntityHandle root = BuildArticulatedHumanoid(
        world, label, position, assets, assets.AccentMats[3], kind, core30Only);

    Components::KimodoMotion comp{};
    comp.SkeletonKind = kind;
    comp.Core30Only = core30Only;
    comp.SetPrompt(prompt);
    comp.Playing = true;
    comp.Looping = true;
    comp.DriveChildTransforms = true;
    world.AddComponentImmediate<Components::KimodoMotion>(root, comp);

    report.RootEntity = root;
    report.CreatedEntities.push_back(root);
    report.AttachedComponents.push_back("KimodoMotion");
    report.Summary = "Spawned articulated " + label + " with live SkeletonStore + child pose driving.";
    Editor::EditorSceneCommands::Get().NotifyWorldStructureChanged(&world);
    Editor::EditorSceneCommands::Get().SelectEntity(root);
    return report;
}

KimodoSpawnReport SpawnAllFiveAnimationDemos(ECS::World& world)
{
    KimodoSpawnReport report;
    auto& am = EngineCore::GetInstance().GetAssetManager();
    const std::filesystem::path outDir = am.GetAssetRoot() / "Generated" / "KimodoMotion";
    const PartAssetSet assets = EnsureDemoAssets(outDir, &am.GetRegistry());

    const ECS::EntityHandle stageRoot = world.CreateEntity();
    world.AddComponentImmediate<Components::Name>(stageRoot, Components::MakeName("Animation_Demos_Stage"));
    world.AddComponentImmediate<Components::Transform>(
        stageRoot,
        Components::Transform::FromTRS(
            Mathematics::WorldPosition::FromVector3(Vector3(0.0f, 0.0f, 0.0f)),
            Quaternion::Identity(),
            Vector3(1.0f, 1.0f, 1.0f)));
    report.RootEntity = stageRoot;
    report.CreatedEntities.push_back(stageRoot);

    if (!assets.UnitBoxGuid.IsNull())
    {
        const ECS::EntityHandle plinth = world.CreateEntity();
        world.AddComponentImmediate<Components::Name>(plinth, Components::MakeName("Stage_Floor"));
        world.AddComponentImmediate<Components::Transform>(
            plinth,
            Components::Transform::FromTRS(
                Mathematics::WorldPosition::FromVector3(Vector3(0.0f, -0.05f, 0.0f)),
                Quaternion::Identity(),
                Vector3(10.5f, 0.10f, 3.2f)));
        world.AddComponentImmediate<Components::Parent>(plinth, Components::Parent{stageRoot});
        Components::MeshRenderer mr{};
        mr.modelAssetGuid.Set(assets.UnitBoxGuid);
        if (!assets.StageMatGuid.IsNull())
            mr.materialAssetGuid.Set(assets.StageMatGuid);
        world.AddComponentImmediate<Components::MeshRenderer>(plinth, mr);
        world.AddComponentImmediate<Components::LocalBounds>(plinth, BoxBounds(Vector3(0.5f, 0.5f, 0.5f)));
    }

    constexpr std::array<std::string_view, 5> kDemoComponents = {
        "AjianMotion",
        "NekoAnimator",
        "CrayonHumans",
        "KimodoMotion",
        "Audio2Face",
    };

    for (size_t i = 0u; i < kDemoComponents.size(); ++i)
    {
        const std::string_view compName = kDemoComponents[i];
        const float xPos = (static_cast<float>(i) - 2.0f) * 2.0f;
        const std::string entityName = "Demo_" + std::string(compName);
        const ECS::EntityHandle actor = BuildArticulatedHumanoid(
            world, entityName, Vector3(xPos, 0.0f, 0.0f), assets, assets.AccentMats[i],
            KimodoSkeletonKind::Soma, true);
        world.AddComponentImmediate<Components::Parent>(actor, Components::Parent{stageRoot});
        world.AddComponentImmediate<Components::HierarchyOrder>(actor, Components::HierarchyOrder{static_cast<int32_t>(i)});
        report.CreatedEntities.push_back(actor);

        if (compName == "Audio2Face")
        {
            Components::MorphTargetWeights morph{};
            morph.weightCount = 52u;
            world.AddComponentImmediate<Components::MorphTargetWeights>(actor, morph);
        }

        const ECS::ComponentTypeId typeId = ResolveComponentId(compName);
        if (typeId != 0u && ECS::ComponentFactory::Has(typeId) && ECS::ComponentFactory::Create(world, actor, typeId))
        {
            report.AttachedComponents.push_back(std::string(compName));
        }
        else
        {
            report.MissingComponents.push_back(std::string(compName));
        }
    }

    std::ostringstream summary;
    summary << "Spawned 5 animation demo humanoids (" << report.AttachedComponents.size()
            << " / 5 components attached";
    if (!report.MissingComponents.empty())
    {
        summary << "; missing: ";
        for (size_t i = 0u; i < report.MissingComponents.size(); ++i)
        {
            if (i > 0u) summary << ", ";
            summary << report.MissingComponents[i];
        }
    }
    summary << ").";
    report.Summary = summary.str();

    Editor::EditorSceneCommands::Get().NotifyWorldStructureChanged(&world);
    Editor::EditorSceneCommands::Get().SelectEntity(stageRoot);
    return report;
}

} // namespace GameEngine::KimodoMotion
