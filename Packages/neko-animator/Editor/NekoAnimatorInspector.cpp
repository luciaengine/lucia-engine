#include "NekoAnimatorInspector.h"

#include "ECS/ECSTemplates.h"
#include "ECS/World.h"
#include "ECS/WorldTemplateImplementations.inl"
#include "EditorChangeNotifications.h"
#include "InspectorRegistry.h"
#include "Inspectors/InspectorDragHelpers.h"
#include "Inspectors/InspectorUIHelpers.h"
#include "NekoAnimatorComponent.h"
#include "Types/FormatNumber.h"
#include "UI/Controls/Dropdown.h"
#include "UI/Controls/Foldout.h"
#include "UI/Controls/Label.h"
#include "UndoRedo/UndoRedoService.h"

#include <algorithm>
#include <cstring>
#include <functional>
#include <map>
#include <memory>
#include <string>
#include <string_view>
#include <vector>

namespace GameEngine::NekoAnimator
{
namespace
{

using Comp = Components::NekoAnimator;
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
    const std::string fullKey = "NekoAnimator/" + std::string(key);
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

ECS::World* ResolveWorld(const InspectorContext& ctx)
{
    return ctx.GetWorld ? ctx.GetWorld() : ctx.World;
}

struct EditTarget
{
    ECS::World* World = nullptr;
    ECS::EntityHandle Entity{};
    Editor::EditorChangeNotifications* Notifications = nullptr;
    std::function<void()> OnAfterChange;

    bool IsValid() const
    {
        return World && Entity.IsValid() && World->IsValid(Entity) && World->HasComponent<Comp>(Entity);
    }

    static bool Capture(const EditTarget& t, Snapshot& bytes)
    {
        if (!t.IsValid())
            return false;
        const Comp* c = t.World->GetComponent<Comp>(t.Entity);
        if (!c)
            return false;
        bytes.resize(sizeof(Comp));
        std::memcpy(bytes.data(), c, sizeof(Comp));
        return true;
    }

    static bool Restore(const EditTarget& t, const Snapshot& bytes)
    {
        if (!t.IsValid() || bytes.size() != sizeof(Comp))
            return false;
        Comp restored{};
        std::memcpy(&restored, bytes.data(), sizeof(Comp));
        t.World->AddComponentImmediate(t.Entity, restored);
        return true;
    }

    static void Notify(const EditTarget& t, Editor::EditChangeKind kind)
    {
        if (t.Notifications)
            t.Notifications->NotifyComponentChange<Comp>(t.World, t.Entity, kind);
        if (t.OnAfterChange)
            t.OnAfterChange();
    }
};

void ApplyImmediate(const InspectorContext& ctx,
                    const std::string& label,
                    const std::function<void(Comp&)>& mutate,
                    const std::function<void()>& refresh)
{
    ECS::World* world = ResolveWorld(ctx);
    if (!world || !ctx.Entity.IsValid() || !world->IsValid(ctx.Entity))
        return;
    const Comp* existing = world->GetComponent<Comp>(ctx.Entity);
    if (!existing)
        return;

    auto write = [&]() {
        Comp next = *existing;
        mutate(next);
        world->AddComponentImmediate(ctx.Entity, next);
    };
    if (!ctx.Undo)
    {
        write();
        if (ctx.ChangeNotifications)
            ctx.ChangeNotifications->NotifyComponentCommit<Comp>(world, ctx.Entity);
        if (refresh)
            refresh();
        return;
    }
    EditTarget target{world, ctx.Entity, ctx.ChangeNotifications, refresh};
    auto edit = ctx.Undo->BeginInteractiveEdit(
        label, History::SnapshotTarget(target, EditTarget::Capture, EditTarget::Restore, EditTarget::Notify));
    if (!edit)
    {
        write();
        EditTarget::Notify(target, Editor::EditChangeKind::Commit);
        return;
    }
    write();
    edit.Commit();
}

void AddFloatSlider(UIElement* parent,
                    const InspectorContext& ctx,
                    const std::string& label,
                    float initial,
                    float minVal,
                    float maxVal,
                    float defaultVal,
                    const char* tooltip,
                    const char* unit,
                    std::function<void(Comp&, float)> setter,
                    std::function<void()> refresh)
{
    auto edit = std::make_shared<History::InteractiveEdit>();
    auto apply = [ctx, edit, label, setter, refresh](float value, bool commit) {
        ECS::World* world = ResolveWorld(ctx);
        if (!world || !ctx.Entity.IsValid() || !world->IsValid(ctx.Entity))
            return;
        auto writeValue = [world, entity = ctx.Entity, setter, value]() {
            if (const Comp* cur = world->GetComponent<Comp>(entity))
            {
                Comp next = *cur;
                setter(next, value);
                world->AddComponentImmediate(entity, next);
            }
        };
        if (!ctx.Undo)
        {
            writeValue();
            if (ctx.ChangeNotifications)
            {
                ctx.ChangeNotifications->NotifyComponentChange<Comp>(
                    world, ctx.Entity, commit ? Editor::EditChangeKind::Commit : Editor::EditChangeKind::Preview);
            }
            if (refresh)
                refresh();
            return;
        }
        EditTarget target{world, ctx.Entity, ctx.ChangeNotifications, refresh};
        if (!*edit)
        {
            *edit = ctx.Undo->BeginInteractiveEdit(
                "Change " + label,
                History::SnapshotTarget(target, EditTarget::Capture, EditTarget::Restore, EditTarget::Notify));
        }
        if (!*edit)
        {
            writeValue();
            EditTarget::Notify(target, commit ? Editor::EditChangeKind::Commit : Editor::EditChangeKind::Preview);
            return;
        }
        if (commit)
        {
            writeValue();
            edit->Commit();
            *edit = History::InteractiveEdit{};
        }
        else
        {
            edit->Preview([writeValue] { writeValue(); });
        }
    };

    const auto row = InspectorDrag::AddFloatSliderRow(
        parent, label, initial, minVal, maxVal,
        [apply](float v) { apply(v, false); },
        [apply](float v) { apply(v, true); },
        tooltip, unit);
    InspectorDrag::SetupLabelDragSlider(row.Label, row.Slider, nullptr, nullptr, defaultVal);
}

} // namespace

void BuildNekoAnimatorInspector(const InspectorContext& ctx)
{
    ECS::World* world = ResolveWorld(ctx);
    if (!ctx.Parent || !world || !ctx.Entity.IsValid() || !world->IsValid(ctx.Entity))
        return;
    const Comp* compPtr = world->GetComponent<Comp>(ctx.Entity);
    if (!compPtr)
        return;
    const Comp comp = *compPtr;

    struct Readouts
    {
        Label* TimelineTime = nullptr;
        Label* KeyCount = nullptr;
        Label* PinError = nullptr;
        Label* ActiveState = nullptr;
    };
    auto readouts = std::make_shared<Readouts>();

    auto refresh = [ctx, readouts]() {
        ECS::World* w = ResolveWorld(ctx);
        if (!w || !ctx.Entity.IsValid() || !w->IsValid(ctx.Entity))
            return;
        const Comp* c = w->GetComponent<Comp>(ctx.Entity);
        if (!c)
            return;
        static constexpr const char* kPresetNames[] = {"Idle", "Alert", "Wave", "Crouch"};
        const int pIdx = std::clamp(static_cast<int>(c->StatePreset), 0, 3);
        if (readouts->TimelineTime)
            readouts->TimelineTime->SetText(FormatFixed(c->ScrubTimeSeconds, 2) + " s");
        if (readouts->KeyCount)
            readouts->KeyCount->SetText(c->Playing ? "Playing" : "Paused");
        if (readouts->PinError)
            readouts->PinError->SetText(c->Enabled ? "Active" : "Off");
        if (readouts->ActiveState)
            readouts->ActiveState->SetText(kPresetNames[pIdx]);
    };

    InspectorDrag::AddToggleRow(
        ctx.Parent, "Enabled", comp.Enabled,
        [ctx, refresh](bool v) { ApplyImmediate(ctx, "Toggle Neko Animator", [v](Comp& c) { c.Enabled = v; }, refresh); },
        "Enable or disable Neko Animator evaluation.");
    InspectorDrag::AddToggleRow(
        ctx.Parent, "Playing", comp.Playing,
        [ctx, refresh](bool v) { ApplyImmediate(ctx, "Toggle Neko Playback", [v](Comp& c) { c.Playing = v; }, refresh); },
        "Advance the pose timeline.");
    InspectorDrag::AddToggleRow(
        ctx.Parent, "Looping", comp.Looping,
        [ctx, refresh](bool v) { ApplyImmediate(ctx, "Toggle Neko Looping", [v](Comp& c) { c.Looping = v; }, refresh); },
        "Loop the pose timeline seamlessly.");

    const std::vector<Dropdown::Option> presets = {
        {"0", "Idle"}, {"1", "Alert"}, {"2", "Wave"}, {"3", "Crouch"},
    };
    if (Dropdown* dd = InspectorUI::AddDropdownRow(
            ctx.Parent, "State Preset", presets, static_cast<int>(comp.StatePreset),
            "Cross-faded base posture blended with the timeline."))
    {
        dd->SetOnValueChanged([ctx, refresh](const std::string& val) {
            int idx = 0;
            try { idx = std::stoi(val); } catch (...) { idx = 0; }
            const auto preset = static_cast<Components::NekoAnimatorStatePreset>(std::clamp(idx, 0, 3));
            ApplyImmediate(ctx, "Change Neko State Preset", [preset](Comp& c) { c.StatePreset = preset; }, refresh);
        });
    }

    if (Foldout* sec = AddSection(ctx.Parent, "timeline", "Timeline & Procedural", true))
    {
        UIElement* body = sec->GetContentContainer();
        AddFloatSlider(body, ctx, "Speed", comp.TimelineSpeed, 0.0f, 3.0f, 1.0f,
                       "Playback speed multiplier.", "x", [](Comp& c, float v) { c.TimelineSpeed = v; }, refresh);
        AddFloatSlider(body, ctx, "Frame Rate", comp.FrameRate, 12.0f, 120.0f, 30.0f,
                       "Frames per second for step controls.", "fps", [](Comp& c, float v) { c.FrameRate = v; }, refresh);
        AddFloatSlider(body, ctx, "Cross-Fade", comp.CrossFadeDuration, 0.0f, 1.5f, 0.25f,
                       "Blend duration when switching state presets.", "s", [](Comp& c, float v) { c.CrossFadeDuration = v; }, refresh);
        AddFloatSlider(body, ctx, "Breathing Amp", comp.BreathingAmplitudeDegrees, 0.0f, 12.0f, 2.4f,
                       "Chest breathing rotation amplitude.", "deg", [](Comp& c, float v) { c.BreathingAmplitudeDegrees = v; }, refresh);
        AddFloatSlider(body, ctx, "Breathing Rate", comp.BreathingFrequencyHz, 0.0f, 1.5f, 0.30f,
                       "Chest breathing cycle frequency.", "Hz", [](Comp& c, float v) { c.BreathingFrequencyHz = v; }, refresh);
        AddFloatSlider(body, ctx, "Head Yaw", comp.HeadYawDegrees, -70.0f, 70.0f, 0.0f,
                       "Procedural head-look yaw angle.", "deg", [](Comp& c, float v) { c.HeadYawDegrees = v; }, refresh);
        AddFloatSlider(body, ctx, "Head Pitch", comp.HeadPitchDegrees, -45.0f, 45.0f, 0.0f,
                       "Procedural head-look pitch angle.", "deg", [](Comp& c, float v) { c.HeadPitchDegrees = v; }, refresh);
        AddFloatSlider(body, ctx, "Spine Lean", comp.SpineLeanDegrees, -30.0f, 30.0f, 0.0f,
                       "Additive spine pitch lean.", "deg", [](Comp& c, float v) { c.SpineLeanDegrees = v; }, refresh);
    }

    if (Foldout* sec = AddSection(ctx.Parent, "ikpins", "Limb IK & World Pinning", true))
    {
        UIElement* body = sec->GetContentContainer();
        InspectorDrag::AddToggleRow(
            body, "Pin Left Foot", comp.PinLeftFoot,
            [ctx, refresh](bool v) { ApplyImmediate(ctx, "Toggle Pin Left Foot", [v](Comp& c) { c.PinLeftFoot = v; }, refresh); },
            "Lock left foot to its world-space anchor to eliminate sliding.");
        InspectorDrag::AddToggleRow(
            body, "Pin Right Foot", comp.PinRightFoot,
            [ctx, refresh](bool v) { ApplyImmediate(ctx, "Toggle Pin Right Foot", [v](Comp& c) { c.PinRightFoot = v; }, refresh); },
            "Lock right foot to its world-space anchor to eliminate sliding.");
        InspectorDrag::AddToggleRow(
            body, "Pin Left Hand", comp.PinLeftHand,
            [ctx, refresh](bool v) { ApplyImmediate(ctx, "Toggle Pin Left Hand", [v](Comp& c) { c.PinLeftHand = v; }, refresh); },
            "Lock left hand to a world-space anchor.");
        InspectorDrag::AddToggleRow(
            body, "Pin Right Hand", comp.PinRightHand,
            [ctx, refresh](bool v) { ApplyImmediate(ctx, "Toggle Pin Right Hand", [v](Comp& c) { c.PinRightHand = v; }, refresh); },
            "Lock right hand to a world-space anchor.");
        AddFloatSlider(body, ctx, "Pin Blend Rate", comp.PinBlendRate, 1.0f, 30.0f, 12.0f,
                       "Rate at which limb pins blend in and out.", "1/s", [](Comp& c, float v) { c.PinBlendRate = v; }, refresh);
    }

    if (Foldout* sec = AddSection(ctx.Parent, "readout", "Solver Readout", true))
    {
        UIElement* body = sec->GetContentContainer();
        readouts->ActiveState = InspectorUI::AddReadoutRow(body, "Active State", nullptr, "Idle", nullptr);
        readouts->TimelineTime = InspectorUI::AddReadoutRow(body, "Timeline", nullptr, "0.00 / 0.00 s", nullptr);
        readouts->KeyCount = InspectorUI::AddReadoutRow(body, "Keyframes", nullptr, "0", nullptr);
        readouts->PinError = InspectorUI::AddReadoutRow(body, "Max IK Error", nullptr, "0.00 mm", nullptr);
        refresh();
    }
}

} // namespace GameEngine::NekoAnimator
