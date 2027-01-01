#include "Components/Hierarchy.h"
#include "Components/Transform.h"
#include "Engine/Rendering/WindVolumeResolver.h"
#include "IslandTools.h"
#include "UI/Controls/Dropdown.h"
#include "WindECS/Systems/SceneWindSystem.h"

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

namespace
{
void SetInitialClimate(const InspectorContext& context, Comp& island)
{
    auto* world = ResolveWorld(context);
    island.Values[Setting::BaseBearing] = glm::radians(34.f);
    island.Values[Setting::BaseTide] = island.Values[0];
    world->Query<ECS::Read<Components::ShadelandOcean>, ECS::Read<Components::Parent>>().Each(
        [&](ECS::EntityHandle, const Components::ShadelandOcean& ocean, const Components::Parent& parent)
        {
            if (parent.Entity == context.Entity)
                island.Values[Setting::BaseTide] = ocean.Values[0];
        });
    if (auto* pose = world->GetComponent<Components::WorldTransform>(context.Entity))
    {
        auto point = pose->GetPosition();
        auto gust = WindECS::SceneWindQuery(*world).SampleNow(point);
        auto wind = Engine::Renderer::WindVolumeResolver::ResolveAt(*world, point, {gust.x, gust.y, gust.z});
        const auto& basis = pose->Basis.GetGLM();
        if (std::abs(glm::determinant(basis)) > 1e-12f)
        {
            auto v = glm::inverse(basis) * glm::vec3(wind.VelocityX, wind.VelocityY, wind.VelocityZ);
            if (std::hypot(v.x, v.z) > 1e-6f)
                island.Values[Setting::BaseBearing] = std::atan2(-v.z, v.x);
        }
    }
}

void AddGenerationControls(const InspectorContext& context, const Comp& island)
{
    auto* preset = InspectorUI::AddDropdownRow(context.Parent, "Landscape", {{"tropical", "Tropical"}, {"highlands", "Highlands"}}, island.Values[Setting::Highlands] > .5f ? 1 : 0,
                                               "Regenerate this seed with a new landscape and clear its strokes. Undo restores the previous landscape.");
    preset->SetOnValueChanged([context](const std::string& value) {
        const auto regenerate = [context, alpine = value == "highlands"](Comp& item) {
            if (alpine == (item.Values[Setting::Highlands] > .5f))
                return;
            item.Values[Setting::Highlands] = alpine;
            item.Values[Setting::SnowLine] = alpine ? 19 : 38;
            item.Values[Setting::Lakes] = alpine ? 1 : 0;
            item.Revision = 0;
            SetInitialClimate(context, item);
        };
        ApplyPreviewOrCommit(context, std::make_shared<History::InteractiveEdit>(), "Change Island Landscape", true, regenerate);
    });
    const auto erode = [context] {
        for (auto* plugin : Plugins::EnginePluginRegistry::Get().GetEnabledPlugins())
        {
            if (std::string_view(plugin->GetDescriptor().Id) != "shadeland")
                continue;
            const auto runoff = [context, plugin](Comp& item) {
                Comp climate = item;
                SetInitialClimate(context, climate);
                item.Revision = static_cast<IslandPlugin*>(plugin)->Erode(item.Revision, climate.Values[Setting::BaseTide], item.Values[Setting::Wild]);
            };
            ApplyPreviewOrCommit(context, std::make_shared<History::InteractiveEdit>(), "Erode Island", true, runoff);
            break;
        }
    };
    InspectorUI::AddActionButton(context.Parent, "inspector-row", "Erode", erode,
                                 "Cut gullies where rain collects. Each pass is one undo step.");
    std::vector<Dropdown::Option> looks;
    for (const auto& look : kLooks)
        looks.push_back({look.Name, look.Name});
    auto* choice = InspectorUI::AddDropdownRow(context.Parent, "Lighting look", looks, int(island.Values[Setting::Look]),
        "Scene follows the weather clock. A look sets the painted palette. Scene lights and wind retain control.");
    choice->SetOnValueChanged([context](const std::string& value) {
        for (size_t i = 0; i < std::size(kLooks); ++i)
        {
            if (kLooks[i].Name != value)
                continue;
            const auto select = [i](Comp& item) {
                item.Values[Setting::Look] = float(i);
                item.Values[Setting::Mist] = kLooks[i].Mist;
            };
            ApplyPreviewOrCommit(context, std::make_shared<History::InteractiveEdit>(), "Change Island Lighting", true, select);
            break;
        }
    });
}
} // namespace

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
    const auto change = [context, edit](int value, bool commit)
    {
        ApplyPreviewOrCommit(context, edit, "Change Island Seed", commit, [value, context](Comp& item)
                             {
            const auto seed = static_cast<uint32_t>(std::clamp(value, 1, 1000000000));
            if (item.Seed == seed)
                return;
            item.Seed = seed;
            SetInitialClimate(context,item);
            item.Revision = 0; });
    };
    seed->SetOnValueChanged([change](int v) { change(v, true); });
    InspectorUI::AddFieldRow(context.Parent, "Seed", std::move(seed),
        "Generate a new island and clear strokes. Tropical seed 1 restores the original island.");
    AddGenerationControls(context, *island);
    AddBrushControls(Section(context.Parent, "Scene View brush"));
    UIElement* body = nullptr;
    std::string_view previous;
    for (size_t i = 0; i < std::size(kParameters); ++i)
    {
        const std::string_view key = kParameters[i].Key;
        if (i == Setting::Highlands || (i >= Setting::BaseBearing && i <= Setting::Look) || (island->Layout && i < 14) || key == "sunAzimuth" || key == "sunElevation" ||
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
