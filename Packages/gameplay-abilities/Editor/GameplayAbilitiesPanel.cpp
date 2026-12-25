#include "GameplayAbilitiesPanel.h"

#include "Inspectors/InspectorUIHelpers.h"
#include "Types/FormatNumber.h"
#include "UI/Controls/Button.h"
#include "UI/Controls/Dropdown.h"
#include "UI/Controls/Label.h"
#include "UI/Controls/ScrollView.h"
#include "UI/InspectorSection.h"
#include "UI/StyleProperties.h"
#include "UndoRedo/History/EditChangeKind.h"

#include <algorithm>
#include <cstdint>
#include <cstring>
#include <memory>
#include <string>
#include <vector>

namespace GameEngine::GameplayAbilities
{
namespace
{

void MountScrollContent(ScrollView* scroll, UIElement* content)
{
    if (!scroll)
        return;
    scroll->AddClass("inspector-scrollview");
    if (auto* hbar = scroll->GetHorizontalScrollbar())
        hbar->AddClass("inspector-scroll-horizontal-bar");
    if (content && content->GetParent() == scroll)
    {
        if (auto owned = scroll->TakeChild(content))
            scroll->AddContent(std::move(owned));
    }
}

UIElement& AddSection(UIElement& parent, const std::string& title)
{
    auto section = std::make_unique<InspectorSection>(title);
    section->SetShowEnabledToggle(false);
    section->HideOptions();
    UIElement* body = section->GetContentRoot();
    parent.AddChild(std::move(section));
    return *body;
}

void AddTextLine(UIElement& parent, const std::string& text, const char* cssClass)
{
    auto label = std::make_unique<Label>();
    label->AddClass(cssClass);
    label->SetText(text);
    parent.AddChild(std::move(label));
}

const char* FillClassForAttribute(std::string_view name)
{
    if (name == "Health")
        return "abilities-bar-fill-health";
    if (name == "Mana")
        return "abilities-bar-fill-mana";
    if (name == "Stamina")
        return "abilities-bar-fill-stamina";
    return "abilities-bar-fill-armor";
}

} // namespace

struct GameplayAbilitiesPanel::PresetSnapshotState
{
    std::weak_ptr<CharacterPreset> Target;
    std::weak_ptr<bool> Alive;
    GameplayAbilitiesPanel* Panel = nullptr;

    static bool Capture(const PresetSnapshotState& state,
                        Editor::UndoRedoService::SnapshotTarget::Snapshot& outBytes)
    {
        const auto preset = state.Target.lock();
        if (!preset)
            return false;
        outBytes.resize(sizeof(std::uint8_t));
        const std::uint8_t raw = static_cast<std::uint8_t>(*preset);
        std::memcpy(outBytes.data(), &raw, sizeof(std::uint8_t));
        return true;
    }

    static bool Apply(const PresetSnapshotState& state,
                      const Editor::UndoRedoService::SnapshotTarget::Snapshot& bytes)
    {
        const auto preset = state.Target.lock();
        if (!preset || bytes.size() != sizeof(std::uint8_t))
            return false;
        std::uint8_t raw = 0;
        std::memcpy(&raw, bytes.data(), sizeof(std::uint8_t));
        if (raw > static_cast<std::uint8_t>(CharacterPreset::Ranger))
            raw = static_cast<std::uint8_t>(CharacterPreset::Arcanist);
        *preset = static_cast<CharacterPreset>(raw);
        return true;
    }

    static void Notify(const PresetSnapshotState& state, Editor::EditChangeKind kind)
    {
        if (!state.Alive.lock() || !state.Panel)
            return;
        const auto preset = state.Target.lock();
        if (preset)
        {
            LoadCharacterPreset(state.Panel->m_AbilitySystem, *preset);
            state.Panel->m_LastFeedback = std::string("Loaded preset: ") + CharacterPresetLabel(*preset);
        }
        state.Panel->RefreshHeader();
        if (kind == Editor::EditChangeKind::UndoRedo)
            state.Panel->ScheduleRebuild();
    }
};

GameplayAbilitiesPanel::GameplayAbilitiesPanel()
    : AssetBoundDockPanel("Gameplay Abilities", kAssetSourceAlias, kLayoutAssetPath, kStyleAssetPath),
      m_Preset(std::make_shared<CharacterPreset>(CharacterPreset::Arcanist)),
      m_Alive(std::make_shared<bool>(true)),
      m_SampleGraph(BuildSampleFireballAbilityGraph()),
      m_CompiledGraph(CompileAbilityGraph(m_SampleGraph))
{
    LoadCharacterPreset(m_AbilitySystem, *m_Preset);
    if (m_CompiledGraph.Success)
        m_GraphVm.Bind(m_CompiledGraph);
}

GameplayAbilitiesPanel::~GameplayAbilitiesPanel()
{
    if (m_Alive)
        *m_Alive = false;
}

void GameplayAbilitiesPanel::OnLayoutBound()
{
    MountScrollContent(FindById<ScrollView>("AbilitiesScroll"_sid).Get(),
                       FindById<UIElement>("AbilitiesFields"_sid).Get());

    if (auto* resetButton = FindById<Button>("AbilitiesResetButton"_sid).Get())
    {
        resetButton->SetOnClick([this](UIEvent&) {
            LoadCharacterPreset(m_AbilitySystem, *m_Preset);
            m_LastFeedback = std::string("Reset preset: ") + CharacterPresetLabel(*m_Preset);
            ScheduleRebuild();
        });
    }

    RebuildControls();
}

void GameplayAbilitiesPanel::OnLayoutReconciled()
{
    OnLayoutBound();
}

void GameplayAbilitiesPanel::ScheduleRebuild()
{
    PostSafeAction([alive = m_Alive, this] {
        if (alive && *alive)
            RebuildControls();
    });
}

void GameplayAbilitiesPanel::ApplyPresetWithUndo(CharacterPreset nextPreset, const std::string& label)
{
    if (*m_Preset == nextPreset)
        return;

    if (m_Undo)
    {
        PresetSnapshotState state{m_Preset, m_Alive, this};
        Editor::UndoRedoService::SnapshotTarget target(
            state,
            &PresetSnapshotState::Capture,
            &PresetSnapshotState::Apply,
            &PresetSnapshotState::Notify);
        auto edit = m_Undo->BeginInteractiveEdit(label, std::move(target));
        edit.Preview([this, nextPreset] {
            *m_Preset = nextPreset;
        });
        edit.Commit();
    }
    else
    {
        *m_Preset = nextPreset;
        LoadCharacterPreset(m_AbilitySystem, *m_Preset);
        m_LastFeedback = std::string("Loaded preset: ") + CharacterPresetLabel(*m_Preset);
    }

    ScheduleRebuild();
}

void GameplayAbilitiesPanel::RefreshHeader()
{
    if (auto* summaryLabel = FindById<Label>("AbilitiesSummaryLine"_sid).Get())
    {
        const std::string text = "Preset: " + std::string(CharacterPresetLabel(*m_Preset)) +
            " | Time: " + FormatFixed(m_AbilitySystem.GetElapsedTime(), 1) + "s" +
            " | Active Effects: " + std::to_string(m_AbilitySystem.GetActiveEffects().size()) +
            " | Tags: " + std::to_string(m_AbilitySystem.GetCombinedTags().Size());
        summaryLabel->SetText(text);
    }

    if (auto* graphLabel = FindById<Label>("AbilitiesGraphStatus"_sid).Get())
    {
        graphLabel->SetText("Graph '" + m_CompiledGraph.DisplayName + "': " + m_CompiledGraph.Summary());
    }
}

void GameplayAbilitiesPanel::RebuildControls()
{
    auto* fields = FindById<UIElement>("AbilitiesFields"_sid).Get();
    if (!fields)
        return;

    fields->RemoveAllChildren();
    BuildPresetAndActionsSection(*fields);
    BuildAttributesSection(*fields);
    BuildEffectsAndTagsSection(*fields);
    BuildGraphStatusSection(*fields);
    BuildEventLogSection(*fields);
    RefreshHeader();
}

void GameplayAbilitiesPanel::BuildPresetAndActionsSection(UIElement& fields)
{
    UIElement& body = AddSection(fields, "Character & Controls");

    const std::vector<Dropdown::Option> presetOptions = {
        {"0", std::string(CharacterPresetLabel(CharacterPreset::Vanguard))},
        {"1", std::string(CharacterPresetLabel(CharacterPreset::Arcanist))},
        {"2", std::string(CharacterPresetLabel(CharacterPreset::Ranger))},
    };
    Dropdown* presetDropdown = InspectorUI::AddDropdownRow(
        &body,
        "Character Preset",
        presetOptions,
        static_cast<int>(*m_Preset),
        "Switch between built-in attribute and ability loadouts.");
    if (presetDropdown)
    {
        presetDropdown->SetOnValueChanged([this](const std::string& value) {
            if (value == "0")
                ApplyPresetWithUndo(CharacterPreset::Vanguard, "Change Ability Preset to Vanguard");
            else if (value == "1")
                ApplyPresetWithUndo(CharacterPreset::Arcanist, "Change Ability Preset to Arcanist");
            else if (value == "2")
                ApplyPresetWithUndo(CharacterPreset::Ranger, "Change Ability Preset to Ranger");
        });
    }

    AddTextLine(body, "Trigger Abilities", "abilities-note");
    auto abilityRow = std::make_unique<UIElement>();
    abilityRow->AddClass("abilities-button-row");
    for (const AbilitySpec& spec : m_AbilitySystem.GetAbilities())
    {
        const std::string abilityId = spec.Id;
        const float cooldown = m_AbilitySystem.GetAbilityCooldownRemaining(abilityId);
        std::string buttonText = spec.DisplayName;
        if (cooldown > 0.01f)
            buttonText += " (" + FormatFixed(static_cast<double>(cooldown), 1) + "s)";

        auto button = std::make_unique<Button>();
        button->AddClass("small");
        button->AddClass("secondary");
        button->SetText(buttonText);
        button->SetOnClick([this, abilityId](UIEvent&) {
            const AbilityActivationResult res = m_AbilitySystem.TryActivateAbility(abilityId);
            m_LastFeedback = res.Succeeded
                ? "Activated '" + abilityId + "'"
                : "Blocked '" + abilityId + "': " + res.Reason;
            ScheduleRebuild();
        });
        abilityRow->AddChild(std::move(button));
    }
    body.AddChild(std::move(abilityRow));

    AddTextLine(body, "Simulation Time & Graph", "abilities-note");
    auto timeRow = std::make_unique<UIElement>();
    timeRow->AddClass("abilities-button-row");

    auto addStepButton = [this, &timeRow](const std::string& label, float dt) {
        auto button = std::make_unique<Button>();
        button->AddClass("small");
        button->AddClass("secondary");
        button->SetText(label);
        button->SetOnClick([this, dt](UIEvent&) {
            m_AbilitySystem.Tick(dt);
            m_LastFeedback = "Stepped +" + FormatFixed(static_cast<double>(dt), 1) + "s";
            ScheduleRebuild();
        });
        timeRow->AddChild(std::move(button));
    };

    addStepButton("Step +0.5s", 0.5f);
    addStepButton("Step +1.0s", 1.0f);
    addStepButton("Step +2.5s", 2.5f);

    auto runGraphButton = std::make_unique<Button>();
    runGraphButton->AddClass("small");
    runGraphButton->AddClass("secondary");
    runGraphButton->SetText("Run Graph");
    runGraphButton->SetOnClick([this](UIEvent&) {
        const AbilityGraphExecResult exec = m_GraphVm.Execute(m_CompiledGraph, m_AbilitySystem);
        if (exec.Succeeded)
        {
            const AbilityValue* stacks = m_GraphVm.GetVariable("StacksApplied");
            const std::string stackText = stacks ? std::to_string(stacks->IntValue) : "0";
            m_LastFeedback = "Graph ran " + std::to_string(exec.StepsExecuted) + " steps, applied " +
                std::to_string(exec.EffectsApplied) + " effect(s), StacksApplied=" + stackText;
        }
        else
        {
            m_LastFeedback = "Graph failed: " + exec.Error;
        }
        ScheduleRebuild();
    });
    timeRow->AddChild(std::move(runGraphButton));

    body.AddChild(std::move(timeRow));
    AddTextLine(body, m_LastFeedback, "abilities-feedback");
}

void GameplayAbilitiesPanel::BuildAttributesSection(UIElement& fields)
{
    UIElement& body = AddSection(fields, "Attributes");

    constexpr const char* kOrderedAttributes[] = {"Health", "Mana", "Stamina", "Armor"};
    for (const char* name : kOrderedAttributes)
    {
        const GameplayAttribute* attr = m_AbilitySystem.Attributes.FindAttribute(name);
        if (!attr)
            continue;

        auto row = std::make_unique<UIElement>();
        row->AddClass("abilities-attr-row");

        auto header = std::make_unique<UIElement>();
        header->AddClass("abilities-attr-header");
        AddTextLine(*header, attr->Name, "abilities-attr-name");
        const std::string valueText = FormatFixed(static_cast<double>(attr->CurrentValue), 1) +
            " / " + FormatFixed(static_cast<double>(attr->MaxValue), 0) +
            " (base " + FormatFixed(static_cast<double>(attr->BaseValue), 1) + ")";
        AddTextLine(*header, valueText, "abilities-attr-value");
        row->AddChild(std::move(header));

        const float range = std::max(0.001f, attr->MaxValue - attr->MinValue);
        const float ratio = std::clamp((attr->CurrentValue - attr->MinValue) / range, 0.0f, 1.0f);
        auto track = std::make_unique<UIElement>();
        track->AddClass("abilities-bar-track");

        auto fill = std::make_unique<UIElement>();
        fill->AddClass(FillClassForAttribute(attr->Name));
        fill->Style().Set(Style::FlexGrow, ratio);
        track->AddChild(std::move(fill));

        auto empty = std::make_unique<UIElement>();
        empty->AddClass("abilities-bar-empty");
        empty->Style().Set(Style::FlexGrow, 1.0f - ratio);
        track->AddChild(std::move(empty));

        row->AddChild(std::move(track));
        body.AddChild(std::move(row));
    }
}

void GameplayAbilitiesPanel::BuildEffectsAndTagsSection(UIElement& fields)
{
    UIElement& body = AddSection(fields, "Active Effects & Tags");

    const auto& effects = m_AbilitySystem.GetActiveEffects();
    if (effects.empty())
    {
        AddTextLine(body, "No active effects.", "abilities-note");
    }
    else
    {
        for (const ActiveGameplayEffect& active : effects)
        {
            std::string line = active.Effect.DisplayName.empty() ? active.Effect.Id : active.Effect.DisplayName;
            line += " [";
            line += EffectDurationPolicyLabel(active.Effect.DurationPolicy);
            if (active.Effect.DurationPolicy == GameplayEffectDurationPolicy::Duration)
                line += " " + FormatFixed(static_cast<double>(active.RemainingSeconds), 1) + "s";
            if (active.Effect.MaxStacks > 1 || active.StackCount > 1)
                line += " x" + std::to_string(active.StackCount);
            if (active.Effect.PeriodSeconds > 0.0f)
                line += " | tick " + FormatFixed(static_cast<double>(active.Effect.PeriodSeconds), 1) + "s";
            line += "]";
            AddTextLine(body, line, "abilities-list-line");
        }
    }

    const GameplayTagContainer combinedTags = m_AbilitySystem.GetCombinedTags();
    AddTextLine(body, "Owned + Granted Tags (" + std::to_string(combinedTags.Size()) + ")", "abilities-note");
    auto strip = std::make_unique<UIElement>();
    strip->AddClass("abilities-tag-strip");
    for (const GameplayTag& tag : combinedTags.GetTags())
        AddTextLine(*strip, tag.GetName(), "abilities-tag-chip");
    body.AddChild(std::move(strip));
}

void GameplayAbilitiesPanel::BuildGraphStatusSection(UIElement& fields)
{
    UIElement& body = AddSection(fields, "Visual Ability Graph Compiler");

    AddTextLine(body, m_CompiledGraph.Summary(),
                m_CompiledGraph.Success ? "abilities-status-accent" : "abilities-status-error");

    if (m_CompiledGraph.InsertedConversions.empty())
    {
        AddTextLine(body, "No automatic numeric conversions inserted.", "abilities-note");
    }
    else
    {
        AddTextLine(body, "Auto-Inserted Numeric Coercions:", "abilities-note");
        for (const InsertedConversionInfo& info : m_CompiledGraph.InsertedConversions)
        {
            const std::string line = info.ConversionNodeId + ": " +
                NumericConversionLabel(info.Kind) + " (" +
                info.OriginalEdge.SourceNodeId + "." + info.OriginalEdge.SourcePinName +
                " -> " + info.OriginalEdge.TargetNodeId + "." + info.OriginalEdge.TargetPinName + ")";
            AddTextLine(body, line, "abilities-list-line");
        }
    }

    for (const std::string& error : m_CompiledGraph.Errors)
        AddTextLine(body, "Error: " + error, "abilities-status-error");
}

void GameplayAbilitiesPanel::BuildEventLogSection(UIElement& fields)
{
    UIElement& body = AddSection(fields, "Telemetry Log");

    const auto& log = m_AbilitySystem.GetEventLog();
    if (log.empty())
    {
        AddTextLine(body, "No events recorded.", "abilities-note");
        return;
    }

    const std::size_t maxShown = 8;
    const std::size_t start = log.size() > maxShown ? log.size() - maxShown : 0;
    for (std::size_t i = log.size(); i > start; --i)
    {
        const AbilityEvent& evt = log[i - 1];
        const std::string line = "[" + FormatFixed(evt.TimestampSeconds, 1) + "s] " +
            AbilityEventKindLabel(evt.Kind) + " - " + evt.SubjectId +
            (evt.Detail.empty() ? "" : ": " + evt.Detail);
        AddTextLine(body, line, "abilities-list-line");
    }
}

} // namespace GameEngine::GameplayAbilities
