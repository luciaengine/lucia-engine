#include "AlltagObjectInspector.h"

#include "AlltagCatalog.h"
#include "AlltagComponent.h"
#include "AlltagMeshBuilder.h"
#include "ECS/ECSTemplates.h"
#include "ECS/World.h"
#include "ECS/WorldTemplateImplementations.inl"
#include "EditorChangeNotifications.h"
#include "InspectorRegistry.h"
#include "Inspectors/InspectorDragHelpers.h"
#include "Inspectors/InspectorUIHelpers.h"
#include "Types/FlatMap.h"
#include "Types/FormatNumber.h"
#include "UI/Controls/Dropdown.h"
#include "UI/Controls/Foldout.h"
#include "UI/Controls/IntField.h"
#include "UI/Controls/Label.h"
#include "UI/Controls/Slider.h"
#include "UI/Controls/Toggle.h"
#include "UndoRedo/History/HistorySnapshotCommand.h"
#include "UndoRedo/UndoRedoService.h"

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstring>
#include <functional>
#include <memory>
#include <string>
#include <string_view>
#include <vector>

namespace GameEngine::AlltagJs
{
namespace
{

using Comp = Components::AlltagObject;
using History = Editor::UndoRedoService;
using Snapshot = History::SnapshotTarget::Snapshot;

bool& SectionExpandedState(const std::string& key, bool expandedByDefault)
{
    static FlatMap<std::string, bool> s_Flags;
    if (bool* found = s_Flags.Find(key))
        return *found;
    return s_Flags.InsertOrAssign(key, expandedByDefault);
}

Foldout* AddNativeSection(UIElement* parent, std::string_view key, std::string_view title, bool expandedByDefault)
{
    if (!parent)
        return nullptr;

    const std::string fullKey = "AlltagObject/" + std::string(key);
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

std::string FormatControlLabel(std::string_view raw)
{
    if (raw.empty())
        return {};
    std::string out(raw);
    out[0] = static_cast<char>(std::toupper(static_cast<unsigned char>(out[0])));
    return out;
}

std::string FormatCatalogLabel(const AlltagCatalogEntry& entry)
{
    std::string label(entry.Kind);
    label += " [";
    label += FamilyName(entry.Family);
    if (entry.Collection && entry.Collection[0] != '\0')
    {
        label += "/";
        label += entry.Collection;
    }
    label += "]";
    return label;
}

struct ReadoutState
{
    UIElement::WeakRef<Label> Primary;
    UIElement::WeakRef<Label> Secondary;
    UIElement::WeakRef<Label> Summary;

    void Refresh(const Comp& comp) const
    {
        Comp clean = comp;
        SanitizeAlltagObject(clean);
        const AlltagCatalogEntry& entry = GetCatalogEntry(clean.KindIndex);
        const AlltagPlan plan = ToAlltagPlan(clean);
        const AlltagObjectPose pose = DescribeObject(plan);

        std::string primary = std::string(FamilyName(entry.Family));
        if (entry.Collection && entry.Collection[0] != '\0')
        {
            primary += " / ";
            primary += entry.Collection;
        }
        else
        {
            primary += " / Core";
        }
        primary += "  (";
        primary += FormatFixed(entry.Size[0], 2) + " x ";
        primary += FormatFixed(entry.Size[1], 2) + " x ";
        primary += FormatFixed(entry.Size[2], 2) + " m)";

        std::string secondary = "Rigs: " + std::to_string(pose.Rigs.size()) +
                                "  Contacts: " + std::to_string(pose.Contacts.size()) +
                                "  Anchors: " + std::to_string(pose.Anchors.size());

        std::string summary;
        if (pose.Water.Valid)
        {
            summary = "Water: " + FormatFixed(pose.Water.Liters, 2) + " L  Overflow: " +
                      FormatFixed(pose.Water.Overflow, 2) + " L";
            if (pose.Water.OutletHead > 0.0f)
                summary += "  Head: " + FormatFixed(pose.Water.OutletHead * 100.0f, 1) + " cm";
        }
        else if (pose.Cargo.Liters > 0.0f)
        {
            summary = "Cargo: " + FormatFixed(pose.Cargo.Liters, 1) + " L  Depth: " +
                      FormatFixed(pose.Cargo.Depth * 100.0f, 1) + " cm";
        }
        else if (std::fabs(pose.FoldAngle) > 1e-4f)
        {
            summary = "Articulation: " + FormatFixed(pose.FoldAngle * 57.29578f, 1) + " deg";
        }
        else
        {
            summary = std::string("Finish: ") + FinishName(static_cast<AlltagFinish>(clean.Finish)) +
                      "  Wear: " + FormatFixed(clean.Wear * 100.0f, 0) + "%";
        }

        if (auto* p = Primary.Get()) p->SetText(primary);
        if (auto* s = Secondary.Get()) s->SetText(secondary);
        if (auto* m = Summary.Get()) m->SetText(summary);
    }
};

struct AlltagEditTarget
{
    ECS::World* World = nullptr;
    std::function<ECS::World*()> GetWorld;
    ECS::EntityHandle Entity{};
    Editor::EditorChangeNotifications* Notifications = nullptr;
    std::weak_ptr<ReadoutState> Readout;

    ECS::World* ResolveWorld() const { return GetWorld ? GetWorld() : World; }

    static bool Capture(const AlltagEditTarget& target, Snapshot& outBytes)
    {
        ECS::World* world = target.ResolveWorld();
        if (!world || !target.Entity.IsValid() || !world->IsValid(target.Entity))
            return false;
        const auto* comp = world->GetComponent<Comp>(target.Entity);
        if (!comp)
            return false;
        outBytes.resize(sizeof(Comp));
        std::memcpy(outBytes.data(), comp, sizeof(Comp));
        return true;
    }

    static bool Restore(const AlltagEditTarget& target, const Snapshot& bytes)
    {
        ECS::World* world = target.ResolveWorld();
        if (!world || !target.Entity.IsValid() || !world->IsValid(target.Entity) || bytes.size() != sizeof(Comp))
            return false;
        Comp restored{};
        std::memcpy(&restored, bytes.data(), sizeof(Comp));
        SanitizeAlltagObject(restored);
        world->AddComponentImmediate(target.Entity, restored);
        return true;
    }

    static void Notify(const AlltagEditTarget& target, Editor::EditChangeKind kind)
    {
        ECS::World* world = target.ResolveWorld();
        if (!world || !target.Entity.IsValid() || !world->IsValid(target.Entity))
            return;
        if (target.Notifications)
            target.Notifications->NotifyComponentChange<Comp>(world, target.Entity, kind);
        if (auto readout = target.Readout.lock())
        {
            if (const auto* comp = world->GetComponent<Comp>(target.Entity))
                readout->Refresh(*comp);
        }
    }

    bool Write(const std::function<void(Comp&)>& mutate) const
    {
        ECS::World* world = ResolveWorld();
        if (!world || !Entity.IsValid() || !world->IsValid(Entity))
            return false;
        const auto* existing = world->GetComponent<Comp>(Entity);
        if (!existing)
            return false;
        Comp updated{};
        std::memcpy(&updated, existing, sizeof(Comp));
        mutate(updated);
        SanitizeAlltagObject(updated);
        if (updated == *existing)
            return false;
        ++updated.Revision;
        world->AddComponentImmediate(Entity, updated);
        return true;
    }
};

void ApplyDiscreteEdit(const AlltagEditTarget& target,
                       History* undo,
                       const std::string& label,
                       const std::function<void(Comp&)>& mutate,
                       const std::function<void()>& refreshInspector = nullptr)
{
    Snapshot before;
    if (!AlltagEditTarget::Capture(target, before))
        return;

    Comp afterComp{};
    std::memcpy(&afterComp, before.data(), sizeof(Comp));
    mutate(afterComp);
    SanitizeAlltagObject(afterComp);

    Comp beforeComp{};
    std::memcpy(&beforeComp, before.data(), sizeof(Comp));
    if (afterComp == beforeComp)
        return;
    afterComp.Revision = beforeComp.Revision + 1u;

    Snapshot after(sizeof(Comp));
    std::memcpy(after.data(), &afterComp, sizeof(Comp));

    if (undo)
    {
        undo->Execute(std::make_unique<Editor::HistorySnapshotCommand>(
            label,
            History::SnapshotTarget(target,
                                    &AlltagEditTarget::Capture,
                                    &AlltagEditTarget::Restore,
                                    &AlltagEditTarget::Notify),
            std::move(before),
            std::move(after)));
    }
    else
    {
        if (AlltagEditTarget::Restore(target, after))
            AlltagEditTarget::Notify(target, Editor::EditChangeKind::Commit);
    }
    if (refreshInspector)
        refreshInspector();
}

void AddFloatSlider(UIElement* body,
                    const AlltagEditTarget& target,
                    History* undo,
                    const std::string& label,
                    float current,
                    float minV,
                    float maxV,
                    float defaultV,
                    const char* tooltip,
                    std::function<void(Comp&, float)> setter)
{
    auto edit = std::make_shared<History::InteractiveEdit>();
    auto apply = [target, edit, undo, label, setter](float value, bool commit) {
        if (!undo)
        {
            if (target.Write([&setter, value](Comp& c) { setter(c, value); }))
            {
                AlltagEditTarget::Notify(
                    target,
                    commit ? Editor::EditChangeKind::Commit : Editor::EditChangeKind::Preview);
            }
            return;
        }
        if (!*edit)
        {
            *edit = undo->BeginInteractiveEdit(
                label,
                History::SnapshotTarget(target,
                                        &AlltagEditTarget::Capture,
                                        &AlltagEditTarget::Restore,
                                        &AlltagEditTarget::Notify));
        }
        if (!*edit)
            return;
        if (commit)
        {
            target.Write([&setter, value](Comp& c) { setter(c, value); });
            edit->Commit();
        }
        else
        {
            edit->Preview([target, setter, value] {
                target.Write([&setter, value](Comp& c) { setter(c, value); });
            });
        }
    };

    auto row = InspectorDrag::AddFloatSliderRow(
        body,
        label,
        current,
        minV,
        maxV,
        [apply](float v) { apply(v, false); },
        [apply](float v) { apply(v, true); },
        tooltip);
    if (row.Slider)
    {
        row.Slider->SetOnCancel([edit]() {
            if (*edit)
                edit->Cancel();
        });
    }
    InspectorDrag::SetupLabelDragSlider(row.Label, row.Slider, nullptr, nullptr, defaultV);
}

void AddToggleRow(UIElement* body,
                  const AlltagEditTarget& target,
                  History* undo,
                  const char* label,
                  bool initial,
                  const char* tooltip,
                  std::function<void(Comp&, bool)> setter)
{
    UIElement* row = InspectorUI::AddRow(body);
    InspectorUI::AddLabel(row, label);
    UIElement* cell = InspectorUI::AddFieldContainer(row);
    auto toggle = std::make_unique<Toggle>();
    if (tooltip)
        toggle->SetTooltip(tooltip);
    toggle->SetChecked(initial);
    toggle->SetOnValueChanged([target, undo, label, setter](const bool& v) {
        ApplyDiscreteEdit(target, undo, std::string("Toggle ") + label,
                          [&setter, v](Comp& c) { setter(c, v); });
    });
    cell->AddChild(std::move(toggle));
}

void ControlRange(std::string_view name, const AlltagCatalogEntry& entry, float& outMin, float& outMax) noexcept
{
    if (name == "distance")
    {
        outMin = -2.0f;
        outMax = 2.0f;
    }
    else if (name == "bottles")
    {
        outMin = 0.0f;
        outMax = 15.0f;
    }
    else if (name == "steer")
    {
        outMin = -0.8f;
        outMax = 0.8f;
    }
    else if (name == "load" && std::string_view(entry.Kind) == "scale")
    {
        outMin = 0.0f;
        outMax = entry.Capacity > 0.0f ? entry.Capacity : 15.0f;
    }
    else
    {
        outMin = 0.0f;
        outMax = 1.0f;
    }
}

} // namespace

void BuildAlltagObjectInspector(const InspectorContext& ctx)
{
    ECS::World* world = ctx.GetWorld ? ctx.GetWorld() : ctx.World;
    if (!ctx.Parent || !world || !ctx.Entity.IsValid() || !world->IsValid(ctx.Entity))
        return;
    const auto* comp = world->GetComponent<Comp>(ctx.Entity);
    if (!comp)
        return;

    Comp snapshot = *comp;
    SanitizeAlltagObject(snapshot);
    const AlltagCatalogEntry& entry = GetCatalogEntry(snapshot.KindIndex);

    auto readout = std::make_shared<ReadoutState>();
    AlltagEditTarget target{};
    target.World = ctx.World;
    target.GetWorld = ctx.GetWorld;
    target.Entity = ctx.Entity;
    target.Notifications = ctx.ChangeNotifications;
    target.Readout = readout;

    // Catalog section
    if (Foldout* catalogSec = AddNativeSection(ctx.Parent, "Catalog", "Catalog & Placement", true))
    {
        UIElement* body = catalogSec->GetContentContainer();

        // Kind selector covering all 460 catalog models.
        {
            UIElement* row = InspectorUI::AddRow(body);
            InspectorUI::AddLabel(row, "Kind");
            UIElement* cell = InspectorUI::AddFieldContainer(row);
            auto dd = std::make_unique<Dropdown>();
            dd->AddClass("inspector-dropdown");
            std::vector<Dropdown::Option> opts;
            opts.reserve(kAlltagCatalogCount);
            for (std::size_t i = 0; i < kAlltagCatalogCount; ++i)
                opts.push_back({std::to_string(i), FormatCatalogLabel(kAlltagCatalog[i])});
            dd->SetOptions(opts, static_cast<int>(snapshot.KindIndex));
            dd->SetOnValueChanged([target, undo = ctx.Undo, refresh = ctx.RequestInspectorRefresh](const std::string& val) {
                try
                {
                    const int idx = std::clamp(std::stoi(val), 0, static_cast<int>(kAlltagCatalogCount) - 1);
                    const AlltagCatalogEntry& nextEntry = GetCatalogEntry(static_cast<std::size_t>(idx));
                    ApplyDiscreteEdit(target, undo, "Change Alltag Kind",
                        [idx, &nextEntry](Comp& c) {
                            c.KindIndex = static_cast<uint16_t>(idx);
                            c.PrimaryControl = nextEntry.DefaultControl0;
                            c.SecondaryControl = nextEntry.DefaultControl1;
                            c.TertiaryControl = nextEntry.DefaultControl2;
                        },
                        refresh);
                }
                catch (...)
                {
                }
            });
            cell->AddChild(std::move(dd));
        }

        // Seed & Year
        {
            auto seedField = std::make_unique<IntField>();
            seedField->SetValueWithoutNotify(static_cast<int>(snapshot.Seed));
            seedField->SetOnValueChanged([target, undo = ctx.Undo](const int& v) {
                ApplyDiscreteEdit(target, undo, "Edit Alltag Seed",
                    [v](Comp& c) { c.Seed = static_cast<uint32_t>(std::max(0, v)); });
            });
            InspectorUI::AddFieldRow(body, "Seed", std::move(seedField),
                                     "Deterministic seed for finish variation and weathering.");
        }
        {
            auto yearField = std::make_unique<IntField>();
            yearField->SetValueWithoutNotify(static_cast<int>(snapshot.Year));
            yearField->SetOnValueChanged([target, undo = ctx.Undo](const int& v) {
                ApplyDiscreteEdit(target, undo, "Edit Alltag Year",
                    [v](Comp& c) { c.Year = static_cast<uint16_t>(std::clamp(v, 1800, 2200)); });
            });
            InspectorUI::AddFieldRow(body, "Year", std::move(yearField),
                                     "Historical catalog year (1800-2200).");
        }

        // Attachment mode
        {
            UIElement* row = InspectorUI::AddRow(body);
            InspectorUI::AddLabel(row, "Attachment");
            UIElement* cell = InspectorUI::AddFieldContainer(row);
            auto dd = std::make_unique<Dropdown>();
            dd->AddClass("inspector-dropdown");
            std::vector<Dropdown::Option> opts = {
                {"0", "Ground"}, {"1", "Hung"}, {"2", "Leaning"},
                {"3", "Mounted"}, {"4", "Resting"}, {"5", "Manual"},
            };
            dd->SetOptions(opts, static_cast<int>(snapshot.AttachmentMode));
            dd->SetOnValueChanged([target, undo = ctx.Undo](const std::string& val) {
                try
                {
                    const int mode = std::clamp(std::stoi(val), 0, 5);
                    ApplyDiscreteEdit(target, undo, "Change Attachment Mode",
                        [mode](Comp& c) { c.AttachmentMode = static_cast<uint8_t>(mode); });
                }
                catch (...)
                {
                }
            });
            cell->AddChild(std::move(dd));
        }

        // Ground slope tilt preview
        AddFloatSlider(body, target, ctx.Undo, "Ground Slope (deg)", snapshot.GroundSlopeDeg, -16.0f, 16.0f, 0.0f,
                       "Preview object grounding pitch across sloped surfaces.",
                       [](Comp& c, float v) { c.GroundSlopeDeg = v; });

        // Live metadata readout labels
        auto addReadoutLine = [&](UIElement::WeakRef<Label>& slot) {
            auto lbl = std::make_unique<Label>();
            lbl->AddClass("inspector-muted-label");
            slot = UIElement::MakeWeakRef(lbl.get());
            body->AddChild(std::move(lbl));
        };
        addReadoutLine(readout->Primary);
        addReadoutLine(readout->Secondary);
        addReadoutLine(readout->Summary);
        readout->Refresh(snapshot);
    }

    // Articulation section (real-time live preview + single undo step + Escape cancel; no Regenerate button)
    const bool hasAnyControl = (entry.Control0 && entry.Control0[0] != '\0') ||
                               (entry.Control1 && entry.Control1[0] != '\0') ||
                               (entry.Control2 && entry.Control2[0] != '\0');
    if (hasAnyControl)
    {
        if (Foldout* artSec = AddNativeSection(ctx.Parent, "Articulation", "Articulation & Motion", true))
        {
            UIElement* body = artSec->GetContentContainer();
            auto addControl = [&](const char* name, float current, float defVal, std::function<void(Comp&, float)> setter) {
                if (!name || name[0] == '\0')
                    return;
                float lo = 0.0f, hi = 1.0f;
                ControlRange(name, entry, lo, hi);
                AddFloatSlider(body, target, ctx.Undo, FormatControlLabel(name), current, lo, hi, defVal,
                               "Live kinematic joint or vessel control.",
                               std::move(setter));
            };
            addControl(entry.Control0, snapshot.PrimaryControl, entry.DefaultControl0,
                       [](Comp& c, float v) { c.PrimaryControl = v; });
            addControl(entry.Control1, snapshot.SecondaryControl, entry.DefaultControl1,
                       [](Comp& c, float v) { c.SecondaryControl = v; });
            addControl(entry.Control2, snapshot.TertiaryControl, entry.DefaultControl2,
                       [](Comp& c, float v) { c.TertiaryControl = v; });
        }
    }

    // Surface & Finish section
    if (Foldout* styleSec = AddNativeSection(ctx.Parent, "Style", "Finish & Weathering", true))
    {
        UIElement* body = styleSec->GetContentContainer();

        {
            UIElement* row = InspectorUI::AddRow(body);
            InspectorUI::AddLabel(row, "Finish");
            UIElement* cell = InspectorUI::AddFieldContainer(row);
            auto dd = std::make_unique<Dropdown>();
            dd->AddClass("inspector-dropdown");
            std::vector<Dropdown::Option> opts;
            for (std::size_t i = 0; i < kAlltagFinishPresets.size(); ++i)
                opts.push_back({std::to_string(i), kAlltagFinishPresets[i].Name});
            opts.push_back({std::to_string(static_cast<int>(AlltagFinish::Custom)), "Custom"});
            dd->SetOptions(opts, static_cast<int>(snapshot.Finish));
            dd->SetOnValueChanged([target, undo = ctx.Undo, refresh = ctx.RequestInspectorRefresh](const std::string& val) {
                try
                {
                    const int f = std::clamp(std::stoi(val), 0, static_cast<int>(AlltagFinish::Count) - 1);
                    ApplyDiscreteEdit(target, undo, "Change Alltag Finish",
                        [f](Comp& c) {
                            c.Finish = static_cast<uint8_t>(f);
                            c.UseCustomColor = (f == static_cast<int>(AlltagFinish::Custom));
                        },
                        refresh);
                }
                catch (...)
                {
                }
            });
            cell->AddChild(std::move(dd));
        }

        if (snapshot.Finish == static_cast<uint8_t>(AlltagFinish::Custom))
        {
            AddFloatSlider(body, target, ctx.Undo, "Custom Red", snapshot.CustomColorRgb[0], 0.0f, 1.0f, 0.255f,
                           "Custom finish red channel.",
                           [](Comp& c, float v) { c.CustomColorRgb[0] = v; });
            AddFloatSlider(body, target, ctx.Undo, "Custom Green", snapshot.CustomColorRgb[1], 0.0f, 1.0f, 0.408f,
                           "Custom finish green channel.",
                           [](Comp& c, float v) { c.CustomColorRgb[1] = v; });
            AddFloatSlider(body, target, ctx.Undo, "Custom Blue", snapshot.CustomColorRgb[2], 0.0f, 1.0f, 0.353f,
                           "Custom finish blue channel.",
                           [](Comp& c, float v) { c.CustomColorRgb[2] = v; });
        }

        {
            UIElement* row = InspectorUI::AddRow(body);
            InspectorUI::AddLabel(row, "Construction");
            UIElement* cell = InspectorUI::AddFieldContainer(row);
            auto dd = std::make_unique<Dropdown>();
            dd->AddClass("inspector-dropdown");
            std::vector<Dropdown::Option> opts = {{"0", "Riveted"}, {"1", "Welded"}};
            dd->SetOptions(opts, static_cast<int>(snapshot.Construction));
            dd->SetOnValueChanged([target, undo = ctx.Undo](const std::string& val) {
                try
                {
                    const int cons = std::clamp(std::stoi(val), 0, 1);
                    ApplyDiscreteEdit(target, undo, "Change Construction",
                        [cons](Comp& c) { c.Construction = static_cast<uint8_t>(cons); });
                }
                catch (...)
                {
                }
            });
            cell->AddChild(std::move(dd));
        }

        {
            UIElement* row = InspectorUI::AddRow(body);
            InspectorUI::AddLabel(row, "LOD");
            UIElement* cell = InspectorUI::AddFieldContainer(row);
            auto dd = std::make_unique<Dropdown>();
            dd->AddClass("inspector-dropdown");
            std::vector<Dropdown::Option> opts = {{"0", "Near"}, {"1", "Mid"}, {"2", "Far"}};
            dd->SetOptions(opts, static_cast<int>(snapshot.Lod));
            dd->SetOnValueChanged([target, undo = ctx.Undo](const std::string& val) {
                try
                {
                    const int lod = std::clamp(std::stoi(val), 0, 2);
                    ApplyDiscreteEdit(target, undo, "Change LOD",
                        [lod](Comp& c) { c.Lod = static_cast<uint8_t>(lod); });
                }
                catch (...)
                {
                }
            });
            cell->AddChild(std::move(dd));
        }

        AddFloatSlider(body, target, ctx.Undo, "Wear", snapshot.Wear, 0.0f, 1.0f, 0.35f,
                       "Surface abrasion, aging, and greyed timber weathering.",
                       [](Comp& c, float v) { c.Wear = v; });
        AddFloatSlider(body, target, ctx.Undo, "Wetness", snapshot.Wetness, 0.0f, 1.0f, 0.0f,
                       "Surface rain film darkening and roughness reduction.",
                       [](Comp& c, float v) { c.Wetness = v; });

        AddToggleRow(body, target, ctx.Undo, "Repaired", snapshot.Repaired,
                     "Include workshop repair patch state.",
                     [](Comp& c, bool v) { c.Repaired = v; });
        AddToggleRow(body, target, ctx.Undo, "Casts Shadows", snapshot.CastsShadows,
                     "Submit this prop to shadow-map rendering.",
                     [](Comp& c, bool v) { c.CastsShadows = v; });
    }
}

} // namespace GameEngine::AlltagJs
