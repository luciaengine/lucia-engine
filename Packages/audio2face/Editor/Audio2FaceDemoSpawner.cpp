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
#include "Mathematics/Quaternion.h"
#include "Mathematics/WorldPosition.h"
#include "Rendering/Materials/MaterialDocument.h"

#include <nlohmann/json.hpp>

#include <algorithm>
#include <cmath>
#include <filesystem>
#include <fstream>
#include <iomanip>
#include <sstream>
#include <vector>

namespace GameEngine::Audio2Face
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

    void AddBox(float hx, float hy, float hz)
    {
        const float x0 = -hx, x1 = hx;
        const float y0 = -hy, y1 = hy;
        const float z0 = -hz, z1 = hz;
        AddQuad({x0, y1, z0}, {x1, y1, z0}, {x1, y1, z1}, {x0, y1, z1}, {0.0f, 1.0f, 0.0f});
        AddQuad({x0, y0, z1}, {x1, y0, z1}, {x1, y0, z0}, {x0, y0, z0}, {0.0f, -1.0f, 0.0f});
        AddQuad({x0, y0, z1}, {x0, y1, z1}, {x0, y1, z0}, {x0, y0, z0}, {-1.0f, 0.0f, 0.0f});
        AddQuad({x1, y0, z0}, {x1, y1, z0}, {x1, y1, z1}, {x1, y0, z1}, {1.0f, 0.0f, 0.0f});
        AddQuad({x0, y0, z0}, {x0, y1, z0}, {x1, y1, z0}, {x1, y0, z0}, {0.0f, 0.0f, -1.0f});
        AddQuad({x1, y0, z1}, {x1, y1, z1}, {x0, y1, z1}, {x0, y0, z1}, {0.0f, 0.0f, 1.0f});
    }

    std::string Finish() const
    {
        return "o UnitFaceBox\nusemtl Mat\n" +
               Vertices.str() + Uvs.str() + Normals.str() + Faces.str();
    }
};

bool WriteTextFile(const std::filesystem::path& path, const std::string& text)
{
    std::error_code ec;
    std::filesystem::create_directories(path.parent_path(), ec);
    std::ofstream out(path, std::ios::binary | std::ios::trunc);
    if (!out.is_open()) return false;
    out.write(text.data(), static_cast<std::streamsize>(text.size()));
    return out.good();
}

std::string MakeMaterialJson(const std::string& name, float r, float g, float b)
{
    MaterialDocument doc = MaterialDocument::CreateDefaultPBR(name);
    doc.properties["baseColor"] = std::vector<float>{r, g, b, 1.0f};
    doc.properties["roughness"] = 0.48f;
    doc.properties["metallic"] = 0.08f;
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
    return GUID::Derive(GUID::Null(), "audio2face:" + path.generic_string());
}

ECS::EntityHandle CreateFacePart(ECS::World& world,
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
        Components::MeshRenderer mr{};
        mr.modelAssetGuid.Set(boxGuid);
        if (!matGuid.IsNull())
            mr.materialAssetGuid.Set(matGuid);
        world.AddComponentImmediate<Components::MeshRenderer>(entity, mr);
        Components::LocalBounds bounds{};
        bounds.Box.center = Vector3(0.0f, 0.0f, 0.0f);
        bounds.Box.halfExtents = Vector3(0.5f, 0.5f, 0.5f);
        world.AddComponentImmediate<Components::LocalBounds>(entity, bounds);
    }
    return entity;
}

} // namespace

Audio2FaceSpawnReport SpawnTalkingFaceDemo(ECS::World& world, const Vector3& position)
{
    auto& am = EngineCore::GetInstance().GetAssetManager();
    const std::filesystem::path outDir = am.GetAssetRoot() / "Generated" / "Audio2Face";
    std::vector<std::filesystem::path> files;

    const std::filesystem::path boxPath = outDir / "UnitFaceBox.obj";
    if (!std::filesystem::exists(boxPath))
    {
        BoxObjWriter writer;
        writer.AddBox(0.5f, 0.5f, 0.5f);
        if (WriteTextFile(boxPath, writer.Finish()))
            files.push_back(boxPath);
    }

    const std::filesystem::path skinMatPath = outDir / "FaceSkin.mat";
    if (!std::filesystem::exists(skinMatPath))
    {
        if (WriteTextFile(skinMatPath, MakeMaterialJson("FaceSkin", 0.44f, 0.85f, 0.62f)))
            files.push_back(skinMatPath);
    }
    const std::filesystem::path featureMatPath = outDir / "FaceFeature.mat";
    if (!std::filesystem::exists(featureMatPath))
    {
        if (WriteTextFile(featureMatPath, MakeMaterialJson("FaceFeature", 0.14f, 0.18f, 0.22f)))
            files.push_back(featureMatPath);
    }
    const std::filesystem::path mouthMatPath = outDir / "FaceMouth.mat";
    if (!std::filesystem::exists(mouthMatPath))
    {
        if (WriteTextFile(mouthMatPath, MakeMaterialJson("FaceMouth", 0.94f, 0.52f, 0.48f)))
            files.push_back(mouthMatPath);
    }

    if (!files.empty())
        Editor::EditorSceneCommands::Get().RegisterImportedAssets(files);

    AssetRegistry* registry = &am.GetRegistry();
    const GUID boxGuid = EnsureAssetGuid(registry, boxPath);
    const GUID skinGuid = EnsureAssetGuid(registry, skinMatPath);
    const GUID featureGuid = EnsureAssetGuid(registry, featureMatPath);
    const GUID mouthGuid = EnsureAssetGuid(registry, mouthMatPath);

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

    CreateFacePart(world, root, "FaceHead", 0, {0.0f, 0.0f, 0.0f}, {0.20f, 0.24f, 0.20f}, boxGuid, skinGuid);
    CreateFacePart(world, root, "FaceJaw", 1, {0.0f, -0.055f, 0.085f}, {0.11f, 0.025f, 0.035f}, boxGuid, mouthGuid);
    CreateFacePart(world, root, "FaceLeftEye", 2, {-0.045f, 0.035f, 0.10f}, {0.032f, 0.024f, 0.018f}, boxGuid, featureGuid);
    CreateFacePart(world, root, "FaceRightEye", 3, {0.045f, 0.035f, 0.10f}, {0.032f, 0.024f, 0.018f}, boxGuid, featureGuid);
    CreateFacePart(world, root, "FaceLeftBrow", 4, {-0.048f, 0.068f, 0.10f}, {0.045f, 0.012f, 0.016f}, boxGuid, featureGuid);
    CreateFacePart(world, root, "FaceRightBrow", 5, {0.048f, 0.068f, 0.10f}, {0.045f, 0.012f, 0.016f}, boxGuid, featureGuid);

    Editor::EditorSceneCommands::Get().NotifyWorldStructureChanged(&world);
    Editor::EditorSceneCommands::Get().SelectEntity(root);

    Audio2FaceSpawnReport report;
    report.RootEntity = root;
    report.Summary = "Spawned Audio2Face talking face demo with 52 MorphTargetWeights channels.";
    return report;
}

} // namespace GameEngine::Audio2Face
