#include "Editor/Hierarchy/HierarchyGameplayTags.h"

#include "Core/Engine.h"
#include "ECS/ECSTemplates.h"
#include "EditorChangeNotifications.h"
#include "Gameplay/GameplayTagMessages.h"
#include "Logger/Logger.h"
#include "Types/StringUtils.h"
#include "UI/Controls/SearchDialog.h"
#include "UI/UIManager.h"
#include "UI/GameplayTagAppearance.h"
#include "UndoRedo/UndoRedoService.h"

namespace GameEngine::Editor
{
namespace
{
using Components::GameplayTags;
constexpr float kTagPickerWidth = 300.0f;
constexpr float kTagPickerListHeight = 240.0f;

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

bool TrySaveFirstTag(ECS::World& world, const std::vector<ECS::EntityHandle>& entities,
                     const std::filesystem::path& project, const std::string& name)
{
    if (project != EngineCore::GetInstance().GetWorkspaceRoot())
        return false;
    const auto selected = ReadSelection(world, entities);
    if (selected.empty() || !CanAdd(selected, name))
        return false;

    const auto& styles = GameplayTagStyles::All();
    const auto& names = GameplayTagMessages::ForWorld(world).Registry().Names();
    if (styles.Contains(name) || names.Find(HashStringId(name)))
        return true;
    if (!styles.Empty() || !names.Empty())
    {
        Logger::Log::Warning("The tag list changed. Reopen the tag picker.");
        return false;
    }
    if (project.empty() || GameplayTagStyles::Save(name, {.Color = {}, .Icon = {}, .IsDefined = true}))
        return true;

    Logger::Log::Warning("Could not save component tag {} in project settings", name);
    return false;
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

    bool IsCreatingFirstTag() const { return m_Names.empty(); }

    std::string GetPlaceholderText() const override
    {
        return IsCreatingFirstTag() ? "Name a tag" : "Find a tag to add";
    }

    std::string FormatResultSummary(std::span<const SearchResultItem> results) const override
    {
        if (!IsCreatingFirstTag())
            return ISearchProvider::FormatResultSummary(results);
        return m_EnteredName ? "Enter a valid dotted tag name." : "Type a name to create the first tag.";
    }
    void CancelSearch() override {}

    void BeginSearch(const std::string& query, ResultSink sink) override
    {
        const auto icon = SearchIcon::FromClass("icon-gameplay-tag-picker");
        std::vector<SearchResultItem> items;
        if (IsCreatingFirstTag())
        {
            const auto name = TrimWhitespace(query);
            m_EnteredName = !name.empty();
            if (m_EnteredName && CanAdd(m_Current, name))
                items.push_back({HashStringId(name), "Create " + name, {}, {}, icon, name});
            sink(std::move(items), true);
            return;
        }
        for (const auto& name : m_Names)
        {
            if (name.find(query) == name.npos || !CanAdd(m_Current, name))
                continue;
            auto tagIcon = icon;
            if (auto appearance = GameplayTagStyles::Find(name))
            {
                tagIcon.ImagePath = appearance->IconPath();
                if (tagIcon.ImagePath.empty() && appearance->Color)
                    tagIcon.SwatchArgb = *appearance->Color;
            }
            items.push_back({HashStringId(name), name, {}, {}, std::move(tagIcon), name});
        }
        sink(std::move(items), true);
    }

  private:
    std::vector<GameplayTags> m_Current;
    std::vector<std::string> m_Names;
    bool m_EnteredName = false;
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
    ReplayResult TryUndo() override { return Apply(false) ? ReplayResult::Written : ReplayResult::Refused; }
    ReplayResult TryRedo() override { return Apply(true) ? ReplayResult::Written : ReplayResult::Refused; }
    void Undo() override { if (TryUndo() == ReplayResult::Written) NotifyReplay(); }
    void Redo() override { if (TryRedo() == ReplayResult::Written) NotifyReplay(); }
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
    const bool createTag = provider->IsCreatingFirstTag();
    auto choose = [worldId = world.GetWorldId(), epoch = world.GetEntityHandleEpoch(),
                   project = EngineCore::GetInstance().GetWorkspaceRoot(), entities = std::move(entities),
                   undo, notifications, panelWorld = std::move(panelWorld), createTag](const std::string& name) {
        auto* current = ECS::World::FindLiveWorld(worldId);
        if (!current || current != panelWorld() || current->GetEntityHandleEpoch() != epoch)
            return;
        if (createTag && !TrySaveFirstTag(*current, entities, project, name))
            return;
        ApplyHierarchyTagEdit(*current, entities, undo, notifications, name, false);
    };
    auto dialog = std::make_unique<SearchDialog>(SearchDialog::Presentation::Dropdown);
    auto* picker = dialog.get();
    picker->AddClass("gameplay-tag-picker");
    picker->SetPanelWidth(kTagPickerWidth);
    picker->SetMaxListHeight(kTagPickerListHeight);
    picker->SetHighlightsFirstBeforeQuery(createTag);
    picker->SetProvider(provider.get());
    picker->SetOnResult([root, picker, provider, anchor = UIElement::MakeWeakRef(&source), choose](const SearchResultItem& item) {
        const auto& tagName = std::any_cast<const std::string&>(item.UserData);
        root->PostSafeAction([root, picker, anchor, choose, name = tagName] {
            root->RemoveChild(picker);
            if (anchor.Get())
                choose(name);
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
