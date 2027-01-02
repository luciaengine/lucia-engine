#include "KimodoMotionInspector.h"

#include "KimodoBridge.h"
#include "KimodoConstraintSolver.h"
#include "KimodoDemoSpawner.h"
#include "KimodoMotionComponent.h"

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
#include "UI/Controls/TextField.h"
#include "UndoRedo/UndoRedoService.h"

#include <cstring>
#include <filesystem>
#include <fstream>
#include <functional>
#include <map>
#include <memory>
#include <string>
#include <string_view>
#include <vector>

namespace GameEngine::KimodoMotion
{
namespace
{

using Comp = Components::KimodoMotion;
using History = Editor::UndoRedoService;
using Snapshot = History::SnapshotTarget::Snapshot;

bool& SectionExpanded(std::string_view key, bool expandedByDefault)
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
    bool& expanded = SectionExpanded("KimodoMotion/" + std::string(key), expandedByDefault);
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
    std::function<void()> OnAfter;

    bool IsValid() const
    {
        return World && Entity.IsValid() && World->IsValid(Entity) && World->HasComponent<Comp>(Entity);
    }

    static bool Capture(const EditTarget& target, Snapshot& bytes)
    {
        if (!target.IsValid()) return false;
        const Comp* comp = target.World->GetComponent<Comp>(target.Entity);
        if (!comp) return false;
        bytes.resize(sizeof(Comp));
        std::memcpy(bytes.data(), comp, sizeof(Comp));
        return true;
    }

    static bool Restore(const EditTarget& target, const Snapshot& bytes)
    {
        if (!target.IsValid() || bytes.size() != sizeof(Comp)) return false;
        Comp restored{};
        std::memcpy(&restored, bytes.data(), sizeof(Comp));
        target.World->AddComponentImmediate(target.Entity, restored);
        return true;
    }

    static void Notify(const EditTarget& target, Editor::EditChangeKind kind)
    {
        if (target.Notifications)
            target.Notifications->NotifyComponentChange<Comp>(target.World, target.Entity, kind);
        if (target.OnAfter)
            target.OnAfter();
    }
};

void ApplyEdit(const InspectorContext& ctx,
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
        if (refresh) refresh();
        return;
    }

    EditTarget target{world, ctx.Entity, ctx.ChangeNotifications, refresh};
    auto edit = ctx.Undo->BeginInteractiveEdit(
        label,
        History::SnapshotTarget(target, EditTarget::Capture, EditTarget::Restore, EditTarget::Notify));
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
        auto writeVal = [world, entity = ctx.Entity, setter, value]() {
            if (const Comp* cur = world->GetComponent<Comp>(entity))
            {
                Comp next = *cur;
                setter(next, value);
                world->AddComponentImmediate(entity, next);
            }
        };
        if (!ctx.Undo)
        {
            writeVal();
            if (ctx.ChangeNotifications)
                ctx.ChangeNotifications->NotifyComponentChange<Comp>(
                    world, ctx.Entity, commit ? Editor::EditChangeKind::Commit : Editor::EditChangeKind::Preview);
            if (refresh) refresh();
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
            writeVal();
            EditTarget::Notify(target, commit ? Editor::EditChangeKind::Commit : Editor::EditChangeKind::Preview);
            return;
        }
        if (commit)
        {
            writeVal();
            edit->Commit();
            *edit = History::InteractiveEdit{};
        }
        else
        {
            edit->Preview([writeVal] { writeVal(); });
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

void BuildKimodoMotionInspector(const InspectorContext& ctx)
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
        Label* Intent = nullptr;
        Label* Root = nullptr;
        Label* Contacts = nullptr;
        Label* ExportStatus = nullptr;
    };
    auto readouts = std::make_shared<Readouts>();

    auto refresh = [ctx, readouts]() {
        ECS::World* w = ResolveWorld(ctx);
        if (!w || !ctx.Entity.IsValid() || !w->IsValid(ctx.Entity))
            return;
        const Comp* cur = w->GetComponent<Comp>(ctx.Entity);
        if (!cur) return;
        const auto intent = static_cast<KimodoMotionIntent>(cur->ActiveIntent);
        if (readouts->Intent)
            readouts->Intent->SetText(KimodoMotionIntentToString(intent));
        if (readouts->Root)
        {
            readouts->Root->SetText(
                FormatFixed(cur->ActiveRootX, 2) + ", " +
                FormatFixed(cur->ActiveRootY, 2) + ", " +
                FormatFixed(cur->ActiveRootZ, 2) + " (" +
                FormatFixed(cur->ActiveHeadingDeg, 1) + " deg)");
        }
        if (readouts->Contacts)
        {
            readouts->Contacts->SetText(
                std::string(cur->LeftFootLocked ? "Locked" : "Swing") + " / " +
                std::string(cur->RightFootLocked ? "Locked" : "Swing"));
        }
    };

    InspectorDrag::AddToggleRow(
        ctx.Parent, "Enabled", comp.Enabled,
        [ctx, refresh](bool v) { ApplyEdit(ctx, "Toggle Kimodo Motion", [v](Comp& c) { c.Enabled = v; }, refresh); },
        "Enable or disable two-stage kinematic motion synthesis on this entity.");

    const std::vector<Dropdown::Option> rigOptions = {
        {"0", "SOMA (77 / 30 joints)"},
        {"1", "G1 (34 joints)"},
    };
    if (Dropdown* dd = InspectorUI::AddDropdownRow(
            ctx.Parent, "Skeleton", rigOptions, static_cast<int>(comp.SkeletonKind),
            "Clean-room humanoid or robotic skeleton layout."))
    {
        dd->SetOnValueChanged([ctx, refresh](const std::string& val) {
            const auto kind = (val == "1") ? KimodoSkeletonKind::G1 : KimodoSkeletonKind::Soma;
            ApplyEdit(ctx, "Change Kimodo Skeleton", [kind](Comp& c) {
                c.SkeletonKind = kind;
                ++c.DirtyRevision;
            }, refresh);
        });
    }

    InspectorDrag::AddToggleRow(
        ctx.Parent, "SOMA Core 30", comp.Core30Only,
        [ctx, refresh](bool v) {
            ApplyEdit(ctx, "Toggle SOMA Core 30", [v](Comp& c) {
                c.Core30Only = v;
                ++c.DirtyRevision;
            }, refresh);
        },
        "Use the 30-joint core SOMA hierarchy instead of the full 77-joint rig.");

    if (TextField* promptField = InspectorUI::AddTextRow(
            ctx.Parent, "Prompt", std::string(comp.GetPromptView()),
            "Keywords: walk, run, turn, reach, wave, crouch, pick up, balance."))
    {
        promptField->SetOnValueChanged([ctx, refresh](const std::string& val) {
            ApplyEdit(ctx, "Change Motion Prompt", [val](Comp& c) { c.SetPrompt(val); }, refresh);
        });
    }

    if (Foldout* sec = AddSection(ctx.Parent, "trajectory", "Trajectory & Playback", true))
    {
        UIElement* body = sec->GetContentContainer();
        InspectorDrag::AddToggleRow(
            body, "Playing", comp.Playing,
            [ctx, refresh](bool v) { ApplyEdit(ctx, "Toggle Playing", [v](Comp& c) { c.Playing = v; }, refresh); });
        InspectorDrag::AddToggleRow(
            body, "Looping", comp.Looping,
            [ctx, refresh](bool v) { ApplyEdit(ctx, "Toggle Looping", [v](Comp& c) { c.Looping = v; }, refresh); });
        InspectorDrag::AddToggleRow(
            body, "Apply Root Motion", comp.ApplyRootMotion,
            [ctx, refresh](bool v) { ApplyEdit(ctx, "Toggle Root Motion", [v](Comp& c) { c.ApplyRootMotion = v; }, refresh); });
        InspectorDrag::AddToggleRow(
            body, "Drive Child Rig", comp.DriveChildTransforms,
            [ctx, refresh](bool v) { ApplyEdit(ctx, "Toggle Child Rig", [v](Comp& c) { c.DriveChildTransforms = v; }, refresh); });
        AddFloatSlider(body, ctx, "Duration", comp.DurationSeconds, 0.5f, 12.0f, 4.0f,
                       "Total clip duration in seconds.", "s",
                       [](Comp& c, float v) { c.DurationSeconds = v; ++c.DirtyRevision; }, refresh);
        AddFloatSlider(body, ctx, "Target Speed", comp.TargetSpeedMps, 0.0f, 5.0f, 1.35f,
                       "Preferred locomotion speed along the Stage 1 trajectory.", "m/s",
                       [](Comp& c, float v) { c.TargetSpeedMps = v; ++c.DirtyRevision; }, refresh);
        AddFloatSlider(body, ctx, "Playback Speed", comp.PlaybackSpeed, 0.0f, 3.0f, 1.0f,
                       "Playback rate multiplier.", "x",
                       [](Comp& c, float v) { c.PlaybackSpeed = v; }, refresh);
        AddFloatSlider(body, ctx, "Waypoint End X", comp.WaypointEndX, -8.0f, 8.0f, 0.0f,
                       "Ground-plane X endpoint for Stage 1 trajectory.", "m",
                       [](Comp& c, float v) { c.WaypointEndX = v; ++c.DirtyRevision; }, refresh);
        AddFloatSlider(body, ctx, "Waypoint End Z", comp.WaypointEndZ, -8.0f, 8.0f, 2.4f,
                       "Ground-plane Z endpoint for Stage 1 trajectory.", "m",
                       [](Comp& c, float v) { c.WaypointEndZ = v; ++c.DirtyRevision; }, refresh);
    }

    if (Foldout* sec = AddSection(ctx.Parent, "constraints", "Constraints & Bridge", true))
    {
        UIElement* body = sec->GetContentContainer();
        InspectorDrag::AddToggleRow(
            body, "Foot Contact Lock", comp.FootLockEnabled,
            [ctx, refresh](bool v) {
                ApplyEdit(ctx, "Toggle Foot Lock", [v](Comp& c) { c.FootLockEnabled = v; ++c.DirtyRevision; }, refresh);
            },
            "Lock planted feet during stance phases using two-bone leg IK.");
        InspectorDrag::AddToggleRow(
            body, "Hand IK Target", comp.UseHandConstraint,
            [ctx, refresh](bool v) {
                ApplyEdit(ctx, "Toggle Hand Target", [v](Comp& c) { c.UseHandConstraint = v; ++c.DirtyRevision; }, refresh);
            },
            "Apply an analytical two-bone reach target to the right hand.");
        AddFloatSlider(body, ctx, "Hand Target X", comp.HandTargetX, -1.5f, 1.5f, 0.35f, nullptr, "m",
                       [](Comp& c, float v) { c.HandTargetX = v; ++c.DirtyRevision; }, refresh);
        AddFloatSlider(body, ctx, "Hand Target Y", comp.HandTargetY, 0.2f, 2.2f, 1.28f, nullptr, "m",
                       [](Comp& c, float v) { c.HandTargetY = v; ++c.DirtyRevision; }, refresh);
        AddFloatSlider(body, ctx, "Hand Target Z", comp.HandTargetZ, -1.5f, 1.5f, 0.42f, nullptr, "m",
                       [](Comp& c, float v) { c.HandTargetZ = v; ++c.DirtyRevision; }, refresh);
        if (TextField* endpointField = InspectorUI::AddTextRow(
                body, "External Endpoint", std::string(comp.GetEndpointView()),
                "Optional user-run motion inference server URL. Leave empty for local clean-room synthesis."))
        {
            endpointField->SetOnValueChanged([ctx, refresh](const std::string& val) {
                ApplyEdit(ctx, "Change External Endpoint", [val](Comp& c) { c.SetEndpoint(val); }, refresh);
            });
        }
    }

    if (Foldout* sec = AddSection(ctx.Parent, "readout", "Live Solver Readout", true))
    {
        UIElement* body = sec->GetContentContainer();
        readouts->Intent = InspectorUI::AddReadoutRow(body, "Intent", nullptr, "Walk", nullptr);
        readouts->Root = InspectorUI::AddReadoutRow(body, "Root / Heading", nullptr, "0.00, 0.00, 0.00", nullptr);
        readouts->Contacts = InspectorUI::AddReadoutRow(body, "Foot Contacts", nullptr, "Locked / Locked", nullptr);
        readouts->ExportStatus = InspectorUI::AddReadoutRow(body, "Status", nullptr, "Ready", nullptr);
        refresh();
    }

    InspectorUI::AddActionRowButtons(ctx.Parent, "kimodo-actions-row", {
        {"Export BVH", "Write synthesized clip as BVH under Generated/KimodoMotion/.", [ctx, readouts] {
            ECS::World* w = ResolveWorld(ctx);
            if (!w || !ctx.Entity.IsValid() || !w->IsValid(ctx.Entity))
                return;
            KimodoMotionClip clip;
            if (const Comp* c = w->GetComponent<Comp>(ctx.Entity))
            {
                KimodoMotionRequest req;
                req.SkeletonKind = c->SkeletonKind;
                req.Core30Only = c->Core30Only;
                req.Prompt = std::string(c->GetPromptView());
                req.DurationSeconds = c->DurationSeconds;
                req.TargetSpeedMps = c->TargetSpeedMps;
                req.FootLockEnabled = c->FootLockEnabled;
                clip = GenerateKimodoMotion(req);
            }
            std::string bvh;
            if (!ExportKimodoMotionToBvh(clip, bvh))
            {
                if (readouts->ExportStatus) readouts->ExportStatus->SetText("Export failed");
                return;
            }
            const std::filesystem::path outPath =
                EngineCore::GetInstance().GetAssetManager().GetAssetRoot() / "Generated" / "KimodoMotion" / "kimodo_export.bvh";
            std::error_code ec;
            std::filesystem::create_directories(outPath.parent_path(), ec);
            std::ofstream out(outPath, std::ios::binary | std::ios::trunc);
            out.write(bvh.data(), static_cast<std::streamsize>(bvh.size()));
            if (readouts->ExportStatus)
                readouts->ExportStatus->SetText(out.good() ? "Saved kimodo_export.bvh" : "Write failed");
        }},
        {"Reset Defaults", "Restore default Kimodo Motion parameters.", [ctx, refresh] {
            ApplyEdit(ctx, "Reset Kimodo Motion Defaults", [](Comp& c) { c = Comp{}; }, refresh);
            if (ctx.RequestInspectorRefresh)
                ctx.RequestInspectorRefresh();
        }},
    });
}

} // namespace GameEngine::KimodoMotion
