#include "SceneView/Moss/MossTufts.h"

#include "Assets/AssetManager.h"
#include "Components/Hierarchy.h"
#include "Components/Name.h"
#include "Components/Rendering/InstanceColor.h"
#include "Components/Rendering/MeshRenderer.h"
#include "Components/Transform.h"
#include "Core/Engine.h"
#include "ECS/ECSTemplates.h"
#include "EditorChangeNotifications.h"
#include "Types/FlatMap.h"

#include <nlohmann/json.hpp>

namespace GameEngine::Editor
{
namespace
{
struct Tuft
{
    ECS::EntityHandle Entity;
    Components::Transform Pose;
    Components::InstanceColor Tint;
    GUID Model;
};

class TuftEdit final : public IEditorCommand
{
  public:
    TuftEdit(ECS::World& world, ECS::EntityHandle patch, EditorChangeNotifications* changes)
        : World(world), Patch(patch), Changes(changes) {}

    const char* GetName() const override { return "Update moss tufts"; }
    void Do() override { Replace(Before, After); }
    void Undo() override { Replace(After, Before); }

    void Replace(const std::vector<Tuft>& remove, std::vector<Tuft>& add)
    {
        if (!World.IsValid(Patch))
            return;
        for (const Tuft& tuft : remove)
            if (World.IsValid(tuft.Entity))
                World.DestroyEntityImmediatePreserveHandle(tuft.Entity);
        for (Tuft& tuft : add)
        {
            if (!tuft.Entity.IsValid())
                tuft.Entity = World.CreateEntity();
            else if (!World.ReviveEntityImmediatePreserveHandle(tuft.Entity))
                continue;
            Components::MeshRenderer mesh;
            mesh.modelAssetGuid.Set(tuft.Model);
            mesh.shadowCasting = Components::ShadowCasting::Off;
            World.AddComponentImmediate(tuft.Entity, Components::MakeName("Moss tuft"));
            World.AddComponentImmediate(tuft.Entity, Components::Parent{Patch});
            World.AddComponentImmediate(tuft.Entity, tuft.Pose);
            World.AddComponentImmediate(tuft.Entity, tuft.Tint);
            World.AddComponentImmediate(tuft.Entity, mesh);
        }
        if (!remove.empty() || !add.empty())
            NotifyWorldStructure(Changes, &World);
    }

    ECS::World& World;
    ECS::EntityHandle Patch;
    EditorChangeNotifications* Changes;
    std::vector<Tuft> Before, After;
};
} // namespace

std::unique_ptr<IEditorCommand> MakeMossTuftEdit(ECS::World& world, ECS::EntityHandle patch,
                                                 const std::filesystem::path& directory, const nlohmann::json& rows, EditorChangeNotifications* changes)
{
    auto edit = std::make_unique<TuftEdit>(world, patch, changes);
    world.Query<ECS::Read<Components::Parent>, ECS::Read<Components::InstanceColor>, ECS::Read<Components::Transform>,
                ECS::Read<Components::Name>, ECS::Read<Components::MeshRenderer>>()
        .Each(
            [&](ECS::EntityHandle e, const Components::Parent& parent, const Components::InstanceColor& tint,
                const Components::Transform& pose, const Components::Name& name, const Components::MeshRenderer& mesh)
            {
                if (parent.Entity == patch && name.View() == "Moss tuft")
                    edit->Before.push_back({e, pose, tint, mesh.modelAssetGuid.ToGuid()});
            });
    FlatMap<std::string, GUID> templates;
    for (const auto& row : rows)
    {
        const auto file = row.at("model").get<std::string>();
        if (file.size() != 73 || !file.starts_with("Tuft-") || !file.ends_with(".glb") ||
            file.find_first_not_of("0123456789abcdef", 5) != 69)
            throw std::runtime_error("Invalid moss tuft model");
        auto& model = templates.GetOrInsert(file);
        if (model.IsNull())
        {
            const auto registered = EngineCore::GetInstance().GetAssetManager().GetRegistry().RegisterAssetByPath(directory / file);
            if (!registered.IsOk())
                throw std::runtime_error("Cannot register moss tuft mesh");
            model = registered.Value();
        }
        const auto p = row.at("position").get<std::array<double, 3>>();
        const auto b = row.at("basis").get<std::array<float, 9>>();
        const auto c = row.at("color").get<std::array<float, 3>>();
        Components::Transform pose;
        pose.Position = {p[0], p[1], p[2]};
        for (int i = 0; i < 9; ++i)
            pose.Basis.GetGLM()[i / 3][i % 3] = b[i];
        edit->After.push_back({{}, pose, {ColorLinear(c[0], c[1], c[2])}, model});
    }
    return edit;
}
} // namespace GameEngine::Editor
