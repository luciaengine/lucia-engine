#pragma once

#include "ECS/Entity.h"
#include "UI/Controls/TextField.h"
#include "UndoRedo/UndoRedoService.h"

#include <functional>
#include <string>

namespace GameEngine
{
struct InspectorContext;

/// Edits the primary entity's name. One typing session, from the first change to Enter or blur, is one
/// undo step; the step also adds or removes the Name component.
class InspectorEntityNameField final : public TextField
{
public:
    InspectorEntityNameField(const InspectorContext& context, std::function<void()> componentSetChanged);
    ~InspectorEntityNameField() override;

private:
    void PreviewName(const std::string& text);
    void CommitName();
    void ApplyName(const Editor::HistorySnapshotTarget::Snapshot& bytes);

    ECS::World* m_World;
    ECS::EntityHandle m_Entity;
    Editor::UndoRedoService* m_Undo;
    Editor::HistorySnapshotTarget m_Target;
    Editor::UndoRedoService::InteractiveEdit m_Edit;
    Editor::HistorySnapshotTarget::Snapshot m_InitialName;
    std::string m_InitialText;
    std::string m_SelectionSuffix;
    std::function<void()> m_ComponentSetChanged;
};
}
