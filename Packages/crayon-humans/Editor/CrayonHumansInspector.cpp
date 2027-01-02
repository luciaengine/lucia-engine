#include "CrayonHumansInspector.h"

#include "Assets/AssetManager.h"
#include "Core/Engine.h"
#include "CrayonCharacterComponent.h"
#include "CrayonCharacterPreset.h"
#include "ECS/ECSTemplates.h"
#include "ECS/World.h"
#include "ECS/WorldTemplateImplementations.inl"
#include "EditorChangeNotifications.h"
#include "InspectorRegistry.h"
#include "Inspectors/InspectorDragHelpers.h"
#include "Inspectors/InspectorUIHelpers.h"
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

namespace GameEngine::CrayonHumans
{
namespace
{

using Comp = Components::CrayonCharacter;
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
    const std::string fullKey = "CrayonHumans/" + std::string(key);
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
                    const std::function<void(Comp&)>& mutate)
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
        return;
    }
    EditTarget target{world, ctx.Entity, ctx.ChangeNotifications, {}};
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
                    std::function<void(Comp&, float)> setter)
{
    auto edit = std::make_shared<History::InteractiveEdit>();
    auto apply = [ctx, edit, label, setter](float value, bool commit) {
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
            return;
        }
        EditTarget target{world, ctx.Entity, ctx.ChangeNotifications, {}};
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

void ApplyArchetypePreset(Comp& c, int index)
{
    const auto presets = GetBuiltInCrayonPresets();
    const std::size_t safe = std::min<std::size_t>(std::max(0, index), presets.size() - 1u);
    const CrayonBodySculptParams sculpt = presets[safe].ToSculptParams();
    c.ArchetypeIndex = static_cast<std::uint8_t>(safe);
    c.TargetRestPose = static_cast<std::uint8_t>(presets[safe].RestPose);
    c.HeightMeters = sculpt.HeightMeters;
    c.HeadScale = sculpt.HeadScale;
    c.ShoulderWidth = sculpt.ShoulderWidth;
    c.ArmLength = sculpt.ArmLength;
    c.LegLength = sculpt.LegLength;
}

std::string WriteSidecarFile(const Comp& c)
{
    const auto presets = GetBuiltInCrayonPresets();
    const auto& preset = presets[std::min<std::size_t>(c.ArchetypeIndex, presets.size() - 1u)];
    CrayonAttributionInfo info;
    info.Title = preset.DisplayName;
    info.License = preset.AttributionLicense;
    info.Modified = true;
    const std::string json = WriteAttributionSidecar(info);

    const std::filesystem::path dir =
        EngineCore::GetInstance().GetAssetManager().GetAssetRoot() / "Exports" / "CrayonHumans";
    std::error_code ec;
    std::filesystem::create_directories(dir, ec);
    const std::filesystem::path outPath = dir / (preset.Id + ".attribution.json");
    std::ofstream out(outPath, std::ios::binary | std::ios::trunc);
    if (!out.is_open())
        return "Export failed: could not write sidecar.";
    out.write(json.data(), static_cast<std::streamsize>(json.size()));
    return "Exported " + outPath.filename().string();
}

} // namespace

void BuildCrayonHumansInspector(const InspectorContext& ctx)
{
    ECS::World* world = ResolveWorld(ctx);
    if (!ctx.Parent || !world || !ctx.Entity.IsValid() || !world->IsValid(ctx.Entity))
        return;
    const Comp* compPtr = world->GetComponent<Comp>(ctx.Entity);
    if (!compPtr)
        return;
    const Comp comp = *compPtr;

    InspectorDrag::AddToggleRow(
        ctx.Parent, "Enabled", comp.Enabled,
        [ctx](bool v) { ApplyImmediate(ctx, "Toggle Crayon Character", [v](Comp& c) { c.Enabled = v; }); },
        "Enable or disable live stylized proportion sculpting and preview posing.");

    const auto presets = GetBuiltInCrayonPresets();
    std::vector<Dropdown::Option> archetypeOpts;
    for (std::size_t i = 0; i < presets.size(); ++i)
        archetypeOpts.push_back({std::to_string(i), presets[i].DisplayName});

    if (Dropdown* dd = InspectorUI::AddDropdownRow(
            ctx.Parent, "Archetype", archetypeOpts, static_cast<int>(comp.ArchetypeIndex),
            "Apply one of the 5 stylized body proportion presets."))
    {
        dd->SetOnValueChanged([ctx](const std::string& val) {
            int idx = 0;
            try { idx = std::stoi(val); } catch (...) { idx = 0; }
            ApplyImmediate(ctx, "Apply Crayon Archetype", [idx](Comp& c) { ApplyArchetypePreset(c, idx); });
            if (ctx.RequestInspectorRefresh)
                ctx.RequestInspectorRefresh();
        });
    }

    const std::vector<Dropdown::Option> restOpts = {{"0", "A-Pose"}, {"1", "T-Pose"}};
    if (Dropdown* dd = InspectorUI::AddDropdownRow(
            ctx.Parent, "Target Rest Pose", restOpts, static_cast<int>(comp.TargetRestPose),
            "Normalize rest arms between A-pose and T-pose."))
    {
        dd->SetOnValueChanged([ctx](const std::string& val) {
            const std::uint8_t rp = (val == "1") ? 1u : 0u;
            ApplyImmediate(ctx, "Change Target Rest Pose", [rp](Comp& c) { c.TargetRestPose = rp; });
        });
    }

    const std::vector<Dropdown::Option> poseOpts = {
        {"0", "Idle"}, {"1", "HeroStand"}, {"2", "CasualWave"}, {"3", "WalkPreview"}, {"4", "Victory"},
    };
    if (Dropdown* dd = InspectorUI::AddDropdownRow(
            ctx.Parent, "Preview Pose", poseOpts, static_cast<int>(comp.PreviewPose),
            "Built-in preview posture driven onto the rig."))
    {
        dd->SetOnValueChanged([ctx](const std::string& val) {
            int idx = 0;
            try { idx = std::stoi(val); } catch (...) { idx = 0; }
            const auto p = static_cast<std::uint8_t>(std::clamp(idx, 0, 4));
            ApplyImmediate(ctx, "Change Preview Pose", [p](Comp& c) { c.PreviewPose = p; });
        });
    }

    if (Foldout* sec = AddSection(ctx.Parent, "sculpt", "Body Sculpt & Proportions", true))
    {
        UIElement* body = sec->GetContentContainer();
        AddFloatSlider(body, ctx, "Height", comp.HeightMeters, 0.70f, 2.50f, 1.68f, "Overall character height.", "m", [](Comp& c, float v) { c.HeightMeters = v; });
        AddFloatSlider(body, ctx, "Head Scale", comp.HeadScale, 0.65f, 2.10f, 1.15f, "Stylized head scale multiplier.", "x", [](Comp& c, float v) { c.HeadScale = v; });
        AddFloatSlider(body, ctx, "Neck Length", comp.NeckLength, 0.65f, 1.50f, 1.0f, "Neck height proportion.", "x", [](Comp& c, float v) { c.NeckLength = v; });
        AddFloatSlider(body, ctx, "Shoulder Width", comp.ShoulderWidth, 0.70f, 1.45f, 0.98f, "Upper torso width scale.", "x", [](Comp& c, float v) { c.ShoulderWidth = v; });
        AddFloatSlider(body, ctx, "Chest Depth", comp.ChestDepth, 0.70f, 1.45f, 1.0f, "Chest front-to-back depth.", "x", [](Comp& c, float v) { c.ChestDepth = v; });
        AddFloatSlider(body, ctx, "Waist Width", comp.WaistWidth, 0.70f, 1.45f, 1.0f, "Mid-torso width.", "x", [](Comp& c, float v) { c.WaistWidth = v; });
        AddFloatSlider(body, ctx, "Hip Width", comp.HipWidth, 0.70f, 1.45f, 1.0f, "Pelvis width scale.", "x", [](Comp& c, float v) { c.HipWidth = v; });
        AddFloatSlider(body, ctx, "Arm Length", comp.ArmLength, 0.65f, 1.40f, 1.0f, "Upper and lower arm length.", "x", [](Comp& c, float v) { c.ArmLength = v; });
        AddFloatSlider(body, ctx, "Leg Length", comp.LegLength, 0.65f, 1.40f, 1.0f, "Upper and lower leg length.", "x", [](Comp& c, float v) { c.LegLength = v; });
        AddFloatSlider(body, ctx, "Limb Bulk", comp.LimbBulk, 0.65f, 1.55f, 1.0f, "Limb thickness multiplier.", "x", [](Comp& c, float v) { c.LimbBulk = v; });
        AddFloatSlider(body, ctx, "Hand / Foot Scale", comp.HandFootScale, 0.70f, 1.65f, 1.0f, "Extremity scale multiplier.", "x", [](Comp& c, float v) { c.HandFootScale = v; });
    }

    if (Foldout* sec = AddSection(ctx.Parent, "style", "Shading & Cloth Presets", true))
    {
        UIElement* body = sec->GetContentContainer();
        const std::vector<Dropdown::Option> styleOpts = {
            {"0", "Matte Clay"}, {"1", "Toon Rim"}, {"2", "Crayon Hatch"},
        };
        if (Dropdown* dd = InspectorUI::AddDropdownRow(
                body, "Shading Style", styleOpts, static_cast<int>(comp.ShadingStyle),
                "Surface shading look preset."))
        {
            dd->SetOnValueChanged([ctx](const std::string& val) {
                int idx = 0;
                try { idx = std::stoi(val); } catch (...) { idx = 0; }
                const auto styles = GetBuiltInCrayonStylePresets();
                const auto& sp = styles[std::min<std::size_t>(std::max(0, idx), styles.size() - 1u)];
                ApplyImmediate(ctx, "Change Shading Style", [sp, idx](Comp& c) {
                    c.ShadingStyle = static_cast<std::uint8_t>(std::clamp(idx, 0, 2));
                    c.RimIntensity = sp.RimIntensity;
                    c.HatchDensity = sp.HatchDensity;
                    c.ClothStiffness = sp.ClothStiffness;
                    c.ClothDrape = sp.ClothDrape;
                    c.ClothDamping = sp.ClothDamping;
                });
                if (ctx.RequestInspectorRefresh)
                    ctx.RequestInspectorRefresh();
            });
        }
        AddFloatSlider(body, ctx, "Rim Intensity", comp.RimIntensity, 0.0f, 1.0f, 0.18f, "Stylized rim highlight strength.", "", [](Comp& c, float v) { c.RimIntensity = v; });
        AddFloatSlider(body, ctx, "Hatch Density", comp.HatchDensity, 2.0f, 32.0f, 8.0f, "Cross-hatch line density.", "", [](Comp& c, float v) { c.HatchDensity = v; });
        AddFloatSlider(body, ctx, "Cloth Stiffness", comp.ClothStiffness, 0.0f, 1.0f, 0.48f, "Garment stretch resistance.", "", [](Comp& c, float v) { c.ClothStiffness = v; });
        AddFloatSlider(body, ctx, "Cloth Drape", comp.ClothDrape, 0.0f, 1.0f, 0.62f, "Garment drape looseness.", "", [](Comp& c, float v) { c.ClothDrape = v; });
        AddFloatSlider(body, ctx, "Cloth Damping", comp.ClothDamping, 0.0f, 1.0f, 0.35f, "Garment motion damping.", "", [](Comp& c, float v) { c.ClothDamping = v; });
    }

    if (Foldout* sec = AddSection(ctx.Parent, "attribution", "CC BY 4.0 Attribution", true))
    {
        UIElement* body = sec->GetContentContainer();
        const auto& preset = presets[std::min<std::size_t>(comp.ArchetypeIndex, presets.size() - 1u)];
        CrayonAttributionInfo info;
        info.Title = preset.DisplayName;
        info.License = preset.AttributionLicense;
        info.Modified = true;
        Label* status = InspectorUI::AddReadoutRow(body, "License Notice", nullptr, FormatAttributionNotice(info), nullptr);
        InspectorUI::AddActionButton(
            body, "crayon-sidecar-row", "Export Attribution Sidecar",
            [ctx, status] {
                ECS::World* w = ResolveWorld(ctx);
                if (w && ctx.Entity.IsValid() && w->IsValid(ctx.Entity))
                    if (const Comp* c = w->GetComponent<Comp>(ctx.Entity); c && status)
                        status->SetText(WriteSidecarFile(*c));
            },
            "Write a CC BY 4.0 attribution JSON sidecar next to exported assets.");
    }
}

} // namespace GameEngine::CrayonHumans
