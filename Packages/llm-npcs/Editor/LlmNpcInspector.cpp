#include "LlmNpcInspector.h"

#include "ECS/ECSTemplates.h"
#include "ECS/World.h"
#include "EditorChangeNotifications.h"
#include "InspectorRegistry.h"
#include "Inspectors/InspectorDragHelpers.h"
#include "Inspectors/InspectorUIHelpers.h"
#include "LlmNpc.h"
#include "LlmNpcComponent.h"
#include "Types/FormatNumber.h"
#include "UI/Controls/Foldout.h"
#include "UI/Controls/IntField.h"
#include "UI/Controls/TextField.h"
#include "UndoRedo/UndoRedoService.h"

#include <algorithm>
#include <cstring>
#include <functional>
#include <map>
#include <memory>
#include <string>
#include <string_view>
#include <vector>

namespace GameEngine::LlmNpcs
{
namespace
{

using Comp = Components::LlmNpc;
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

    const std::string fullKey = "LlmNpc/" + std::string(key);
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

struct CompEditTarget
{
    ECS::World* World = nullptr;
    ECS::EntityHandle Entity{};
    Editor::EditorChangeNotifications* Notifications = nullptr;

    bool Write(const Comp& value) const
    {
        if (!World || !Entity.IsValid() || !World->IsValid(Entity))
            return false;
        auto* dst = World->GetComponentForWrite<Comp>(Entity);
        if (!dst)
            return false;
        std::memcpy(dst, &value, sizeof(Comp));
        return true;
    }

    static bool Capture(const CompEditTarget& target, Snapshot& bytes)
    {
        if (!target.World || !target.Entity.IsValid() || !target.World->IsValid(target.Entity))
            return false;
        const auto* src = target.World->GetComponent<Comp>(target.Entity);
        if (!src)
            return false;
        bytes.resize(sizeof(Comp));
        std::memcpy(bytes.data(), src, sizeof(Comp));
        return true;
    }

    static bool Restore(const CompEditTarget& target, const Snapshot& bytes)
    {
        if (bytes.size() != sizeof(Comp))
            return false;
        Comp value{};
        std::memcpy(&value, bytes.data(), sizeof(Comp));
        return target.Write(value);
    }

    static void Notify(const CompEditTarget& target, Editor::EditChangeKind kind)
    {
        if (target.Notifications)
            target.Notifications->NotifyComponentChange<Comp>(target.World, target.Entity, kind);
    }
};

CompEditTarget MakeTarget(const InspectorContext& ctx)
{
    ECS::World* world = ctx.GetWorld ? ctx.GetWorld() : ctx.World;
    return CompEditTarget{world, ctx.Entity, ctx.ChangeNotifications};
}

void ExecuteDiscreteEdit(const InspectorContext& ctx,
                         const std::string& label,
                         const std::function<void(Comp&)>& mutate,
                         bool refreshInspector = false)
{
    const CompEditTarget target = MakeTarget(ctx);
    Snapshot before;
    if (!CompEditTarget::Capture(target, before))
        return;
    Comp next{};
    std::memcpy(&next, before.data(), sizeof(Comp));
    mutate(next);
    Snapshot after(sizeof(Comp));
    std::memcpy(after.data(), &next, sizeof(Comp));
    if (before == after)
        return;

    if (ctx.Undo)
    {
        ctx.Undo->Execute(std::make_unique<Editor::HistorySnapshotCommand>(
            label,
            History::SnapshotTarget(target, &CompEditTarget::Capture, &CompEditTarget::Restore, &CompEditTarget::Notify),
            std::move(before),
            std::move(after)));
    }
    else
    {
        if (target.Write(next))
            CompEditTarget::Notify(target, Editor::EditChangeKind::Commit);
    }

    if (refreshInspector && ctx.RequestInspectorRefresh)
        ctx.RequestInspectorRefresh();
}

void AddInteractiveSlider(UIElement* parent,
                          const InspectorContext& ctx,
                          const std::string& label,
                          float initial,
                          float minVal,
                          float maxVal,
                          const std::function<void(Comp&, float)>& setter,
                          const char* tooltip,
                          const char* unit = nullptr)
{
    auto edit = std::make_shared<History::InteractiveEdit>();
    auto apply = [ctx, edit, label, setter](float value, bool commit) {
        const CompEditTarget target = MakeTarget(ctx);
        if (!target.World || !target.Entity.IsValid() || !target.World->IsValid(target.Entity))
            return;
        const auto* current = target.World->GetComponent<Comp>(target.Entity);
        if (!current)
            return;
        Comp updated{};
        std::memcpy(&updated, current, sizeof(Comp));
        setter(updated, value);

        if (!ctx.Undo)
        {
            if (target.Write(updated))
                CompEditTarget::Notify(target, commit ? Editor::EditChangeKind::Commit : Editor::EditChangeKind::Preview);
            return;
        }
        if (!*edit)
        {
            *edit = ctx.Undo->BeginInteractiveEdit(
                "Edit " + label,
                History::SnapshotTarget(target, &CompEditTarget::Capture, &CompEditTarget::Restore, &CompEditTarget::Notify));
        }
        if (!*edit)
            return;
        if (commit)
        {
            target.Write(updated);
            edit->Commit();
        }
        else
        {
            edit->Preview([target, updated] { target.Write(updated); });
        }
    };

    auto row = InspectorDrag::AddFloatSliderRow(
        parent, label, initial, minVal, maxVal,
        [apply](float v) { apply(v, false); },
        [apply](float v) { apply(v, true); },
        tooltip, unit);
    InspectorDrag::SetupLabelDragSlider(row.Label, row.Slider, nullptr, nullptr, initial);
}

void AddPersonaTextRow(UIElement* parent,
                       const InspectorContext& ctx,
                       const std::string& label,
                       const char* initial,
                       std::size_t maxLen,
                       const std::function<void(Comp&, const std::string&)>& setter,
                       const char* tooltip,
                       bool refresh = false)
{
    if (TextField* field = InspectorUI::AddTextRow(
            parent, label, std::string(ReadFixedString(initial, maxLen)), tooltip))
    {
        field->SetOnValueChanged([ctx, label, setter, refresh](const std::string& val) {
            ExecuteDiscreteEdit(ctx, "Edit " + label, [setter, val](Comp& c) { setter(c, val); }, refresh);
        });
    }
}

void AddPreviewFoldout(UIElement* parent, const Comp& comp)
{
    Foldout* section = AddSection(parent, "preview", "Retrieval & Prompt Budget Preview", true);
    if (!section)
        return;
    UIElement* body = section->GetContentContainer();
    if (!body)
        return;

    RetrievalWeights weights;
    weights.Recency = comp.RecencyWeight;
    weights.Importance = comp.ImportanceWeight;
    weights.Relevance = comp.RelevanceWeight;
    weights.RecencyDecayRate = comp.RecencyDecayRate;
    weights.Sanitize();

    NpcAgent agent;
    agent.Persona.Id = std::string(ReadFixedString(comp.NpcId, sizeof(comp.NpcId)));
    agent.Persona.Name = std::string(ReadFixedString(comp.Name, sizeof(comp.Name)));
    agent.Persona.Role = std::string(ReadFixedString(comp.Role, sizeof(comp.Role)));
    agent.Persona.Traits = std::string(ReadFixedString(comp.Traits, sizeof(comp.Traits)));
    agent.Persona.HomeLocation = std::string(ReadFixedString(comp.HomeLocation, sizeof(comp.HomeLocation)));
    agent.CurrentEmotion = std::string(ReadFixedString(comp.InitialEmotion, sizeof(comp.InitialEmotion)));

    const double nowHour = static_cast<double>(std::clamp(comp.DayStartHour, 0.0f, 24.0f));
    agent.Memories.AddMemory(MemoryKind::Observation, "Fresh chamomile arrived from the hillside greenhouse.", nowHour - 1.5, 6.0f, {}, {}, "supply");
    agent.Memories.AddMemory(MemoryKind::Observation, "Requested willow tonic after repairing the tower clock.", nowHour - 0.8, 7.0f, {}, {}, "clock");
    agent.Memories.AddMemory(MemoryKind::Observation, "A coastal fog warning was posted on the harbor notice board.", nowHour - 0.4, 5.0f, {}, {}, "weather");

    if (comp.AutoGenerateDailyPlan)
    {
        LocalRuleLlmBackend backend;
        agent.Planner.GenerateDefaultDailyPlan(agent.Persona.Name, agent.Persona.Role, std::max(0.0, nowHour - 1.0), backend);
    }

    const std::string query(ReadFixedString(comp.DefaultQuery, sizeof(comp.DefaultQuery)));
    const std::vector<ScoredMemory> ranked = agent.Memories.ScoreAll(query, nowHour, weights);

    ConversationConfig cfg;
    cfg.MaxPromptTokens = static_cast<std::size_t>(std::clamp(comp.MaxPromptTokens, 64, 8192));
    cfg.RetrievalTopK = static_cast<std::size_t>(std::clamp(comp.RetrievalTopK, 1, 32));
    cfg.MaxRecentTurns = static_cast<std::size_t>(std::clamp(comp.MaxRecentTurns, 0, 32));
    cfg.ObservationImportance = comp.ObservationImportance;
    cfg.Weights = weights;

    NpcConversationSession session;
    const std::string prompt = session.BuildPrompt(agent, "Visitor", "Any updates near the harbor?", nowHour, cfg);
    const std::size_t tokenCount = EstimateTokenCount(prompt);

    InspectorUI::AddReadoutRow(
        body, "Sample Prompt", nullptr,
        std::to_string(tokenCount) + " / " + std::to_string(cfg.MaxPromptTokens) + " tokens",
        "Estimated prompt token usage against MaxPromptTokens budget.");

    if (!ranked.empty())
    {
        const ScoredMemory& top = ranked.front();
        InspectorUI::AddReadoutRow(
            body, "Top Memory", nullptr,
            "Score " + FormatFixed(top.TotalScore, 2) + " (R " + FormatFixed(top.RecencyScore, 2) +
                " | I " + FormatFixed(top.ImportanceScore, 2) +
                " | Rel " + FormatFixed(top.RelevanceScore, 2) + ")",
            top.Entry.Description.c_str());
    }

    if (const PlanBlock* active = agent.Planner.GetActiveBlock(nowHour))
    {
        InspectorUI::AddReadoutRow(
            body, "Active Plan", nullptr,
            active->Activity + " @ " + active->Location,
            "First active block generated for the configured day start hour.");
    }
    else
    {
        InspectorUI::AddReadoutRow(
            body, "Active Plan", nullptr,
            comp.AutoGenerateDailyPlan ? "No block at start hour" : "Disabled",
            "Toggle Auto-Generate Daily Plan to populate schedule blocks.");
    }
}

} // namespace

void BuildLlmNpcInspector(const InspectorContext& ctx)
{
    ECS::World* world = ctx.GetWorld ? ctx.GetWorld() : ctx.World;
    if (!ctx.Parent || !world || !ctx.Entity.IsValid() || !world->IsValid(ctx.Entity))
        return;
    const auto* comp = world->GetComponent<Comp>(ctx.Entity);
    if (!comp)
        return;

    const Comp snapshot = *comp;

    // Persona section
    if (Foldout* persona = AddSection(ctx.Parent, "persona", "Persona", true))
    {
        UIElement* body = persona->GetContentContainer();
        AddPersonaTextRow(body, ctx, "NPC ID", snapshot.NpcId, sizeof(snapshot.NpcId),
                          [](Comp& c, const std::string& v) { CopyFixedString(c.NpcId, v); },
                          "Stable unique identifier for this NPC agent.");
        AddPersonaTextRow(body, ctx, "Name", snapshot.Name, sizeof(snapshot.Name),
                          [](Comp& c, const std::string& v) { CopyFixedString(c.Name, v); },
                          "Display name used in prompts and dialogue turns.", true);
        AddPersonaTextRow(body, ctx, "Role", snapshot.Role, sizeof(snapshot.Role),
                          [](Comp& c, const std::string& v) { CopyFixedString(c.Role, v); },
                          "Occupation or role shaping default plans and replies.", true);
        AddPersonaTextRow(body, ctx, "Traits", snapshot.Traits, sizeof(snapshot.Traits),
                          [](Comp& c, const std::string& v) { CopyFixedString(c.Traits, v); },
                          "Comma-separated personality descriptors.");
        AddPersonaTextRow(body, ctx, "Home Location", snapshot.HomeLocation, sizeof(snapshot.HomeLocation),
                          [](Comp& c, const std::string& v) { CopyFixedString(c.HomeLocation, v); },
                          "Primary home or workspace location.");
        AddPersonaTextRow(body, ctx, "Initial Emotion", snapshot.InitialEmotion, sizeof(snapshot.InitialEmotion),
                          [](Comp& c, const std::string& v) { CopyFixedString(c.InitialEmotion, v); },
                          "Initial emotional state label.");
        AddPersonaTextRow(body, ctx, "Default Query", snapshot.DefaultQuery, sizeof(snapshot.DefaultQuery),
                          [](Comp& c, const std::string& v) { CopyFixedString(c.DefaultQuery, v); },
                          "Keywords used to score memory relevance in preview.", true);
    }

    // Retrieval weights section
    if (Foldout* weights = AddSection(ctx.Parent, "weights", "Retrieval Weights", true))
    {
        UIElement* body = weights->GetContentContainer();
        AddInteractiveSlider(body, ctx, "Recency", snapshot.RecencyWeight, 0.0f, 3.0f,
                             [](Comp& c, float v) { c.RecencyWeight = std::max(0.0f, v); },
                             "Weight applied to exponential recency decay.");
        AddInteractiveSlider(body, ctx, "Importance", snapshot.ImportanceWeight, 0.0f, 3.0f,
                             [](Comp& c, float v) { c.ImportanceWeight = std::max(0.0f, v); },
                             "Weight applied to normalized importance (1..10).");
        AddInteractiveSlider(body, ctx, "Relevance", snapshot.RelevanceWeight, 0.0f, 3.0f,
                             [](Comp& c, float v) { c.RelevanceWeight = std::max(0.0f, v); },
                             "Weight applied to token/embedding cosine similarity.");
        AddInteractiveSlider(body, ctx, "Decay Rate", snapshot.RecencyDecayRate, 0.0f, 1.0f,
                             [](Comp& c, float v) { c.RecencyDecayRate = std::max(0.0f, v); },
                             "Hourly exponential decay coefficient.");
    }

    // Reflection & schedule section
    if (Foldout* reflection = AddSection(ctx.Parent, "reflection", "Reflection & Schedule", false))
    {
        UIElement* body = reflection->GetContentContainer();
        AddInteractiveSlider(body, ctx, "Reflection Threshold", snapshot.ReflectionThreshold, 1.0f, 100.0f,
                             [](Comp& c, float v) { c.ReflectionThreshold = std::max(1.0f, v); },
                             "Cumulative importance needed to synthesize a reflection.");
        InspectorDrag::AddIntRowWithDrag(
            body, "Recent Window Count", snapshot.ReflectionWindowCount,
            [](int) {},
            [ctx](int v) {
                const int clamped = std::clamp(v, 1, 64);
                ExecuteDiscreteEdit(ctx, "Change Reflection Window",
                                    [clamped](Comp& c) { c.ReflectionWindowCount = clamped; });
            },
            8, "Number of recent memories inspected during reflection synthesis.");
        AddInteractiveSlider(body, ctx, "Reflection Importance", snapshot.ReflectionImportance, 1.0f, 10.0f,
                             [](Comp& c, float v) { c.ReflectionImportance = std::clamp(v, 1.0f, 10.0f); },
                             "Importance assigned to newly synthesized reflections.");
        InspectorDrag::AddIntRowWithDrag(
            body, "Max Insights", snapshot.MaxSynthesizedInsights,
            [](int) {},
            [ctx](int v) {
                const int clamped = std::clamp(v, 1, 8);
                ExecuteDiscreteEdit(ctx, "Change Max Insights",
                                    [clamped](Comp& c) { c.MaxSynthesizedInsights = clamped; });
            },
            2, "Maximum reflections synthesized per trigger.");
        AddInteractiveSlider(body, ctx, "Day Start Hour", snapshot.DayStartHour, 0.0f, 24.0f,
                             [](Comp& c, float v) { c.DayStartHour = std::clamp(v, 0.0f, 24.0f); },
                             "Starting hour of the daily plan.", "h");
        InspectorDrag::AddToggleRow(
            body, "Auto-Generate Daily Plan", snapshot.AutoGenerateDailyPlan,
            [ctx](const bool& v) {
                ExecuteDiscreteEdit(ctx, "Toggle Auto-Generate Daily Plan",
                                    [v](Comp& c) { c.AutoGenerateDailyPlan = v; }, true);
            },
            "Generate a default daily schedule from the NPC's persona role.");
    }

    // Conversation budget section
    if (Foldout* conv = AddSection(ctx.Parent, "conversation", "Conversation Budget", false))
    {
        UIElement* body = conv->GetContentContainer();
        InspectorDrag::AddIntRowWithDrag(
            body, "Max Prompt Tokens", snapshot.MaxPromptTokens,
            [](int) {},
            [ctx](int v) {
                const int clamped = std::clamp(v, 64, 8192);
                ExecuteDiscreteEdit(ctx, "Change Max Prompt Tokens",
                                    [clamped](Comp& c) { c.MaxPromptTokens = clamped; }, true);
            },
            320, "Token cap enforced when assembling prompts.");
        InspectorDrag::AddIntRowWithDrag(
            body, "Retrieval Top-K", snapshot.RetrievalTopK,
            [](int) {},
            [ctx](int v) {
                const int clamped = std::clamp(v, 1, 32);
                ExecuteDiscreteEdit(ctx, "Change Retrieval Top-K",
                                    [clamped](Comp& c) { c.RetrievalTopK = clamped; }, true);
            },
            4, "Maximum retrieved memories included in a prompt.");
        InspectorDrag::AddIntRowWithDrag(
            body, "Max Recent Turns", snapshot.MaxRecentTurns,
            [](int) {},
            [ctx](int v) {
                const int clamped = std::clamp(v, 0, 32);
                ExecuteDiscreteEdit(ctx, "Change Max Recent Turns",
                                    [clamped](Comp& c) { c.MaxRecentTurns = clamped; }, true);
            },
            6, "Maximum recent dialogue turns retained in prompt context.");
        AddInteractiveSlider(body, ctx, "Observation Importance", snapshot.ObservationImportance, 1.0f, 10.0f,
                             [](Comp& c, float v) { c.ObservationImportance = std::clamp(v, 1.0f, 10.0f); },
                             "Default importance score recorded for dialogue observations.");
    }

    AddPreviewFoldout(ctx.Parent, snapshot);

    InspectorUI::AddActionButton(
        ctx.Parent, "llm-npcs-reset-row", "Reset Defaults",
        [ctx]() {
            ExecuteDiscreteEdit(ctx, "Reset LLM NPC Defaults",
                                [](Comp& c) { c = Comp{}; }, true);
        },
        "Restore default persona, retrieval weights, reflection thresholds, and prompt budgets.");
}

} // namespace GameEngine::LlmNpcs
