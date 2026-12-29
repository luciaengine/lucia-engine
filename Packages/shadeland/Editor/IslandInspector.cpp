#include "IslandTools.h"

#include "ECS/ECSTemplates.h"
#include "ECS/World.h"
#include "ECS/WorldTemplateImplementations.inl"
#include "EditorChangeNotifications.h"
#include "Inspectors/InspectorDragHelpers.h"
#include "Inspectors/InspectorUIHelpers.h"
#include "UI/Controls/Foldout.h"
#include "UI/Controls/IntField.h"
#include "UndoRedo/UndoRedoService.h"

#include <algorithm>
#include <cstring>
#include <memory>

namespace GameEngine::Shadeland
{
namespace
{
using Comp = Components::ShadelandIsland;
using History = Editor::UndoRedoService;
using Snapshot = History::SnapshotTarget::Snapshot;

ECS::World* ResolveWorld(const InspectorContext& ctx)
{
    return ctx.GetWorld ? ctx.GetWorld() : ctx.World;
}

template <class Comp>
struct ComponentEditTarget
{
    ECS::World* World = nullptr;
    ECS::EntityHandle Entity{};
    Editor::EditorChangeNotifications* Notifications = nullptr;

    bool IsValid() const
    {
        return World && Entity.IsValid() && World->IsValid(Entity) && World->HasComponent<Comp>(Entity);
    }

    static bool Capture(const ComponentEditTarget& target, Snapshot& bytes)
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

    static bool Restore(const ComponentEditTarget& target, const Snapshot& bytes)
    {
        if (!target.IsValid() || bytes.size() != sizeof(Comp))
            return false;
        Comp restored{};
        std::memcpy(&restored, bytes.data(), sizeof(Comp));
        target.World->AddComponentImmediate(target.Entity, restored);
        return true;
    }

    static void Notify(const ComponentEditTarget& target, Editor::EditChangeKind kind)
    {
        if (target.Notifications)
            target.Notifications->NotifyComponentChange<Comp>(target.World, target.Entity, kind);
    }
};

template <class Comp = Components::ShadelandIsland, class Mutate>
void ApplyPreviewOrCommit(const InspectorContext& ctx,
                          const std::shared_ptr<History::InteractiveEdit>& edit,
                          const std::string& label,
                          bool commit,
                          Mutate mutate)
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

    using Target = ComponentEditTarget<Comp>;
    Target target{world, ctx.Entity, ctx.ChangeNotifications};
    if (!*edit)
    {
        *edit = ctx.Undo->BeginInteractiveEdit(
            label,
            History::SnapshotTarget(target, Target::Capture,
                                    Target::Restore, Target::Notify));
    }
    if (!*edit)
    {
        writeValue();
        Target::Notify(target, commit ? Editor::EditChangeKind::Commit : Editor::EditChangeKind::Preview);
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
}

UIElement* Section(UIElement* parent, const char* title)
{
    auto section = std::make_unique<Foldout>();
    section->SetTitle(title);
    section->AddClass("rp-foldout");
    section->AddClass("inspector-component-section");
    section->SetExpanded(true);
    auto* body = section->GetContentContainer();
    parent->AddChild(std::move(section));
    return body;
}

template <class Comp = Components::ShadelandIsland>
void AddSetting(UIElement* body, const InspectorContext& context, size_t index, float value, size_t first = 0)
{
    const auto& parameter = kParameters[index];
    auto edit = std::make_shared<History::InteractiveEdit>();
    const auto apply = [context, edit, index, first](float next, bool commit) {
        const auto& field = kParameters[index];
        ApplyPreviewOrCommit<Comp>(context, edit, std::string("Change ") + field.Label, commit,
            [index, first, next, &field](Comp& island) {
                island.Values[index - first] = std::clamp(next, field.Minimum, field.Maximum);
            });
    };
    const auto row = InspectorDrag::AddFloatSliderRow(body, parameter.Label, value, parameter.Minimum,
        parameter.Maximum, [apply](float v) { apply(v, false); }, [apply](float v) { apply(v, true); });
    row.Slider->SetOnCancel([edit] { if (*edit) edit->Cancel(); });
    InspectorDrag::SetupLabelDragSlider(row.Label, row.Slider, nullptr, nullptr, parameter.Default);
}
}

void CommitStroke(const InspectorContext& context, uint64_t revision)
{
    ApplyPreviewOrCommit(context, std::make_shared<History::InteractiveEdit>(), "Edit Shadeland Island", true,
                         [revision](Comp& island) { island.Revision = revision; });
}

template <class T>
void BuildEnvironmentInspector(const InspectorContext& context)
{
    auto* world = ResolveWorld(context);
    if (!world || !context.Parent || !world->IsValid(context.Entity))
        return;
    if (const auto* part = world->GetComponent<T>(context.Entity))
        for (size_t i = 0; i < part->Values.size(); ++i)
            AddSetting<T>(context.Parent, context, i + T::First, part->Values[i], T::First);
}

void BuildOceanInspector(const InspectorContext& context)
{
    BuildEnvironmentInspector<Components::ShadelandOcean>(context);
}

void BuildSkyInspector(const InspectorContext& context)
{
    BuildEnvironmentInspector<Components::ShadelandSky>(context);
}

void BuildInspector(const InspectorContext& context)
{
    auto* world = ResolveWorld(context);
    if (!world || !context.Parent || !world->IsValid(context.Entity))
        return;
    const auto* island = world->GetComponent<Comp>(context.Entity);
    if (!island)
        return;
    auto seed = std::make_unique<IntField>();
    seed->SetRange(1, 1000000000);
    seed->SetValueWithoutNotify(static_cast<int>(island->Seed));
    auto edit = std::make_shared<History::InteractiveEdit>();
    const auto change = [context, edit](int value, bool commit) {
        ApplyPreviewOrCommit(context, edit, "Change Island Seed", commit, [value](Comp& item) {
            const auto seed = static_cast<uint32_t>(std::clamp(value, 1, 1000000000));
            if (item.Seed == seed)
                return;
            item.Seed = seed;
            item.Revision = 0;
        });
    };
    seed->SetOnValueChanged([change](int v) { change(v, true); });
    InspectorUI::AddFieldRow(context.Parent, "Seed", std::move(seed),
        "Generate a new island and clear strokes. Seed 1 restores the original island.");
    AddBrushControls(Section(context.Parent, "Scene View brush"));
    UIElement* body = nullptr;
    std::string_view previous;
    for (size_t i = 0; i < std::size(kParameters); ++i)
    {
        const std::string_view key = kParameters[i].Key;
        if ((island->Layout && i < 14) || key == "sunAzimuth" || key == "sunElevation" ||
            key == "wind" || key == "ink" || key == "wash" || key == "grain")
            continue;
        if (previous != kParameters[i].Group)
        {
            previous = kParameters[i].Group;
            body = Section(context.Parent, kParameters[i].Group);
        }
        AddSetting(body, context, i, island->Values[i]);
    }
}
}
