#include "LlmNpcsPanel.h"

#include "Inspectors/InspectorDragHelpers.h"
#include "Inspectors/InspectorUIHelpers.h"
#include "Types/FormatNumber.h"
#include "UI/Controls/Button.h"
#include "UI/Controls/Dropdown.h"
#include "UI/Controls/Label.h"
#include "UI/Controls/ScrollView.h"
#include "UI/Controls/TextField.h"
#include "UI/InspectorSection.h"
#include "UndoRedo/History/EditChangeKind.h"

#include <algorithm>
#include <cmath>
#include <cstring>
#include <functional>
#include <memory>
#include <string>
#include <type_traits>
#include <vector>

namespace GameEngine::LlmNpcs
{
namespace
{

static_assert(std::is_trivially_copyable_v<RetrievalWeights>,
              "RetrievalWeights snapshots rely on trivial byte-copying for undo/redo.");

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

void AddNoteLine(UIElement& parent, const std::string& text)
{
    auto label = std::make_unique<Label>();
    label->AddClass("llm-npc-note");
    label->SetText(text);
    parent.AddChild(std::move(label));
}

void AddActionButton(UIElement& parent,
                     const std::string& text,
                     const char* tooltip,
                     std::function<void()> onClick)
{
    auto button = std::make_unique<Button>();
    button->AddClass("small");
    button->AddClass("secondary");
    button->SetText(text);
    if (tooltip && tooltip[0] != '\0')
        button->SetTooltip(tooltip);
    button->SetOnClick([cb = std::move(onClick)](UIEvent&) {
        if (cb)
            cb();
    });
    parent.AddChild(std::move(button));
}

TextField* AddTextRow(UIElement& parent,
                      const std::string& labelText,
                      const std::string& initialValue,
                      const std::string& placeholder,
                      const char* tooltip,
                      std::function<void(const std::string&)> onChanged)
{
    UIElement* row = InspectorUI::AddRow(&parent);
    InspectorUI::AddLabel(row, labelText, tooltip);
    UIElement* fieldContainer = InspectorUI::AddFieldContainer(row);

    auto field = std::make_unique<TextField>();
    field->SetValue(initialValue);
    field->SetPlaceholder(placeholder);
    if (tooltip && tooltip[0] != '\0')
        field->SetTooltip(tooltip);
    field->SetOnValueChanged(std::move(onChanged));
    TextField* raw = field.get();
    fieldContainer->AddChild(std::move(field));
    return raw;
}

std::string FormatHourShort(double hourValue)
{
    const double wrapped = std::max(0.0, hourValue);
    const int totalMinutes = static_cast<int>(std::llround(wrapped * 60.0));
    const int minutesInDay = totalMinutes % (24 * 60);
    const int hour = minutesInDay / 60;
    const int minute = minutesInDay % 60;
    const std::string hh = hour < 10 ? ("0" + std::to_string(hour)) : std::to_string(hour);
    const std::string mm = minute < 10 ? ("0" + std::to_string(minute)) : std::to_string(minute);
    return hh + ":" + mm;
}

} // namespace

struct LlmNpcsPanel::WeightsSnapshotState
{
    std::weak_ptr<RetrievalWeights> Target;
    std::weak_ptr<bool> Alive;
    LlmNpcsPanel* Panel = nullptr;

    static bool Capture(const WeightsSnapshotState& state,
                        Editor::UndoRedoService::SnapshotTarget::Snapshot& outBytes)
    {
        const auto target = state.Target.lock();
        if (!target)
            return false;
        outBytes.resize(sizeof(RetrievalWeights));
        std::memcpy(outBytes.data(), target.get(), sizeof(RetrievalWeights));
        return true;
    }

    static bool Apply(const WeightsSnapshotState& state,
                      const Editor::UndoRedoService::SnapshotTarget::Snapshot& bytes)
    {
        const auto target = state.Target.lock();
        if (!target || bytes.size() != sizeof(RetrievalWeights))
            return false;
        std::memcpy(target.get(), bytes.data(), sizeof(RetrievalWeights));
        target->Sanitize();
        return true;
    }

    static void Notify(const WeightsSnapshotState& state, Editor::EditChangeKind kind)
    {
        if (!state.Alive.lock() || !state.Panel)
            return;
        if (kind == Editor::EditChangeKind::UndoRedo)
            state.Panel->ScheduleRebuild();
        else
            state.Panel->RefreshSummaryLabels();
    }
};

LlmNpcsPanel::LlmNpcsPanel()
    : AssetBoundDockPanel("LLM NPCs", kAssetSourceAlias, kLayoutAssetPath, kStyleAssetPath),
      m_Weights(std::make_shared<RetrievalWeights>()),
      m_Alive(std::make_shared<bool>(true))
{
    m_Weights->Sanitize();
    ResetScenario();
}

LlmNpcsPanel::~LlmNpcsPanel()
{
    if (m_ActiveEdit)
        m_ActiveEdit.Commit();
    if (m_Alive)
        *m_Alive = false;
}

void LlmNpcsPanel::ResetScenario()
{
    m_Simulation.SeedDefaultTownScenario();
    m_Sessions.Clear();
    const std::vector<std::string> ids = m_Simulation.GetAgentIds();
    if (!ids.empty())
        m_ActiveNpcId = ids.front();
    else
        m_ActiveNpcId.clear();
}

void LlmNpcsPanel::OnLayoutBound()
{
    MountScrollContent(FindById<ScrollView>("LlmNpcsScroll"_sid).Get(),
                       FindById<UIElement>("LlmNpcsFields"_sid).Get());

    if (auto* resetButton = FindById<Button>("LlmNpcsResetButton"_sid).Get())
    {
        resetButton->SetOnClick([this](UIEvent&) {
            ResetScenario();
            ScheduleRebuild();
        });
    }

    RebuildControls();
}

void LlmNpcsPanel::OnLayoutReconciled()
{
    OnLayoutBound();
}

void LlmNpcsPanel::ScheduleRebuild()
{
    PostSafeAction([alive = m_Alive, this] {
        if (alive && *alive)
            RebuildControls();
    });
}

void LlmNpcsPanel::BeginEdit(const std::string& label)
{
    if (!m_Undo || m_ActiveEdit)
        return;
    WeightsSnapshotState state{m_Weights, m_Alive, this};
    Editor::UndoRedoService::SnapshotTarget target(
        state,
        &WeightsSnapshotState::Capture,
        &WeightsSnapshotState::Apply,
        &WeightsSnapshotState::Notify);
    m_ActiveEdit = m_Undo->BeginInteractiveEdit(label, std::move(target));
}

void LlmNpcsPanel::CommitEdit()
{
    if (m_ActiveEdit)
        m_ActiveEdit.Commit();
}

NpcAgent* LlmNpcsPanel::GetActiveAgent()
{
    return m_Simulation.FindAgent(m_ActiveNpcId);
}

const NpcAgent* LlmNpcsPanel::GetActiveAgent() const
{
    return m_Simulation.FindAgent(m_ActiveNpcId);
}

NpcConversationSession& LlmNpcsPanel::GetActiveSession()
{
    return m_Sessions.GetOrInsert(m_ActiveNpcId);
}

void LlmNpcsPanel::RefreshSummaryLabels()
{
    if (auto* clockLabel = FindById<Label>("LlmNpcsClockLabel"_sid).Get())
    {
        clockLabel->SetText("Clock: " + m_Simulation.FormatClock() +
                            " | Backend: " + std::string(m_Backend.GetBackendName()));
    }

    const NpcAgent* agent = GetActiveAgent();
    if (!agent)
        return;

    if (auto* agentLabel = FindById<Label>("LlmNpcsAgentLabel"_sid).Get())
    {
        std::string text = "Active NPC: " + agent->Persona.Name + " (" + agent->Persona.Role +
                           ") | Emotion: " + agent->CurrentEmotion;
        if (const PlanBlock* active = agent->Planner.GetActiveBlock(m_Simulation.GetCurrentHour()))
            text += " | Now: " + active->Activity;
        agentLabel->SetText(text);
    }

    if (auto* statsLabel = FindById<Label>("LlmNpcsStatsLabel"_sid).Get())
    {
        std::size_t reflections = 0;
        for (const MemoryEntry& entry : agent->Memories.GetEntries())
        {
            if (entry.Kind == MemoryKind::Reflection)
                ++reflections;
        }
        statsLabel->SetText("Memories: " + std::to_string(agent->Memories.Size()) +
                            " | Reflections: " + std::to_string(reflections) +
                            " | Pending Reflection Load: " +
                            FormatFixed(agent->Memories.GetCumulativeImportanceSinceReflection(), 1));
    }
}

void LlmNpcsPanel::RebuildControls()
{
    auto* fields = FindById<UIElement>("LlmNpcsFields"_sid).Get();
    if (!fields)
        return;

    InspectorDrag::FinalizeAndClearLabelDragState();
    fields->RemoveAllChildren();

    BuildAgentAndActionsSection(*fields);
    BuildWeightsSection(*fields);
    BuildMemoriesSection(*fields);
    BuildScheduleSection(*fields);
    BuildTranscriptSection(*fields);
    RefreshSummaryLabels();
}

void LlmNpcsPanel::BuildAgentAndActionsSection(UIElement& fields)
{
    UIElement& body = AddSection(fields, "Agent & Simulation Controls");

    const std::vector<std::string> ids = m_Simulation.GetAgentIds();
    std::vector<Dropdown::Option> options;
    options.reserve(ids.size());
    int selectedIndex = 0;
    for (std::size_t i = 0; i < ids.size(); ++i)
    {
        const NpcAgent* candidate = m_Simulation.FindAgent(ids[i]);
        const std::string display = candidate ? (candidate->Persona.Name + " - " + candidate->Persona.Role) : ids[i];
        options.push_back({ids[i], display});
        if (ids[i] == m_ActiveNpcId)
            selectedIndex = static_cast<int>(i);
    }

    if (Dropdown* npcDropdown = InspectorUI::AddDropdownRow(
            &body, "Active NPC", options, selectedIndex, "Select which autonomous NPC to inspect and converse with."))
    {
        npcDropdown->SetOnValueChanged([this](const std::string& id) {
            m_ActiveNpcId = id;
            ScheduleRebuild();
        });
    }

    AddTextRow(body, "Query", m_RetrievalQuery, "Keywords for memory retrieval",
               "Query text used to score memory relevance.",
               [this](const std::string& value) {
                   m_RetrievalQuery = value;
                   ScheduleRebuild();
               });

    AddTextRow(body, "Message", m_CustomMessage, "Observation or greeting text",
               "Text appended by Add Observation or sent during conversation.",
               [this](const std::string& value) {
                   m_CustomMessage = value;
               });

    auto buttonRow = std::make_unique<UIElement>();
    buttonRow->AddClass("llm-npc-button-row");

    AddActionButton(*buttonRow, "Add Observation", "Record the message as a new observation (importance 7)", [this] {
        NpcAgent* agent = GetActiveAgent();
        if (!agent)
            return;
        const std::string text = m_CustomMessage.empty() ? std::string("Noticed fresh activity in the square.") : m_CustomMessage;
        agent->Memories.AddMemory(MemoryKind::Observation, text, m_Simulation.GetCurrentHour(), 7.0f, {}, {}, "editor");
        m_Simulation.AppendEvent({m_Simulation.GetCurrentHour(), "editor", agent->Persona.Id, "observation", text});
        ScheduleRebuild();
    });

    AddActionButton(*buttonRow, "Trigger Reflection", "Synthesize a higher-level reflection linked to recent memories", [this] {
        NpcAgent* agent = GetActiveAgent();
        if (!agent)
            return;
        ReflectionEngine engine;
        engine.ForceReflect(agent->Memories, m_Simulation.GetCurrentHour(), m_Backend, agent->Persona.Name);
        ScheduleRebuild();
    });

    AddActionButton(*buttonRow, "Send Greeting", "Run a budgeted conversation turn using the offline rule backend", [this] {
        NpcAgent* agent = GetActiveAgent();
        if (!agent)
            return;
        ConversationConfig cfg;
        cfg.Weights = *m_Weights;
        const std::string msg = m_CustomMessage.empty()
            ? ("Hello " + agent->Persona.Name + ", how is your day going?")
            : ("Hello " + agent->Persona.Name + "! " + m_CustomMessage);
        GetActiveSession().SendMessage(*agent, "Visitor", msg, m_Simulation.GetCurrentHour(), m_Backend, cfg);
        ScheduleRebuild();
    });

    AddActionButton(*buttonRow, "Advance 1h", "Advance the simulation clock by one hour and evaluate plans/reflections", [this] {
        m_Simulation.Step(1.0, m_Backend);
        ScheduleRebuild();
    });

    body.AddChild(std::move(buttonRow));
}

void LlmNpcsPanel::BuildWeightsSection(UIElement& fields)
{
    UIElement& body = AddSection(fields, "Retrieval Weights");
    AddNoteLine(body, "Total = alpha * recency + beta * importance + gamma * relevance.");

    auto addWeightSlider = [this, &body](const std::string& label,
                                         float current,
                                         float low,
                                         float high,
                                         float* memberPtr,
                                         const char* tooltip) {
        auto onPreview = [this, label, memberPtr](float value) {
            BeginEdit("LLM NPCs: " + label);
            if (m_ActiveEdit)
                m_ActiveEdit.Preview([memberPtr, value] { *memberPtr = value; });
            else
            {
                *memberPtr = value;
                RefreshSummaryLabels();
            }
        };
        auto onCommit = [this, memberPtr](float value) {
            if (m_ActiveEdit)
                m_ActiveEdit.Preview([memberPtr, value] { *memberPtr = value; });
            else
                *memberPtr = value;
            m_Weights->Sanitize();
            CommitEdit();
            ScheduleRebuild();
        };
        auto row = InspectorDrag::AddFloatSliderRow(&body, label, current, low, high, onPreview, onCommit, tooltip);
        InspectorDrag::SetupLabelDragSlider(row.Label, row.Slider, nullptr, nullptr, current);
    };

    addWeightSlider("Recency", m_Weights->Recency, 0.0f, 3.0f,
                    &m_Weights->Recency, "Weight applied to exponential recency decay.");
    addWeightSlider("Importance", m_Weights->Importance, 0.0f, 3.0f,
                    &m_Weights->Importance, "Weight applied to normalized importance (1..10).");
    addWeightSlider("Relevance", m_Weights->Relevance, 0.0f, 3.0f,
                    &m_Weights->Relevance, "Weight applied to TF-IDF / embedding cosine similarity.");
    addWeightSlider("Decay Rate", m_Weights->RecencyDecayRate, 0.0f, 1.0f,
                    &m_Weights->RecencyDecayRate, "Hourly exponential decay coefficient.");
}

void LlmNpcsPanel::BuildMemoriesSection(UIElement& fields)
{
    UIElement& body = AddSection(fields, "Top-K Retrieved Memories");
    const NpcAgent* agent = GetActiveAgent();
    if (!agent)
    {
        AddNoteLine(body, "No active NPC selected.");
        return;
    }

    const std::vector<ScoredMemory> ranked =
        agent->Memories.ScoreAll(m_RetrievalQuery, m_Simulation.GetCurrentHour(), *m_Weights);
    const std::size_t showCount = std::min<std::size_t>(ranked.size(), 6);
    if (showCount == 0)
    {
        AddNoteLine(body, "Memory stream is empty.");
        return;
    }

    for (std::size_t i = 0; i < showCount; ++i)
    {
        const ScoredMemory& item = ranked[i];
        auto card = std::make_unique<UIElement>();
        card->AddClass(item.Entry.Kind == MemoryKind::Reflection ? "llm-npc-list-card-active" : "llm-npc-list-card");

        auto title = std::make_unique<Label>();
        title->AddClass("llm-npc-item-title");
        title->SetText("#" + std::to_string(item.Entry.Id) + " [" +
                       std::string(MemoryKindLabel(item.Entry.Kind)) + "] " +
                       item.Entry.Description);
        card->AddChild(std::move(title));

        std::string metaText =
            "Score: " + FormatFixed(item.TotalScore, 2) +
            "  (R " + FormatFixed(item.RecencyScore, 2) +
            " | I " + FormatFixed(item.ImportanceScore, 2) +
            " | Rel " + FormatFixed(item.RelevanceScore, 2) + ")";
        if (!item.Entry.ParentIds.empty())
        {
            metaText += " | Parents: ";
            for (std::size_t p = 0; p < item.Entry.ParentIds.size(); ++p)
            {
                if (p > 0)
                    metaText += ",";
                metaText += "#" + std::to_string(item.Entry.ParentIds[p]);
            }
        }
        auto meta = std::make_unique<Label>();
        meta->AddClass(item.Entry.Kind == MemoryKind::Reflection ? "llm-npc-item-accent" : "llm-npc-item-meta");
        meta->SetText(metaText);
        card->AddChild(std::move(meta));

        body.AddChild(std::move(card));
    }
}

void LlmNpcsPanel::BuildScheduleSection(UIElement& fields)
{
    UIElement& body = AddSection(fields, "Daily Schedule");
    const NpcAgent* agent = GetActiveAgent();
    if (!agent)
        return;

    const double nowHour = m_Simulation.GetCurrentHour();
    const PlanBlock* active = agent->Planner.GetActiveBlock(nowHour);
    const std::vector<PlanBlock>& schedule = agent->Planner.GetSchedule();
    if (schedule.empty())
    {
        AddNoteLine(body, "No scheduled blocks.");
        return;
    }

    for (const PlanBlock& block : schedule)
    {
        const bool isActive = active == &block;
        auto card = std::make_unique<UIElement>();
        card->AddClass(isActive ? "llm-npc-list-card-active" : "llm-npc-list-card");

        auto title = std::make_unique<Label>();
        title->AddClass("llm-npc-item-title");
        title->SetText(FormatHourShort(block.StartHour) + " - " +
                       FormatHourShort(block.StartHour + block.DurationHours) +
                       "  " + block.Activity);
        card->AddChild(std::move(title));

        std::string status = "Upcoming";
        const char* statusClass = "llm-npc-item-meta";
        if (block.Interrupted)
        {
            status = "Interrupted";
            statusClass = "llm-npc-item-warn";
        }
        else if (block.Completed)
        {
            status = "Completed";
            statusClass = "llm-npc-item-meta";
        }
        else if (isActive)
        {
            status = "Active";
            statusClass = "llm-npc-item-accent";
        }

        auto meta = std::make_unique<Label>();
        meta->AddClass(statusClass);
        meta->SetText("Location: " + block.Location + " | Priority: " +
                      std::to_string(block.Priority) + " | " + status);
        card->AddChild(std::move(meta));

        body.AddChild(std::move(card));
    }
}

void LlmNpcsPanel::BuildTranscriptSection(UIElement& fields)
{
    UIElement& body = AddSection(fields, "Conversation Transcript");
    const std::vector<DialogueTurn>& transcript = GetActiveSession().GetTranscript();
    if (transcript.empty())
    {
        AddNoteLine(body, "No dialogue yet. Click Send Greeting to run an offline conversation turn.");
        return;
    }

    for (const DialogueTurn& turn : transcript)
    {
        auto card = std::make_unique<UIElement>();
        card->AddClass("llm-npc-list-card");

        auto header = std::make_unique<Label>();
        header->AddClass("llm-npc-item-meta");
        std::string meta = turn.Speaker + " (" + FormatHourShort(turn.TimestampHours) + ")";
        if (!turn.Emotion.empty() && turn.Emotion != "neutral")
            meta += " [" + turn.Emotion + "]";
        if (!turn.Action.empty())
            meta += " *" + turn.Action + "*";
        header->SetText(meta);
        card->AddChild(std::move(header));

        auto text = std::make_unique<Label>();
        text->AddClass("llm-npc-item-title");
        text->SetText(turn.Text);
        card->AddChild(std::move(text));

        body.AddChild(std::move(card));
    }
}

} // namespace GameEngine::LlmNpcs
