#include "NekoAnimatorInspector.h"

#include "ECS/ECSTemplates.h"
#include "ECS/World.h"
#include "ECS/WorldTemplateImplementations.inl"
#include "EditorChangeNotifications.h"
#include "InspectorRegistry.h"
#include "Inspectors/InspectorDragHelpers.h"
#include "Inspectors/InspectorUIHelpers.h"
#include "NekoAnimatorComponent.h"
#include "NekoAnimatorSections.h"
#include "UndoRedo/UndoRedoService.h"

#include <cstring>
#include <functional>
#include <memory>
#include <string>

namespace GameEngine::NekoAnimator
{
namespace
{

using Comp = Components::NekoAnimator;
using History = Editor::UndoRedoService;
using Snapshot = History::SnapshotTarget::Snapshot;

ECS::World* ResolveWorld(const InspectorContext& ctx)
{
    return ctx.GetWorld ? ctx.GetWorld() : ctx.World;
}

struct EditTarget
{
    ECS::World* World = nullptr;
    ECS::EntityHandle Entity{};
    Editor::EditorChangeNotifications* Notifications = nullptr;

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
    }
};

void ApplyEditWithUndo(const InspectorContext& ctx,
                       const std::shared_ptr<History::InteractiveEdit>& activeEdit,
                       const std::string& label,
                       const std::function<void(Comp&)>& mutate,
                       bool commit)
{
    ECS::World* world = ResolveWorld(ctx);
    if (!world || !ctx.Entity.IsValid() || !world->IsValid(ctx.Entity) || !world->HasComponent<Comp>(ctx.Entity))
        return;

    auto writeValue = [world, entity = ctx.Entity, mutate]() {
        if (const Comp* cur = world->GetComponent<Comp>(entity))
        {
            Comp next = *cur;
            mutate(next);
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
        return;
    }

    EditTarget target{world, ctx.Entity, ctx.ChangeNotifications};
    if (!*activeEdit)
    {
        *activeEdit = ctx.Undo->BeginInteractiveEdit(
            label,
            History::SnapshotTarget(target, EditTarget::Capture, EditTarget::Restore, EditTarget::Notify));
    }
    if (!*activeEdit)
    {
        writeValue();
        EditTarget::Notify(target, commit ? Editor::EditChangeKind::Commit : Editor::EditChangeKind::Preview);
        return;
    }
    if (commit)
    {
        writeValue();
        activeEdit->Commit();
        *activeEdit = History::InteractiveEdit{};
    }
    else
    {
        activeEdit->Preview([writeValue] { writeValue(); });
    }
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

    InspectorUI::AddInfoCard(
        ctx.Parent,
        "Humanoid pose timeline with analytical 2-bone IK, spatial pins, joint limits, hand shapes, "
        "springs, helper twist bones, and 10 clip action tools.");

    auto activeEdit = std::make_shared<History::InteractiveEdit>();
    InspectorDrag::AddToggleRow(
        ctx.Parent, "Enabled", compPtr->Enabled,
        [ctx, activeEdit](bool v) {
            ApplyEditWithUndo(ctx, activeEdit, "Toggle Neko Animator", [v](Comp& c) { c.Enabled = v; }, true);
        },
        "Enable or disable Neko Animator evaluation.");

    NekoSectionHost host;
    host.SectionKeyPrefix = "NekoAnimatorInspector";
    host.ResolveWorld = [ctx]() { return ResolveWorld(ctx); };
    host.ResolveEntity = [ctx](ECS::World*) { return ctx.Entity; };
    host.ReadComponent = [ctx]() -> Comp {
        ECS::World* w = ResolveWorld(ctx);
        if (w && ctx.Entity.IsValid() && w->IsValid(ctx.Entity))
        {
            if (const Comp* c = w->GetComponent<Comp>(ctx.Entity))
                return *c;
        }
        return Comp{};
    };
    host.ApplyEdit = [ctx, activeEdit](const std::string& label, const std::function<void(Comp&)>& mutate, bool commit) {
        ApplyEditWithUndo(ctx, activeEdit, label, mutate, commit);
    };
    BuildNekoAnimatorSections(ctx.Parent, host);
}

} // namespace GameEngine::NekoAnimator
