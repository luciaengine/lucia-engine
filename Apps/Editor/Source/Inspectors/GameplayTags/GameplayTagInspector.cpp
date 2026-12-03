#include "Inspectors/GameplayTags/GameplayTagInspector.h"

#include "ECS/Query.h"
#include "Gameplay/GameplayTagMessages.h"
#include "InspectorRegistry.h"
#include "Inspectors/InspectorComponent/InspectorComponentRowHelpers.h"
#include "Inspectors/InspectorUIHelpers.h"
#include "UI/Controls/Button.h"
#include "UI/Controls/SearchDialog.h"
#include "UI/UIManager.h"

namespace GameEngine
{
namespace
{
using Components::GameplayTags;

class GameplayTagSearch final : public ISearchProvider
{
  public:
    GameplayTagSearch(const GameplayTagRegistry& registry, GameplayTags current) : m_Current(current)
    {
        for (const auto& [id, name] : registry.Names())
            m_Names.push_back(name);
        std::ranges::sort(m_Names);
    }

    std::string GetPlaceholderText() const override { return "Find or create a tag"; }
    void CancelSearch() override {}

    void BeginSearch(const std::string& query, ResultSink sink) override
    {
        std::vector<SearchResultItem> items;
        for (const auto& name : m_Names)
        {
            GameplayTags updated = m_Current;
            if (name.find(query) != name.npos && updated.TryAdd(name))
                items.push_back({HashStringId(name), name});
        }
        GameplayTags updated = m_Current;
        if (!std::ranges::binary_search(m_Names, query) && updated.TryAdd(query))
            items.push_back({HashStringId(query), query, "Create tag"});
        sink(std::move(items), true);
    }

  private:
    GameplayTags m_Current;
    std::vector<std::string> m_Names;
};

void OpenTagPicker(UIElement& source, ECS::World& world, ECS::EntityHandle entity,
                   std::function<void(std::string)> choose)
{
    auto* manager = source.GetOwnerManager();
    auto* root = manager ? manager->GetRootElement() : nullptr;
    const auto* tags = world.GetComponent<GameplayTags>(entity);
    if (!root || !tags)
        return;

    auto& registry = world.GetOrCreateResource<GameplayTagMessages>().Registry();
    world.Query<ECS::Read<GameplayTags>>().Each([&registry](const GameplayTags& value) {
        registry.RegisterCollection(value);
    });
    auto provider = std::make_shared<GameplayTagSearch>(registry, *tags);
    auto dialog = std::make_unique<SearchDialog>();
    auto* picker = dialog.get();
    picker->SetProvider(provider.get());
    picker->SetOnResult([root, picker, provider, anchor = UIElement::MakeWeakRef(&source), choose](const SearchResultItem& item) {
        root->PostSafeAction([root, picker, anchor, choose, name = item.Label] {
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

void BuildTagInspector(const InspectorContext& ctx)
{
    using namespace InspectorDrag;
    if (!ctx.World || !ctx.Parent)
        return;
    const auto* tags = ctx.World->GetComponent<GameplayTags>(ctx.Entity);
    if (!tags)
        return;
    const auto extras = GetAdditionalEntities(ctx);
    auto remove = MakeComponentInteractiveHandlers<GameplayTags, std::string>(
        ctx.World, ctx.Entity, ctx.ChangeNotifications, ctx.Undo, "Remove Gameplay Tag",
        [](GameplayTags& value, const std::string& name) { value.Remove(name); }, extras, ctx.GetWorld).second;
    auto names = FixedStringView(tags->Names);
    while (!names.empty())
    {
        const auto end = names.find(' ');
        const std::string name(names.substr(0, end));

        auto* row = InspectorUI::AddRow(ctx.Parent);
        InspectorUI::AddLabel(row, name);
        auto button = std::make_unique<Button>();
        button->SetText("Remove");
        button->SetTooltip("Remove " + name);
        button->SetOnClick([name, remove, refresh = ctx.RequestInspectorRefresh](UIEvent&) {
            remove(name);
            if (refresh)
                refresh();
        });
        InspectorUI::AddFieldContainer(row)->AddChild(std::move(button));
        if (end == names.npos)
            break;
        names.remove_prefix(end + 1);
    }

    auto add = MakeComponentInteractiveHandlers<GameplayTags, std::string>(
        ctx.World, ctx.Entity, ctx.ChangeNotifications, ctx.Undo, "Add Gameplay Tag",
        [](GameplayTags& value, const std::string& name) { value.TryAdd(name); }, extras, ctx.GetWorld).second;
    auto choose = [add, refresh = ctx.RequestInspectorRefresh](std::string name) {
        add(std::move(name));
        if (refresh)
            refresh();
    };
    auto button = std::make_unique<Button>();
    button->SetText("Add Tag");
    button->SetOnClick([worldId = ctx.World->GetWorldId(), entity = ctx.Entity, choose](UIEvent& event) {
        if (auto* world = ECS::World::FindLiveWorld(worldId))
            OpenTagPicker(*event.CurrentTarget, *world, entity, choose);
    });
    ctx.Parent->AddChild(std::move(button));
}
}

void RegisterGameplayTagInspector()
{
    InspectorRegistry::Get().RegisterComponentInspector<Components::GameplayTags>(BuildTagInspector);
}
}
