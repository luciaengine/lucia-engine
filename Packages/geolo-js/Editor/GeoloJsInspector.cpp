#include "GeoloJsInspector.h"

#include "ECS/ECSTemplates.h"
#include "ECS/World.h"
#include "ECS/WorldTemplateImplementations.inl"
#include "EditorChangeNotifications.h"
#include "GeoloFormationBuilder.h"
#include "GeoloJsComponent.h"
#include "InspectorRegistry.h"
#include "Inspectors/InspectorDragHelpers.h"
#include "Inspectors/InspectorUIHelpers.h"
#include "Types/FlatMap.h"
#include "Types/FormatNumber.h"
#include "Types/ParseNumber.h"
#include "UI/Controls/Dropdown.h"
#include "UI/Controls/Foldout.h"
#include "UI/Controls/IntField.h"
#include "UI/Controls/Label.h"
#include "UI/Controls/Slider.h"
#include "UI/Controls/Toggle.h"
#include "UndoRedo/History/HistorySnapshotCommand.h"
#include "UndoRedo/UndoRedoService.h"

#include <algorithm>
#include <cstdint>
#include <cstring>
#include <functional>
#include <memory>
#include <string>
#include <string_view>
#include <vector>

namespace GameEngine::GeoloJs
{
namespace
{

using Comp = Components::GeoloFormation;
using History = Editor::UndoRedoService;
using Snapshot = History::SnapshotTarget::Snapshot;

bool& SectionExpandedState(std::string_view key, bool expandedByDefault)
{
    static FlatMap<std::string, bool> s_Flags;
    const std::string keyStr(key);
    if (bool* found = s_Flags.Find(keyStr))
        return *found;
    return s_Flags.InsertOrAssign(keyStr, expandedByDefault);
}

Foldout* AddNativeSection(UIElement* parent, std::string_view key, std::string_view title, bool expandedByDefault)
{
    if (!parent)
        return nullptr;

    const std::string fullKey = "GeoloFormation/" + std::string(key);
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

const char* ProcessLabelForMode(GeoloMode mode) noexcept
{
    switch (mode)
    {
    case GeoloMode::Basalt: return "Cooling";
    case GeoloMode::Concretion: return "Shrinkage / Growth";
    case GeoloMode::Tsingy: return "Rain Dissolution";
    case GeoloMode::Tufa: return "Porosity";
    case GeoloMode::Stone: return "Age";
    default: return "Erosion";
    }
}

struct ReadoutState
{
    UIElement::WeakRef<Label> Primary;
    UIElement::WeakRef<Label> Secondary;
    UIElement::WeakRef<Label> Summary;

    void Refresh(const Comp& comp) const
    {
        Comp clean = comp;
        clean.Sanitize();
        const auto mode = static_cast<GeoloMode>(clean.Mode);
        const auto rock = static_cast<Lithology>(clean.Rock);
        const LithologySpec& spec = GetLithologySpec(rock);

        if (auto* p = Primary.Get())
        {
            p->SetText(std::string(GeoloModeLabel(mode)) + " - " +
                       VariantLabelForMode(mode, clean.Variant));
        }
        if (auto* sec = Secondary.Get())
        {
            sec->SetText(std::string("Rock: ") + spec.Label +
                         " | LOD: " + LodTierLabel(static_cast<LodTier>(clean.Lod)) +
                         " | Seed: " + std::to_string(clean.Seed));
        }
        if (auto* sum = Summary.Get())
        {
            sum->SetText("Scale: " + FormatFixed(clean.ScaleX, 2) + " x " +
                         FormatFixed(clean.ScaleY, 2) + " x " +
                         FormatFixed(clean.ScaleZ, 2));
        }
    }
};

struct GeoloEditTarget
{
    ECS::World* World = nullptr;
    std::function<ECS::World*()> GetWorld;
    ECS::EntityHandle Entity{};
    Editor::EditorChangeNotifications* Notifications = nullptr;
    std::weak_ptr<ReadoutState> Readout;

    ECS::World* ResolveWorld() const { return GetWorld ? GetWorld() : World; }

    static bool Capture(const GeoloEditTarget& target, Snapshot& outBytes)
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

    static bool Restore(const GeoloEditTarget& target, const Snapshot& bytes)
    {
        ECS::World* world = target.ResolveWorld();
        if (!world || !target.Entity.IsValid() || !world->IsValid(target.Entity) || bytes.size() != sizeof(Comp))
            return false;
        Comp restored{};
        std::memcpy(&restored, bytes.data(), sizeof(Comp));
        restored.Sanitize();
        world->AddComponentImmediate(target.Entity, restored);
        return true;
    }

    static void Notify(const GeoloEditTarget& target, Editor::EditChangeKind kind)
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
        updated.Sanitize();
        if (updated == *existing)
            return false;
        updated.Revision = existing->Revision + 1u;
        world->AddComponentImmediate(Entity, updated);
        return true;
    }
};

void ApplyDiscreteEdit(const GeoloEditTarget& target,
                       History* undo,
                       const std::string& label,
                       const std::function<void(Comp&)>& mutate)
{
    Snapshot before;
    if (!GeoloEditTarget::Capture(target, before))
        return;

    Comp afterComp{};
    std::memcpy(&afterComp, before.data(), sizeof(Comp));
    const uint32_t prevRev = afterComp.Revision;
    mutate(afterComp);
    afterComp.Sanitize();
    afterComp.Revision = prevRev;
    Comp beforeComp{};
    std::memcpy(&beforeComp, before.data(), sizeof(Comp));
    if (afterComp == beforeComp)
        return;
    afterComp.Revision = prevRev + 1u;

    Snapshot after(sizeof(Comp));
    std::memcpy(after.data(), &afterComp, sizeof(Comp));

    if (undo)
    {
        undo->Execute(std::make_unique<Editor::HistorySnapshotCommand>(
            label,
            History::SnapshotTarget(target,
                                    &GeoloEditTarget::Capture,
                                    &GeoloEditTarget::Restore,
                                    &GeoloEditTarget::Notify),
            std::move(before),
            std::move(after)));
    }
    else
    {
        if (GeoloEditTarget::Restore(target, after))
            GeoloEditTarget::Notify(target, Editor::EditChangeKind::Commit);
    }
}

void AddFloatSlider(UIElement* body,
                    const GeoloEditTarget& target,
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
                GeoloEditTarget::Notify(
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
                                        &GeoloEditTarget::Capture,
                                        &GeoloEditTarget::Restore,
                                        &GeoloEditTarget::Notify));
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

void AddIntSlider(UIElement* body,
                  const GeoloEditTarget& target,
                  History* undo,
                  const std::string& label,
                  int current,
                  int minV,
                  int maxV,
                  int defaultV,
                  const char* tooltip,
                  std::function<void(Comp&, int)> setter)
{
    auto edit = std::make_shared<History::InteractiveEdit>();
    auto apply = [target, edit, undo, label, minV, maxV, setter](int rawValue, bool commit) {
        const int value = std::clamp(rawValue, minV, maxV);
        if (!undo)
        {
            if (target.Write([&setter, value](Comp& c) { setter(c, value); }))
            {
                GeoloEditTarget::Notify(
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
                                        &GeoloEditTarget::Capture,
                                        &GeoloEditTarget::Restore,
                                        &GeoloEditTarget::Notify));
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

    auto row = InspectorDrag::AddSliderWithIntValueRow(body, label, current, minV, maxV, tooltip);
    if (row.Slider && row.ValueField)
    {
        row.Slider->SetOnValueChanging([field = row.ValueField, minV, maxV, apply](const float& value) {
            const int v = std::clamp(static_cast<int>(value + 0.5f), minV, maxV);
            field->SetValueWithoutNotify(v);
            apply(v, false);
        });
        row.Slider->SetOnValueChanged([slider = row.Slider, field = row.ValueField, minV, maxV, apply](const float& value) {
            const int v = std::clamp(static_cast<int>(value + 0.5f), minV, maxV);
            slider->SetValueWithoutNotify(static_cast<float>(v));
            field->SetValueWithoutNotify(v);
            apply(v, true);
        });
        row.Slider->SetOnCancel([edit]() {
            if (*edit)
                edit->Cancel();
        });
        row.ValueField->SetOnValueChanged([slider = row.Slider, field = row.ValueField, minV, maxV, apply](const int& value) {
            const int v = std::clamp(value, minV, maxV);
            slider->SetValueWithoutNotify(static_cast<float>(v));
            field->SetValueWithoutNotify(v);
            apply(v, true);
        });
        InspectorDrag::SetupLabelDragSlider(row.Label, row.Slider, nullptr, nullptr, static_cast<float>(defaultV));
    }
}

void AddReadoutLine(UIElement* parent, UIElement::WeakRef<Label>& outRef)
{
    auto lbl = std::make_unique<Label>();
    lbl->AddClass("inspector-row-hint");
    outRef = UIElement::MakeWeakRef(lbl.get());
    parent->AddChild(std::move(lbl));
}

} // namespace

void BuildGeoloJsInspector(const InspectorContext& ctx)
{
    ECS::World* world = ctx.GetWorld ? ctx.GetWorld() : ctx.World;
    if (!ctx.Parent || !world || !ctx.Entity.IsValid() || !world->IsValid(ctx.Entity))
        return;
    const auto* comp = world->GetComponent<Comp>(ctx.Entity);
    if (!comp)
        return;

    Comp snapshot = *comp;
    snapshot.Sanitize();

    auto readout = std::make_shared<ReadoutState>();
    GeoloEditTarget target{world, ctx.GetWorld, ctx.Entity, ctx.ChangeNotifications, readout};
    History* undo = ctx.Undo;

    // Live summary readout (no manual Regenerate button; edits update live).
    if (Foldout* statusSec = AddNativeSection(ctx.Parent, "Summary", "Summary", true))
    {
        if (UIElement* body = statusSec->GetContentContainer())
        {
            AddReadoutLine(body, readout->Primary);
            AddReadoutLine(body, readout->Secondary);
            AddReadoutLine(body, readout->Summary);
            readout->Refresh(snapshot);
        }
    }

    // Core formation identity
    if (Foldout* genSec = AddNativeSection(ctx.Parent, "Formation", "Formation", true))
    {
        if (UIElement* body = genSec->GetContentContainer())
        {
            // Mode dropdown
            {
                UIElement* row = InspectorUI::AddRow(body);
                InspectorUI::AddLabel(row, "Mode");
                UIElement* cell = InspectorUI::AddFieldContainer(row);
                auto dd = std::make_unique<Dropdown>();
                dd->AddClass("inspector-dropdown");
                std::vector<Dropdown::Option> opts;
                opts.reserve(static_cast<std::size_t>(GeoloMode::Count));
                for (uint8_t i = 0u; i < static_cast<uint8_t>(GeoloMode::Count); ++i)
                    opts.push_back({std::to_string(i), GeoloModeLabel(static_cast<GeoloMode>(i))});
                dd->SetOptions(opts, static_cast<int>(snapshot.Mode));
                dd->SetOnValueChanged([target, undo, refresh = ctx.RequestInspectorRefresh](const std::string& val) {
                    const auto parsed = ParseInt(val);
                    if (!parsed.has_value())
                        return;
                    const uint8_t nextMode = static_cast<uint8_t>(
                        std::clamp<int64_t>(*parsed, 0, static_cast<int64_t>(GeoloMode::Count) - 1));
                    ApplyDiscreteEdit(target, undo, "Change GeoloJS Mode", [nextMode](Comp& c) {
                        c.Mode = nextMode;
                        c.Variant = 0u;
                    });
                    if (refresh)
                        refresh();
                });
                cell->AddChild(std::move(dd));
            }

            // Variant dropdown for current mode
            const auto modeEnum = static_cast<GeoloMode>(snapshot.Mode);
            const uint8_t varCount = VariantCountForMode(modeEnum);
            if (varCount > 1u)
            {
                UIElement* row = InspectorUI::AddRow(body);
                InspectorUI::AddLabel(row, "Variant");
                UIElement* cell = InspectorUI::AddFieldContainer(row);
                auto dd = std::make_unique<Dropdown>();
                dd->AddClass("inspector-dropdown");
                std::vector<Dropdown::Option> opts;
                opts.reserve(varCount);
                for (uint8_t i = 0u; i < varCount; ++i)
                    opts.push_back({std::to_string(i), VariantLabelForMode(modeEnum, i)});
                dd->SetOptions(opts, static_cast<int>(snapshot.Variant));
                dd->SetOnValueChanged([target, undo](const std::string& val) {
                    const auto parsed = ParseInt(val);
                    if (!parsed.has_value())
                        return;
                    const uint8_t nextVar = static_cast<uint8_t>(std::clamp<int64_t>(*parsed, 0, 255));
                    ApplyDiscreteEdit(target, undo, "Change GeoloJS Variant", [nextVar](Comp& c) {
                        c.Variant = nextVar;
                    });
                });
                cell->AddChild(std::move(dd));
            }

            // Lithology dropdown
            {
                UIElement* row = InspectorUI::AddRow(body);
                InspectorUI::AddLabel(row, "Lithology");
                UIElement* cell = InspectorUI::AddFieldContainer(row);
                auto dd = std::make_unique<Dropdown>();
                dd->AddClass("inspector-dropdown");
                std::vector<Dropdown::Option> opts;
                opts.reserve(kLithologySpecs.size());
                for (std::size_t i = 0u; i < kLithologySpecs.size(); ++i)
                    opts.push_back({std::to_string(i), kLithologySpecs[i].Label});
                dd->SetOptions(opts, static_cast<int>(snapshot.Rock));
                dd->SetOnValueChanged([target, undo](const std::string& val) {
                    const auto parsed = ParseInt(val);
                    if (!parsed.has_value())
                        return;
                    const uint8_t nextRock = static_cast<uint8_t>(
                        std::clamp<int64_t>(*parsed, 0, static_cast<int64_t>(Lithology::Count) - 1));
                    ApplyDiscreteEdit(target, undo, "Change GeoloJS Lithology", [nextRock](Comp& c) {
                        c.Rock = nextRock;
                    });
                });
                cell->AddChild(std::move(dd));
            }

            // LOD dropdown
            {
                UIElement* row = InspectorUI::AddRow(body);
                InspectorUI::AddLabel(row, "LOD Tier");
                UIElement* cell = InspectorUI::AddFieldContainer(row);
                auto dd = std::make_unique<Dropdown>();
                dd->AddClass("inspector-dropdown");
                std::vector<Dropdown::Option> opts;
                opts.reserve(static_cast<std::size_t>(LodTier::Count));
                for (uint8_t i = 0u; i < static_cast<uint8_t>(LodTier::Count); ++i)
                    opts.push_back({std::to_string(i), LodTierLabel(static_cast<LodTier>(i))});
                dd->SetOptions(opts, static_cast<int>(snapshot.Lod));
                dd->SetOnValueChanged([target, undo](const std::string& val) {
                    const auto parsed = ParseInt(val);
                    if (!parsed.has_value())
                        return;
                    const uint8_t nextLod = static_cast<uint8_t>(
                        std::clamp<int64_t>(*parsed, 0, static_cast<int64_t>(LodTier::Count) - 1));
                    ApplyDiscreteEdit(target, undo, "Change GeoloJS LOD", [nextLod](Comp& c) {
                        c.Lod = nextLod;
                    });
                });
                cell->AddChild(std::move(dd));
            }

            // Seed
            {
                auto field = std::make_unique<IntField>();
                field->SetValueWithoutNotify(static_cast<int>(snapshot.Seed));
                field->SetOnValueChanged([target, undo](const int& v) {
                    ApplyDiscreteEdit(target, undo, "Edit GeoloJS Seed", [v](Comp& c) {
                        c.Seed = static_cast<uint32_t>(std::max(0, v));
                    });
                });
                InspectorUI::AddFieldRow(body, "Seed", std::move(field),
                                         "Deterministic seed controlling joints, strata, and fractures.");
            }
        }
    }

    // Geological process controls (live preview + single undo commit + cancel support)
    if (Foldout* procSec = AddNativeSection(ctx.Parent, "Geology", "Geology & Weathering", true))
    {
        if (UIElement* body = procSec->GetContentContainer())
        {
            const auto modeEnum = static_cast<GeoloMode>(snapshot.Mode);
            AddFloatSlider(body, target, undo, ProcessLabelForMode(modeEnum),
                           snapshot.Process, 0.0f, 1.0f, 0.55f,
                           "Primary geological formation process (cooling, erosion, rain, shrinkage, or porosity).",
                           [](Comp& c, float v) { c.Process = v; });
            AddFloatSlider(body, target, undo, "Weathering",
                           snapshot.Weathering, 0.0f, 1.0f, 0.35f,
                           "Edge rounding, undercutting, and surface pitting.",
                           [](Comp& c, float v) { c.Weathering = v; });
            AddFloatSlider(body, target, undo, "Fluvial Transport",
                           snapshot.Transport, 0.0f, 1.0f, 0.0f,
                           "River rounding from angular fracture blocks (0) to smooth cobbles (1).",
                           [](Comp& c, float v) { c.Transport = v; });
            AddFloatSlider(body, target, undo, "Strata Strength",
                           snapshot.StrataStrength, 0.0f, 1.0f, 0.65f,
                           "Relief of horizontal and dipping sedimentary bedding planes.",
                           [](Comp& c, float v) { c.StrataStrength = v; });
            AddFloatSlider(body, target, undo, "Fracture Density",
                           snapshot.FractureDensity, 0.0f, 1.0f, 0.50f,
                           "Frequency of vertical joints and cross-fractures.",
                           [](Comp& c, float v) { c.FractureDensity = v; });
        }
    }

    // Dimensions & scatter controls
    if (Foldout* dimSec = AddNativeSection(ctx.Parent, "Dimensions", "Scale & Scatter", false))
    {
        if (UIElement* body = dimSec->GetContentContainer())
        {
            AddFloatSlider(body, target, undo, "Scale X",
                           snapshot.ScaleX, 0.2f, 6.0f, 1.0f,
                           "Horizontal X scale multiplier.",
                           [](Comp& c, float v) { c.ScaleX = v; });
            AddFloatSlider(body, target, undo, "Scale Y",
                           snapshot.ScaleY, 0.2f, 6.0f, 1.0f,
                           "Vertical Y scale multiplier.",
                           [](Comp& c, float v) { c.ScaleY = v; });
            AddFloatSlider(body, target, undo, "Scale Z",
                           snapshot.ScaleZ, 0.2f, 6.0f, 1.0f,
                           "Depth Z scale multiplier.",
                           [](Comp& c, float v) { c.ScaleZ = v; });

            if (static_cast<GeoloMode>(snapshot.Mode) == GeoloMode::GravelCluster)
            {
                AddIntSlider(body, target, undo, "Gravel Count",
                             snapshot.GravelCount, 1, 160, 28,
                             "Number of scattered gravel chips and river cobbles.",
                             [](Comp& c, int v) { c.GravelCount = v; });
                AddFloatSlider(body, target, undo, "Gravel Spread",
                               snapshot.GravelSpread, 0.4f, 12.0f, 2.4f,
                               "Scatter radius in meters.",
                               [](Comp& c, float v) { c.GravelSpread = v; });
            }

            UIElement* row = InspectorUI::AddRow(body);
            InspectorUI::AddLabel(row, "Casts Shadows");
            UIElement* cell = InspectorUI::AddFieldContainer(row);
            auto toggle = std::make_unique<Toggle>();
            toggle->SetChecked(snapshot.CastsShadows);
            toggle->SetOnValueChanged([target, undo](const bool& v) {
                ApplyDiscreteEdit(target, undo, "Toggle GeoloJS Casts Shadows", [v](Comp& c) {
                    c.CastsShadows = v;
                });
            });
            cell->AddChild(std::move(toggle));
        }
    }
}

} // namespace GameEngine::GeoloJs
