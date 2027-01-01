#pragma once

#include "Island.h"

#include "Editor/Registries/EditorSceneCommands.h"
#include "UI/Interaction/DropTarget.h"
#include "UndoRedo/IEditorCommand.h"

#include <memory>
#include <string>
#include <vector>

namespace GameEngine
{
struct InspectorContext;
}

namespace GameEngine::Shadeland
{
struct BrushPreset
{
    std::string Uri;
    std::string Label;
    std::string Group;
};

std::vector<BrushPreset> LibraryPresets();

// One gesture can both paint and erase. All its library changes join the
// terrain edit in a single undo group when the pointer is released.
class IslandPresetStroke
{
public:
    void Begin(const InspectorContext& context, const std::string& uri);
    void Apply(const InspectorContext& context, const PresetDab& dab);
    void Commit(const InspectorContext& context);
    float Spacing() const { return m_Spacing; }
    bool Changed() const { return !m_Created.empty() || !m_Removed.empty(); }

private:
    void Erase(const InspectorContext& context, const PresetDab& dab);

    Editor::EditorSceneCommands::EntityHistoryFactory m_History;
    UI::Interaction::DropRequest m_Request;
    std::vector<ECS::EntityHandle> m_Created;
    std::vector<std::unique_ptr<Editor::IEditorCommand>> m_Removed;
    uint64_t m_World = 0;
    float m_Spacing = 1;
    bool m_Rotate = true;
};
}
