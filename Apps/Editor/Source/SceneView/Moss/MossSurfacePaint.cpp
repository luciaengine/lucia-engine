#include "SceneView/Moss/MossBrush.h"

#include "Assets/AssetManager.h"
#include "Assets/LodAssetSettings.h"
#include "Assets/ModelAsset.h"
#include "Components/Hierarchy.h"
#include "Components/Rendering/DecalProjector.h"
#include "Components/Rendering/MeshRenderer.h"
#include "Components/Transform.h"
#include "Core/ApplicationPaths.h"
#include "Core/Engine.h"
#include "ECS/ECSTemplates.h"
#include "Engine/Build/CancellableShellProcess.h"
#include "Engine/Rendering/ModelRenderSetup.h"
#include "Engine/Rendering/PrimitiveGenerator.h"
#include "Logger/Logger.h"
#include "Platform/Process.h"
#include "Scene/SceneRaycast.h"
#include "SceneView/SceneViewController.h"
#include "Types/PathUtils.h"
#include "UndoRedo/EntityComponentsEdit.h"

#include <algorithm>
#include <fstream>
#include <nlohmann/json.hpp>

namespace GameEngine::Editor
{
namespace
{
struct Dab
{
    ECS::EntityHandle Entity;
    Components::WorldTransform Pose;
    size_t Species;
    float Opacity;
};

struct BakeRequest
{
    std::filesystem::path Path;
    ~BakeRequest()
    {
        std::error_code error;
        std::filesystem::remove(Path, error);
    }
};
} // namespace

void BakeMossSurface(SceneViewController& view, ECS::EntityHandle receiver, std::span<const GUID> brushTextures)
{
    auto& world = view.GetWorld();
    const auto* renderer = world.GetComponent<Components::MeshRenderer>(receiver);
    const auto* host = world.GetComponent<Components::WorldTransform>(receiver);
    if (!renderer || !host)
        return;
    auto& engine = EngineCore::GetInstance();
    auto& assets = engine.GetAssetManager();
    const auto guid = renderer->modelAssetGuid.ToGuid();
    const auto asset = assets.GetAsset(guid);
    const auto* model = dynamic_cast<const ModelAsset*>(asset.get());
    const Mesh* mesh = Engine::Renderer::PrimitiveGenerator::CachedMeshByGuid(guid);
    if (!mesh && model && model->IsLoaded())
    {
        const auto submesh = Engine::Renderer::ResolveSubmeshIndex(guid, *model, *renderer);
        if (submesh < model->GetMeshCount())
            mesh = &model->GetMesh(submesh);
    }
    if (!mesh || mesh->Indices.empty())
        return;
    std::vector<Dab> dabs;
    world.Query<ECS::Read<Components::Parent>, ECS::Read<Components::Transform>, ECS::Read<Components::DecalProjector>>()
        .Each([&](ECS::EntityHandle entity, const Components::Parent& parent, const Components::Transform& local,
                  const Components::DecalProjector& decal)
              {
                  if (parent.Entity != receiver || decal.Texture.IsNull()) return;
                  const auto preset = std::find(brushTextures.begin(), brushTextures.end(), decal.Texture.Guid);
                  if (preset == brushTextures.end()) return;
                  Components::WorldTransform pose;
                  Components::ComposeWorldPose(*host, local, pose);
                  dabs.push_back({entity, pose, static_cast<size_t>(preset - brushTextures.begin()), decal.Opacity}); });
    if (dabs.empty())
        return;
    // Entity order is stable across archetype changes and deterministic for overlapping species.
    std::sort(dabs.begin(), dabs.end(), [](const Dab& a, const Dab& b)
              { return a.Entity < b.Entity; });
    nlohmann::json request;
    const auto assetsRoot = engine.GetResolvedAssetRoot();
    const auto modelPath = model ? assets.ResolveAssetPath(model->GetPath()) : std::filesystem::path{};
    std::error_code ec;
    const bool generatedRock = !modelPath.empty() && std::filesystem::equivalent(
        modelPath.parent_path(), assetsRoot / "Models/GeoloJS/Generated", ec);
    if (generatedRock)
    {
        request["assets"] = PathToUtf8(assetsRoot);
        request["current"] = PathToUtf8(modelPath);
        AssetMetadata original{};
        if (!assets.GetRegistry().TryGetAssetMetadata(GUID{"5723f483-8ede-468c-a295-bb217e01d620"}, original))
            return;
        request["original"] = PathToUtf8(assets.ResolveAssetPath(original.Path));
        auto& basis = request["hostBasis"] = nlohmann::json::array();
        for (int i = 0; i < 3; ++i)
            for (int j = 0; j < 3; ++j)
                basis.push_back(host->Basis.GetGLM()[i][j]);
    }
    else
    {
        auto& positions = request["position"] = nlohmann::json::array();
        for (const auto& vertex : mesh->Vertices)
        {
            const auto p = host->Basis.GetGLM() * glm::vec3(vertex.Position[0], vertex.Position[1], vertex.Position[2]);
            positions.push_back(p.x);
            positions.push_back(p.y);
            positions.push_back(p.z);
        }
        auto indices = mesh->Indices;
        if (glm::determinant(host->Basis.GetGLM()) < 0)
            for (size_t i = 0; i + 2 < indices.size(); i += 3)
                std::swap(indices[i + 1], indices[i + 2]);
        request["indices"] = std::move(indices);
    }
    auto& stamps = request["stamps"] = nlohmann::json::array();
    for (const auto& dab : dabs)
    {
        const auto p = dab.Pose.Position - host->Position;
        const auto& basis = dab.Pose.Basis.GetGLM();
        nlohmann::json stamp{{"position", {p.x, p.y, p.z}}, {"opacity", dab.Opacity}, {"preset", dab.Species}};
        auto& columns = stamp["basis"] = nlohmann::json::array();
        for (int i = 0; i < 3; ++i)
            for (int j = 0; j < 3; ++j)
                columns.push_back(basis[i][j]);
        if (!generatedRock)
        {
            const Mathematics::Vector3 normal = Mathematics::Vector3(basis[1]).Normalize();
            Scene::PickOptions options;
            options.RestrictToEntity = receiver;
            options.MaxDistance = .008f;
            const auto pick = Scene::RaycastScene({dab.Pose.Position + normal * .004f, normal * -1.0f}, world, options);
            if (pick.Hit && pick.Best.TriangleIndex < mesh->Indices.size() / 3)
                stamp["face"] = pick.Best.TriangleIndex;
        }
        stamps.push_back(std::move(stamp));
    }

    const auto directory = engine.GetResolvedAssetRoot() / "Models/Moss/Surfaces";
    const auto script = ApplicationPaths::GetInstallAssetsRoot().parent_path() / "Tools/StandaloneThree" /
                        (generatedRock ? "geolo/paint.mjs" : "moss/paint.mjs");
    const BakeRequest scratch{std::filesystem::temp_directory_path() / ("lucia-moss-" + GUID::Generate().ToString() + ".json")};
    {
        std::ofstream out(scratch.Path, std::ios::binary);
        out << request;
        if (!out)
            return;
    }
    auto folders = Platform::PathFolders({});
#if defined(__APPLE__)
    folders.emplace_back("/opt/homebrew/bin");
    folders.emplace_back("/usr/local/bin");
#endif
    const auto programs = Platform::FindPrograms("node", folders);
    const auto node = std::ranges::find(programs, Platform::FoundProgramKind::Executable, &Platform::FoundProgram::Kind);
    if (node == programs.end())
    {
        Logger::Log::Warning("Moss brush: Node.js is required to bake the WeedsJS surface.");
        return;
    }
    const auto process = RunProcessCaptured(PathToUtf8(node->Path), {PathToUtf8(script), PathToUtf8(scratch.Path), PathToUtf8(directory)},
                                            std::chrono::seconds(15));
    if (process.exitCode != 0)
    {
        Logger::Log::Warning("Moss brush: WeedsJS surface bake failed: {}", process.output);
        return;
    }
    std::ifstream result(scratch.Path);
    const auto files = nlohmann::json::parse(result, nullptr, false);
    if (!files.is_array() || files.size() != dabs.size())
        return;
    std::vector<GUID> models(dabs.size());
    for (size_t i = 0; i < dabs.size(); ++i)
    {
        if (files[i].is_null())
            continue;
        const auto path = directory / files[i].get<std::string>();
        auto& registry = assets.GetRegistry();
        const auto registered = registry.RegisterAssetByPath(path);
        if (!registered.IsOk())
            return;
        // Each triangle has its own pigment chart. Simplification breaks that mapping.
        if (!registry.SetMetaValue(path, LodAssetSettings::kUseGlobalKey, "0") ||
            !registry.SetMetaValue(path, LodAssetSettings::kGenerateKey, "0"))
            return;
        models[i] = registered.Value();
    }
    for (size_t i = 0; i < dabs.size(); ++i)
    {
        const auto entity = dabs[i].Entity;
        CommitEntityComponentsEdit(world, entity, view.GetUndoRedoService(), view.GetChangeNotifications(),
                                   "Paint surface moss", [&]
                                   {
            auto decal = *world.GetComponent<Components::DecalProjector>(entity);
            const auto* existing = world.GetComponent<Components::MeshRenderer>(entity);
            if (existing && existing->modelAssetGuid.Guid == models[i] && decal.Tint.a == 0) return false;
            Components::MeshRenderer surface;
            surface.modelAssetGuid.Guid = models[i];
            surface.shadowCasting = Components::ShadowCasting::Off;
            if (models[i].IsNull()) surface.RenderLayers = Rendering::RenderLayerMask::None();
            // The projector keeps editable stroke parameters. Its pigment is now in the shared surface.
            decal.Tint.a = 0;
            world.AddComponentImmediate(entity, decal);
            world.AddComponentImmediate(entity, surface);
            return true; });
    }
}
} // namespace GameEngine::Editor
