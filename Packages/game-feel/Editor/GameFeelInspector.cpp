#include "GameFeelInspector.h"

#include "ECS/ECSTemplates.h"
#include "ECS/World.h"
#include "EditorChangeNotifications.h"
#include "GameFeel.h"
#include "GameFeelComponent.h"
#include "InspectorRegistry.h"
#include "Inspectors/InspectorDragHelpers.h"
#include "Inspectors/InspectorUIHelpers.h"
#include "Types/FormatNumber.h"
#include "UI/Controls/Dropdown.h"
#include "UI/Controls/Foldout.h"
#include "UndoRedo/UndoRedoService.h"

#include <cstring>
#include <functional>
#include <map>
#include <memory>
#include <string>
#include <string_view>
#include <vector>

namespace GameEngine::GameFeel
{
namespace
{

using Comp = Components::GameFeel;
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

    const std::string fullKey = "GameFeel/" + std::string(key);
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
        GameFeelSettings sanitized = ToSettings(updated);
        sanitized.Sanitize();
        ApplySettings(updated, sanitized);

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

void AddPreviewFoldout(UIElement* parent, const Comp& comp)
{
    Foldout* section = AddSection(parent, "preview", "Impact Response Preview", true);
    if (!section)
        return;
    UIElement* body = section->GetContentContainer();
    if (!body)
        return;

    const GameFeelSettings settings = ToSettings(comp);
    const float critDamp = ComputeCriticalDamping(settings.SpringStiffness);
    const float dampRatio = (critDamp > 0.0f) ? (settings.SpringDamping / critDamp) : 0.0f;

    ImpactJuiceController previewController(settings);
    previewController.TriggerHeavyCrit();
    const GameFeelOutput out = previewController.Tick(1.0f / 60.0f);

    InspectorUI::AddReadoutRow(
        body, "Spring Damping Ratio", nullptr,
        FormatFixedPlaces(static_cast<double>(dampRatio), 2) +
            " (crit " + FormatFixedPlaces(static_cast<double>(critDamp), 1) + ")",
        "1.0 = critically damped; < 1.0 overshoots for bouncy squash-and-stretch.");
    InspectorUI::AddReadoutRow(
        body, "Heavy Crit Hitstop", nullptr,
        FormatFixedPlaces(static_cast<double>(out.HitstopRemainingSeconds * 1000.0f), 1) +
            " ms · dt scale " + FormatFixedPlaces(static_cast<double>(out.TimeScale), 2),
        "Simulated remaining hitstop and time scale one 60 Hz frame after a heavy crit.");
    InspectorUI::AddReadoutRow(
        body, "Peak Flash / Shake", nullptr,
        FormatFixedPlaces(static_cast<double>(out.FlashIntensity * 100.0f), 1) +
            "% · intensity " + FormatFixedPlaces(static_cast<double>(out.ShakeIntensity), 2),
        "Flash envelope and trauma-squared shake intensity one 60 Hz frame after a heavy crit.");
    InspectorUI::AddReadoutRow(
        body, "Squash Scale / Vol", nullptr,
        "(" + FormatFixedPlaces(static_cast<double>(out.VisualScale.x), 2) + ", " +
            FormatFixedPlaces(static_cast<double>(out.VisualScale.y), 2) + ", " +
            FormatFixedPlaces(static_cast<double>(out.VisualScale.z), 2) + ") · vol " +
            FormatFixedPlaces(static_cast<double>(out.VisualVolume), 3),
        "Volume-preserving visual scale one 60 Hz frame after a heavy crit.");
}

} // namespace

void BuildGameFeelInspector(const InspectorContext& ctx)
{
    ECS::World* world = ctx.GetWorld ? ctx.GetWorld() : ctx.World;
    if (!ctx.Parent || !world || !ctx.Entity.IsValid() || !world->IsValid(ctx.Entity))
        return;
    const auto* comp = world->GetComponent<Comp>(ctx.Entity);
    if (!comp)
        return;

    const Comp snapshot = *comp;

    // Preset section
    if (Foldout* presetSection = AddSection(ctx.Parent, "preset", "Preset Profile", true))
    {
        UIElement* body = presetSection->GetContentContainer();
        const std::vector<Dropdown::Option> presetOptions = {
            {"0", std::string(PresetLabel(GameFeelPreset::CrispAction))},
            {"1", std::string(PresetLabel(GameFeelPreset::HeavyBrawler))},
            {"2", std::string(PresetLabel(GameFeelPreset::SnappyPlatformer))},
        };
        if (Dropdown* dd = InspectorUI::AddDropdownRow(
                body, "Preset", presetOptions, static_cast<int>(snapshot.Preset),
                "Apply a curated tuning baseline to hitstop, grace windows, spring feel, and shake."))
        {
            dd->SetOnValueChanged([ctx](const std::string& value) {
                GameFeelPreset preset = GameFeelPreset::CrispAction;
                if (value == "1")
                    preset = GameFeelPreset::HeavyBrawler;
                else if (value == "2")
                    preset = GameFeelPreset::SnappyPlatformer;
                const GameFeelSettings nextSettings = MakePresetSettings(preset);
                ExecuteDiscreteEdit(ctx, "Change Game Feel Preset",
                                    [nextSettings](Comp& c) { ApplySettings(c, nextSettings); }, true);
            });
        }
    }

    // Timing & grace windows
    if (Foldout* timing = AddSection(ctx.Parent, "timing", "Timing & Grace Windows", true))
    {
        UIElement* body = timing->GetContentContainer();
        AddInteractiveSlider(body, ctx, "Hitstop", snapshot.HitstopMs, 0.0f, 300.0f,
                             [](Comp& c, float v) { c.HitstopMs = v; },
                             "Freeze-frame duration on a unit-strength impact.", "ms");
        AddInteractiveSlider(body, ctx, "Hitstop Recovery", snapshot.HitstopRecoveryMs, 0.0f, 300.0f,
                             [](Comp& c, float v) { c.HitstopRecoveryMs = v; },
                             "Smooth ramp duration returning from freeze scale back to 1.0.", "ms");
        AddInteractiveSlider(body, ctx, "Hitstop Time Scale", snapshot.HitstopTimeScale, 0.0f, 1.0f,
                             [](Comp& c, float v) { c.HitstopTimeScale = v; },
                             "Simulation time scale while hitstop is frozen.");
        const std::vector<Dropdown::Option> policyOptions = {
            {"0", std::string(HitstopStackPolicyLabel(HitstopStackPolicy::Extend))},
            {"1", std::string(HitstopStackPolicyLabel(HitstopStackPolicy::Max))},
            {"2", std::string(HitstopStackPolicyLabel(HitstopStackPolicy::Replace))},
        };
        if (Dropdown* dd = InspectorUI::AddDropdownRow(
                body, "Stack Policy", policyOptions, static_cast<int>(snapshot.HitstopPolicy),
                "Controls how overlapping hitstop triggers combine."))
        {
            dd->SetOnValueChanged([ctx](const std::string& value) {
                HitstopStackPolicy policy = HitstopStackPolicy::Max;
                if (value == "0")
                    policy = HitstopStackPolicy::Extend;
                else if (value == "2")
                    policy = HitstopStackPolicy::Replace;
                ExecuteDiscreteEdit(ctx, "Change Hitstop Stack Policy",
                                    [policy](Comp& c) { c.HitstopPolicy = policy; });
            });
        }
        AddInteractiveSlider(body, ctx, "Coyote Window", snapshot.CoyoteMs, 0.0f, 300.0f,
                             [](Comp& c, float v) { c.CoyoteMs = v; },
                             "Grace duration allowing jump execution after leaving a ledge.", "ms");
        AddInteractiveSlider(body, ctx, "Input Buffer", snapshot.BufferMs, 0.0f, 300.0f,
                             [](Comp& c, float v) { c.BufferMs = v; },
                             "Window during which early action presses remain queued.", "ms");
    }

    // Squash & stretch spring
    if (Foldout* spring = AddSection(ctx.Parent, "spring", "Squash & Stretch Spring", true))
    {
        UIElement* body = spring->GetContentContainer();
        AddInteractiveSlider(body, ctx, "Spring Stiffness", snapshot.SpringStiffness, 40.0f, 800.0f,
                             [](Comp& c, float v) { c.SpringStiffness = v; },
                             "Restoring spring stiffness returning visual scale toward rest.");
        AddInteractiveSlider(body, ctx, "Spring Damping", snapshot.SpringDamping, 2.0f, 80.0f,
                             [](Comp& c, float v) { c.SpringDamping = v; },
                             "Viscous damping coefficient controlling overshoot and settle time.");
        AddInteractiveSlider(body, ctx, "Min Scale", snapshot.MinScale, 0.25f, 0.95f,
                             [](Comp& c, float v) { c.MinScale = v; },
                             "Lower clamp on vertical squash factor (volume-preserving).");
        AddInteractiveSlider(body, ctx, "Max Scale", snapshot.MaxScale, 1.05f, 4.0f,
                             [](Comp& c, float v) { c.MaxScale = v; },
                             "Upper clamp on vertical stretch factor (volume-preserving).");
    }

    // Impact shake, recoil & flash
    if (Foldout* feedback = AddSection(ctx.Parent, "feedback", "Impact Shake, Recoil & Flash", false))
    {
        UIElement* body = feedback->GetContentContainer();
        AddInteractiveSlider(body, ctx, "Shake Trauma", snapshot.ShakeTrauma, 0.0f, 1.0f,
                             [](Comp& c, float v) { c.ShakeTrauma = v; },
                             "Normalized trauma impulse added on impact (squared for amplitude).");
        AddInteractiveSlider(body, ctx, "Shake Amplitude", snapshot.ShakeAmplitude, 0.0f, 1.0f,
                             [](Comp& c, float v) { c.ShakeAmplitude = v; },
                             "Maximum shake offset magnitude at full trauma.");
        AddInteractiveSlider(body, ctx, "Shake Decay", snapshot.ShakeDecayPerSecond, 0.1f, 20.0f,
                             [](Comp& c, float v) { c.ShakeDecayPerSecond = v; },
                             "Linear trauma decay rate per second.", "/s");
        AddInteractiveSlider(body, ctx, "Shake Frequency", snapshot.ShakeFrequencyHz, 1.0f, 90.0f,
                             [](Comp& c, float v) { c.ShakeFrequencyHz = v; },
                             "Harmonic oscillation frequency for micro-shake.", "Hz");
        AddInteractiveSlider(body, ctx, "Recoil Stiffness", snapshot.RecoilStiffness, 10.0f, 1200.0f,
                             [](Comp& c, float v) { c.RecoilStiffness = v; },
                             "Restoring spring stiffness for directional knockback recoil.");
        AddInteractiveSlider(body, ctx, "Recoil Damping", snapshot.RecoilDamping, 0.5f, 120.0f,
                             [](Comp& c, float v) { c.RecoilDamping = v; },
                             "Viscous damping coefficient for directional recoil.");
        AddInteractiveSlider(body, ctx, "Flash Duration", snapshot.FlashDurationMs, 0.0f, 300.0f,
                             [](Comp& c, float v) { c.FlashDurationMs = v; },
                             "Duration of the impact flash intensity decay envelope.", "ms");
    }

    AddPreviewFoldout(ctx.Parent, snapshot);

    InspectorUI::AddActionButton(
        ctx.Parent, "game-feel-reset-row", "Reset Defaults",
        [ctx]() {
            ExecuteDiscreteEdit(ctx, "Reset Game Feel Defaults",
                                [](Comp& c) { c = Comp{}; }, true);
        },
        "Restore Crisp Action defaults for hitstop, grace windows, springs, shake, and flash.");
}

} // namespace GameEngine::GameFeel
