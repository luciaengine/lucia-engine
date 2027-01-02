#include "KimodoMotionInspector.h"

#include "KimodoBridge.h"
#include "KimodoConstraintSolver.h"
#include "KimodoMotionComponent.h"
#include "KimodoMotionSections.h"

#include "Assets/AssetManager.h"
#include "Core/Engine.h"
#include "ECS/ECSTemplates.h"
#include "ECS/World.h"
#include "ECS/WorldTemplateImplementations.inl"
#include "EditorChangeNotifications.h"
#include "InspectorRegistry.h"
#include "Inspectors/InspectorUIHelpers.h"
#include "UndoRedo/UndoRedoService.h"

#include <cstring>
#include <filesystem>
#include <functional>
#include <memory>
#include <string>

namespace GameEngine::KimodoMotion
{
namespace
{

using Comp = Components::KimodoMotion;
using History = Editor::UndoRedoService;
using Snapshot = History::SnapshotTarget::Snapshot;

constexpr const char* kInfoCardText =
    "Clean-room local two-stage kinematic synthesis (Stage 1 root trajectory planning, Stage 2 constraint-conditioned "
    "full-body articulation) runs out of the box for SOMA-77, SOMA-30 Core, and G1-34 skeletons. Switch Model Version "
    "to Remote PyTorch Server and configure External Endpoint to delegate to a user-run inference server. "
    "SMPL-X, Llama-3, and neural checkpoints are never bundled.";

ECS::World* ResolveWorld(const InspectorContext& ctx)
{
    return ctx.GetWorld ? ctx.GetWorld() : ctx.World;
}

std::filesystem::path GetKimodoExportDir()
{
    return EngineCore::GetInstance().GetAssetManager().GetAssetRoot() / "Exports" / "KimodoMotion";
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
        if (target.OnAfter)
            target.OnAfter();
    }
};

} // namespace

void BuildKimodoMotionInspector(const InspectorContext& ctx)
{
    ECS::World* world = ResolveWorld(ctx);
    if (!ctx.Parent || !world || !ctx.Entity.IsValid() || !world->IsValid(ctx.Entity))
        return;
    const Comp* compPtr = world->GetComponent<Comp>(ctx.Entity);
    if (!compPtr)
        return;
    const Comp initialComp = *compPtr;

    InspectorUI::AddInfoCard(ctx.Parent, kInfoCardText);

    auto refs = std::make_shared<KimodoMotionDiagnosticsRefs>();
    auto activeEdit = std::make_shared<History::InteractiveEdit>();
    auto lastStatus = std::make_shared<std::string>("Ready");

    auto refreshDiagnostics = [ctx, refs, lastStatus](const KimodoMotionClip* clipOverride = nullptr) {
        ECS::World* w = ResolveWorld(ctx);
        if (!w || !ctx.Entity.IsValid() || !w->IsValid(ctx.Entity))
            return;
        const Comp* cur = w->GetComponent<Comp>(ctx.Entity);
        if (!cur)
            return;
        UpdateKimodoDiagnosticsLabels(*cur, clipOverride, *refs, lastStatus.get());
    };

    auto applyEdit = [ctx, activeEdit, refreshDiagnostics](
                         const std::string& undoLabel,
                         std::function<void(Comp&)> mutate,
                         bool commit,
                         bool regenerate,
                         bool rebuildUi) {
        ECS::World* w = ResolveWorld(ctx);
        if (!w || !ctx.Entity.IsValid() || !w->IsValid(ctx.Entity))
            return;

        auto writeFn = [w, entity = ctx.Entity, mutate, regenerate]() {
            if (const Comp* cur = w->GetComponent<Comp>(entity))
            {
                Comp next = *cur;
                mutate(next);
                if (regenerate)
                    ++next.DirtyRevision;
                w->AddComponentImmediate(entity, next);
            }
        };

        if (!ctx.Undo)
        {
            writeFn();
            if (ctx.ChangeNotifications)
            {
                ctx.ChangeNotifications->NotifyComponentChange<Comp>(
                    w, ctx.Entity, commit ? Editor::EditChangeKind::Commit : Editor::EditChangeKind::Preview);
            }
            refreshDiagnostics(nullptr);
            if (commit && rebuildUi && ctx.RequestInspectorRefresh)
                ctx.RequestInspectorRefresh();
            return;
        }

        EditTarget target{w, ctx.Entity, ctx.ChangeNotifications, [refreshDiagnostics]() { refreshDiagnostics(nullptr); }};
        if (!*activeEdit)
        {
            *activeEdit = ctx.Undo->BeginInteractiveEdit(
                undoLabel,
                History::SnapshotTarget(target, EditTarget::Capture, EditTarget::Restore, EditTarget::Notify));
        }
        if (!*activeEdit)
        {
            writeFn();
            EditTarget::Notify(target, commit ? Editor::EditChangeKind::Commit : Editor::EditChangeKind::Preview);
            if (commit && rebuildUi && ctx.RequestInspectorRefresh)
                ctx.RequestInspectorRefresh();
            return;
        }

        if (commit)
        {
            writeFn();
            activeEdit->Commit();
            *activeEdit = History::InteractiveEdit{};
            if (rebuildUi && ctx.RequestInspectorRefresh)
                ctx.RequestInspectorRefresh();
        }
        else
        {
            activeEdit->Preview(writeFn);
        }
    };

    auto readComp = [ctx](Comp& outComp) -> bool {
        ECS::World* w = ResolveWorld(ctx);
        if (!w || !ctx.Entity.IsValid() || !w->IsValid(ctx.Entity))
            return false;
        if (const Comp* c = w->GetComponent<Comp>(ctx.Entity))
        {
            outComp = *c;
            return true;
        }
        return false;
    };

    KimodoMotionUiCallbacks callbacks;
    callbacks.Read = readComp;
    callbacks.Edit = applyEdit;
    callbacks.OnStatus = [lastStatus, refreshDiagnostics](const std::string& msg) {
        *lastStatus = msg;
        refreshDiagnostics(nullptr);
    };
    callbacks.OnGenerate = [readComp, applyEdit, lastStatus, refreshDiagnostics](const std::string& statusMessage) {
        Comp cur{};
        if (!readComp(cur))
            return;
        applyEdit("Generate Kimodo Motion", [](Comp& c) { ++c.DirtyRevision; }, true, true, false);
        if (readComp(cur))
        {
            const KimodoMotionClip clip = GenerateKimodoMotion(BuildKimodoRequestFromComponent(cur));
            *lastStatus = statusMessage;
            refreshDiagnostics(&clip);
        }
    };
    callbacks.OnExportBvh = [readComp, lastStatus, refreshDiagnostics]() {
        Comp cur{};
        if (!readComp(cur))
            return;
        const KimodoMotionClip clip = GenerateKimodoMotion(BuildKimodoRequestFromComponent(cur));
        const std::filesystem::path outPath =
            ResolveKimodoExportPath(GetKimodoExportDir(), cur.GetMotionIoNameView(), "kimodo_export", ".bvh");
        std::string err;
        if (SaveKimodoMotionFile(clip, outPath, KimodoMotionExportFormat::Bvh, cur.StandardTPoseBvh, &err))
            *lastStatus = "Exported " + outPath.filename().string();
        else
            *lastStatus = err.empty() ? "BVH export failed" : err;
        refreshDiagnostics(&clip);
    };
    callbacks.OnMotionIo = [readComp, applyEdit, lastStatus, refreshDiagnostics](bool isLoad) {
        Comp cur{};
        if (!readComp(cur))
            return;
        const char* ext = (cur.ExportFormat == KimodoMotionExportFormat::Json) ? ".json" : ".bvh";
        const std::filesystem::path ioPath =
            ResolveKimodoExportPath(GetKimodoExportDir(), cur.GetMotionIoNameView(), "kimodo_motion", ext);

        if (!isLoad)
        {
            const KimodoMotionClip clip = GenerateKimodoMotion(BuildKimodoRequestFromComponent(cur));
            std::string err;
            if (SaveKimodoMotionFile(clip, ioPath, cur.ExportFormat, cur.StandardTPoseBvh, &err))
                *lastStatus = "Saved " + ioPath.filename().string();
            else
                *lastStatus = err.empty() ? "Motion save failed" : err;
            refreshDiagnostics(&clip);
            return;
        }

        KimodoMotionClip loaded{};
        std::string err;
        if (!LoadKimodoMotionFile(ioPath, loaded, &err))
        {
            *lastStatus = err.empty() ? ("Could not load " + ioPath.filename().string()) : err;
            refreshDiagnostics(nullptr);
            return;
        }

        applyEdit("Load Kimodo Motion",
                  [loaded](Comp& c) {
                      c.SkeletonKind = loaded.SkeletonKind;
                      c.Core30Only = loaded.Core30Only;
                      c.DurationSeconds = std::clamp(loaded.DurationSeconds, 0.25f, 12.0f);
                      c.ModelFps = std::clamp(loaded.Fps, 15.0f, 60.0f);
                      c.Seed = loaded.Seed;
                      c.RealRobotRotations = loaded.RealRobotRotations;
                      c.PlaybackTime = 0.0f;
                  },
                  true, true, true);
        *lastStatus = "Loaded " + ioPath.filename().string() + " (" + std::to_string(loaded.Frames.size()) + " frames)";
        refreshDiagnostics(&loaded);
    };
    callbacks.OnConstraintsIo = [readComp, applyEdit, lastStatus, refreshDiagnostics](bool isLoad) {
        Comp cur{};
        if (!readComp(cur))
            return;
        const std::filesystem::path ioPath =
            ResolveKimodoExportPath(GetKimodoExportDir(), cur.GetConstraintsIoNameView(), "kimodo_constraints", ".json");

        std::string err;
        if (!isLoad)
        {
            if (SaveKimodoConstraintsFile(cur, ioPath, &err))
                *lastStatus = "Saved " + ioPath.filename().string();
            else
                *lastStatus = err.empty() ? "Constraint save failed" : err;
            refreshDiagnostics(nullptr);
            return;
        }

        Comp parsed = cur;
        if (!LoadKimodoConstraintsFile(ioPath, parsed, &err))
        {
            *lastStatus = err.empty() ? ("Could not load " + ioPath.filename().string()) : err;
            refreshDiagnostics(nullptr);
            return;
        }

        applyEdit("Load Kimodo Constraints",
                  [parsed](Comp& c) {
                      c.GizmoSpace = parsed.GizmoSpace;
                      c.DensePath = parsed.DensePath;
                      c.ShowOnlyCurrentConstraint = parsed.ShowOnlyCurrentConstraint;
                      c.WaypointEndX = parsed.WaypointEndX;
                      c.WaypointEndZ = parsed.WaypointEndZ;
                      c.UseHandConstraint = parsed.UseHandConstraint;
                      c.HandTargetX = parsed.HandTargetX;
                      c.HandTargetY = parsed.HandTargetY;
                      c.HandTargetZ = parsed.HandTargetZ;
                      c.ConstraintCount = parsed.ConstraintCount;
                      c.ActiveConstraintIndex = parsed.ActiveConstraintIndex;
                      c.DraftConstraint = parsed.DraftConstraint;
                      for (uint32 i = 0u; i < kMaxKimodoConstraints; ++i)
                          c.Constraints[i] = parsed.Constraints[i];
                  },
                  true, true, true);
        *lastStatus = "Loaded " + std::to_string(parsed.ConstraintCount) + " constraints from " + ioPath.filename().string();
        refreshDiagnostics(nullptr);
    };

    BuildKimodoMotionSections(ctx.Parent, "KimodoInspector", initialComp, callbacks, *refs);
    refreshDiagnostics(nullptr);

    InspectorUI::AddActionRowButtons(ctx.Parent, "km-inspector-footer-row", {
        {"Reset Defaults", "Restore default Kimodo Motion component parameters.", [applyEdit, lastStatus] {
            *lastStatus = "Restored defaults";
            applyEdit("Reset Kimodo Motion Defaults", [](Comp& c) { c = Comp{}; }, true, true, true);
        }},
    });
}

} // namespace GameEngine::KimodoMotion
