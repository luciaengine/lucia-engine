#include "Editor/Hierarchy/HierarchyGameplayTags.h"

#include "ECS/ECSTemplates.h"
#include "EditorChangeNotifications.h"
#include "Gameplay/GameplayTagMessages.h"
#include "UI/Controls/SearchDialog.h"
#include "UI/UIManager.h"
#include "UI/GameplayTagAppearance.h"
#include "UndoRedo/UndoRedoService.h"

namespace GameEngine::Editor
{
namespace
{
using Components::GameplayTags;

std::vector<GameplayTags> ReadSelection(const ECS::World& world, const std::vector<ECS::EntityHandle>& entities)
{
    std::vector<GameplayTags> result;
    result.reserve(entities.size());
    for (auto entity : entities)
    {
        if (!world.IsValid(entity))
            return {};
        const auto* tags = world.GetComponent<GameplayTags>(entity);
        result.push_back(tags ? *tags : GameplayTags{});
    }
    return result;
}

bool CanAdd(const std::vector<GameplayTags>& selection, std::string_view name)
{
    bool changes = false;
    for (auto tags : selection)
    {
        if (tags.Contains(name, true))
            continue;
        if (!tags.TryAdd(name))
            return false;
        changes = true;
    }
    return changes;
}

class GameplayTagSearch final : public ISearchProvider
{
  public:
    GameplayTagSearch(GameplayTagRegistry& registry, std::vector<GameplayTags> current) : m_Current(std::move(current))
    {
        for (const auto& [id, name] : registry.Names())
            m_Names.push_back(name);
        for (const auto& [name, style] : GameplayTagStyles::All())
            m_Names.push_back(name);
        std::ranges::sort(m_Names);
        m_Names.erase(std::unique(m_Names.begin(), m_Names.end()), m_Names.end());
    }

    std::string GetPlaceholderText() const override { return "Find a tag to add or remove"; }
    void CancelSearch() override {}

    void BeginSearch(const std::string& query, ResultSink sink) override
    {
        const auto icon = SearchIcon::FromClass("inspector-section-icon-gameplay-tag");
        std::vector<SearchResultItem> items;
        for (const auto& name : m_Names)
        {
            if (name.find(query) == name.npos)
                continue;
            auto tagIcon = icon;
            const auto& styles = GameplayTagStyles::All();
            if (auto it = styles.find(name); it != styles.end())
            {
                tagIcon.ImagePath = it->second.IconPath();
                if (tagIcon.ImagePath.empty() && it->second.Color)
                    tagIcon.SwatchArgb = *it->second.Color;
            }
            if (CanAdd(m_Current, name))
                items.push_back({HashStringId("+" + name), name, "Add tag", {}, tagIcon});
            if (std::ranges::any_of(m_Current, [&](const GameplayTags& tags) { return tags.Contains(name, true); }))
                items.push_back({HashStringId("-" + name), name, "Remove tag", {}, tagIcon, true});
        }
        if (!std::ranges::binary_search(m_Names, query) && CanAdd(m_Current, query))
            items.push_back({HashStringId("+" + query), query, "Create tag", {}, icon});
        sink(std::move(items), true);
    }

  private:
    std::vector<GameplayTags> m_Current;
    std::vector<std::string> m_Names;
};

bool StorageRequired(ECS::World& world, ECS::EntityHandle entity)
{
    const auto type = ECS::GetComponentTypeId<GameplayTags>();
    const auto* archetype = world.GetEntityArchetype(entity);
    if (!archetype)
        return false;
    for (auto held : archetype->GetSignature().GetComponents())
    {
        const auto* info = ECS::ComponentRegistry::GetComponentInfo(held);
        if (info && std::ranges::find(info->Required, type) != info->Required.end())
            return true;
    }
    return false;
}

class TagEdit final : public IEditorCommand
{
  public:
    struct Change
    {
        ECS::EntityHandle Entity;
        std::optional<GameplayTags> Before;
        std::optional<GameplayTags> After;
    };

    TagEdit(ECS::World& world, std::vector<Change> changes, bool removing, EditorChangeNotifications* notifications)
        : m_WorldId(world.GetWorldId()), m_Epoch(world.GetEntityHandleEpoch()), m_Changes(std::move(changes)),
          m_Removing(removing), m_Notifications(notifications) {}

    const char* GetName() const override { return m_Removing ? "Remove Tag" : "Add Tag"; }
    void Do() override
    {
        m_Applied = Apply(true);
        if (m_Applied)
            Notify(EditChangeKind::Commit);
    }
    bool IsNoOp() const override { return !m_Applied; }
    bool TryUndo() override { return Apply(false); }
    bool TryRedo() override { return Apply(true); }
    void Undo() override { if (TryUndo()) NotifyReplay(); }
    void Redo() override { if (TryRedo()) NotifyReplay(); }
    void NotifyReplay() override { Notify(EditChangeKind::UndoRedo); }

  private:
    ECS::World* Resolve() const
    {
        auto* world = ECS::World::FindLiveWorld(m_WorldId);
        return world && world->GetEntityHandleEpoch() == m_Epoch ? world : nullptr;
    }
    bool Apply(bool after)
    {
        auto* world = Resolve();
        if (!world)
            return false;
        for (const auto& change : m_Changes)
        {
            const auto& value = after ? change.After : change.Before;
            if (!world->IsValid(change.Entity) || (!value && StorageRequired(*world, change.Entity)))
                return false;
        }
        for (const auto& change : m_Changes)
        {
            const auto& value = after ? change.After : change.Before;
            if (value)
                world->AddComponentImmediate(change.Entity, *value);
            else
                world->RemoveComponentImmediate<GameplayTags>(change.Entity);
        }
        return true;
    }
    void Notify(EditChangeKind kind)
    {
        if (auto* world = Resolve(); world && m_Notifications)
            for (const auto& change : m_Changes)
                m_Notifications->NotifyComponentChange<GameplayTags>(world, change.Entity, kind);
    }

    uint64 m_WorldId;
    uint64 m_Epoch;
    std::vector<Change> m_Changes;
    bool m_Removing;
    bool m_Applied = false;
    EditorChangeNotifications* m_Notifications;
};
} // namespace

void ApplyHierarchyTagEdit(ECS::World& world, const std::vector<ECS::EntityHandle>& entities,
                           UndoRedoService* undo, EditorChangeNotifications* notifications,
                           std::string_view name, bool removing)
{
    std::vector<TagEdit::Change> changes;
    for (auto entity : entities)
    {
        if (!world.IsValid(entity))
            return;
        const auto* before = world.GetComponent<GameplayTags>(entity);
        GameplayTags after = before ? *before : GameplayTags{};
        if (removing ? !after.Contains(name, true) : after.Contains(name, true))
            continue;
        if (!(removing ? after.Remove(name) : after.TryAdd(name)))
            return;
        changes.push_back({entity, before ? std::optional(*before) : std::nullopt,
                           after.Names[0] || StorageRequired(world, entity) ? std::optional(after) : std::nullopt});
    }
    if (changes.empty())
        return;
    auto command = std::make_unique<TagEdit>(world, std::move(changes), removing, notifications);
    if (undo)
        undo->Execute(std::move(command));
    else
        command->Do();
}

void OpenHierarchyTagPicker(UIElement& source, ECS::World& world, std::vector<ECS::EntityHandle> entities,
                            UndoRedoService* undo, EditorChangeNotifications* notifications,
                            std::function<ECS::World*()> panelWorld)
{
    auto* manager = source.GetOwnerManager();
    auto* root = manager ? manager->GetRootElement() : nullptr;
    auto selection = ReadSelection(world, entities);
    if (!root || selection.empty())
        return;

    auto& registry = GameplayTagMessages::ForWorld(world).Registry();
    auto provider = std::make_shared<GameplayTagSearch>(registry, std::move(selection));
    auto choose = [worldId = world.GetWorldId(), epoch = world.GetEntityHandleEpoch(),
                   entities = std::move(entities), undo, notifications, panelWorld = std::move(panelWorld)](const std::string& name, bool remove) {
        auto* current = ECS::World::FindLiveWorld(worldId);
        if (current && current == panelWorld() && current->GetEntityHandleEpoch() == epoch)
            ApplyHierarchyTagEdit(*current, entities, undo, notifications, name, remove);
    };
    auto dialog = std::make_unique<SearchDialog>();
    auto* picker = dialog.get();
    picker->AddClass("gameplay-tag-picker");
    picker->SetProvider(provider.get());
    picker->SetOnResult([root, picker, provider, anchor = UIElement::MakeWeakRef(&source), choose](const SearchResultItem& item) {
        root->PostSafeAction([root, picker, anchor, choose, name = item.Label, remove = item.UserData.has_value()] {
            root->RemoveChild(picker);
            if (anchor.Get())
                choose(name, remove);
        });
    });
    picker->SetOnCancel([root, picker] {
        root->PostSafeAction([root, picker] { root->RemoveChild(picker); });
    });
    root->AddChild(std::move(dialog));
    picker->SetAnchorPosition(source.GetLayoutX() + source.GetLayoutWidth(),
                              source.GetLayoutY() + source.GetLayoutHeight(),
                              SearchDialogHorizontalAnchor::TrailingRight, source.GetLayoutHeight());
    picker->Show();
}
} // namespace GameEngine::Editor
