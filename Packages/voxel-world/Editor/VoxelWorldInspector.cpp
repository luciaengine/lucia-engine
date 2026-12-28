#include "VoxelWorldInspector.h"

#include "VoxelWorldComponent.h"

#include "ECS/ECSTemplates.h"
#include "ECS/World.h"
#include "ECS/WorldTemplateImplementations.inl"
#include "EditorChangeNotifications.h"
#include "InspectorRegistry.h"
#include "Inspectors/InspectorDragHelpers.h"
#include "Inspectors/InspectorUIHelpers.h"
#include "UI/Controls/Button.h"
#include "UI/Controls/Dropdown.h"
#include "UI/Controls/Foldout.h"
#include "UI/Controls/IntField.h"
#include "UI/Controls/Label.h"
#include "UI/Controls/Toggle.h"
#include "UndoRedo/UndoRedoService.h"

#include <algorithm>
#include <cmath>
#include <cstring>
#include <functional>
#include <map>
#include <memory>
#include <string>
#include <string_view>
#include <vector>

namespace GameEngine::VoxelWorldEditor
{
namespace
{

using Comp = Components::VoxelWorldVolume;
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

    const std::string fullKey = "VoxelWorldVolume/" + std::string(key);
    bool& expanded = SectionExpanded(fullKey, expandedByDefault);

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

struct ComponentEditTarget
{
    ECS::World* World = nullptr;
    ECS::EntityHandle Entity{};
    Editor::EditorChangeNotifications* Notifications = nullptr;
    std::function<void()> RequestRefresh;

    bool IsValid() const
    {
        return World && Entity.IsValid() && World->IsValid(Entity) && World->HasComponent<Comp>(Entity);
    }

    static bool Capture(const ComponentEditTarget& target, Snapshot& outBytes)
    {
        if (!target.IsValid())
            return false;
        const Comp* comp = target.World->GetComponent<Comp>(target.Entity);
        if (!comp)
            return false;
        outBytes.resize(sizeof(Comp));
        std::memcpy(outBytes.data(), comp, sizeof(Comp));
        return true;
    }

    static bool Restore(const ComponentEditTarget& target, const Snapshot& bytes)
    {
        if (!target.IsValid() || bytes.size() != sizeof(Comp))
            return false;
        Comp restored{};
        std::memcpy(&restored, bytes.data(), sizeof(Comp));
        Components::SanitizeVoxelWorldVolume(restored);
        target.World->AddComponentImmediate(target.Entity, restored);
        return true;
    }

    static void Notify(const ComponentEditTarget& target, Editor::EditChangeKind kind)
    {
        if (target.Notifications && target.World && target.Entity.IsValid())
            target.Notifications->NotifyComponentChange<Comp>(target.World, target.Entity, kind);
        if (kind == Editor::EditChangeKind::UndoRedo && target.RequestRefresh)
            target.RequestRefresh();
    }
};

struct EditSession
{
    std::shared_ptr<History::InteractiveEdit> Active;
    History* Undo = nullptr;
    ComponentEditTarget Target{};

    Comp Read() const
    {
        if (const Comp* comp = Target.IsValid() ? Target.World->GetComponent<Comp>(Target.Entity) : nullptr)
            return *comp;
        return Comp{};
    }

    void ApplyRaw(const Comp& value, Editor::EditChangeKind kind) const
    {
        if (!Target.IsValid())
            return;
        Comp sanitized = value;
        Components::SanitizeVoxelWorldVolume(sanitized);
        Target.World->AddComponentImmediate(Target.Entity, sanitized);
        if (Target.Notifications)
            Target.Notifications->NotifyComponentChange<Comp>(Target.World, Target.Entity, kind);
    }

    void Begin(const std::string& label)
    {
        if (!Undo || (Active && *Active))
            return;
        History::SnapshotTarget target(
            Target,
            &ComponentEditTarget::Capture,
            &ComponentEditTarget::Restore,
            &ComponentEditTarget::Notify);
        *Active = Undo->BeginInteractiveEdit(label, std::move(target));
    }

    void Preview(const std::string& label, const std::function<void(Comp&)>& mutate)
    {
        if (!Target.IsValid())
            return;
        Begin(label);
        Comp next = Read();
        mutate(next);
        Components::SanitizeVoxelWorldVolume(next);
        if (Active && *Active)
        {
            Active->Preview([this, next] {
                if (Target.IsValid())
                    Target.World->AddComponentImmediate(Target.Entity, next);
            });
        }
        else
        {
            ApplyRaw(next, Editor::EditChangeKind::Preview);
        }
    }

    void Commit(const std::string& label, const std::function<void(Comp&)>& mutate)
    {
        if (!Target.IsValid())
            return;
        Begin(label);
        Comp next = Read();
        mutate(next);
        Components::SanitizeVoxelWorldVolume(next);
        if (Active && *Active)
        {
            Active->Preview([this, next] {
                if (Target.IsValid())
                    Target.World->AddComponentImmediate(Target.Entity, next);
            });
            Active->Commit();
        }
        else
        {
            ApplyRaw(next, Editor::EditChangeKind::Commit);
        }
    }

    void CommitImmediate(const std::string& label, const std::function<void(Comp&)>& mutate)
    {
        if (!Target.IsValid())
            return;
        if (Undo)
        {
            History::SnapshotTarget target(
                Target,
                &ComponentEditTarget::Capture,
                &ComponentEditTarget::Restore,
                &ComponentEditTarget::Notify);
            auto edit = Undo->BeginInteractiveEdit(label, std::move(target));
            Comp next = Read();
            mutate(next);
            Components::SanitizeVoxelWorldVolume(next);
            edit.Preview([this, next] {
                if (Target.IsValid())
                    Target.World->AddComponentImmediate(Target.Entity, next);
            });
            edit.Commit();
        }
        else
        {
            Comp next = Read();
            mutate(next);
            ApplyRaw(next, Editor::EditChangeKind::Commit);
        }
    }
};

void AddClampedIntRow(UIElement* parent,
                      const std::string& label,
                      int initial,
                      int minVal,
                      int maxVal,
                      int defaultVal,
                      const char* tooltip,
                      const std::shared_ptr<EditSession>& session,
                      const std::string& editLabel,
                      std::function<void(Comp&, int)> assign)
{
    if (IntField* field = InspectorDrag::AddIntRowWithDrag(
            parent,
            label,
            initial,
            [session, editLabel, minVal, maxVal, assign](int v) {
                const int clamped = std::clamp(v, minVal, maxVal);
                session->Preview(editLabel, [assign, clamped](Comp& c) { assign(c, clamped); });
            },
            [session, editLabel, minVal, maxVal, assign](int v) {
                const int clamped = std::clamp(v, minVal, maxVal);
                session->Commit(editLabel, [assign, clamped](Comp& c) { assign(c, clamped); });
            },
            defaultVal,
            tooltip))
    {
        field->SetRange(minVal, maxVal);
    }
}

} // namespace

void BuildVoxelWorldVolumeInspector(const InspectorContext& ctx)
{
    if (!ctx.Parent)
        return;

    ECS::World* world = ResolveWorld(ctx);
    if (!world || !ctx.Entity.IsValid() || !world->HasComponent<Comp>(ctx.Entity))
        return;

    const Comp current = *world->GetComponent<Comp>(ctx.Entity);
    const Comp defaults{};

    auto session = std::make_shared<EditSession>();
    session->Active = std::make_shared<History::InteractiveEdit>();
    session->Undo = ctx.Undo;
    session->Target.World = world;
    session->Target.Entity = ctx.Entity;
    session->Target.Notifications = ctx.ChangeNotifications;
    session->Target.RequestRefresh = ctx.RequestInspectorRefresh;

    if (Foldout* terrainSection = AddSection(ctx.Parent, "Terrain", "Terrain Volume", true))
    {
        UIElement* body = terrainSection->GetContentContainer();

        AddClampedIntRow(
            body, "Seed", current.Seed, 1, 999999, defaults.Seed,
            "Deterministic seed for voxel terrain generation.",
            session, "Voxel Volume: Seed",
            [](Comp& c, int v) { c.Seed = v; });

        const std::vector<Dropdown::Option> presetOptions = {
            {"0", "Hills"},
            {"1", "Caves"},
            {"2", "Terrace"},
            {"3", "Islands"},
        };
        if (Dropdown* dropdown = InspectorUI::AddDropdownRow(
                body,
                "Terrain Preset",
                presetOptions,
                static_cast<int>(current.TerrainPreset),
                "Selects the procedural 3D terrain generator preset."))
        {
            dropdown->SetOnValueChanged([session](const std::string& value) {
                int parsed = 0;
                if (value == "1")
                    parsed = 1;
                else if (value == "2")
                    parsed = 2;
                else if (value == "3")
                    parsed = 3;
                session->CommitImmediate("Voxel Volume: Terrain Preset", [parsed](Comp& c) {
                    c.TerrainPreset = static_cast<Components::VoxelTerrainPreset>(parsed);
                });
            });
        }

        AddClampedIntRow(
            body, "Width", current.Width, 16, 64, defaults.Width,
            "Volume width in voxels (16..64).",
            session, "Voxel Volume: Width",
            [](Comp& c, int v) { c.Width = v; });

        AddClampedIntRow(
            body, "Height", current.Height, 16, 64, defaults.Height,
            "Volume height in voxels (16..64).",
            session, "Voxel Volume: Height",
            [](Comp& c, int v) { c.Height = v; });

        AddClampedIntRow(
            body, "Depth", current.Depth, 16, 64, defaults.Depth,
            "Volume depth in voxels (16..64).",
            session, "Voxel Volume: Depth",
            [](Comp& c, int v) { c.Depth = v; });
    }

    if (Foldout* meshingSection = AddSection(ctx.Parent, "Meshing", "Surface & Meshing", true))
    {
        UIElement* body = meshingSection->GetContentContainer();

        auto scaleRow = InspectorDrag::AddFloatSliderRow(
            body,
            "Voxel Scale",
            current.VoxelScale,
            0.1f,
            4.0f,
            [session](float v) {
                session->Preview("Voxel Volume: Voxel Scale", [v](Comp& c) { c.VoxelScale = v; });
            },
            [session](float v) {
                session->Commit("Voxel Volume: Voxel Scale", [v](Comp& c) { c.VoxelScale = v; });
            },
            "World-space size of one voxel cell in meters.",
            "m");
        InspectorDrag::SetupLabelDragSlider(
            scaleRow.Label, scaleRow.Slider, nullptr, nullptr, defaults.VoxelScale);

        auto thresholdRow = InspectorDrag::AddFloatSliderRow(
            body,
            "Surface Threshold",
            current.SurfaceThreshold,
            0.05f,
            0.95f,
            [session](float v) {
                session->Preview("Voxel Volume: Surface Threshold", [v](Comp& c) { c.SurfaceThreshold = v; });
            },
            [session](float v) {
                session->Commit("Voxel Volume: Surface Threshold", [v](Comp& c) { c.SurfaceThreshold = v; });
            },
            "Controls elevation bias and solid density cutoff.");
        InspectorDrag::SetupLabelDragSlider(
            thresholdRow.Label, thresholdRow.Slider, nullptr, nullptr, defaults.SurfaceThreshold);

        InspectorDrag::AddToggleRow(
            body,
            "Greedy Meshing",
            current.GreedyMeshing,
            [session](bool enabled) {
                session->CommitImmediate("Voxel Volume: Greedy Meshing", [enabled](Comp& c) {
                    c.GreedyMeshing = enabled;
                });
            },
            "Merge adjacent coplanar faces of identical material and AO to reduce triangle count.");

        InspectorDrag::AddToggleRow(
            body,
            "Generate Collider",
            current.GenerateCollider,
            [session](bool enabled) {
                session->CommitImmediate("Voxel Volume: Generate Collider", [enabled](Comp& c) {
                    c.GenerateCollider = enabled;
                });
            },
            "Build and sync a static triangle-mesh physics collider when physics is active.");
    }

    if (UIElement* actionRow = InspectorUI::AddRow(ctx.Parent))
    {
        auto resetBtn = std::make_unique<Button>();
        resetBtn->AddClass("small");
        resetBtn->AddClass("secondary");
        resetBtn->SetText("Reset Defaults");
        resetBtn->SetTooltip("Restore all Voxel World Volume fields to their default values.");
        resetBtn->SetOnClick([session, requestRefresh = ctx.RequestInspectorRefresh](UIEvent&) {
            session->CommitImmediate("Voxel Volume: Reset Defaults", [](Comp& c) { c = Comp{}; });
            if (requestRefresh)
                requestRefresh();
        });
        actionRow->AddChild(std::move(resetBtn));
    }
}

} // namespace GameEngine::VoxelWorldEditor
