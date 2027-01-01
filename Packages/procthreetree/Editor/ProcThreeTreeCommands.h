#pragma once

#include "ECS/Entity.h"
#include "ProcThreeTreeComponent.h"
#include "ProcThreeTreeTypes.h"
#include "UndoRedo/IEditorCommand.h"

#include <functional>
#include <string>
#include <vector>

namespace GameEngine::ECS
{
class World;
}
namespace GameEngine::Editor
{
class EditorChangeNotifications;
}

namespace GameEngine::ProcThreeTreeEditor
{

struct EntityMutationCallbacks
{
    std::function<void(ECS::EntityHandle)> SelectEntity;
    std::function<void(ECS::EntityHandle)> NotifyEntityCreated;
    std::function<void()> NotifyWorldStructureChanged;
};

void NotifyProcThreeTreeChanged(Editor::EditorChangeNotifications* notifications,
                                ECS::World* world,
                                ECS::EntityHandle entity);
void NotifyProcThreeTreePreview(Editor::EditorChangeNotifications* notifications,
                                ECS::World* world,
                                ECS::EntityHandle entity);

class CreateProcThreeTreeCommand final : public Editor::IEditorCommand
{
public:
    CreateProcThreeTreeCommand(ECS::World* world,
                               ECS::EntityHandle parent,
                               int32_t order,
                               std::string name,
                               std::string recipeJson,
                               EntityMutationCallbacks callbacks);

    const char* GetName() const override { return "Create Preset Library Plant"; }
    std::string GetDescription() const override { return "Create Preset Library Plant"; }
    void Do() override;
    void Undo() override;

private:
    ECS::World* m_World = nullptr;
    ECS::EntityHandle m_Parent{};
    ECS::EntityHandle m_Created{};
    int32_t m_Order = 0;
    std::string m_Name;
    std::string m_RecipeJson;
    EntityMutationCallbacks m_Callbacks;
};

class ModifyProcThreeTreeRecipeCommand final : public Editor::IEditorCommand
{
public:
    ModifyProcThreeTreeRecipeCommand(ECS::World* world,
                                     ECS::EntityHandle entity,
                                     std::string oldRecipeJson,
                                     std::string newRecipeJson,
                                     std::string description = "Edit Preset Library Recipe",
                                     Editor::EditorChangeNotifications* notifications = nullptr);

    const char* GetName() const override { return m_Description.c_str(); }
    std::string GetDescription() const override { return m_Description; }
    void Do() override;
    void Undo() override;
    void Redo() override;

private:
    void ApplyRecipe(const std::string& json, bool replay);

    ECS::World* m_World = nullptr;
    ECS::EntityHandle m_Entity{};
    std::string m_OldRecipeJson;
    std::string m_NewRecipeJson;
    std::string m_Description;
    Editor::EditorChangeNotifications* m_Notifications = nullptr;
};

class ScatterProcThreeTreeForestCommand final : public Editor::IEditorCommand
{
public:
    ScatterProcThreeTreeForestCommand(ECS::World* world,
                                      std::vector<ProcThreeTree::ForestPlacement> placements,
                                      EntityMutationCallbacks callbacks);

    const char* GetName() const override { return "Scatter Preset Library Forest"; }
    std::string GetDescription() const override { return "Scatter Preset Library Forest"; }
    void Do() override;
    void Undo() override;

private:
    ECS::World* m_World = nullptr;
    std::vector<ProcThreeTree::ForestPlacement> m_Placements;
    std::vector<ECS::EntityHandle> m_Created;
    ECS::EntityHandle m_Root{};
    EntityMutationCallbacks m_Callbacks;
};

} // namespace GameEngine::ProcThreeTreeEditor
