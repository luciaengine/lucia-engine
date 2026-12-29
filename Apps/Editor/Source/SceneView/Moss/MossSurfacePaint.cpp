#include "SceneView/Moss/MossBrush.h"

#include "Assets/AssetManager.h"
#include "Assets/LodAssetSettings.h"
#include "Assets/ModelAsset.h"
#include "Components/Hierarchy.h"
#include "Components/Rendering/DecalProjector.h"
#include "Components/Rendering/MeshRenderer.h"
#include "Components/Rendering/MossPatch.h"
#include "Components/Transform.h"
#include "Core/ApplicationPaths.h"
#include "Core/Engine.h"
#include "ECS/ECSTemplates.h"
#include "EditorChangeNotifications.h"
#include "Engine/Build/CancellableShellProcess.h"
#include "Engine/Rendering/ExternalProceduralProviders.h"
#include "Engine/Rendering/ModelRenderSetup.h"
#include "Engine/Rendering/PrimitiveGenerator.h"
#include "JobSystem/WorkStealingThreadPool.h"
#include "Logger/Logger.h"
#include "Picking/ScenePick.h"
#include "Platform/Process.h"
#include "Scene/SceneRaycast.h"
#include "SceneView/Moss/MossBakeQueue.h"
#include "SceneView/Moss/MossDistribution.h"
#include "SceneView/Moss/MossTufts.h"
#include "SceneView/Moss/NativeMossBaker.h"
#include "SceneView/SceneViewController.h"
#include "Types/PathUtils.h"
#include "UndoRedo/UndoRedoService.h"

#include <algorithm>
#include <array>
#include <cmath>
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
    float Density;
    bool MossOnly;
    bool Bake;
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
// A command is attached to the stroke immediately. Undo can disarm a pending
// result; redo can reuse it without running the texture baker again.
struct SurfaceBake
{
    ECS::EntityHandleRun Run;
    ECS::EntityHandle Receiver;
    GUID Rock;
    EditorChangeNotifications* Changes{};
    struct Patch
    {
        ECS::EntityHandle Entity;
        GUID Model;
        nlohmann::json Tufts;
        std::optional<Components::MeshRenderer> Previous;
        float PreviousAlpha{};
        std::unique_ptr<IEditorCommand> Instances;
    };
    std::vector<Patch> Patches;
    std::filesystem::path Directory;
    bool Active = false;
    bool Applied = false;

    void SetActive(bool active)
    {
        Active = active;
        if (Applied == active || Patches.empty() || !ECS::World::IsEntityHandleRunLive(Run))
            return;
        auto& world = *ECS::World::FindLiveWorld(Run.WorldId);
        auto* rock = world.GetComponent<Components::MeshRenderer>(Receiver);
        Engine::Renderer::ExternalProceduralMeshInfo extRock{};
        const bool isExternalRock = !rock && Engine::Renderer::ResolveExternalCpuMesh(world, Receiver, extRock);
        if ((rock && rock->modelAssetGuid.ToGuid() != Rock)
            || (!rock && (!isExternalRock || extRock.MeshGuid != Rock))
            || (!rock && !isExternalRock))
            return;
        if (active)
        {
            // Validate and prepare every replacement before changing the first live patch.
            for (auto& patch : Patches)
            {
                if (patch.Instances)
                    continue;
                const auto* mesh = world.GetComponent<Components::MeshRenderer>(patch.Entity);
                const auto* decal = world.GetComponent<Components::DecalProjector>(patch.Entity);
                if (!mesh || !decal)
                    continue;
                patch.Previous = *mesh;
                patch.PreviousAlpha = decal->Tint.a;
                patch.Instances = MakeMossTuftEdit(world, patch.Entity, Directory, patch.Tufts, nullptr);
            }
        }
        for (auto& patch : Patches)
        {
            const auto* previous = world.GetComponent<Components::DecalProjector>(patch.Entity);
            if (!previous || !patch.Instances)
                continue;
            auto decal = *previous;
            if (active)
            {
                Components::MeshRenderer surface;
                surface.shadowCasting = Components::ShadowCasting::Off;
                surface.modelAssetGuid.Set(patch.Model);
                if (patch.Model.IsNull())
                    surface.RenderLayers = Rendering::RenderLayerMask::None();
                decal.Tint.a = 0;
                world.AddComponentImmediate(patch.Entity, surface);
                patch.Instances->Do();
            }
            else if (patch.Previous)
            {
                patch.Instances->Undo();
                auto restored = *patch.Previous;
                restored.meshGpuHandleId = 0;
                world.AddComponentImmediate(patch.Entity, restored);
                decal.Tint.a = patch.PreviousAlpha;
            }
            world.AddComponentImmediate(patch.Entity, decal);
        }
        Applied = active;
        NotifyWorldStructure(Changes, &world);
    }
};
class SurfaceBakeCommand final : public IEditorCommand
{
  public:
    explicit SurfaceBakeCommand(std::shared_ptr<SurfaceBake> result) : m_Result(std::move(result)) {}
    const char* GetName() const override { return "Bake moss surface"; }
    void Do() override { m_Result->SetActive(true); }
    void Undo() override { m_Result->SetActive(false); }

  private:
    std::shared_ptr<SurfaceBake> m_Result;
};

} // namespace

bool BakeMossSurface(SceneViewController& view, ECS::EntityHandle receiver, std::span<const GUID> brushTextures,
                     std::span<const MossBrushRegion> regions, bool allowAsyncFallback)
{
    auto& world = view.GetWorld();
    const auto* renderer = world.GetComponent<Components::MeshRenderer>(receiver);
    const auto* host = world.GetComponent<Components::WorldTransform>(receiver);
    if (!host)
        return true;
    auto& engine = EngineCore::GetInstance();
    auto& assets = engine.GetAssetManager();
    GUID guid{};
    uint64_t geometryRevision = 0u;
    const ModelAsset* model = nullptr;
    SharedPtr<Asset> asset;
    const Mesh* mesh = nullptr;
    if (renderer)
    {
        guid = renderer->modelAssetGuid.ToGuid();
        asset = assets.GetAsset(guid);
        model = dynamic_cast<const ModelAsset*>(asset.get());
        mesh = Engine::Renderer::PrimitiveGenerator::CachedMeshByGuid(guid);
        if (!mesh && model && model->IsLoaded())
        {
            const auto submesh = Engine::Renderer::ResolveSubmeshIndex(guid, *model, *renderer);
            if (submesh < model->GetMeshCount())
                mesh = &model->GetMesh(submesh);
        }
    }
    if (!mesh)
    {
        Engine::Renderer::ExternalProceduralMeshInfo extInfo{};
        if (Engine::Renderer::ResolveExternalCpuMesh(world, receiver, extInfo) && extInfo.CpuMesh)
        {
            mesh = extInfo.CpuMesh.get();
            guid = extInfo.MeshGuid;
            geometryRevision = extInfo.GeometryRevision;
        }
    }
    if (!mesh || mesh->Indices.empty())
        return true;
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
                  const float radius = glm::length(pose.Basis.GetGLM()[0]) * 0.5f;
                  const bool bake = std::ranges::any_of(regions, [&](const auto& region)
                  { return (pose.Position - region.Center).Length() <= radius + region.Radius + 0.18f; });
                  const auto* meta = world.GetComponent<Components::MossPatch>(entity);
                  const float density = meta ? ClampMossDensity(meta->Density) : kMossBrushDefaultDensity;
                  const bool mossOnly = meta ? meta->MossOnly : false;
                  dabs.push_back({entity, pose, static_cast<size_t>(preset - brushTextures.begin()), decal.Opacity,
                                  density, mossOnly, bake}); });
    if (std::ranges::none_of(dabs, &Dab::Bake))
        return true;
    // Entity order is stable across archetype changes and deterministic for overlapping species.
    std::sort(dabs.begin(), dabs.end(), [](const Dab& a, const Dab& b)
              { return a.Entity < b.Entity; });
    const auto assetsRoot = engine.GetResolvedAssetRoot();
    const auto modelPath = model ? assets.ResolveAssetPath(model->GetPath()) : std::filesystem::path{};
    std::error_code ec;
    const bool generatedRock = !modelPath.empty() && std::filesystem::equivalent(
                                                         modelPath.parent_path(), assetsRoot / "Models/GeoloJS/Generated", ec);
    const auto directory = engine.GetResolvedAssetRoot() / "Models/Moss/Surfaces";

    if (!generatedRock)
    {
        // Fast synchronous native C++20 WeedsJS surface bake (zero Node.js dependency).
        std::vector<float> rawPositions;
        rawPositions.reserve(mesh->Vertices.size() * 3);
        for (const auto& vertex : mesh->Vertices)
        {
            rawPositions.push_back(vertex.Position[0]);
            rawPositions.push_back(vertex.Position[1]);
            rawPositions.push_back(vertex.Position[2]);
        }
        NativeMossHostMesh hostMesh{};
        hostMesh.MeshGuid = guid;
        hostMesh.GeometryRevision = geometryRevision;
        hostMesh.HostBasis = host->Basis;
        hostMesh.Positions = rawPositions;
        hostMesh.Indices = mesh->Indices;

        std::vector<NativeMossStamp> nativeStamps;
        nativeStamps.reserve(dabs.size());
        for (const auto& dab : dabs)
        {
            NativeMossStamp stamp{};
            stamp.Position = Mathematics::Vector3(dab.Pose.Position - host->Position);
            stamp.Basis = dab.Pose.Basis;
            const auto& basis = dab.Pose.Basis.GetGLM();
            stamp.Opacity = dab.Opacity;
            stamp.Preset = dab.Species;
            stamp.Density = dab.Density;
            stamp.MossOnly = dab.MossOnly;
            stamp.Bake = dab.Bake;
            if (dab.Bake && !dab.MossOnly)
            {
                const auto* previous = world.GetComponent<Components::MeshRenderer>(dab.Entity);
                AssetMetadata metadata{};
                if (previous && assets.GetRegistry().TryGetAssetMetadata(previous->modelAssetGuid.ToGuid(), metadata))
                    stamp.PreviousModelFile = PathToUtf8(metadata.Path.filename());
            }
            const Mathematics::Vector3 normal = Mathematics::Vector3(basis[1]).Normalize();
            Scene::PickOptions options;
            options.RestrictToEntity = receiver;
            options.MaxDistance = .008f;
            const auto pick = Editor::Picking::PickScene({dab.Pose.Position + normal * .004f, normal * -1.0f}, world, options);
            if (pick.Hit && pick.Best.TriangleIndex < mesh->Indices.size() / 3)
                stamp.FaceIndex = static_cast<uint32_t>(pick.Best.TriangleIndex);
            nativeStamps.push_back(std::move(stamp));
        }

        std::vector<NativeMossBakeResult> baked;
        std::string bakeError;
        if (!NativeMossBaker::Bake(hostMesh, nativeStamps, directory, baked, &bakeError))
        {
            Logger::Log::Warning("Moss brush: native surface bake failed: {}", bakeError);
            return true;
        }

        auto result = std::make_shared<SurfaceBake>();
        result->Run = world.GetEntityHandleRun();
        result->Receiver = receiver;
        result->Rock = guid;
        result->Changes = view.GetChangeNotifications();
        result->Directory = directory;
        auto& registry = assets.GetRegistry();
        for (size_t i = 0; i < dabs.size(); ++i)
        {
            if (!dabs[i].Bake)
                continue;
            GUID coatModel;
            if (!baked[i].ModelFile.empty())
            {
                const auto path = directory / baked[i].ModelFile;
                const auto registered = registry.RegisterAssetByPath(path);
                if (!registered.IsOk() || !registry.SetMetaValue(path, LodAssetSettings::kUseGlobalKey, "0") ||
                    !registry.SetMetaValue(path, LodAssetSettings::kGenerateKey, "0"))
                {
                    Logger::Log::Warning("Moss brush: cannot register painted coat {}", PathToUtf8(path));
                    return true;
                }
                coatModel = registered.Value();
            }
            nlohmann::json tufts = nlohmann::json::array();
            for (const auto& t : baked[i].Tufts)
            {
                std::vector<float> elements;
                elements.reserve(9);
                for (int col = 0; col < 3; ++col)
                    for (int row = 0; row < 3; ++row)
                        elements.push_back(t.Basis[col][row]);
                tufts.push_back({{"model", t.ModelFile},
                                 {"position", {t.Position.x, t.Position.y, t.Position.z}},
                                 {"basis", std::move(elements)},
                                 {"color", {t.Color.r, t.Color.g, t.Color.b}}});
            }
            SurfaceBake::Patch patch{};
            patch.Entity = dabs[i].Entity;
            patch.Model = coatModel;
            patch.Tufts = std::move(tufts);
            result->Patches.push_back(std::move(patch));
        }
        view.GetUndoRedoService()->Execute(std::make_unique<SurfaceBakeCommand>(result));
        return true;
    }

    // Procedural boulder meshes require geolo/paint.mjs deformation against the original base rock.
    if (!allowAsyncFallback)
        return false;

    nlohmann::json request{{"instanceData", true}};
    request["assets"] = PathToUtf8(assetsRoot);
    request["current"] = PathToUtf8(modelPath);
    AssetMetadata original{};
    if (!assets.GetRegistry().TryGetAssetMetadata(GUID{"5723f483-8ede-468c-a295-bb217e01d620"}, original))
        return true;
    request["original"] = PathToUtf8(assets.ResolveAssetPath(original.Path));
    auto& hostBasisJson = request["hostBasis"] = nlohmann::json::array();
    for (int i = 0; i < 3; ++i)
        for (int j = 0; j < 3; ++j)
            hostBasisJson.push_back(host->Basis.GetGLM()[i][j]);

    auto& stamps = request["stamps"] = nlohmann::json::array();
    for (const auto& dab : dabs)
    {
        const auto p = dab.Pose.Position - host->Position;
        const auto& basis = dab.Pose.Basis.GetGLM();
        nlohmann::json stamp{
            {"position", {p.x, p.y, p.z}},
            {"opacity", dab.Opacity},
            {"preset", dab.Species},
            {"density", dab.Density},
            {"mossOnly", dab.MossOnly},
            {"bake", dab.Bake}};
        if (dab.Bake && !dab.MossOnly)
        {
            const auto* previous = world.GetComponent<Components::MeshRenderer>(dab.Entity);
            AssetMetadata metadata{};
            if (previous && assets.GetRegistry().TryGetAssetMetadata(previous->modelAssetGuid.ToGuid(), metadata))
                stamp["previous"] = PathToUtf8(metadata.Path.filename());
        }
        auto& columns = stamp["basis"] = nlohmann::json::array();
        for (int i = 0; i < 3; ++i)
            for (int j = 0; j < 3; ++j)
                columns.push_back(basis[i][j]);
        stamps.push_back(std::move(stamp));
    }

    const auto script = ApplicationPaths::GetInstallAssetsRoot().parent_path() / "Tools/StandaloneThree/geolo/paint.mjs";
    auto result = std::make_shared<SurfaceBake>();
    result->Run = world.GetEntityHandleRun();
    result->Receiver = receiver;
    result->Rock = guid;
    result->Changes = view.GetChangeNotifications();
    result->Directory = directory;
    view.GetUndoRedoService()->Execute(std::make_unique<SurfaceBakeCommand>(result));
    QueueMossBake(world.GetWorldId(), receiver.Bits(), [request = std::move(request), directory, script, result, dabs = std::move(dabs)]() -> std::function<void()>
                  {
    const BakeRequest scratch{std::filesystem::temp_directory_path() / ("lucia-moss-" + GUID::Generate().ToString() + ".json")};
    {
        std::ofstream out(scratch.Path, std::ios::binary);
        out << request;
        if (!out)
            return {};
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
        Logger::Log::Warning("Moss brush: Node.js is required to bake the GeoloJS boulder surface.");
        return {};
    }
    const auto process = RunProcessCaptured(PathToUtf8(node->Path), {PathToUtf8(script), PathToUtf8(scratch.Path), PathToUtf8(directory)},
                                            std::chrono::minutes(2));
    if (process.exitCode != 0)
    {
        Logger::Log::Warning("Moss brush: GeoloJS surface bake failed: {}", process.output);
        return {};
    }
    std::ifstream input(scratch.Path);
    const auto files = nlohmann::json::parse(input, nullptr, false);
    if (!files.is_array() || files.size() != dabs.size())
        return {};
    return [result, dabs, files, directory]()
    {
        if (!ECS::World::IsEntityHandleRunLive(result->Run)) return;
        auto& registry = EngineCore::GetInstance().GetAssetManager().GetRegistry();
        for (size_t i = 0; i < dabs.size(); ++i)
        {
            if (!dabs[i].Bake) continue;
            const auto& file = files.at(i);
            GUID model;
            if (!file.at("model").is_null())
            {
                const auto path = directory / file.at("model").get<std::string>();
                const auto registered = registry.RegisterAssetByPath(path);
                if (!registered.IsOk() || !registry.SetMetaValue(path, LodAssetSettings::kUseGlobalKey, "0") ||
                    !registry.SetMetaValue(path, LodAssetSettings::kGenerateKey, "0"))
                    throw std::runtime_error("Cannot register painted coat");
                model = registered.Value();
            }
            SurfaceBake::Patch patch{};
            patch.Entity = dabs[i].Entity;
            patch.Model = model;
            patch.Tufts = file.at("tufts");
            result->Patches.push_back(std::move(patch));
        }
        result->SetActive(result->Active);
    }; });
    return true;
}
} // namespace GameEngine::Editor
