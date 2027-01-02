#include "AjianMotionInspector.h"

#include "AjianExport.h"
#include "AjianGaitController.h"
#include "AjianMotionComponent.h"

#include "Assets/AssetManager.h"
#include "Core/Engine.h"
#include "ECS/ECSTemplates.h"
#include "ECS/World.h"
#include "ECS/WorldTemplateImplementations.inl"
#include "EditorChangeNotifications.h"
#include "InspectorRegistry.h"
#include "Inspectors/InspectorDragHelpers.h"
#include "Inspectors/InspectorUIHelpers.h"
#include "Types/FormatNumber.h"
#include "UI/Controls/Dropdown.h"
#include "UI/Controls/Foldout.h"
#include "UI/Controls/Label.h"
#include "UndoRedo/UndoRedoService.h"

#include <algorithm>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <functional>
#include <map>
#include <memory>
#include <string>
#include <string_view>
#include <vector>

namespace GameEngine::AjianMotion
{
namespace
{

using Comp = Components::AjianMotion;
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
    const std::string fullKey = "AjianMotion/" + std::string(key);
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

    static bool Capture(const EditTarget& target, Snapshot& bytes)
    {
        if (!target.IsValid())
            return false;
        const Comp* comp = target.World->GetComponent<Comp>(target.Entity);
        if (!comp)
            return false;
        bytes.resize(sizeof(Comp));
        std::memcpy(bytes.data(), comp, sizeof(Comp));
        return true;
    }

    static bool Restore(const EditTarget& target, const Snapshot& bytes)
    {
        if (!target.IsValid() || bytes.size() != sizeof(Comp))
            return false;
        Comp restored{};
        std::memcpy(&restored, bytes.data(), sizeof(Comp));
        target.World->AddComponentImmediate(target.Entity, restored);
        return true;
    }

    static void Notify(const EditTarget& target, Editor::EditChangeKind kind)
    {
        if (target.Notifications)
            target.Notifications->NotifyComponentChange<Comp>(target.World, target.Entity, kind);
        if (target.OnAfterChange)
            target.OnAfterChange();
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

std::string WriteExportFile(const Comp& comp, bool asJson)
{
    AjianGaitParams params;
    params.StrideLength = comp.StrideLength;
    params.CadenceHz = comp.CadenceHz;
    params.StepHeight = comp.StepHeight;
    params.ArmSwing = comp.ArmSwing;
    params.HipBounce = comp.HipBounce;
    params.HipSway = comp.HipSway;
    params.TorsoLeanDegrees = comp.TorsoLeanDegrees;
    params.GestureWeight = comp.GestureWeight;
    params.GestureSpeed = comp.GestureSpeed;
    params.TurnRateDegreesPerSec = comp.TurnRateDegreesPerSec;

    const auto mode = static_cast<AjianGaitMode>(static_cast<int>(comp.Mode));
    const AjianMotionClip clip = BuildClipFromGait(mode, params, 2.0f, comp.ExportFps,
                                                   std::string("Ajian_") + AjianGaitModeToString(mode));
    const std::string payload = asJson ? ExportClipToJson51(clip, comp.ExportFps)
                                       : ExportClipToBvh(clip, comp.ExportFps);
    const std::filesystem::path dir =
        EngineCore::GetInstance().GetAssetManager().GetAssetRoot() / "Exports" / "AjianMotion";
    std::error_code ec;
    std::filesystem::create_directories(dir, ec);
    const std::string fileName = std::string("ajian_") + AjianGaitModeToString(mode) + (asJson ? ".json" : ".bvh");
    const std::filesystem::path outPath = dir / fileName;
    std::ofstream out(outPath, std::ios::binary | std::ios::trunc);
    if (!out.is_open())
        return "Export failed: could not open " + outPath.filename().string();
    out.write(payload.data(), static_cast<std::streamsize>(payload.size()));
    return "Exported " + outPath.filename().string() + " (" + std::to_string(payload.size()) + " B)";
}

} // namespace

void BuildAjianMotionInspector(const InspectorContext& ctx)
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
        Label* Phase = nullptr;
        Label* MappedBones = nullptr;
        Label* ExportStatus = nullptr;
    };
    auto readouts = std::make_shared<Readouts>();

    auto refresh = [ctx, readouts]() {
        ECS::World* w = ResolveWorld(ctx);
        if (!w || !ctx.Entity.IsValid() || !w->IsValid(ctx.Entity))
            return;
        const Comp* c = w->GetComponent<Comp>(ctx.Entity);
        if (!c)
            return;
        const float phase = c->Playing ? c->CadenceHz * c->PlaybackSpeed : 0.0f;
        if (readouts->Phase)
            readouts->Phase->SetText(FormatFixed(phase, 2) + " Hz");
        if (readouts->MappedBones)
            readouts->MappedBones->SetText(c->Enabled ? "Active" : "Paused");
    };

    InspectorDrag::AddToggleRow(
        ctx.Parent, "Enabled", comp.Enabled,
        [ctx, refresh](bool v) {
            ApplyImmediate(ctx, "Toggle Ajian Motion", [v](Comp& c) { c.Enabled = v; }, refresh);
        },
        "Enable or disable procedural locomotion evaluation on this entity.");

    InspectorDrag::AddToggleRow(
        ctx.Parent, "Playing", comp.Playing,
        [ctx, refresh](bool v) {
            ApplyImmediate(ctx, "Toggle Ajian Playback", [v](Comp& c) { c.Playing = v; }, refresh);
        },
        "Advance gait phase continuously.");

    const std::vector<Dropdown::Option> modeOptions = {
        {"0", "Idle"},
        {"1", "Walk"},
        {"2", "Run"},
        {"3", "Sprint"},
        {"4", "Wave"},
        {"5", "Reach"},
        {"6", "Turn"},
    };
    if (Dropdown* dd = InspectorUI::AddDropdownRow(
            ctx.Parent, "Gait Mode", modeOptions, static_cast<int>(comp.Mode),
            "Locomotion or gesture mode synthesized onto the humanoid rig."))
    {
        dd->SetOnValueChanged([ctx, refresh](const std::string& val) {
            int idx = 0;
            try { idx = std::stoi(val); } catch (...) { idx = 0; }
            const auto mode = static_cast<Components::AjianGaitModeId>(std::clamp(idx, 0, 6));
            ApplyImmediate(ctx, "Change Gait Mode", [mode](Comp& c) { c.Mode = mode; }, refresh);
        });
    }

    if (Foldout* sec = AddSection(ctx.Parent, "locomotion", "Locomotion Parameters", true))
    {
        UIElement* body = sec->GetContentContainer();
        AddFloatSlider(body, ctx, "Stride Length", comp.StrideLength, 0.0f, 1.8f, 0.72f,
                       "Forward stride scaling.", "m", [](Comp& c, float v) { c.StrideLength = v; }, refresh);
        AddFloatSlider(body, ctx, "Cadence", comp.CadenceHz, 0.1f, 4.5f, 1.65f,
                       "Cycle frequency of the gait loop.", "Hz", [](Comp& c, float v) { c.CadenceHz = v; }, refresh);
        AddFloatSlider(body, ctx, "Step Height", comp.StepHeight, 0.0f, 0.45f, 0.14f,
                       "Peak knee lift during swing phase.", "m", [](Comp& c, float v) { c.StepHeight = v; }, refresh);
        AddFloatSlider(body, ctx, "Arm Swing", comp.ArmSwing, 0.0f, 1.8f, 0.65f,
                       "Counter-phase arm swing amplitude.", "", [](Comp& c, float v) { c.ArmSwing = v; }, refresh);
        AddFloatSlider(body, ctx, "Hip Bounce", comp.HipBounce, 0.0f, 0.15f, 0.04f,
                       "Vertical pelvis oscillation amplitude.", "m", [](Comp& c, float v) { c.HipBounce = v; }, refresh);
        AddFloatSlider(body, ctx, "Hip Sway", comp.HipSway, 0.0f, 0.15f, 0.03f,
                       "Lateral pelvis shift amplitude.", "m", [](Comp& c, float v) { c.HipSway = v; }, refresh);
        AddFloatSlider(body, ctx, "Torso Lean", comp.TorsoLeanDegrees, -20.0f, 35.0f, 6.0f,
                       "Forward spine lean angle.", "deg", [](Comp& c, float v) { c.TorsoLeanDegrees = v; }, refresh);
        AddFloatSlider(body, ctx, "Turn Rate", comp.TurnRateDegreesPerSec, -180.0f, 180.0f, 45.0f,
                       "Yaw angular velocity in Turn mode.", "deg/s", [](Comp& c, float v) { c.TurnRateDegreesPerSec = v; }, refresh);
        AddFloatSlider(body, ctx, "Playback Speed", comp.PlaybackSpeed, 0.0f, 3.0f, 1.0f,
                       "Time multiplier for gait playback.", "x", [](Comp& c, float v) { c.PlaybackSpeed = v; }, refresh);
    }

    if (Foldout* sec = AddSection(ctx.Parent, "gesture", "Gesture Overlay", true))
    {
        UIElement* body = sec->GetContentContainer();
        AddFloatSlider(body, ctx, "Gesture Weight", comp.GestureWeight, 0.0f, 1.0f, 0.0f,
                       "Blend weight of additive wave overlay during locomotion.", "", [](Comp& c, float v) { c.GestureWeight = v; }, refresh);
        AddFloatSlider(body, ctx, "Gesture Speed", comp.GestureSpeed, 0.2f, 4.0f, 1.25f,
                       "Oscillation speed of the gesture overlay.", "Hz", [](Comp& c, float v) { c.GestureSpeed = v; }, refresh);
    }

    if (Foldout* sec = AddSection(ctx.Parent, "export", "Motion Readout & Export", true))
    {
        UIElement* body = sec->GetContentContainer();
        readouts->Phase = InspectorUI::AddReadoutRow(body, "Gait Phase", nullptr, "0.00 rad", nullptr);
        readouts->MappedBones = InspectorUI::AddReadoutRow(body, "Mapped Bones", nullptr, "0", nullptr);
        readouts->ExportStatus = InspectorUI::AddReadoutRow(body, "Export Status", nullptr, "Ready", nullptr);
        AddFloatSlider(body, ctx, "Export FPS", comp.ExportFps, 12.0f, 120.0f, 30.0f,
                       "Sampling rate used when exporting BVH or 51-joint JSON.", "fps",
                       [](Comp& c, float v) { c.ExportFps = v; }, refresh);

        InspectorUI::AddActionRowButtons(
            body, "ajian-export-row",
            {
                {"Export BVH", "Write a looping BVH clip to Exports/AjianMotion", [ctx, readouts] {
                    ECS::World* w = ResolveWorld(ctx);
                    if (w && ctx.Entity.IsValid() && w->IsValid(ctx.Entity))
                        if (const Comp* c = w->GetComponent<Comp>(ctx.Entity); c && readouts->ExportStatus)
                            readouts->ExportStatus->SetText(WriteExportFile(*c, false));
                }},
                {"Export 51-Joint JSON", "Write a 51-joint JSON clip to Exports/AjianMotion", [ctx, readouts] {
                    ECS::World* w = ResolveWorld(ctx);
                    if (w && ctx.Entity.IsValid() && w->IsValid(ctx.Entity))
                        if (const Comp* c = w->GetComponent<Comp>(ctx.Entity); c && readouts->ExportStatus)
                            readouts->ExportStatus->SetText(WriteExportFile(*c, true));
                }},
            });
        refresh();
    }
}

} // namespace GameEngine::AjianMotion
