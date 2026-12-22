#include "Inspectors/MeshRendererInspector.h"
#include "SceneView/Moss/MossTufts.h"
#include "SceneView/Moss/MossBakeQueue.h"

#include "Assets/AssetManager.h"
#include "Assets/LodAssetSettings.h"
#include "Components/Hierarchy.h"
#include "Components/Name.h"
#include "Components/Rendering/DecalProjector.h"
#include "Components/Rendering/InstanceColor.h"
#include "Components/Rendering/MeshGPUData.h"
#include "Components/Rendering/MeshRenderer.h"
#include "Components/Transform.h"
#include "Core/ApplicationPaths.h"
#include "Core/Engine.h"
#include "ECS/ECSTemplates.h"
#include "Engine/Build/CancellableShellProcess.h"
#include "InspectorRegistry.h"
#include "Inspectors/InspectorUIHelpers.h"
#include "Logger/Logger.h"
#include "Platform/Process.h"
#include "Types/ParseNumber.h"
#include "Types/PathUtils.h"
#include "UndoRedo/EntityComponentsEdit.h"
#include "UndoRedo/CompoundScope.h"

#include <algorithm>
#include <array>
#include <fstream>
#include <nlohmann/json.hpp>

namespace GameEngine
{
namespace
{
const GUID kGranite{"5723f483-8ede-468c-a295-bb217e01d620"};
constexpr std::array kSegments{0, 8, 16, 24, 32, 48, 64, 96, 128};

struct GeneratorRequest
{
    std::filesystem::path Path = std::filesystem::temp_directory_path() / ("lucia-granite-" + GUID::Generate().ToString() + ".json");
    ~GeneratorRequest()
    {
        std::error_code ec;
        std::filesystem::remove(Path, ec);
    }
};

std::filesystem::path ModelPath(const GUID& guid)
{
    auto& assets = EngineCore::GetInstance().GetAssetManager();
    AssetMetadata md{};
    if (!assets.GetRegistry().TryGetAssetMetadata(guid, md))
        return {};
    return assets.ResolveAssetPath(md.Path);
}

int Resolution(const GUID& guid)
{
    if (guid == kGranite)
        return 0;
    const auto path = ModelPath(guid);
    const auto directory = EngineCore::GetInstance().GetResolvedAssetRoot() / "Models/GeoloJS/Generated";
    std::error_code ec;
    if (path.empty() || !std::filesystem::equivalent(path.parent_path(), directory, ec))
        return -1;
    auto name = path.filename().string();
    for (auto& c : name)
        if (c >= 'A' && c <= 'Z')
            c = static_cast<char>(c - 'A' + 'a');
    for (int count : kSegments)
        if (count && name.starts_with("granite-" + std::to_string(count) + "-"))
            return count;
    return -1;
}

struct Placement
{
    ECS::EntityHandle Entity;
    GUID Model;
    Mathematics::WorldPosition Position;
};

void Regenerate(const InspectorContext& ctx, int target)
{
    auto* world = ctx.GetWorld ? ctx.GetWorld() : nullptr;
    if (!world || !world->IsValid(ctx.Entity))
        return;
    Editor::SettleMossBakes(world->GetWorldId(), true);
    const auto* renderer = world->GetComponent<Components::MeshRenderer>(ctx.Entity);
    if (!renderer)
        return;
    const int source = Resolution(renderer->modelAssetGuid.ToGuid());
    if (source < 0 || source == target)
        return;
    auto& engine = EngineCore::GetInstance();
    const auto assets = engine.GetResolvedAssetRoot();
    const auto materials = ApplicationPaths::GetInstallAssetsRoot() / "Tools/ThreeJs/GeoloJS";
    const auto original = ModelPath(kGranite);
    nlohmann::json request{{"assets", PathToUtf8(assets)}, {"original", PathToUtf8(original)}, {"materials", PathToUtf8(materials)}, {"from", source}, {"to", target}, {"instanceData", true}};
    auto& patches = request["patches"] = nlohmann::json::array();
    std::vector<Placement> changes;
    auto collectPatch = [&](ECS::EntityHandle entity, const Components::Parent& parent, const Components::Transform& pose, const Components::DecalProjector& decal)
    {
        if (parent.Entity != ctx.Entity || decal.Texture.IsNull())
            return;
        std::error_code ec;
        if (!std::filesystem::equivalent(ModelPath(decal.Texture.Guid).parent_path(), assets / "Textures/Moss", ec))
            return;
        nlohmann::json patch{{"position", {pose.Position.X, pose.Position.Y, pose.Position.Z}}, {"model", nullptr}};
        auto& basis = patch["basis"] = nlohmann::json::array();
        for (int i = 0; i < 3; ++i)
            for (int j = 0; j < 3; ++j)
                basis.push_back(pose.Basis.GetGLM()[i][j]);
        const auto* mesh = world->GetComponent<Components::MeshRenderer>(entity);
        if (mesh && !mesh->modelAssetGuid.ToGuid().IsNull())
        {
            const auto model = ModelPath(mesh->modelAssetGuid.ToGuid());
            if (std::filesystem::equivalent(model.parent_path(), assets / "Models/Moss/Surfaces", ec))
                patch["model"] = PathToUtf8(model);
        }
        if (patch["model"].is_null())
        {
            nlohmann::json tufts = nlohmann::json::array();
            world->Query<ECS::Read<Components::Parent>, ECS::Read<Components::InstanceColor>,
                         ECS::Read<Components::Transform>, ECS::Read<Components::Name>,
                         ECS::Read<Components::MeshRenderer>>()
                .Each([&](ECS::EntityHandle, const Components::Parent& childParent,
                          const Components::InstanceColor& tint, const Components::Transform& childPose,
                          const Components::Name& name, const Components::MeshRenderer& childMesh) {
                    if (childParent.Entity != entity || name.View() != "Moss tuft" ||
                        childMesh.modelAssetGuid.ToGuid().IsNull())
                        return;
                    std::error_code tuftEc;
                    const auto tuftPath = ModelPath(childMesh.modelAssetGuid.ToGuid());
                    if (!std::filesystem::equivalent(tuftPath.parent_path(), assets / "Models/Moss/Surfaces", tuftEc))
                        return;
                    nlohmann::json basisArr = nlohmann::json::array();
                    for (int idx = 0; idx < 9; ++idx)
                        basisArr.push_back(childPose.Basis.GetGLM()[idx / 3][idx % 3]);
                    tufts.push_back({
                        {"model", PathToUtf8(tuftPath.filename())},
                        {"position", {childPose.Position.X, childPose.Position.Y, childPose.Position.Z}},
                        {"basis", std::move(basisArr)},
                        {"color", {tint.Color.r, tint.Color.g, tint.Color.b}},
                    });
                });
            if (!tufts.empty())
                patch["tufts"] = std::move(tufts);
        }
        patches.push_back(std::move(patch));
        changes.push_back({entity, {}, {}});
    };
    world->Query<ECS::Read<Components::Parent>, ECS::Read<Components::Transform>, ECS::Read<Components::DecalProjector>>().Each(collectPatch);
    GeneratorRequest scratch;
    {
        std::ofstream out(scratch.Path);
        out << request;
        if (!out)
            throw std::runtime_error("Cannot write the generator request");
    }
    auto folders = Platform::PathFolders({});
#if defined(__APPLE__)
    folders.emplace_back("/opt/homebrew/bin");
    folders.emplace_back("/usr/local/bin");
#endif
    const auto programs = Platform::FindPrograms("node", folders);
    const auto node = std::ranges::find(programs, Platform::FoundProgramKind::Executable, &Platform::FoundProgram::Kind);
    if (node == programs.end())
        throw std::runtime_error("Node.js is required to generate a boulder");
    const auto script = ApplicationPaths::GetInstallAssetsRoot().parent_path() / "Tools/StandaloneThree/geolo/generate.mjs";
    const auto process = RunProcessCaptured(PathToUtf8(node->Path), {PathToUtf8(script), PathToUtf8(scratch.Path)}, std::chrono::seconds(90));
    if (process.exitCode != 0)
        throw std::runtime_error(process.output);
    std::ifstream in(scratch.Path);
    const auto result = nlohmann::json::parse(in);
    auto& registry = engine.GetAssetManager().GetRegistry();
    auto registerModel = [&](const std::string& value)
    {
        auto path = PathFromUtf8(value);
        auto registered = registry.RegisterAssetByPath(path);
        if (!registered.IsOk() || !registry.SetMetaValue(path, LodAssetSettings::kUseGlobalKey, "0") ||
            !registry.SetMetaValue(path, LodAssetSettings::kGenerateKey, "0"))
            throw std::runtime_error("Cannot register generated geometry");
        return registered.Value();
    };
    const GUID model = target ? registerModel(result.at("model").get<std::string>()) : kGranite;
    const auto& outputs = result.at("patches");
    if (outputs.size() != changes.size())
        throw std::runtime_error("Incomplete generator output");
    for (size_t i = 0; i < changes.size(); ++i)
    {
        const auto& p = outputs.at(i);
        const auto& xyz = p.at("position");
        changes[i].Position = {xyz.at(0).get<double>(), xyz.at(1).get<double>(), xyz.at(2).get<double>()};
        if (!p.at("model").is_null())
            changes[i].Model = registerModel(p.at("model").get<std::string>());
    }
    // Pre-build and validate all tuft edits before mutating the boulder or any patch entity.
    std::vector<std::unique_ptr<Editor::IEditorCommand>> tuftEdits(changes.size());
    for (size_t i = 0; i < changes.size(); ++i)
    {
        if (outputs[i].contains("tufts"))
            tuftEdits[i] = Editor::MakeMossTuftEdit(*world, changes[i].Entity, assets / "Models/Moss/Surfaces",
                                                    outputs[i].at("tufts"), ctx.ChangeNotifications);
    }
    const char* label = "Change boulder resolution";
    const Editor::CompoundScope compound(ctx.Undo, label);
    auto assign = [&](ECS::EntityHandle entity, const GUID& guid, const Mathematics::WorldPosition* pos)
    {
        auto apply = [&]
        {
            if (pos)
            {
                auto pose = *world->GetComponent<Components::Transform>(entity);
                pose.Position = *pos;
                world->AddComponentImmediate(entity, pose);
            }
            if (!guid.IsNull())
            {
                auto mesh = *world->GetComponent<Components::MeshRenderer>(entity);
                mesh.modelAssetGuid.Set(guid);
                mesh.meshId = 0;
                mesh.meshGpuHandleId = 0;
                world->AddComponentImmediate(entity, mesh);
                if (world->HasComponent<Components::MeshGPUData>(entity))
                    world->AddComponentImmediate(entity, Components::MeshGPUData{});
            }
            return true;
        };
        Editor::CommitEntityComponentsEdit(*world, entity, ctx.Undo, ctx.ChangeNotifications, label, apply);
    };
    assign(ctx.Entity, model, nullptr);
    for (size_t i = 0; i < changes.size(); ++i)
    {
        const auto& item = changes[i];
        assign(item.Entity, item.Model, &item.Position);
        if (tuftEdits[i])
        {
            if (ctx.Undo) ctx.Undo->Execute(std::move(tuftEdits[i]));
            else tuftEdits[i]->Do();
        }
    }
}
} // namespace

void AddGeoloResolutionInspector(const InspectorContext& ctx, const GUID& guid)
{
    const int current = Resolution(guid);
    if (current < 0)
        return;
    std::vector<Dropdown::Option> choices;
    for (int count : kSegments)
        choices.push_back({std::to_string(count), count ? std::to_string(count) + " segments" : "Original"});
    auto* field = InspectorUI::AddDropdownRow(ctx.Parent, "Rock resolution", choices, static_cast<int>(std::ranges::find(kSegments, current) - kSegments.begin()),
                                              "Regenerate this GeoloJS granite and fit its painted moss to the surface. Original restores the imported boulder.");
    field->SetId("GeoloRockResolution");
    auto changeResolution = [ctx, field, current](const std::string& value)
    {
        try
        {
            const auto segments = ParseInt(value);
            if (!segments || std::ranges::find(kSegments, *segments) == kSegments.end())
                throw std::invalid_argument("Unknown granite resolution");
            Regenerate(ctx, static_cast<int>(*segments));
        }
        catch (const std::exception& error)
        {
            Logger::Log::Warning("Granite generator: {}", error.what());
            field->SetSelectedIndexWithoutNotify(static_cast<int>(std::ranges::find(kSegments, current) - kSegments.begin()));
            field->SetTooltip(std::string("Generation failed: ") + error.what());
            return;
        }
        if (ctx.RequestInspectorRefresh)
            ctx.RequestInspectorRefresh();
    };
    field->SetOnValueChanged(std::move(changeResolution));
}
} // namespace GameEngine
