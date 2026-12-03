#include "Inspectors/BuiltInInspectorRegistration.h"

#include "ECS/ECSTemplates.h"
#include "Gameplay/GameplayTagMessages.h"
#include "InspectorRegistry.h"
#include "Inspectors/InspectorComponent/InspectorComponentRowHelpers.h"
#include "Inspectors/InspectorUIHelpers.h"
#include "UI/InspectorSection.h"
#include "UI/Controls/SearchDialog.h"
#include "UI/UIManager.h"

namespace GameEngine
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
        if (!tags)
            return {};
        result.push_back(*tags);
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

void OpenTagPicker(UIElement& source, ECS::World& world, const std::vector<ECS::EntityHandle>& entities,
                   std::function<void(std::string, bool)> choose)
{
    auto* manager = source.GetOwnerManager();
    auto* root = manager ? manager->GetRootElement() : nullptr;
    auto selection = ReadSelection(world, entities);
    if (!root || selection.empty())
        return;

    auto& registry = GameplayTagMessages::ForWorld(world).Registry();
    auto provider = std::make_shared<GameplayTagSearch>(registry, std::move(selection));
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

void BuildTagInspector(const InspectorContext& ctx)
{
    using namespace InspectorDrag;
    if (!ctx.World || !ctx.Parent || !ctx.Section)
        return;
    const auto* tags = ctx.World->GetComponent<GameplayTags>(ctx.Entity);
    if (!tags)
        return;
    const auto resolveWorld = [id = ctx.World->GetWorldId(), epoch = ctx.World->GetEntityHandleEpoch()]() -> ECS::World* {
        auto* world = ECS::World::FindLiveWorld(id);
        return world && world->GetEntityHandleEpoch() == epoch ? world : nullptr;
    };
    const auto extras = GetAdditionalEntities(ctx);
    auto remove = MakeComponentInteractiveHandlers<GameplayTags, std::string>(
        ctx.World, ctx.Entity, ctx.ChangeNotifications, ctx.Undo, "Remove Gameplay Tag",
        [](GameplayTags& value, const std::string& name) { value.Remove(name); }, extras, ctx.GetWorld).second;
    auto entities = extras;
    entities.push_back(ctx.Entity);
    std::vector<std::string> names;
    for (const auto& value : ReadSelection(*ctx.World, entities))
        for (auto name : Split(FixedStringView(value.Names), ' '))
            if (std::ranges::find(names, name) == names.end())
                names.emplace_back(name);
    if (names.empty())
        ctx.Section->EnsureHasPlaceholderIfEmpty("No tags");
    for (const auto& name : names)
    {
        auto* row = InspectorUI::AddRow(ctx.Parent);
        InspectorUI::AddLabel(row, name);
    }

    auto add = MakeComponentInteractiveHandlers<GameplayTags, std::string>(
        ctx.World, ctx.Entity, ctx.ChangeNotifications, ctx.Undo, "Add Gameplay Tag",
        [](GameplayTags& value, const std::string& name) { value.TryAdd(name); }, extras, ctx.GetWorld).second;
    auto choose = [add, remove, resolveWorld, entities, refresh = ctx.RequestInspectorRefresh](std::string name, bool removing) {
        const auto* world = resolveWorld();
        if (!world)
            return;
        const auto selection = ReadSelection(*world, entities);
        if (removing)
        {
            if (!std::ranges::any_of(selection, [&](const GameplayTags& tags) { return tags.Contains(name, true); }))
                return;
            remove(name);
        }
        else
        {
            if (!CanAdd(selection, name))
                return;
            add(name);
        }
        if (refresh)
            refresh();
    };
    ctx.Section->SetMenuAction("Manage Tags…", [resolveWorld, entities, choose, anchor = UIElement::MakeWeakRef(ctx.Section)] {
        auto* world = resolveWorld();
        if (auto* section = anchor.Get(); world && section)
            OpenTagPicker(*section, *world, entities, choose);
    });
}
}

void RegisterGameplayTagInspector()
{
    InspectorRegistry::Get().RegisterComponentInspector<Components::GameplayTags>(BuildTagInspector);
}
}
