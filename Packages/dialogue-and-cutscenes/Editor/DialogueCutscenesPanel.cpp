#include "DialogueCutscenesPanel.h"

#include "Inspectors/InspectorUIHelpers.h"
#include "Types/FormatNumber.h"
#include "UI/Controls/Button.h"
#include "UI/Controls/Label.h"
#include "UI/Controls/ScrollView.h"
#include "UI/Controls/Toggle.h"
#include "UI/InspectorSection.h"
#include "UndoRedo/History/EditChangeKind.h"

#include <algorithm>
#include <cstdint>
#include <cstring>
#include <functional>
#include <memory>
#include <string>
#include <type_traits>
#include <vector>

namespace GameEngine::DialogueAndCutscenes
{
namespace
{

static_assert(std::is_trivially_copyable_v<DialogueCutscenesPanel::DemoControlState>,
              "DemoControlState snapshots rely on trivial byte-copying for undo/redo.");

constexpr const char* kDemoScript = R"(
set has_passkey = false
set trust = 1
set alarm_active = false
set operator_name = "Sora"

=== arrival ===
cmd camera_frame arrival_wide
Dispatch: Welcome to Relay Four, {operator_name}. The beacon array needs a check.
* Present your passkey if has_passkey -> vault
* Ask about the alarm status if alarm_active -> alarm
* Check beacon diagnostics -> diagnostics
* Leave the relay -> departure

=== diagnostics ===
cmd audio_play console_ping
Dispatch: Telemetry looks steady. Current trust rating is {trust}.
set trust = trust + 1
* Present your passkey if has_passkey -> vault
* Return to the arrival deck -> arrival

=== vault ===
cmd door_unlock relay_vault
Vault Warden: Passkey verified. Inner bay is open.
* Return to the arrival deck -> arrival
* End check-in -> departure

=== alarm ===
cmd vfx_pulse amber_beacon
Security Lead: Caution — an external ping tripped the perimeter alert.
set alarm_active = false
* Return to the arrival deck -> arrival

=== departure ===
Dispatch: Relay channel closed. Safe travels, {operator_name}.
end
)";

std::vector<CueDefinition> MakeDemoLineCues()
{
    return {
        CueDefinition{"camera", "dolly_to_console", 0.0f, "", 1.0f},
        CueDefinition{"audio", "signal_chime", 0.5f, "", 0.75f},
        CueDefinition{"vfx", "unlock_ring", 0.25f, "cue_go", 0.5f},
    };
}

std::vector<SalientCandidate> MakeDemoSalientCandidates()
{
    return {
        SalientCandidate{
            "greeting_default",
            "Routine Greeting",
            "Dispatch: Quiet shift out on the rim today.",
            1,
            {}
        },
        SalientCandidate{
            "greeting_trusted",
            "Trusted Briefing",
            "Dispatch: Good to see you again — full telemetry is unlocked.",
            3,
            {"trust >= 2"}
        },
        SalientCandidate{
            "greeting_passkey",
            "Passkey Clearance",
            "Vault Warden: Priority clearance detected; proceed straight inside.",
            4,
            {"has_passkey", "trust >= 1"}
        },
        SalientCandidate{
            "greeting_alarm",
            "Perimeter Alert",
            "Security Lead: Alert is active! Check the beacon array first.",
            5,
            {"alarm_active"}
        },
        SalientCandidate{
            "greeting_alt_default",
            "Secondary Greeting",
            "Dispatch: Weather relay reports clear skies across sector two.",
            1,
            {}
        },
    };
}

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

void AddHintLine(UIElement& parent, const std::string& text)
{
    auto label = std::make_unique<Label>();
    label->AddClass("dialogue-note");
    label->SetText(text);
    parent.AddChild(std::move(label));
}

std::unique_ptr<Button> MakeButton(const std::string& text,
                                   const char* tooltip,
                                   const char* extraClass,
                                   std::function<void()> onClick)
{
    auto button = std::make_unique<Button>();
    button->AddClass("small");
    if (extraClass && extraClass[0] != '\0')
        button->AddClass(extraClass);
    button->SetText(text);
    if (tooltip && tooltip[0] != '\0')
        button->SetTooltip(tooltip);
    button->SetOnClick([cb = std::move(onClick)](UIEvent&) {
        if (cb)
            cb();
    });
    return button;
}

} // namespace

struct DialogueCutscenesPanel::ControlSnapshotState
{
    std::weak_ptr<DemoControlState> Target;
    std::weak_ptr<bool> Alive;
    DialogueCutscenesPanel* Panel = nullptr;

    static bool Capture(const ControlSnapshotState& state,
                        Editor::UndoRedoService::SnapshotTarget::Snapshot& outBytes)
    {
        const auto target = state.Target.lock();
        if (!target)
            return false;
        outBytes.resize(sizeof(DemoControlState));
        std::memcpy(outBytes.data(), target.get(), sizeof(DemoControlState));
        return true;
    }

    static bool Apply(const ControlSnapshotState& state,
                      const Editor::UndoRedoService::SnapshotTarget::Snapshot& bytes)
    {
        const auto target = state.Target.lock();
        if (!target || bytes.size() != sizeof(DemoControlState))
            return false;
        std::memcpy(target.get(), bytes.data(), sizeof(DemoControlState));
        return true;
    }

    static void Notify(const ControlSnapshotState& state, Editor::EditChangeKind kind)
    {
        if (!state.Alive.lock() || !state.Panel)
            return;
        state.Panel->SyncControlStateToVm();
        if (kind == Editor::EditChangeKind::UndoRedo)
            state.Panel->ScheduleRebuild();
        else
            state.Panel->RefreshSummaryLabels();
    }
};

DialogueCutscenesPanel::DialogueCutscenesPanel()
    : AssetBoundDockPanel("Dialogue & Cutscenes", kAssetSourceAlias, kLayoutAssetPath, kStyleAssetPath),
      m_ControlState(std::make_shared<DemoControlState>()),
      m_Alive(std::make_shared<bool>(true))
{
    LoadDemoContent();
}

DialogueCutscenesPanel::~DialogueCutscenesPanel()
{
    if (m_Alive)
        *m_Alive = false;
}

void DialogueCutscenesPanel::LoadDemoContent()
{
    std::vector<DialogueParseError> errors;
    m_Vm.LoadScript(kDemoScript, errors);
    m_Vm.Start("arrival");
    SyncControlStateFromVm();

    m_Sequencer.SetOnActivate([this](const ActiveCueSnapshot& cue) {
        m_LastCueNotice = "Activated cue #" + std::to_string(cue.Handle.Value) + " (" +
            cue.CueType + ": " + cue.Payload + ")";
    });
    m_Sequencer.SetOnComplete([this](const ActiveCueSnapshot& cue) {
        m_LastCueNotice = "Completed cue #" + std::to_string(cue.Handle.Value) + " (" +
            cue.CueType + ")";
    });
    m_Sequencer.SetOnCancel([this](const ActiveCueSnapshot& cue) {
        m_LastCueNotice = "Cancelled cue #" + std::to_string(cue.Handle.Value) + " (" +
            cue.CueType + ")";
    });
    ResetCueDemo();

    m_Selector.SetCandidates(MakeDemoSalientCandidates());
    m_Selector.SetTieBreak(SelectionTieBreak::InputOrder);
    m_Selector.ResetViews();
    m_LastSalientResult = {};
}

void DialogueCutscenesPanel::ResetCueDemo()
{
    m_Sequencer.Reset();
    const std::vector<CueDefinition> demoCues = MakeDemoLineCues();
    m_Sequencer.BeginLine(demoCues);
    m_LastCueNotice = "Spawned " + std::to_string(demoCues.size()) +
        " cues (one gated on message \"cue_go\").";
}

void DialogueCutscenesPanel::ResetAllDemos()
{
    m_Vm.Reset();
    SyncControlStateFromVm();
    m_ControlState->SeededTieBreak = false;
    m_Selector.SetTieBreak(SelectionTieBreak::InputOrder);
    m_Selector.ResetViews();
    m_LastSalientResult = {};
    ResetCueDemo();
    ScheduleRebuild();
}

void DialogueCutscenesPanel::SyncControlStateToVm()
{
    m_Vm.SetVariable("has_passkey", DialogueValue::FromBool(m_ControlState->HasPasskey));
    m_Vm.SetVariable("trust", DialogueValue::FromInt(m_ControlState->Trust));
    m_Vm.SetVariable("alarm_active", DialogueValue::FromBool(m_ControlState->AlarmActive));
    m_Vm.RefreshAvailableChoices();
    m_Selector.SetTieBreak(m_ControlState->SeededTieBreak
                               ? SelectionTieBreak::SeededRandom
                               : SelectionTieBreak::InputOrder);
}

void DialogueCutscenesPanel::SyncControlStateFromVm()
{
    if (const DialogueValue* passkey = m_Vm.GetVariable("has_passkey"))
        m_ControlState->HasPasskey = passkey->AsBool();
    if (const DialogueValue* trust = m_Vm.GetVariable("trust"))
        m_ControlState->Trust = static_cast<std::int32_t>(trust->AsInt());
    if (const DialogueValue* alarm = m_Vm.GetVariable("alarm_active"))
        m_ControlState->AlarmActive = alarm->AsBool();
}

void DialogueCutscenesPanel::ApplyControlEdit(const std::string& label, const DemoControlState& nextState)
{
    if (*m_ControlState == nextState)
        return;

    if (m_Undo)
    {
        ControlSnapshotState state{m_ControlState, m_Alive, this};
        Editor::UndoRedoService::SnapshotTarget target(
            state,
            &ControlSnapshotState::Capture,
            &ControlSnapshotState::Apply,
            &ControlSnapshotState::Notify);
        auto edit = m_Undo->BeginInteractiveEdit(label, std::move(target));
        edit.Preview([this, &nextState] {
            *m_ControlState = nextState;
            SyncControlStateToVm();
        });
        edit.Commit();
    }
    else
    {
        *m_ControlState = nextState;
        SyncControlStateToVm();
    }
    ScheduleRebuild();
}

void DialogueCutscenesPanel::OnLayoutBound()
{
    MountScrollContent(FindById<ScrollView>("DialogueScroll"_sid).Get(),
                       FindById<UIElement>("DialogueFields"_sid).Get());

    if (auto* resetAll = FindById<Button>("DialogueResetAllButton"_sid).Get())
    {
        resetAll->SetOnClick([this](UIEvent&) {
            ResetAllDemos();
        });
    }

    RebuildControls();
}

void DialogueCutscenesPanel::OnLayoutReconciled()
{
    OnLayoutBound();
}

void DialogueCutscenesPanel::ScheduleRebuild()
{
    PostSafeAction([alive = m_Alive, this] {
        if (alive && *alive)
            RebuildControls();
    });
}

void DialogueCutscenesPanel::RefreshSummaryLabels()
{
    if (auto* nodeLabel = FindById<Label>("DialogueStatusNode"_sid).Get())
    {
        const std::string nodeName = m_Vm.GetCurrentNode().empty() ? "none" : m_Vm.GetCurrentNode();
        const std::size_t visits = m_Vm.GetVisitCount(nodeName);
        std::string text = "Node: " + nodeName + " (visits: " + std::to_string(visits) + ")";
        if (m_Vm.IsFinished())
            text += " [Ended]";
        nodeLabel->SetText(text);
    }

    if (auto* cueLabel = FindById<Label>("DialogueStatusCues"_sid).Get())
    {
        cueLabel->SetText("Cues: " +
                          std::to_string(m_Sequencer.GetLiveCueCount()) + " live | " +
                          std::to_string(m_Sequencer.GetCompletedCount()) + " completed | " +
                          std::to_string(m_Sequencer.GetCancelledCount()) + " cancelled");
    }

    if (auto* salientLabel = FindById<Label>("DialogueStatusSalient"_sid).Get())
    {
        salientLabel->SetText("Salient: " +
                              std::to_string(m_Selector.GetCommitHistory().size()) + " commits | " +
                              (m_ControlState->SeededTieBreak ? "Seeded RNG" : "Input Order"));
    }
}

void DialogueCutscenesPanel::RebuildControls()
{
    auto* fields = FindById<UIElement>("DialogueFields"_sid).Get();
    if (!fields)
        return;

    fields->RemoveAllChildren();
    BuildDialogueSection(*fields);
    BuildVariablesSection(*fields);
    BuildSequencerSection(*fields);
    BuildSalientSection(*fields);
    RefreshSummaryLabels();
}

void DialogueCutscenesPanel::BuildDialogueSection(UIElement& fields)
{
    UIElement& body = AddSection(fields, "Dialogue VM");
    AddHintLine(body, "Click choices or advance lines to test branching flow, commands, and visit counts.");

    auto stage = std::make_unique<UIElement>();
    stage->AddClass("dialogue-stage-card");

    auto speakerLabel = std::make_unique<Label>();
    speakerLabel->AddClass("dialogue-speaker");
    auto textLabel = std::make_unique<Label>();
    textLabel->AddClass("dialogue-line-text");

    if (m_Vm.IsFinished())
    {
        speakerLabel->SetText("Conversation Ended");
        textLabel->SetText("Restart to replay the branching script and observe visit tracking.");
    }
    else if (m_Vm.HasCurrentLine())
    {
        const DialogueLine& line = m_Vm.GetCurrentLine();
        speakerLabel->SetText(line.Speaker.empty() ? "Narration" : line.Speaker);
        textLabel->SetText(line.Text);
    }
    else
    {
        speakerLabel->SetText("Choose Next Branch");
        textLabel->SetText("Select one of the currently eligible choices below.");
    }

    stage->AddChild(std::move(speakerLabel));
    stage->AddChild(std::move(textLabel));
    body.AddChild(std::move(stage));

    auto choicesHost = std::make_unique<UIElement>();
    choicesHost->AddClass("dialogue-choice-list");
    const auto& choices = m_Vm.GetAvailableChoices();
    for (const DialogueChoiceOption& option : choices)
    {
        const std::size_t idx = option.AvailableIndex;
        choicesHost->AddChild(MakeButton(
            option.Text + "  -> " + option.TargetNode,
            "Select this dialogue choice",
            "secondary",
            [this, idx] {
                m_Vm.Choose(idx);
                SyncControlStateFromVm();
                ScheduleRebuild();
            }));
    }
    body.AddChild(std::move(choicesHost));

    auto actions = std::make_unique<UIElement>();
    actions->AddClass("dialogue-button-row");
    if (!m_Vm.IsFinished() && choices.empty())
    {
        actions->AddChild(MakeButton("Advance", "Advance to the next line", "primary", [this] {
            m_Vm.Advance();
            SyncControlStateFromVm();
            ScheduleRebuild();
        }));
    }
    actions->AddChild(MakeButton("Restart Script", "Restart the VM at the entry node", "secondary", [this] {
        m_Vm.Reset();
        SyncControlStateFromVm();
        ScheduleRebuild();
    }));
    body.AddChild(std::move(actions));

    const auto& log = m_Vm.GetExecutionLog();
    if (!log.empty())
    {
        const std::size_t start = log.size() > 3 ? log.size() - 3 : 0;
        std::string tail = "Recent log: ";
        for (std::size_t i = start; i < log.size(); ++i)
        {
            if (i > start)
                tail += " | ";
            tail += std::string(DialogueLogKindLabel(log[i].Kind)) + "(" + log[i].Detail + ")";
        }
        AddHintLine(body, tail);
    }
}

void DialogueCutscenesPanel::BuildVariablesSection(UIElement& fields)
{
    UIElement& body = AddSection(fields, "Variable Inspector");
    AddHintLine(body, "Edits are undoable and immediately re-evaluate conditional choices and salient selection.");

    if (UIElement* row = InspectorUI::AddRow(&body))
    {
        InspectorUI::AddLabel(row, "has_passkey", "Unlocks the vault choice and Passkey Clearance salient line.");
        if (Toggle* toggle = InspectorUI::AddToggle(InspectorUI::AddFieldContainer(row), m_ControlState->HasPasskey))
        {
            toggle->SetOnValueChanged([this](bool enabled) {
                DemoControlState next = *m_ControlState;
                next.HasPasskey = enabled;
                ApplyControlEdit("Toggle has_passkey", next);
            });
        }
    }

    if (UIElement* row = InspectorUI::AddRow(&body))
    {
        InspectorUI::AddLabel(row, "alarm_active", "Enables the alarm branch and Perimeter Alert salient line.");
        if (Toggle* toggle = InspectorUI::AddToggle(InspectorUI::AddFieldContainer(row), m_ControlState->AlarmActive))
        {
            toggle->SetOnValueChanged([this](bool enabled) {
                DemoControlState next = *m_ControlState;
                next.AlarmActive = enabled;
                ApplyControlEdit("Toggle alarm_active", next);
            });
        }
    }

    auto trustRow = std::make_unique<UIElement>();
    trustRow->AddClass("dialogue-list-row");
    auto trustLabel = std::make_unique<Label>();
    trustLabel->AddClass("dialogue-list-label");
    trustLabel->SetText("trust = " + std::to_string(m_ControlState->Trust));
    trustRow->AddChild(std::move(trustLabel));
    trustRow->AddChild(MakeButton("-1", "Decrease trust variable", "secondary", [this] {
        DemoControlState next = *m_ControlState;
        next.Trust = std::max(0, next.Trust - 1);
        ApplyControlEdit("Decrease trust", next);
    }));
    trustRow->AddChild(MakeButton("+1", "Increase trust variable", "secondary", [this] {
        DemoControlState next = *m_ControlState;
        next.Trust = std::min(10, next.Trust + 1);
        ApplyControlEdit("Increase trust", next);
    }));
    body.AddChild(std::move(trustRow));

    if (UIElement* row = InspectorUI::AddRow(&body))
    {
        InspectorUI::AddLabel(row, "Seeded RNG Tie-Break", "Use seeded RNG instead of deterministic input order.");
        if (Toggle* toggle = InspectorUI::AddToggle(InspectorUI::AddFieldContainer(row), m_ControlState->SeededTieBreak))
        {
            toggle->SetOnValueChanged([this](bool enabled) {
                DemoControlState next = *m_ControlState;
                next.SeededTieBreak = enabled;
                ApplyControlEdit("Toggle Salient Tie-Break", next);
            });
        }
    }

    const auto& vars = m_Vm.GetVariables();
    std::vector<std::string> keys;
    keys.reserve(vars.size());
    for (const auto& [name, val] : vars)
        keys.push_back(name);
    std::sort(keys.begin(), keys.end());
    std::string dump = "Live VM vars: ";
    for (std::size_t i = 0; i < keys.size(); ++i)
    {
        if (i > 0)
            dump += ", ";
        const auto it = vars.find(keys[i]);
        dump += keys[i] + "=" + (it != vars.end() ? it->second.ToDisplayString() : "?");
    }
    AddHintLine(body, dump);
}

void DialogueCutscenesPanel::BuildSequencerSection(UIElement& fields)
{
    UIElement& body = AddSection(fields, "Cutscene Cue Sequencer");
    AddHintLine(body, "Step time forward, send message \"cue_go\" to ungate waiting cues, or skip to verify teardown.");

    auto actions = std::make_unique<UIElement>();
    actions->AddClass("dialogue-button-row");
    actions->AddChild(MakeButton("Step (+0.25s)", "Advance sequencer by 0.25 seconds", "primary", [this] {
        m_Sequencer.Step(0.25f);
        ScheduleRebuild();
    }));
    actions->AddChild(MakeButton("Post Message", "Post message \"cue_go\" to release gated cues", "secondary", [this] {
        m_Sequencer.PostMessage("cue_go");
        m_LastCueNotice = "Posted message \"cue_go\" (applies on next Step).";
        ScheduleRebuild();
    }));
    actions->AddChild(MakeButton("Skip Line", "Cancel all live cues via teardown callbacks", "secondary", [this] {
        m_Sequencer.SkipLine();
        ScheduleRebuild();
    }));
    actions->AddChild(MakeButton("Reset", "Reset sequencer and spawn demo line cues", "secondary", [this] {
        ResetCueDemo();
        ScheduleRebuild();
    }));
    body.AddChild(std::move(actions));

    const auto liveCues = m_Sequencer.GetLiveCues();
    if (liveCues.empty())
    {
        auto emptyRow = std::make_unique<UIElement>();
        emptyRow->AddClass("dialogue-list-row");
        auto status = std::make_unique<Label>();
        status->AddClass("dialogue-status-ok");
        status->SetText("No live cues (" +
                        std::string(CueLineEndReasonLabel(m_Sequencer.GetLastEndReason())) + ")");
        emptyRow->AddChild(std::move(status));
        body.AddChild(std::move(emptyRow));
    }
    else
    {
        for (const ActiveCueSnapshot& cue : liveCues)
        {
            auto row = std::make_unique<UIElement>();
            row->AddClass("dialogue-list-row");

            auto label = std::make_unique<Label>();
            label->AddClass("dialogue-list-label");
            std::string desc = "#" + std::to_string(cue.Handle.Value) + " " +
                cue.CueType + " (" + cue.Payload + ")";
            if (!cue.WaitForMessage.empty())
                desc += " [wait: " + cue.WaitForMessage + "]";
            label->SetText(desc);

            auto state = std::make_unique<Label>();
            state->AddClass(cue.State == CueState::Active ? "dialogue-status-ok" : "dialogue-status-warn");
            if (cue.State == CueState::Waiting)
                state->SetText("Waiting " + FormatFixed(cue.DelayRemainingSeconds, 2) + "s");
            else
                state->SetText("Active " + FormatFixed(cue.ElapsedActiveSeconds, 2) + "/" +
                               FormatFixed(cue.DurationSeconds, 2) + "s");

            row->AddChild(std::move(label));
            row->AddChild(std::move(state));
            body.AddChild(std::move(row));
        }
    }

    AddHintLine(body, m_LastCueNotice);
}

void DialogueCutscenesPanel::BuildSalientSection(UIElement& fields)
{
    UIElement& body = AddSection(fields, "Salient Content Selection");
    AddHintLine(body, "Picks least-viewed eligible line, breaking ties by highest complexity. Preview never records a view.");

    auto actions = std::make_unique<UIElement>();
    actions->AddClass("dialogue-button-row");
    actions->AddChild(MakeButton("Preview", "Peek best eligible candidate without recording a view", "secondary", [this] {
        m_LastSalientResult = m_Selector.Preview(m_Vm.GetVariables());
        ScheduleRebuild();
    }));
    actions->AddChild(MakeButton("Commit", "Select best eligible candidate and increment its view count", "primary", [this] {
        m_LastSalientResult = m_Selector.Commit(m_Vm.GetVariables());
        ScheduleRebuild();
    }));
    actions->AddChild(MakeButton("Reset Views", "Clear all salient view counts", "secondary", [this] {
        m_Selector.ResetViews();
        m_LastSalientResult = {};
        ScheduleRebuild();
    }));
    body.AddChild(std::move(actions));

    if (m_LastSalientResult.Found)
    {
        auto resultCard = std::make_unique<UIElement>();
        resultCard->AddClass("dialogue-stage-card");

        auto header = std::make_unique<Label>();
        header->AddClass("dialogue-speaker");
        header->SetText(std::string(m_LastSalientResult.WasCommitted ? "COMMITTED: " : "PREVIEW (no view logged): ") +
                        m_LastSalientResult.Label +
                        " | complexity=" + std::to_string(m_LastSalientResult.ComplexityScore) +
                        " | prior views=" + std::to_string(m_LastSalientResult.ViewCountBefore));

        auto text = std::make_unique<Label>();
        text->AddClass("dialogue-line-text");
        text->SetText(m_LastSalientResult.Text);

        resultCard->AddChild(std::move(header));
        resultCard->AddChild(std::move(text));
        body.AddChild(std::move(resultCard));
    }

    const auto statuses = m_Selector.InspectCandidates(m_Vm.GetVariables());
    for (const SalientCandidateStatus& status : statuses)
    {
        auto row = std::make_unique<UIElement>();
        row->AddClass("dialogue-list-row");

        auto label = std::make_unique<Label>();
        label->AddClass("dialogue-list-label");
        label->SetText(status.Label + " (c=" + std::to_string(status.ComplexityScore) +
                       ", views=" + std::to_string(status.ViewCount) + ")");

        auto badge = std::make_unique<Label>();
        badge->AddClass(status.Eligible ? "dialogue-status-ok" : "dialogue-status-muted");
        badge->SetText(status.Eligible ? "Eligible" : "Filtered");

        row->AddChild(std::move(label));
        row->AddChild(std::move(badge));
        body.AddChild(std::move(row));
    }
}

} // namespace GameEngine::DialogueAndCutscenes
