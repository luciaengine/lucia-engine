#include "Audio2FaceDemoSpawner.h"

#include "Audio2FaceComponent.h"

#include "Assets/AssetManager.h"
#include "Assets/AssetRegistry.h"
#include "Assets/MaterialAsset.h"
#include "Components/Hierarchy.h"
#include "Components/Name.h"
#include "Components/Rendering/LocalBounds.h"
#include "Components/Rendering/MeshRenderer.h"
#include "Components/Rendering/MorphTargetWeights.h"
#include "Components/Transform.h"
#include "Core/Engine.h"
#include "ECS/ECSTemplates.h"
#include "ECS/World.h"
#include "ECS/WorldTemplateImplementations.inl"
#include "Editor/Registries/EditorSceneCommands.h"
#include "Engine/Rendering/MaterialSystem.h"
#include "Engine/Rendering/PrimitiveGenerator.h"
#include "Engine/Rendering/RenderServices.h"
#include "Mathematics/Quaternion.h"
#include "Mathematics/WorldPosition.h"
#include "Rendering/Materials/MaterialDocument.h"

#include <nlohmann/json.hpp>

#include <algorithm>
#include <cmath>
#include <filesystem>
#include <fstream>
#include <vector>

namespace GameEngine::Audio2Face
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
    if (!out.is_open()) return false;
    out.write(text.data(), static_cast<std::streamsize>(text.size()));
    return out.good();
}

MaterialDocument MakeMaterialDoc(const std::string& name, float r, float g, float b)
{
    MaterialDocument doc = MaterialDocument::CreateDefaultPBR(name);
    doc.properties["baseColor"] = std::vector<float>{r, g, b, 1.0f};
    doc.properties["roughness"] = 0.48f;
    doc.properties["metallic"] = 0.08f;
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

ECS::EntityHandle CreateFacePart(ECS::World& world,
                                 Engine::Renderer::RenderServices* rs,
                                 ECS::EntityHandle parent,
                                 const std::string& label,
                                 int32_t order,
                                 const Vector3& pos,
                                 const Vector3& scale,
                                 const GUID& boxGuid,
                                 const GUID& matGuid)
{
    const ECS::EntityHandle entity = world.CreateEntity();
    world.AddComponentImmediate<Components::Name>(entity, Components::MakeName(label));
    world.AddComponentImmediate<Components::Transform>(
        entity,
        Components::Transform::FromTRS(
            Mathematics::WorldPosition::FromVector3(pos),
            Quaternion::Identity(),
            scale));
    world.AddComponentImmediate<Components::HierarchyOrder>(entity, Components::HierarchyOrder{order});
    world.AddComponentImmediate<Components::Parent>(entity, Components::Parent{parent});
    if (!boxGuid.IsNull())
    {
        const GUID resolvedMat =
            matGuid.IsNull() ? Engine::Renderer::PrimitiveGenerator::DefaultMaterialGuid() : matGuid;
        const Components::MeshRenderer mr =
            Engine::Renderer::PrimitiveGenerator::MakePrimitiveMeshRenderer(rs, boxGuid, resolvedMat);
        world.AddComponentImmediate<Components::MeshRenderer>(entity, mr);
        world.AddComponentImmediate<Components::LocalBounds>(
            entity, Engine::Renderer::PrimitiveGenerator::MakePrimitiveLocalBounds(rs, boxGuid));
    }
    return entity;
}

} // namespace

Audio2FaceSpawnReport SpawnTalkingFaceDemo(ECS::World& world, const Vector3& position)
{
    auto& engine = EngineCore::GetInstance();
    auto& am = engine.GetAssetManager();
    auto* rs = engine.GetRenderServices();
    const std::filesystem::path outDir = am.GetAssetRoot() / "AnimationDemos" / "Audio2Face";

    AssetRegistry* registry = &am.GetRegistry();
    const GUID boxGuid = Engine::Renderer::PrimitiveGenerator::CubeGuid();
    const GUID skinGuid = EnsureMaterialAsset(registry, rs, outDir / "FaceSkin.mat",
                                              MakeMaterialDoc("FaceSkin", 0.44f, 0.85f, 0.62f));
    const GUID featureGuid = EnsureMaterialAsset(registry, rs, outDir / "FaceFeature.mat",
                                                 MakeMaterialDoc("FaceFeature", 0.14f, 0.18f, 0.22f));
    const GUID mouthGuid = EnsureMaterialAsset(registry, rs, outDir / "FaceMouth.mat",
                                               MakeMaterialDoc("FaceMouth", 0.94f, 0.52f, 0.48f));

    const ECS::EntityHandle root = world.CreateEntity();
    world.AddComponentImmediate<Components::Name>(root, Components::MakeName("Audio2Face_TalkingFace"));
    world.AddComponentImmediate<Components::Transform>(
        root,
        Components::Transform::FromTRS(
            Mathematics::WorldPosition::FromVector3(position + Vector3(0.0f, 1.45f, 0.0f)),
            Quaternion::Identity(),
            Vector3(1.0f, 1.0f, 1.0f)));

    Components::MorphTargetWeights morph{};
    morph.weightCount = 52u;
    world.AddComponentImmediate<Components::MorphTargetWeights>(root, morph);

    Components::Audio2Face comp{};
    comp.UseSyntheticSpeech = true;
    comp.DriveChildFaceRig = true;
    world.AddComponentImmediate<Components::Audio2Face>(root, comp);

    CreateFacePart(world, rs, root, "FaceHead", 0, {0.0f, 0.0f, 0.0f}, {0.20f, 0.24f, 0.20f}, boxGuid, skinGuid);
    CreateFacePart(world, rs, root, "FaceJaw", 1, {0.0f, -0.055f, 0.085f}, {0.11f, 0.025f, 0.035f}, boxGuid, mouthGuid);
    CreateFacePart(world, rs, root, "FaceLeftEye", 2, {-0.045f, 0.035f, 0.10f}, {0.032f, 0.024f, 0.018f}, boxGuid, featureGuid);
    CreateFacePart(world, rs, root, "FaceRightEye", 3, {0.045f, 0.035f, 0.10f}, {0.032f, 0.024f, 0.018f}, boxGuid, featureGuid);
    CreateFacePart(world, rs, root, "FaceLeftBrow", 4, {-0.048f, 0.068f, 0.10f}, {0.045f, 0.012f, 0.016f}, boxGuid, featureGuid);
    CreateFacePart(world, rs, root, "FaceRightBrow", 5, {0.048f, 0.068f, 0.10f}, {0.045f, 0.012f, 0.016f}, boxGuid, featureGuid);

    Editor::EditorSceneCommands::Get().NotifyWorldStructureChanged(&world);
    Editor::EditorSceneCommands::Get().SelectEntity(root);

    Audio2FaceSpawnReport report;
    report.RootEntity = root;
    report.Summary = "Spawned Audio2Face talking face demo with 52 MorphTargetWeights channels.";
    return report;
}

} // namespace GameEngine::Audio2Face
