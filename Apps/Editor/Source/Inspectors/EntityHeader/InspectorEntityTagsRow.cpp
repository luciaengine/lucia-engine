#include "Panels/InspectorPanel.h"

#include "Components/GameplayTags.h"
#include "ECS/ECSTemplates.h"
#include "Editor/Hierarchy/HierarchyGameplayTags.h"
#include "UI/ControlLayoutLoader.h"
#include "UI/Controls/Button.h"
#include "UI/Interaction/ContextMenuManipulator.h"

namespace GameEngine
{
void InspectorPanel::MountEntityTagsRow(UIElement& parent)
{
    constexpr std::array<std::string_view, 1> ids{"inspector-entity-tags-edit"};
    auto row = Editor::ControlLayoutLoader::Load("UI/inspectors/EntityHeader/EntityTagsRow.uxml", ids);
    if (!row)
        return;
    auto* button = dynamic_cast<Button*>(row->FindById("inspector-entity-tags-edit"_sid));
    if (!button)
        return;

    m_EntityTagsButton = button;
    RefreshEntityTagsRow();
    auto openPicker = [this, anchor = UIElement::MakeWeakRef(button)] {
        auto* field = anchor.Get();
        if (!field || !m_World || !m_World->IsValid(m_Entity))
            return;
        auto entities = m_Entities;
        if (entities.empty())
            entities.push_back(m_Entity);
        Editor::OpenHierarchyTagPicker(*field, *m_World, std::move(entities), m_Undo, m_ChangeNotifications,
            [panel = UIElement::MakeWeakRef(this)] {
                auto* inspector = static_cast<InspectorPanel*>(panel.Get());
                return inspector ? inspector->m_World : nullptr;
            });
    };
    button->SetOnClick([openPicker](UIEvent&) { openPicker(); });
    row->AddManipulator(ContextMenuManipulator::Create({{.Path = "Manage Tags…", .OnActivate = openPicker}}));
    parent.AddChild(std::move(row));
}

void InspectorPanel::RefreshEntityTagsRow()
{
    if (!m_EntityTagsButton || !m_World || !m_World->IsValid(m_Entity))
        return;
    auto namesFor = [this](ECS::EntityHandle entity) -> std::string_view {
        const auto* tags = m_World->GetComponent<Components::GameplayTags>(entity);
        return tags ? FixedStringView(tags->Names) : std::string_view{};
    };
    const auto names = namesFor(m_Entity);
    const auto mixed = std::ranges::any_of(m_Entities, [&](auto entity) {
        const auto other = namesFor(entity);
        if (other == names)
            return false;
        if (other.size() != names.size())
            return true;
        const auto* tags = m_World->GetComponent<Components::GameplayTags>(entity);
        for (auto name : Split(names, ' '))
            if (!tags || !tags->Contains(name, true))
                return true;
        return false;
    });
    const std::string value = mixed ? "Mixed tags" : names.empty() ? "Add tags…" : std::string(names);
    m_EntityTagsButton->SetText(value);
    m_EntityTagsButton->SetTooltip(!mixed && !names.empty() ? "Edit tags: " + value : "Edit tags");
}
} // namespace GameEngine
