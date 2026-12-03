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
    constexpr std::array<std::string_view, 1> kRequiredIds{"inspector-entity-tags-edit"};
    auto row = Editor::ControlLayoutLoader::Load("UI/inspectors/EntityHeader/EntityTagsRow.uxml", kRequiredIds);
    if (!row)
        return;
    auto* button = dynamic_cast<Button*>(row->FindById("inspector-entity-tags-edit"_sid));
    if (!button)
        return;

    m_EntityTagsButton = button;
    RefreshEntityTagsRow(true);
    auto entities = m_Entities;
    if (entities.empty())
        entities.push_back(m_Entity);
    auto resolve = [this, anchor = UIElement::MakeWeakRef(button), id = m_World->GetWorldId(),
                    epoch = m_World->GetEntityHandleEpoch()]() -> ECS::World* {
        auto* world = ECS::World::FindLiveWorld(id);
        return anchor.Get() && world && m_World == world && world->GetEntityHandleEpoch() == epoch ? world : nullptr;
    };
    auto openPicker = [this, button, entities, resolve] {
        if (auto* world = resolve())
            Editor::OpenHierarchyTagPicker(*button, *world, entities, m_Undo, m_ChangeNotifications, resolve);
    };
    button->SetOnClick([openPicker](UIEvent&) { openPicker(); });
    row->AddManipulator(ContextMenuManipulator::Create([this, entities, resolve, openPicker] {
        std::vector<ContextMenuManipulator::Item> items;
        auto* world = resolve();
        if (!world)
            return items;
        items.push_back({.Path = "Manage Tags…", .OnActivate = openPicker});
        std::vector<std::string> names;
        for (auto entity : entities)
        {
            if (const auto* tags = world->GetComponent<Components::GameplayTags>(entity))
                for (auto name : Split(FixedStringView(tags->Names), ' '))
                    if (Components::GameplayTags::IsValidName(name))
                        names.emplace_back(name);
        }
        std::ranges::sort(names);
        names.erase(std::unique(names.begin(), names.end()), names.end());
        for (const auto& name : names)
        {
            items.push_back({.Path = "Remove Tag/" + name, .OnActivate = [this, entities, resolve, name] {
                if (auto* current = resolve())
                    Editor::ApplyHierarchyTagEdit(*current, entities, m_Undo, m_ChangeNotifications, name, true);
            }});
        }
        return items;
    }));
    parent.AddChild(std::move(row));
}

void InspectorPanel::RefreshEntityTagsRow(bool force)
{
    if (!m_EntityTagsButton || !m_World || !m_World->IsValid(m_Entity))
        return;
    const auto entryVersion = m_World->GetGlobalSystemVersion();
    const auto structure = m_World->GetStructureVersionIgnoringEntityActivity();
    if (!force && structure == m_EntityTagsStructureVersion)
    {
        if (entryVersion == m_EntityTagsReadVersion)
            return;
        const auto previousVersion = m_EntityTagsReadVersion;
        m_EntityTagsReadVersion = entryVersion;
        auto changed = [this, previousVersion](ECS::EntityHandle entity) {
            return m_World->GetEntityColumnVersion(entity, ECS::GetComponentTypeId<Components::GameplayTags>()) > previousVersion;
        };
        if (!changed(m_Entity) && std::ranges::none_of(m_Entities, changed))
            return;
    }
    m_EntityTagsReadVersion = entryVersion;
    m_EntityTagsStructureVersion = structure;
    auto namesFor = [this](ECS::EntityHandle entity) -> std::string_view {
        const auto* tags = m_World->GetComponent<Components::GameplayTags>(entity);
        return tags ? FixedStringView(tags->Names) : std::string_view{};
    };
    const auto names = namesFor(m_Entity);
    const auto mixed = std::ranges::any_of(m_Entities, [this, &namesFor, names](auto entity) {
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
