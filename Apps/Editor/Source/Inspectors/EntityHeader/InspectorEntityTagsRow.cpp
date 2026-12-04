#include "Panels/InspectorPanel.h"

#include "Components/GameplayTags.h"
#include "ECS/ECSTemplates.h"
#include "Editor/Hierarchy/HierarchyGameplayTags.h"
#include "EditorContext.h"
#include "Panels/SettingsPanel.h"
#include "Input/KeyCodes.h"
#include "UI/ControlLayoutLoader.h"
#include "UI/Controls/Label.h"
#include "UI/EditorIcons.h"
#include "UI/GameplayTagAppearance.h"
#include "UI/Interaction/ContextMenuManipulator.h"

namespace GameEngine
{
namespace
{
class TagPickerActivation final : public PointerManipulator
{
public:
    explicit TagPickerActivation(std::function<void()> open) : m_Open(std::move(open))
    {
        AddActivationFilter({0, 0});
    }

private:
    UIElement::EventHandlerToken SubscribeStamped(UIElement& target, EventId id, UIElement::EventHandler handler) override
    {
        return Subscribe(target, id, std::move(handler), m_Open);
    }

    void OnActivated(UIElement&, float, float) override { m_Open(); }
    std::function<void()> m_Open;
};
}

void InspectorPanel::MountEntityTagsRow(UIElement& parent)
{
    constexpr std::array<std::string_view, 1> kRequiredIds{"inspector-entity-tag-list"};
    auto row = Editor::ControlLayoutLoader::Load("UI/inspectors/EntityHeader/EntityTagsRow.uxml", kRequiredIds);
    if (!row)
        return;
    m_EntityTagList = row->FindById("inspector-entity-tag-list"_sid);
    RefreshEntityTagsRow(true);
    parent.AddChild(std::move(row));
}

void InspectorPanel::RefreshEntityTagsRow(bool force)
{
    if (!m_EntityTagList || !m_World || !m_World->IsValid(m_Entity))
        return;
    const auto revision = GameplayTagStyles::Revision();
    force |= revision != m_TagStyleRevision;
    m_TagStyleRevision = revision;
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
    std::vector<std::string> names;
    auto collect = [this, &names](ECS::EntityHandle entity) {
        if (const auto* tags = m_World->GetComponent<Components::GameplayTags>(entity))
            for (auto name : Split(FixedStringView(tags->Names), ' '))
                if (Components::GameplayTags::IsValidName(name))
                    names.emplace_back(name);
    };
    if (m_Entities.empty())
        collect(m_Entity);
    else
        for (auto entity : m_Entities)
            collect(entity);
    if (m_Entities.size() > 1)
    {
        std::ranges::sort(names);
        names.erase(std::unique(names.begin(), names.end()), names.end());
    }
    if (!force && names == m_PresentedTagNames)
        return;
    m_PresentedTagNames = std::move(names);
    m_EntityTagList->RemoveAllChildren();
    for (size_t i = 0; i < m_PresentedTagNames.size(); ++i)
        AddEntityTagLabel(m_PresentedTagNames[i], i + 1);
    AddEntityTagLabel({}, 0);
}

void InspectorPanel::AddEntityTagLabel(const std::string& name, size_t ordinal)
{
    auto label = std::make_unique<Label>();
    label->AddClass("gameplay-tag-pill");
    label->AddClass("inspector-entity-tag");
    if (name.empty())
    {
        label->AddClass("inspector-add-tag-pill");
        if (m_PresentedTagNames.empty())
            label->SetText("Tag");
        else
            label->AddClass("inspector-add-tag-icon-only");
    }
    else if (GameplayTagStyles::IconsOnly())
        GameplayTagStyles::ApplyIconOnly(*label, name, ordinal);
    else
    {
        if (auto appearance = GameplayTagStyles::Find(name))
            appearance->Apply(*label, false);
        if (!label->HasClass("component-tag-with-icon"))
        {
            label->AddClass("component-tag-with-icon");
            label->AddClass("inspector-tag-default-icon");
        }
        label->SetText(name);
    }
    label->SetTooltip(name.empty() ? "Add a gameplay tag to this object"
                                   : "Gameplay tag: " + name + "\nRight-click for options");
    auto anchor = UIElement::MakeWeakRef(label.get());
    auto resolve = [this, anchor, id = m_World->GetWorldId(), epoch = m_World->GetEntityHandleEpoch()]() -> ECS::World* {
        auto* world = ECS::World::FindLiveWorld(id);
        return anchor.Get() && world && m_World == world && world->GetEntityHandleEpoch() == epoch ? world : nullptr;
    };
    auto selection = [this] {
        return m_Entities.empty() ? std::vector<ECS::EntityHandle>{m_Entity} : m_Entities;
    };
    std::vector<ContextMenuManipulator::Item> items;
    if (name.empty())
    {
        auto openPicker = [this, anchor, resolve, selection] {
            if (auto* world = resolve())
                Editor::OpenHierarchyTagPicker(*anchor.Get(), *world, selection(), m_Undo, m_ChangeNotifications, resolve);
        };
        label->SetFocusable(true);
        label->AddManipulator(std::make_shared<TagPickerActivation>(openPicker));
        label->RegisterEventHandler(kEventKeyDown, [openPicker](UIEvent& event) {
            if (event.Key == Input::kKeyCode_Enter || event.Key == Input::kKeyCode_Space)
            {
                event.Stop();
                openPicker();
            }
        });
    }
    else
        items.push_back({.Path = "Remove Tag", .IconPath = EditorIcons::kTrash, .OnActivate = [this, resolve, selection, name] {
            if (auto* world = resolve())
                Editor::ApplyHierarchyTagEdit(*world, selection(), m_Undo, m_ChangeNotifications, name, true);
        }});
    if (m_Context && m_Context->OpenSettingsCategory)
        items.push_back({.Path = "Manage Tags…", .IconPath = EditorIcons::kTag,
                         .OnActivate = [openSettings = m_Context->OpenSettingsCategory] {
                             openSettings(SettingsCategory::Tags);
                         }});
    label->AddManipulator(ContextMenuManipulator::Create(std::move(items)));
    m_EntityTagList->AddChild(std::move(label));
}
} // namespace GameEngine
