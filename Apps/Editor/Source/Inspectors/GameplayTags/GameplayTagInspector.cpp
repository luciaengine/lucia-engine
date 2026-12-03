#include "Inspectors/BuiltInInspectorRegistration.h"

#include "ECS/ECSTemplates.h"
#include "Gameplay/GameplayTagMessages.h"
#include "InspectorRegistry.h"
#include "Inspectors/InspectorComponent/InspectorComponentRowHelpers.h"
#include "Inspectors/InspectorUIHelpers.h"
#include "UI/ControlLayoutLoader.h"
#include "UI/Controls/Button.h"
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

    std::string GetPlaceholderText() const override { return "Find or create a tag"; }
    void CancelSearch() override {}

    void BeginSearch(const std::string& query, ResultSink sink) override
    {
        std::vector<SearchResultItem> items;
        for (const auto& name : m_Names)
        {
            if (name.find(query) != name.npos && CanAdd(m_Current, name))
                items.push_back({HashStringId(name), name});
        }
        if (!std::ranges::binary_search(m_Names, query) && CanAdd(m_Current, query))
            items.push_back({HashStringId(query), query, "Create tag"});
        sink(std::move(items), true);
    }

  private:
    std::vector<GameplayTags> m_Current;
    std::vector<std::string> m_Names;
};

void OpenTagPicker(UIElement& source, ECS::World& world, const std::vector<ECS::EntityHandle>& entities,
                   std::function<void(std::string)> choose)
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
    for (const auto& name : names)
    {
        auto* row = InspectorUI::AddRow(ctx.Parent);
        InspectorUI::AddLabel(row, name);
        auto button = std::make_unique<Button>();
        button->SetText("Remove");
        button->SetTooltip("Remove " + name);
        button->SetOnClick([name, remove, resolveWorld, refresh = ctx.RequestInspectorRefresh](UIEvent&) {
            if (!resolveWorld())
                return;
            remove(name);
            if (refresh)
                refresh();
        });
        InspectorUI::AddFieldContainer(row)->AddChild(std::move(button));
    }

    auto add = MakeComponentInteractiveHandlers<GameplayTags, std::string>(
        ctx.World, ctx.Entity, ctx.ChangeNotifications, ctx.Undo, "Add Gameplay Tag",
        [](GameplayTags& value, const std::string& name) { value.TryAdd(name); }, extras, ctx.GetWorld).second;
    auto choose = [add, resolveWorld, entities, refresh = ctx.RequestInspectorRefresh](std::string name) {
        const auto* world = resolveWorld();
        if (!world || !CanAdd(ReadSelection(*world, entities), name))
            return;
        add(std::move(name));
        if (refresh)
            refresh();
    };
    constexpr std::string_view kAddButtonId = "AddGameplayTag";
    auto layout = Editor::ControlLayoutLoader::Load("UI/inspectors/GameplayTags/GameplayTags.uxml", {&kAddButtonId, 1});
    auto* button = layout ? layout->FindById<Button>(HashStringId(kAddButtonId)).Get() : nullptr;
    if (!button)
        return;
    button->SetOnClick([resolveWorld, entities, choose](UIEvent& event) {
        if (auto* world = resolveWorld())
            OpenTagPicker(*event.CurrentTarget, *world, entities, choose);
    });
    ctx.Parent->AddChild(std::move(layout));
}
}

void RegisterGameplayTagInspector()
{
    InspectorRegistry::Get().RegisterComponentInspector<Components::GameplayTags>(BuildTagInspector);
}
}
