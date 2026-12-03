#include "Editor/Hierarchy/HierarchyGameplayTags.h"

#include "ECS/ECSTemplates.h"
#include "EditorChangeNotifications.h"
#include "Gameplay/GameplayTagMessages.h"
#include "UI/Controls/SearchDialog.h"
#include "UI/UIManager.h"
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
        const auto* tags = world.GetComponent<GameplayTags>(entity);
        if (!world.IsValid(entity))
            return {};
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
        std::ranges::sort(m_Names);
    }

    std::string GetPlaceholderText() const override { return "Find a tag to add or remove"; }
    void CancelSearch() override {}

    void BeginSearch(const std::string& query, ResultSink sink) override
    {
        std::vector<SearchResultItem> items;
        for (const auto& name : m_Names)
        {
            if (name.find(query) == name.npos)
                continue;
            if (CanAdd(m_Current, name))
                items.push_back({HashStringId("+" + name), name, "Add tag"});
            if (std::ranges::any_of(m_Current, [&](const GameplayTags& tags) { return tags.Contains(name, true); }))
                items.push_back({HashStringId("-" + name), name, "Remove tag", {}, {}, true});
        }
        if (!std::ranges::binary_search(m_Names, query) && CanAdd(m_Current, query))
            items.push_back({HashStringId("+" + query), query, "Create tag"});
        sink(std::move(items), true);
    }

  private:
    std::vector<GameplayTags> m_Current;
    std::vector<std::string> m_Names;
};

void ApplyTagEdit(ECS::World& world, const std::vector<ECS::EntityHandle>& entities,
                  UndoRedoService* undo, EditorChangeNotifications* notifications,
                  const std::string& name, bool removing)
{
    auto values = ReadSelection(world, entities);
    if (values.empty() || (!removing && !CanAdd(values, name)))
        return;
    const auto resolveWorld = [id = world.GetWorldId(), epoch = world.GetEntityHandleEpoch()] {
        auto* current = ECS::World::FindLiveWorld(id);
        return current && current->GetEntityHandleEpoch() == epoch ? current : nullptr;
    };
    const char* label = removing ? "Remove Tag" : "Add Tag";
    if (undo)
        undo->BeginCompound(label);
    for (size_t index = 0; index < entities.size(); ++index)
    {
        auto& value = values[index];
        if (!(removing ? value.Remove(name) : value.TryAdd(name)))
            continue;
        const auto entity = entities[index];
        UndoRedoService::InteractiveEdit edit;
        if (undo)
        {
            UndoRedoService::SnapshotTarget target;
            target.Capture = [resolveWorld, entity](auto& bytes) {
                auto* current = resolveWorld();
                if (!current || !current->IsValid(entity))
                    return false;
                bytes.clear();
                return !current->HasComponent<GameplayTags>(entity) ||
                       current->CaptureComponentBytes(entity, ECS::GetComponentTypeId<GameplayTags>(), bytes);
            };
            target.Apply = [resolveWorld, entity](const auto& bytes) {
                auto* current = resolveWorld();
                if (!current || !current->IsValid(entity))
                    return false;
                if (!bytes.empty())
                    return current->ApplyComponentBytesImmediate(entity, ECS::GetComponentTypeId<GameplayTags>(), bytes);
                current->RemoveComponentImmediate<GameplayTags>(entity);
                return true;
            };
            target.Notify = [resolveWorld, entity, notifications](EditChangeKind kind) {
                if (auto* current = resolveWorld(); current && notifications)
                    notifications->NotifyComponentChange<GameplayTags>(current, entity, kind);
            };
            edit = undo->BeginInteractiveEdit(label, std::move(target));
            if (!edit)
                break;
        }
        if (value.Names[0])
            world.AddComponentImmediate(entity, value);
        else
            world.RemoveComponentImmediate<GameplayTags>(entity);
        if (edit)
            edit.Commit();
        else if (notifications)
            notifications->NotifyComponentCommit<GameplayTags>(&world, entity);
    }
    if (undo)
        undo->EndCompound();
}
} // namespace

void OpenHierarchyTagPicker(UIElement& source, ECS::World& world, std::vector<ECS::EntityHandle> entities,
                            UndoRedoService* undo, EditorChangeNotifications* notifications)
{
    auto* manager = source.GetOwnerManager();
    auto* root = manager ? manager->GetRootElement() : nullptr;
    auto selection = ReadSelection(world, entities);
    if (!root || selection.empty())
        return;

    auto& registry = GameplayTagMessages::ForWorld(world).Registry();
    auto provider = std::make_shared<GameplayTagSearch>(registry, std::move(selection));
    auto choose = [worldId = world.GetWorldId(), epoch = world.GetEntityHandleEpoch(),
                   entities = std::move(entities), undo, notifications](const std::string& name, bool remove) {
        auto* current = ECS::World::FindLiveWorld(worldId);
        if (current && current->GetEntityHandleEpoch() == epoch)
            ApplyTagEdit(*current, entities, undo, notifications, name, remove);
    };
    auto dialog = std::make_unique<SearchDialog>();
    auto* picker = dialog.get();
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
