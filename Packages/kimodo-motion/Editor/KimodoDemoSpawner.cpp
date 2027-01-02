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
#include "Engine/Rendering/MaterialSystem.h"
#include "Engine/Rendering/PrimitiveGenerator.h"
#include "Engine/Rendering/RenderServices.h"
#include "Mathematics/Quaternion.h"
#include "Mathematics/WorldPosition.h"
#include "Rendering/Materials/MaterialDocument.h"

#include <nlohmann/json.hpp>

#include <algorithm>
#include <array>
#include <cmath>
#include <filesystem>
#include <fstream>
#include <sstream>
#include <string_view>

namespace GameEngine::KimodoMotion
{
namespace
{

using Mathematics::Quaternion;
using Mathematics::Vector3;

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

MaterialDocument MakeMaterialDoc(const std::string& name, float r, float g, float b, float roughness, float metallic)
{
    MaterialDocument doc = MaterialDocument::CreateDefaultPBR(name);
    doc.properties["baseColor"] = std::vector<float>{r, g, b, 1.0f};
    doc.properties["roughness"] = roughness;
    doc.properties["metallic"] = metallic;
    return doc;
}

GUID EnsureMaterialAsset(AssetRegistry* registry,
                         Engine::Renderer::RenderServices* rs,
                         const std::filesystem::path& path,
                         const MaterialDocument& doc)
{
    if (!std::filesystem::exists(path))
        WriteTextFile(path, SerializeMaterialDocument(doc).dump(2) + "\n");

    GUID guid{};
    if (registry)
    {
        guid = registry->GetAssetGUID(path);
        if (guid.IsNull())
        {
            Editor::EditorSceneCommands::Get().RegisterImportedAssets({path});
            guid = registry->GetAssetGUID(path);
        }
    }
    if (guid.IsNull())
        return Engine::Renderer::PrimitiveGenerator::DefaultMaterialGuid();

    if (rs && !rs->Materials().Registry().Find(guid))
        rs->Materials().RegisterMaterialFromDocument(guid, doc);
    return guid;
}

struct PartAssetSet
{
    GUID UnitBoxGuid{};
    GUID StageMatGuid{};
    std::array<GUID, 5> AccentMats{};
};

PartAssetSet EnsureDemoAssets(const std::filesystem::path& outDir,
                              AssetRegistry* registry,
                              Engine::Renderer::RenderServices* rs)
{
    PartAssetSet set;
    set.UnitBoxGuid = Engine::Renderer::PrimitiveGenerator::CubeGuid();

    const std::filesystem::path stageMatPath = outDir / "StageSlate.mat";
    set.StageMatGuid = EnsureMaterialAsset(
        registry, rs, stageMatPath, MakeMaterialDoc("StageSlate", 0.16f, 0.19f, 0.23f, 0.72f, 0.12f));

    struct MatDef { const char* Name; float R; float G; float B; };
    constexpr std::array<MatDef, 5> kMatDefs = {{
        {"AjianMotionMat", 0.94f, 0.58f, 0.34f},
        {"NekoAnimatorMat", 0.72f, 0.52f, 0.96f},
        {"CrayonHumansMat", 0.95f, 0.80f, 0.34f},
        {"KimodoMotionMat", 0.36f, 0.76f, 0.92f},
        {"Audio2FaceMat", 0.44f, 0.88f, 0.58f},
    }};
    for (size_t i = 0u; i < kMatDefs.size(); ++i)
    {
        const std::filesystem::path matPath = outDir / (std::string(kMatDefs[i].Name) + ".mat");
        set.AccentMats[i] = EnsureMaterialAsset(
            registry, rs, matPath,
            MakeMaterialDoc(kMatDefs[i].Name, kMatDefs[i].R, kMatDefs[i].G, kMatDefs[i].B, 0.45f, 0.15f));
    }
    return set;
}

ECS::EntityHandle CreateMeshPart(ECS::World& world,
                                 Engine::Renderer::RenderServices* rs,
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
        const GUID resolvedMat =
            matGuid.IsNull() ? Engine::Renderer::PrimitiveGenerator::DefaultMaterialGuid() : matGuid;
        const Components::MeshRenderer mr =
            Engine::Renderer::PrimitiveGenerator::MakePrimitiveMeshRenderer(rs, boxGuid, resolvedMat);
        world.AddComponentImmediate<Components::MeshRenderer>(mesh, mr);
        world.AddComponentImmediate<Components::LocalBounds>(
            mesh, Engine::Renderer::PrimitiveGenerator::MakePrimitiveLocalBounds(rs, boxGuid));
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
                                           Engine::Renderer::RenderServices* rs,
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
        world, rs, root, "Hips", 0, {0.0f, 0.96f * s, 0.0f}, {0.0f, 0.0f, 0.0f},
        {0.26f * s, 0.14f * s, 0.16f * s}, assets.UnitBoxGuid, bodyMatGuid);
    const ECS::EntityHandle spine = CreateMeshPart(
        world, rs, hips, "Spine", 1, {0.0f, 0.10f * s, 0.0f}, {0.0f, 0.06f * s, 0.0f},
        {0.24f * s, 0.14f * s, 0.15f * s}, assets.UnitBoxGuid, bodyMatGuid);
    const ECS::EntityHandle chest = CreateMeshPart(
        world, rs, spine, "Chest", 2, {0.0f, 0.13f * s, 0.0f}, {0.0f, 0.08f * s, 0.0f},
        {0.31f * s, 0.22f * s, 0.18f * s}, assets.UnitBoxGuid, bodyMatGuid);
    const ECS::EntityHandle neck = CreateMeshPart(
        world, rs, chest, "Neck", 3, {0.0f, 0.22f * s, 0.0f}, {0.0f, 0.04f * s, 0.0f},
        {0.10f * s, 0.09f * s, 0.10f * s}, assets.UnitBoxGuid, bodyMatGuid);
    const ECS::EntityHandle head = CreateMeshPart(
        world, rs, neck, "Head", 4, {0.0f, 0.10f * s, 0.0f}, {0.0f, 0.08f * s, 0.0f},
        {0.20f * s, 0.22f * s, 0.21f * s}, assets.UnitBoxGuid, bodyMatGuid);
    (void)head;

    const ECS::EntityHandle lUpArm = CreateMeshPart(
        world, rs, chest, "LeftUpperArm", 5, {-0.20f * s, 0.15f * s, 0.0f}, {-0.14f * s, 0.0f, 0.0f},
        {0.26f * s, 0.08f * s, 0.08f * s}, assets.UnitBoxGuid, bodyMatGuid);
    const ECS::EntityHandle lLoArm = CreateMeshPart(
        world, rs, lUpArm, "LeftLowerArm", 0, {-0.28f * s, 0.0f, 0.0f}, {-0.12f * s, 0.0f, 0.0f},
        {0.24f * s, 0.07f * s, 0.07f * s}, assets.UnitBoxGuid, bodyMatGuid);
    CreateMeshPart(world, rs, lLoArm, "LeftHand", 0, {-0.25f * s, 0.0f, 0.0f}, {-0.05f * s, 0.0f, 0.0f},
                   {0.10f * s, 0.06f * s, 0.08f * s}, assets.UnitBoxGuid, bodyMatGuid);

    const ECS::EntityHandle rUpArm = CreateMeshPart(
        world, rs, chest, "RightUpperArm", 6, {0.20f * s, 0.15f * s, 0.0f}, {0.14f * s, 0.0f, 0.0f},
        {0.26f * s, 0.08f * s, 0.08f * s}, assets.UnitBoxGuid, bodyMatGuid);
    const ECS::EntityHandle rLoArm = CreateMeshPart(
        world, rs, rUpArm, "RightLowerArm", 0, {0.28f * s, 0.0f, 0.0f}, {0.12f * s, 0.0f, 0.0f},
        {0.24f * s, 0.07f * s, 0.07f * s}, assets.UnitBoxGuid, bodyMatGuid);
    CreateMeshPart(world, rs, rLoArm, "RightHand", 0, {0.25f * s, 0.0f, 0.0f}, {0.05f * s, 0.0f, 0.0f},
                   {0.10f * s, 0.06f * s, 0.08f * s}, assets.UnitBoxGuid, bodyMatGuid);

    const ECS::EntityHandle lUpLeg = CreateMeshPart(
        world, rs, hips, "LeftUpperLeg", 7, {-0.10f * s, -0.04f * s, 0.0f}, {0.0f, -0.22f * s, 0.0f},
        {0.11f * s, 0.42f * s, 0.11f * s}, assets.UnitBoxGuid, bodyMatGuid);
    const ECS::EntityHandle lLoLeg = CreateMeshPart(
        world, rs, lUpLeg, "LeftLowerLeg", 0, {0.0f, -0.44f * s, 0.0f}, {0.0f, -0.20f * s, 0.0f},
        {0.09f * s, 0.40f * s, 0.09f * s}, assets.UnitBoxGuid, bodyMatGuid);
    CreateMeshPart(world, rs, lLoLeg, "LeftFoot", 0, {0.0f, -0.42f * s, 0.0f}, {0.0f, -0.03f * s, 0.06f * s},
                   {0.10f * s, 0.07f * s, 0.22f * s}, assets.UnitBoxGuid, bodyMatGuid);

    const ECS::EntityHandle rUpLeg = CreateMeshPart(
        world, rs, hips, "RightUpperLeg", 8, {0.10f * s, -0.04f * s, 0.0f}, {0.0f, -0.22f * s, 0.0f},
        {0.11f * s, 0.42f * s, 0.11f * s}, assets.UnitBoxGuid, bodyMatGuid);
    const ECS::EntityHandle rLoLeg = CreateMeshPart(
        world, rs, rUpLeg, "RightLowerLeg", 0, {0.0f, -0.44f * s, 0.0f}, {0.0f, -0.20f * s, 0.0f},
        {0.09f * s, 0.40f * s, 0.09f * s}, assets.UnitBoxGuid, bodyMatGuid);
    CreateMeshPart(world, rs, rLoLeg, "RightFoot", 0, {0.0f, -0.42f * s, 0.0f}, {0.0f, -0.03f * s, 0.06f * s},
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
                                          const std::string& prompt,
                                          ECS::EntityHandle parent,
                                          bool notifyAndSelect)
{
    KimodoSpawnReport report;
    auto& engine = EngineCore::GetInstance();
    auto& am = engine.GetAssetManager();
    auto* rs = engine.GetRenderServices();
    const std::filesystem::path outDir = am.GetAssetRoot() / "AnimationDemos" / "KimodoMotion";
    const PartAssetSet assets = EnsureDemoAssets(outDir, &am.GetRegistry(), rs);

    const std::string label = (kind == KimodoSkeletonKind::G1) ? "Kimodo_G1_Humanoid" : "Kimodo_SOMA_Humanoid";
    const ECS::EntityHandle root = BuildArticulatedHumanoid(
        world, rs, label, position, assets, assets.AccentMats[3], kind, core30Only);

    if (parent.IsValid() && world.IsValid(parent))
        world.AddComponentImmediate<Components::Parent>(root, Components::Parent{parent});

    Components::KimodoMotion comp{};
    comp.SkeletonKind = kind;
    comp.Core30Only = core30Only;
    comp.Dataset = (kind == KimodoSkeletonKind::G1) ? KimodoDataset::UnitreeG1 : KimodoDataset::BonesSeed;
    comp.SetPrompt(prompt);
    comp.Playing = true;
    comp.Looping = true;
    comp.DriveChildTransforms = true;
    world.AddComponentImmediate<Components::KimodoMotion>(root, comp);

    report.RootEntity = root;
    report.CreatedEntities.push_back(root);
    report.AttachedComponents.push_back("KimodoMotion");
    report.Summary = "Spawned articulated " + label + " with live SkeletonStore + child pose driving.";
    if (notifyAndSelect)
    {
        Editor::EditorSceneCommands::Get().NotifyWorldStructureChanged(&world);
        Editor::EditorSceneCommands::Get().SelectEntity(root);
    }
    return report;
}

KimodoSpawnReport SpawnAllFiveAnimationDemos(ECS::World& world)
{
    KimodoSpawnReport report;
    auto& engine = EngineCore::GetInstance();
    auto& am = engine.GetAssetManager();
    auto* rs = engine.GetRenderServices();
    const std::filesystem::path outDir = am.GetAssetRoot() / "AnimationDemos" / "KimodoMotion";
    const PartAssetSet assets = EnsureDemoAssets(outDir, &am.GetRegistry(), rs);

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
        const GUID resolvedStageMat =
            assets.StageMatGuid.IsNull() ? Engine::Renderer::PrimitiveGenerator::DefaultMaterialGuid()
                                         : assets.StageMatGuid;
        const Components::MeshRenderer mr =
            Engine::Renderer::PrimitiveGenerator::MakePrimitiveMeshRenderer(rs, assets.UnitBoxGuid, resolvedStageMat);
        world.AddComponentImmediate<Components::MeshRenderer>(plinth, mr);
        world.AddComponentImmediate<Components::LocalBounds>(
            plinth, Engine::Renderer::PrimitiveGenerator::MakePrimitiveLocalBounds(rs, assets.UnitBoxGuid));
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
            world, rs, entityName, Vector3(xPos, 0.0f, 0.0f), assets, assets.AccentMats[i],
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
