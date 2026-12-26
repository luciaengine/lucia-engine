#include "GameplayAbilitiesInspector.h"

#include "AbilityGraph.h"
#include "ECS/ECSTemplates.h"
#include "ECS/World.h"
#include "ECS/WorldTemplateImplementations.inl"
#include "EditorChangeNotifications.h"
#include "GameplayAbilities.h"
#include "GameplayAbilitiesComponent.h"
#include "InspectorRegistry.h"
#include "Inspectors/InspectorDragHelpers.h"
#include "Inspectors/InspectorUIHelpers.h"
#include "Types/FormatNumber.h"
#include "UI/Controls/Dropdown.h"
#include "UI/Controls/Foldout.h"
#include "UI/Controls/TextField.h"
#include "UI/Controls/Toggle.h"
#include "UndoRedo/History/HistorySnapshotCommand.h"
#include "UndoRedo/UndoRedoService.h"

#include <algorithm>
#include <cctype>
#include <cstring>
#include <map>
#include <memory>
#include <string>
#include <string_view>
#include <vector>

namespace GameEngine::GameplayAbilities
{
namespace
{

using Comp = Components::GameplayAbilities;
using History = Editor::UndoRedoService;
using Snapshot = History::SnapshotTarget::Snapshot;

bool& SectionExpandedState(std::string_view key, bool expandedByDefault)
{
    static std::map<std::string, bool, std::less<>> s_Flags;
    if (auto it = s_Flags.find(key); it != s_Flags.end())
        return it->second;
    return s_Flags.emplace(std::string(key), expandedByDefault).first->second;
}

Foldout* AddSection(UIElement* parent, std::string_view key, std::string_view title, bool expandedByDefault)
{
    if (!parent)
        return nullptr;

    const std::string fullKey = "GameplayAbilities/" + std::string(key);
    bool& expanded = SectionExpandedState(fullKey, expandedByDefault);

    auto section = std::make_unique<Foldout>();
    Foldout* raw = section.get();
    raw->SetTitle(std::string(title));
    raw->AddClass("rp-foldout");
    raw->AddClass("inspector-component-section");
    if (UIElement* titleEl = InspectorDrag::FindChildByClass(raw->GetHeader(), "foldout-title"))
        titleEl->AddClass("inspector-component-section-title");
    raw->SetExpanded(expanded);
    raw->SetOnExpandedChanged([&expanded](Foldout&, bool nowExpanded) { expanded = nowExpanded; });
    parent->AddChild(std::move(section));
    return raw;
}

template <std::size_t N>
void CopyFixedString(char (&dst)[N], std::string_view src)
{
    const std::size_t len = std::min(src.size(), N - 1u);
    std::memset(dst, 0, N);
    if (len > 0u)
        std::memcpy(dst, src.data(), len);
}

void AppendCommaSeparatedTags(GameplayTagContainer& tags, std::string_view raw)
{
    std::size_t start = 0;
    while (start < raw.size())
    {
        const std::size_t comma = raw.find(',', start);
        const std::size_t end = (comma == std::string_view::npos) ? raw.size() : comma;
        std::string_view token = raw.substr(start, end - start);
        while (!token.empty() && std::isspace(static_cast<unsigned char>(token.front())))
            token.remove_prefix(1);
        while (!token.empty() && std::isspace(static_cast<unsigned char>(token.back())))
            token.remove_suffix(1);
        if (!token.empty())
            tags.AddTag(token);
        if (comma == std::string_view::npos)
            break;
        start = comma + 1;
    }
}

struct GameplayAbilitiesEdit
{
    ECS::World* World = nullptr;
    ECS::EntityHandle Entity{};
    Editor::EditorChangeNotifications* Notifications = nullptr;

    static bool Capture(const GameplayAbilitiesEdit& target, Snapshot& outBytes)
    {
        if (!target.World || !target.Entity.IsValid() || !target.World->IsValid(target.Entity))
            return false;
        const auto* comp = target.World->GetComponent<Comp>(target.Entity);
        if (!comp)
            return false;
        outBytes.resize(sizeof(Comp));
        std::memcpy(outBytes.data(), comp, sizeof(Comp));
        return true;
    }

    static bool Restore(const GameplayAbilitiesEdit& target, const Snapshot& bytes)
    {
        if (!target.World || !target.Entity.IsValid() || !target.World->IsValid(target.Entity))
            return false;
        if (bytes.size() != sizeof(Comp))
            return false;
        Comp value{};
        std::memcpy(&value, bytes.data(), sizeof(Comp));
        auto* dst = target.World->GetComponentForWrite<Comp>(target.Entity);
        if (!dst)
            return false;
        std::memcpy(dst, &value, sizeof(Comp));
        return true;
    }

    static void Notify(const GameplayAbilitiesEdit& target, Editor::EditChangeKind kind)
    {
        if (target.Notifications && target.World && target.Entity.IsValid())
            target.Notifications->NotifyComponentChange<Comp>(target.World, target.Entity, kind);
    }
};

ECS::World* ResolveWorld(const InspectorContext& ctx)
{
    return ctx.GetWorld ? ctx.GetWorld() : ctx.World;
}

template <typename MutateFn>
void CommitDiscreteEdit(const InspectorContext& ctx,
                        const std::string& label,
                        MutateFn&& mutate,
                        bool refreshInspector = false)
{
    ECS::World* world = ResolveWorld(ctx);
    if (!world || !ctx.Entity.IsValid() || !world->IsValid(ctx.Entity))
        return;
    const auto* existing = world->GetComponent<Comp>(ctx.Entity);
    if (!existing)
        return;

    Comp updated{};
    std::memcpy(&updated, existing, sizeof(Comp));
    mutate(updated);

    GameplayAbilitiesEdit target{world, ctx.Entity, ctx.ChangeNotifications};
    if (ctx.Undo)
    {
        Snapshot before;
        if (!GameplayAbilitiesEdit::Capture(target, before))
            return;
        Snapshot after(sizeof(Comp));
        std::memcpy(after.data(), &updated, sizeof(Comp));
        if (before == after)
            return;
        ctx.Undo->Execute(std::make_unique<Editor::HistorySnapshotCommand>(
            label,
            History::SnapshotTarget(target, GameplayAbilitiesEdit::Capture, GameplayAbilitiesEdit::Restore, GameplayAbilitiesEdit::Notify),
            std::move(before),
            std::move(after)));
    }
    else
    {
        auto* dst = world->GetComponentForWrite<Comp>(ctx.Entity);
        if (!dst)
            return;
        std::memcpy(dst, &updated, sizeof(Comp));
        GameplayAbilitiesEdit::Notify(target, Editor::EditChangeKind::Commit);
    }

    if (refreshInspector && ctx.RequestInspectorRefresh)
        ctx.RequestInspectorRefresh();
}

template <typename SetterFn>
void AddSlider(UIElement* parent,
               const InspectorContext& ctx,
               const std::string& label,
               float initial,
               float minValue,
               float maxValue,
               float defaultValue,
               SetterFn setter,
               const char* tooltip = nullptr)
{
    auto edit = std::make_shared<History::InteractiveEdit>();
    auto apply = [ctx, edit, label, setter](float value, bool commit)
    {
        ECS::World* world = ResolveWorld(ctx);
        if (!world || !ctx.Entity.IsValid() || !world->IsValid(ctx.Entity))
            return;
        GameplayAbilitiesEdit target{world, ctx.Entity, ctx.ChangeNotifications};

        auto writeValue = [world, entity = ctx.Entity, setter, value]()
        {
            if (auto* comp = world->GetComponentForWrite<Comp>(entity))
                setter(*comp, value);
        };

        if (!ctx.Undo)
        {
            writeValue();
            GameplayAbilitiesEdit::Notify(target, commit ? Editor::EditChangeKind::Commit : Editor::EditChangeKind::Preview);
            return;
        }
        if (!*edit)
        {
            *edit = ctx.Undo->BeginInteractiveEdit(
                "Change " + label,
                History::SnapshotTarget(target, GameplayAbilitiesEdit::Capture, GameplayAbilitiesEdit::Restore, GameplayAbilitiesEdit::Notify));
        }
        if (!*edit)
        {
            writeValue();
            return;
        }
        if (commit)
        {
            writeValue();
            edit->Commit();
        }
        else
        {
            edit->Preview(writeValue);
        }
    };

    auto row = InspectorDrag::AddFloatSliderRow(
        parent,
        label,
        initial,
        minValue,
        maxValue,
        [apply](float v) { apply(v, false); },
        [apply](float v) { apply(v, true); },
        tooltip);
    InspectorDrag::SetupLabelDragSlider(row.Label, row.Slider, nullptr, nullptr, defaultValue);
}

void BuildPreviewReadout(UIElement* parent, const Comp& comp)
{
    Foldout* section = AddSection(parent, "preview", "Loadout & Graph Preview", true);
    if (!section)
        return;
    UIElement* body = section->GetContentContainer();
    if (!body)
        return;

    AbilitySystemComponent asc;
    const CharacterPreset preset = static_cast<CharacterPreset>(comp.Preset);
    LoadCharacterPreset(asc, preset);

    if (comp.MaxHealthOverride > 0.0f)
    {
        if (GameplayAttribute* attr = asc.Attributes.FindAttribute("Health"))
        {
            attr->MaxValue = comp.MaxHealthOverride;
            attr->BaseValue = std::min(attr->BaseValue, attr->MaxValue);
        }
    }
    if (comp.MaxManaOverride > 0.0f)
    {
        if (GameplayAttribute* attr = asc.Attributes.FindAttribute("Mana"))
        {
            attr->MaxValue = comp.MaxManaOverride;
            attr->BaseValue = std::min(attr->BaseValue, attr->MaxValue);
        }
    }
    if (comp.MaxStaminaOverride > 0.0f)
    {
        if (GameplayAttribute* attr = asc.Attributes.FindAttribute("Stamina"))
        {
            attr->MaxValue = comp.MaxStaminaOverride;
            attr->BaseValue = std::min(attr->BaseValue, attr->MaxValue);
        }
    }
    if (comp.BaseArmorOverride > 0.0f)
        asc.Attributes.SetBaseValue("Armor", comp.BaseArmorOverride);
    asc.RecalculateAttributes();

    AppendCommaSeparatedTags(asc.OwnedTags, comp.InitialTags);

    constexpr const char* kOrderedAttributes[] = {"Health", "Mana", "Stamina", "Armor"};
    for (const char* attrName : kOrderedAttributes)
    {
        if (const GameplayAttribute* attr = asc.Attributes.FindAttribute(attrName))
        {
            const std::string text = FormatFixed(static_cast<double>(attr->CurrentValue), 1) +
                " / " + FormatFixed(static_cast<double>(attr->MaxValue), 0);
            InspectorUI::AddReadoutRow(body, attr->Name, nullptr, text, nullptr);
        }
    }

    std::string abilityNames;
    for (std::size_t i = 0; i < asc.GetAbilities().size(); ++i)
    {
        if (i > 0u)
            abilityNames += ", ";
        abilityNames += asc.GetAbilities()[i].DisplayName;
    }
    InspectorUI::AddReadoutRow(body, "Abilities", nullptr,
                               abilityNames.empty() ? "(none)" : abilityNames, nullptr);

    const GameplayTagContainer combinedTags = asc.GetCombinedTags();
    InspectorUI::AddReadoutRow(body, "Tags", nullptr,
                               combinedTags.Empty() ? "(none)" : combinedTags.ToJoinedString(", "), nullptr);

    AbilityGraphAsset sampleGraph = BuildSampleFireballAbilityGraph();
    sampleGraph.FloatConversionMode =
        (comp.GraphFloatConversionMode == Components::GameplayAbilitiesFloatToIntMode::Round)
            ? FloatToIntMode::Round
            : FloatToIntMode::Truncate;
    const CompiledAbilityGraph compiled = CompileAbilityGraph(sampleGraph);
    InspectorUI::AddReadoutRow(body, "Sample Graph", nullptr, compiled.Summary(), nullptr);
    InspectorUI::AddReadoutRow(body, "Coercions", nullptr,
                               std::to_string(compiled.InsertedConversions.size()) + " auto-inserted", nullptr);
}

} // namespace

void BuildGameplayAbilitiesInspector(const InspectorContext& ctx)
{
    ECS::World* world = ResolveWorld(ctx);
    if (!ctx.Parent || !world || !ctx.Entity.IsValid() || !world->IsValid(ctx.Entity))
        return;
    const auto* comp = world->GetComponent<Comp>(ctx.Entity);
    if (!comp)
        return;

    const Comp snapshot = *comp;

    const std::vector<Dropdown::Option> presetOptions = {
        {"0", std::string(CharacterPresetLabel(CharacterPreset::Vanguard))},
        {"1", std::string(CharacterPresetLabel(CharacterPreset::Arcanist))},
        {"2", std::string(CharacterPresetLabel(CharacterPreset::Ranger))},
    };
    Dropdown* presetDropdown = InspectorUI::AddDropdownRow(
        ctx.Parent,
        "Character Preset",
        presetOptions,
        static_cast<int>(snapshot.Preset),
        "Select the built-in attribute and ability loadout.");
    if (presetDropdown)
    {
        presetDropdown->SetOnValueChanged([ctx](const std::string& val) {
            Components::GameplayAbilitiesPreset preset = Components::GameplayAbilitiesPreset::Arcanist;
            if (val == "0")
                preset = Components::GameplayAbilitiesPreset::Vanguard;
            else if (val == "2")
                preset = Components::GameplayAbilitiesPreset::Ranger;
            CommitDiscreteEdit(ctx, "Change Ability Preset",
                               [preset](Comp& c) { c.Preset = preset; },
                               /*refreshInspector=*/true);
        });
    }

    const std::vector<Dropdown::Option> convOptions = {
        {"0", "Truncate"},
        {"1", "Round"},
    };
    Dropdown* convDropdown = InspectorUI::AddDropdownRow(
        ctx.Parent,
        "Float-to-Int Mode",
        convOptions,
        static_cast<int>(snapshot.GraphFloatConversionMode),
        "Numeric conversion policy used when compiling ability graphs.");
    if (convDropdown)
    {
        convDropdown->SetOnValueChanged([ctx](const std::string& val) {
            const auto mode = (val == "1")
                ? Components::GameplayAbilitiesFloatToIntMode::Round
                : Components::GameplayAbilitiesFloatToIntMode::Truncate;
            CommitDiscreteEdit(ctx, "Change Graph Conversion Mode",
                               [mode](Comp& c) { c.GraphFloatConversionMode = mode; },
                               /*refreshInspector=*/true);
        });
    }

    if (UIElement* row = InspectorUI::AddRow(ctx.Parent))
    {
        InspectorUI::AddLabel(row, "Auto-Run Sample Graph",
                              "Execute the compiled Fireball sample graph when initialized.");
        if (Toggle* t = InspectorUI::AddToggle(InspectorUI::AddFieldContainer(row), snapshot.AutoExecuteSampleGraph))
        {
            t->SetOnValueChanged([ctx](bool enabled) {
                CommitDiscreteEdit(ctx, "Toggle Auto-Run Sample Graph",
                                   [enabled](Comp& c) { c.AutoExecuteSampleGraph = enabled; });
            });
        }
    }

    auto tagsField = std::make_unique<TextField>();
    tagsField->AddClass("inspector-text-field");
    tagsField->SetValueWithoutNotify(snapshot.InitialTags);
    tagsField->SetOnValueChanged([ctx](const std::string& text) {
        CommitDiscreteEdit(ctx, "Edit Initial Gameplay Tags",
                           [text](Comp& c) { CopyFixedString(c.InitialTags, text); },
                           /*refreshInspector=*/true);
    });
    InspectorUI::AddFieldRow(ctx.Parent, "Initial Tags", std::move(tagsField),
                             "Comma-separated hierarchical gameplay tags granted at spawn.");

    auto loadoutField = std::make_unique<TextField>();
    loadoutField->AddClass("inspector-text-field");
    loadoutField->SetValueWithoutNotify(snapshot.AbilityLoadoutId);
    loadoutField->SetOnValueChanged([ctx](const std::string& text) {
        CommitDiscreteEdit(ctx, "Edit Ability Loadout Id",
                           [text](Comp& c) { CopyFixedString(c.AbilityLoadoutId, text); });
    });
    InspectorUI::AddFieldRow(ctx.Parent, "Loadout Id", std::move(loadoutField),
                             "Optional identifier for a custom ability loadout asset.");

    if (Foldout* sec = AddSection(ctx.Parent, "overrides", "Attribute Overrides (0 = Preset)", false))
    {
        UIElement* body = sec->GetContentContainer();
        AddSlider(body, ctx, "Max Health", snapshot.MaxHealthOverride, 0.0f, 500.0f, 0.0f,
                  [](Comp& c, float v) { c.MaxHealthOverride = v; },
                  "Overrides preset maximum Health when > 0.");
        AddSlider(body, ctx, "Max Mana", snapshot.MaxManaOverride, 0.0f, 500.0f, 0.0f,
                  [](Comp& c, float v) { c.MaxManaOverride = v; },
                  "Overrides preset maximum Mana when > 0.");
        AddSlider(body, ctx, "Max Stamina", snapshot.MaxStaminaOverride, 0.0f, 500.0f, 0.0f,
                  [](Comp& c, float v) { c.MaxStaminaOverride = v; },
                  "Overrides preset maximum Stamina when > 0.");
        AddSlider(body, ctx, "Base Armor", snapshot.BaseArmorOverride, 0.0f, 200.0f, 0.0f,
                  [](Comp& c, float v) { c.BaseArmorOverride = v; },
                  "Overrides preset base Armor when > 0.");
    }

    InspectorUI::AddActionButton(
        ctx.Parent,
        "gameplay-abilities-reset-row",
        "Reset Defaults",
        [ctx]
        {
            CommitDiscreteEdit(
                ctx,
                "Reset Gameplay Abilities Defaults",
                [](Comp& c) { c = Comp{}; },
                /*refreshInspector=*/true);
        },
        "Restore all Gameplay Abilities settings on this entity to defaults.");

    BuildPreviewReadout(ctx.Parent, snapshot);
}

} // namespace GameEngine::GameplayAbilities
