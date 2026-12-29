#include "WeedsInspector.h"

#include "ECS/ECSTemplates.h"
#include "ECS/World.h"
#include "ECS/WorldTemplateImplementations.inl"
#include "EditorChangeNotifications.h"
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
#include "WeedsCatalog.h"
#include "WeedsComponent.h"
#include "WeedsMeshBuilder.h"

#include <algorithm>
#include <cstring>
#include <functional>
#include <memory>
#include <string>
#include <string_view>
#include <vector>

namespace GameEngine::WeedsJs
{
namespace
{

using Comp = Components::WeedsField;
using History = Editor::UndoRedoService;
using Snapshot = History::SnapshotTarget::Snapshot;

bool& SectionExpandedState(std::string_view key, bool expandedByDefault)
{
    static FlatMap<std::string, bool> s_Flags;
    const std::string k(key);
    if (bool* found = s_Flags.Find(k))
        return *found;
    return s_Flags.InsertOrAssign(k, expandedByDefault);
}

Foldout* AddNativeSection(UIElement* parent, std::string_view key, std::string_view title, bool expandedByDefault)
{
    if (!parent)
        return nullptr;

    const std::string fullKey = "WeedsField/" + std::string(key);
    const bool expanded = SectionExpandedState(fullKey, expandedByDefault);

    auto section = std::make_unique<Foldout>();
    Foldout* raw = section.get();
    raw->SetTitle(std::string(title));
    raw->AddClass("rp-foldout");
    raw->AddClass("inspector-component-section");
    if (UIElement* titleEl = InspectorDrag::FindChildByClass(raw->GetHeader(), "foldout-title"))
        titleEl->AddClass("inspector-component-section-title");
    raw->SetExpanded(expanded);
    raw->SetOnExpandedChanged([fullKey](Foldout&, bool nowExpanded) {
        SectionExpandedState(fullKey, nowExpanded) = nowExpanded;
    });
    parent->AddChild(std::move(section));
    return raw;
}

struct ReadoutState
{
    UIElement::WeakRef<Label> Profile;
    UIElement::WeakRef<Label> Instances;
    UIElement::WeakRef<Label> Wind;
    UIElement::WeakRef<Label> Condition;

    void Refresh(const Comp& comp) const
    {
        const WeedsFieldMetrics m = EvaluateWeedsMetrics(comp);
        if (auto* profile = Profile.Get())
        {
            std::string label = FieldModeLabel(static_cast<FieldMode>(comp.Mode));
            if (static_cast<FieldMode>(comp.Mode) == FieldMode::Grass)
                label += std::string(" / ") + GrassStyleLabel(static_cast<GrassStyle>(comp.GrassStyle));
            else if (static_cast<FieldMode>(comp.Mode) == FieldMode::RowCrop)
                label += std::string(" / ") + GetPlantProfileByIndex(comp.SpeciesIndex).Label;
            else if (static_cast<FieldMode>(comp.Mode) == FieldMode::Vineyard)
                label += std::string(" / ") + VineyardTrainingLabel(static_cast<VineyardTraining>(comp.Training));
            else if (static_cast<FieldMode>(comp.Mode) == FieldMode::SurfaceCover)
                label += std::string(" / ") + SurfaceKindLabel(static_cast<SurfaceKind>(comp.SurfaceKind));
            profile->SetText(label);
        }
        if (auto* inst = Instances.Get())
        {
            std::string text = std::to_string(m.InstanceCount);
            if (m.PostCount > 0)
                text += " (" + std::to_string(m.PostCount) + " posts)";
            inst->SetText(text);
        }
        if (auto* wind = Wind.Get())
            wind->SetText("Gust " + FormatFixed(m.AverageGust, 2));
        if (auto* cond = Condition.Get())
        {
            std::string text = "Dry " + FormatFixed(m.DryBlend * 100.0f, 0) + "%";
            text += m.InSeason ? " | In season" : " | Dormant";
            cond->SetText(text);
        }
    }
};

struct WeedsEditTarget
{
    ECS::World* World = nullptr;
    std::function<ECS::World*()> GetWorld;
    ECS::EntityHandle Entity{};
    Editor::EditorChangeNotifications* Notifications = nullptr;
    std::weak_ptr<ReadoutState> Readout;

    ECS::World* ResolveWorld() const { return GetWorld ? GetWorld() : World; }

    static bool Capture(const WeedsEditTarget& target, Snapshot& outBytes)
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

    static bool Restore(const WeedsEditTarget& target, const Snapshot& bytes)
    {
        ECS::World* world = target.ResolveWorld();
        if (!world || !target.Entity.IsValid() || !world->IsValid(target.Entity) || bytes.size() != sizeof(Comp))
            return false;
        Comp restored{};
        std::memcpy(&restored, bytes.data(), sizeof(Comp));
        SanitizeWeedsField(restored);
        world->AddComponentImmediate(target.Entity, restored);
        return true;
    }

    static void Notify(const WeedsEditTarget& target, Editor::EditChangeKind kind)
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
        SanitizeWeedsField(updated);
        if (updated == *existing)
            return false;
        updated.Revision = existing->Revision + 1u;
        world->AddComponentImmediate(Entity, updated);
        return true;
    }
};

void ApplyDiscreteEdit(const WeedsEditTarget& target,
                       History* undo,
                       const std::string& label,
                       const std::function<void(Comp&)>& mutate)
{
    Snapshot before;
    if (!WeedsEditTarget::Capture(target, before))
        return;

    Comp afterComp{};
    std::memcpy(&afterComp, before.data(), sizeof(Comp));
    mutate(afterComp);
    SanitizeWeedsField(afterComp);
    afterComp.Revision += 1u;

    Snapshot after(sizeof(Comp));
    std::memcpy(after.data(), &afterComp, sizeof(Comp));
    if (before == after)
        return;

    if (undo)
    {
        undo->Execute(std::make_unique<Editor::HistorySnapshotCommand>(
            label,
            History::SnapshotTarget(target,
                                    &WeedsEditTarget::Capture,
                                    &WeedsEditTarget::Restore,
                                    &WeedsEditTarget::Notify),
            std::move(before),
            std::move(after)));
    }
    else if (WeedsEditTarget::Restore(target, after))
    {
        WeedsEditTarget::Notify(target, Editor::EditChangeKind::Commit);
    }
}

void AddFloatSlider(UIElement* body,
                    const WeedsEditTarget& target,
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
                WeedsEditTarget::Notify(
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
                                        &WeedsEditTarget::Capture,
                                        &WeedsEditTarget::Restore,
                                        &WeedsEditTarget::Notify));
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
                  const WeedsEditTarget& target,
                  History* undo,
                  const std::string& label,
                  int current,
                  int minV,
                  int maxV,
                  int defaultV,
                  const char* tooltip,
                  std::function<void(Comp&, int)> setter)
{
    AddFloatSlider(body, target, undo, label,
                   static_cast<float>(current),
                   static_cast<float>(minV),
                   static_cast<float>(maxV),
                   static_cast<float>(defaultV),
                   tooltip,
                   [minV, maxV, setter](Comp& c, float v) {
                       setter(c, std::clamp(static_cast<int>(v + 0.5f), minV, maxV));
                   });
}

} // namespace

void BuildWeedsFieldInspector(const InspectorContext& ctx)
{
    ECS::World* world = ctx.GetWorld ? ctx.GetWorld() : ctx.World;
    if (!ctx.Parent || !world || !ctx.Entity.IsValid() || !world->IsValid(ctx.Entity))
        return;

    const auto* compPtr = world->GetComponent<Comp>(ctx.Entity);
    if (!compPtr)
        return;
    const Comp comp = *compPtr;
    const Comp defaults{};

    auto readout = std::make_shared<ReadoutState>();
    const WeedsEditTarget target{ctx.World, ctx.GetWorld, ctx.Entity, ctx.ChangeNotifications, readout};

    // Field Profile section
    if (Foldout* section = AddNativeSection(ctx.Parent, "profile", "Vegetation Field", true))
    {
        UIElement* body = section->GetContentContainer();

        std::vector<Dropdown::Option> modeOptions;
        modeOptions.reserve(static_cast<std::size_t>(FieldMode::Count));
        for (int i = 0; i < static_cast<int>(FieldMode::Count); ++i)
            modeOptions.push_back({std::to_string(i), FieldModeLabel(static_cast<FieldMode>(i))});
        if (Dropdown* dd = InspectorUI::AddDropdownRow(
                body, "Mode", modeOptions, static_cast<int>(comp.Mode),
                "Select procedural vegetation field type."))
        {
            dd->SetOnValueChanged([target, undo = ctx.Undo, refresh = ctx.RequestInspectorRefresh](const std::string& val) {
                const auto parsed = ParseInt(val);
                if (!parsed.has_value())
                    return;
                const int idx = std::clamp(static_cast<int>(*parsed), 0, static_cast<int>(FieldMode::Count) - 1);
                ApplyDiscreteEdit(target, undo, "Change Vegetation Mode", [idx](Comp& c) {
                    c.Mode = static_cast<uint8_t>(idx);
                });
                if (refresh)
                    refresh();
            });
        }

        const auto mode = static_cast<FieldMode>(comp.Mode);
        if (mode == FieldMode::Grass)
        {
            std::vector<Dropdown::Option> opts;
            for (int i = 0; i < static_cast<int>(GrassStyle::Count); ++i)
                opts.push_back({std::to_string(i), GrassStyleLabel(static_cast<GrassStyle>(i))});
            if (Dropdown* dd = InspectorUI::AddDropdownRow(
                    body, "Grass Style", opts, static_cast<int>(comp.GrassStyle),
                    "Preset grass density, width, and clumping style."))
            {
                dd->SetOnValueChanged([target, undo = ctx.Undo](const std::string& val) {
                    const auto parsed = ParseInt(val);
                    if (!parsed.has_value())
                        return;
                    const int idx = std::clamp(static_cast<int>(*parsed), 0, static_cast<int>(GrassStyle::Count) - 1);
                    ApplyDiscreteEdit(target, undo, "Change Grass Style", [idx](Comp& c) {
                        c.GrassStyle = static_cast<uint8_t>(idx);
                    });
                });
            }
        }
        else if (mode == FieldMode::RowCrop)
        {
            std::vector<Dropdown::Option> opts;
            const int32_t cropCount = GetCropCatalogCount();
            opts.reserve(static_cast<std::size_t>(cropCount));
            for (int32_t i = 0; i < cropCount; ++i)
                opts.push_back({std::to_string(i), GetPlantProfileByIndex(i).Label});
            if (Dropdown* dd = InspectorUI::AddDropdownRow(
                    body, "Species", opts, comp.SpeciesIndex,
                    "Botanical species from the WeedsJS crop catalog."))
            {
                dd->SetOnValueChanged([target, undo = ctx.Undo](const std::string& val) {
                    const auto parsed = ParseInt(val);
                    if (!parsed.has_value())
                        return;
                    const int idx = std::clamp(static_cast<int>(*parsed), 0, GetCropCatalogCount() - 1);
                    ApplyDiscreteEdit(target, undo, "Change Crop Species", [idx](Comp& c) {
                        c.SpeciesIndex = idx;
                    });
                });
            }

            std::vector<Dropdown::Option> cultOpts;
            for (int i = 0; i < static_cast<int>(CultivationStyle::Count); ++i)
                cultOpts.push_back({std::to_string(i), CultivationStyleLabel(static_cast<CultivationStyle>(i))});
            if (Dropdown* dd = InspectorUI::AddDropdownRow(
                    body, "Cultivation", cultOpts, static_cast<int>(comp.Cultivation),
                    "Row drilling, broadcast sowing, tramlines, storm lodging, or uneven soil."))
            {
                dd->SetOnValueChanged([target, undo = ctx.Undo](const std::string& val) {
                    const auto parsed = ParseInt(val);
                    if (!parsed.has_value())
                        return;
                    const int idx = std::clamp(static_cast<int>(*parsed), 0, static_cast<int>(CultivationStyle::Count) - 1);
                    ApplyDiscreteEdit(target, undo, "Change Cultivation Pattern", [idx](Comp& c) {
                        c.Cultivation = static_cast<uint8_t>(idx);
                    });
                });
            }
        }
        else if (mode == FieldMode::Vineyard)
        {
            std::vector<Dropdown::Option> opts;
            for (int i = 0; i < static_cast<int>(VineyardTraining::Count); ++i)
                opts.push_back({std::to_string(i), VineyardTrainingLabel(static_cast<VineyardTraining>(i))});
            if (Dropdown* dd = InspectorUI::AddDropdownRow(
                    body, "Training", opts, static_cast<int>(comp.Training),
                    "Grapevine trellis training geometry."))
            {
                dd->SetOnValueChanged([target, undo = ctx.Undo](const std::string& val) {
                    const auto parsed = ParseInt(val);
                    if (!parsed.has_value())
                        return;
                    const int idx = std::clamp(static_cast<int>(*parsed), 0, static_cast<int>(VineyardTraining::Count) - 1);
                    ApplyDiscreteEdit(target, undo, "Change Vineyard Training", [idx](Comp& c) {
                        c.Training = static_cast<uint8_t>(idx);
                    });
                });
            }
        }
        else if (mode == FieldMode::SurfaceCover)
        {
            std::vector<Dropdown::Option> opts;
            for (int i = 0; i < static_cast<int>(SurfaceKind::Count); ++i)
                opts.push_back({std::to_string(i), SurfaceKindLabel(static_cast<SurfaceKind>(i))});
            if (Dropdown* dd = InspectorUI::AddDropdownRow(
                    body, "Surface Type", opts, static_cast<int>(comp.SurfaceKind),
                    "Moss cushion, crustose lichen, or branching reindeer lichen."))
            {
                dd->SetOnValueChanged([target, undo = ctx.Undo](const std::string& val) {
                    const auto parsed = ParseInt(val);
                    if (!parsed.has_value())
                        return;
                    const int idx = std::clamp(static_cast<int>(*parsed), 0, static_cast<int>(SurfaceKind::Count) - 1);
                    ApplyDiscreteEdit(target, undo, "Change Surface Cover", [idx](Comp& c) {
                        c.SurfaceKind = static_cast<uint8_t>(idx);
                    });
                });
            }
        }

        std::vector<Dropdown::Option> seasonOpts;
        for (int i = 0; i < static_cast<int>(Season::Count); ++i)
            seasonOpts.push_back({std::to_string(i), SeasonLabel(static_cast<Season>(i))});
        if (Dropdown* dd = InspectorUI::AddDropdownRow(
                body, "Season", seasonOpts, static_cast<int>(comp.Season),
                "Seasonal growth, dormancy, and drying state."))
        {
            dd->SetOnValueChanged([target, undo = ctx.Undo](const std::string& val) {
                const auto parsed = ParseInt(val);
                if (!parsed.has_value())
                    return;
                const int idx = std::clamp(static_cast<int>(*parsed), 0, static_cast<int>(Season::Count) - 1);
                ApplyDiscreteEdit(target, undo, "Change Season", [idx](Comp& c) {
                    c.Season = static_cast<uint8_t>(idx);
                });
            });
        }

        auto seedField = std::make_unique<IntField>();
        seedField->SetValueWithoutNotify(static_cast<int>(comp.Seed));
        seedField->SetOnValueChanged([target, undo = ctx.Undo](const int& v) {
            ApplyDiscreteEdit(target, undo, "Edit Vegetation Seed", [v](Comp& c) {
                c.Seed = static_cast<uint32_t>(std::max(0, v));
            });
        });
        InspectorUI::AddFieldRow(body, "Seed", std::move(seedField),
                                 "Deterministic seed for placement and variation.");
    }

    // Layout & Density section
    if (Foldout* section = AddNativeSection(ctx.Parent, "layout", "Layout & Density", true))
    {
        UIElement* body = section->GetContentContainer();
        AddFloatSlider(body, target, ctx.Undo, "Extent (m)", comp.Extent, 1.0f, 30.0f,
                       defaults.Extent, "Half-extent of the generated field patch.",
                       [](Comp& c, float v) { c.Extent = v; });
        AddFloatSlider(body, target, ctx.Undo, "Height Scale", comp.HeightScale, 0.15f, 3.0f,
                       defaults.HeightScale, "Uniform vertical scale multiplier.",
                       [](Comp& c, float v) { c.HeightScale = v; });
        AddFloatSlider(body, target, ctx.Undo, "Jitter", comp.Jitter, 0.0f, 1.0f,
                       defaults.Jitter, "Random placement jitter within each cell.",
                       [](Comp& c, float v) { c.Jitter = v; });
        AddFloatSlider(body, target, ctx.Undo, "Clumping", comp.Clumping, 0.0f, 1.0f,
                       defaults.Clumping, "Spine attraction strength for grass tufts.",
                       [](Comp& c, float v) { c.Clumping = v; });
        AddFloatSlider(body, target, ctx.Undo, "Flower Density", comp.FlowerDensity, 0.0f, 2.0f,
                       defaults.FlowerDensity, "Bloom threshold multiplier for wildflower strips.",
                       [](Comp& c, float v) { c.FlowerDensity = v; });
        AddIntSlider(body, target, ctx.Undo, "Max Instances", comp.MaxInstances, 8, 1024,
                     defaults.MaxInstances, "Maximum number of generated plant instances.",
                     [](Comp& c, int v) { c.MaxInstances = v; });
    }

    // Growth & Weather section
    if (Foldout* section = AddNativeSection(ctx.Parent, "growth", "Growth & Conditions", true))
    {
        UIElement* body = section->GetContentContainer();
        AddFloatSlider(body, target, ctx.Undo, "Growth", comp.Growth, 0.0f, 1.0f,
                       defaults.Growth, "Reversible growth progression from cut/bud to full height.",
                       [](Comp& c, float v) { c.Growth = v; });
        AddFloatSlider(body, target, ctx.Undo, "Maturity", comp.Maturity, 0.0f, 1.0f,
                       defaults.Maturity, "Ripeness, straw color shift, and fruit/ear emergence.",
                       [](Comp& c, float v) { c.Maturity = v; });
        AddFloatSlider(body, target, ctx.Undo, "Wetness", comp.Wetness, 0.0f, 1.0f,
                       defaults.Wetness, "Surface wetness darkening and sheen.",
                       [](Comp& c, float v) { c.Wetness = v; });
        AddFloatSlider(body, target, ctx.Undo, "Drought", comp.Drought, 0.0f, 1.0f,
                       defaults.Drought, "Water stress yellowing and early drying.",
                       [](Comp& c, float v) { c.Drought = v; });
        AddFloatSlider(body, target, ctx.Undo, "Cut Height (m)", comp.CutHeight, 0.0f, 0.5f,
                       defaults.CutHeight, "Mowed stubble height when growth is low.",
                       [](Comp& c, float v) { c.CutHeight = v; });
        InspectorDrag::AddToggleRow(
            body,
            "Casts Shadows",
            comp.CastsShadows != 0u,
            [target, undo = ctx.Undo](bool enabled) {
                ApplyDiscreteEdit(target, undo, "Toggle Vegetation Shadows", [enabled](Comp& c) {
                    c.CastsShadows = enabled ? 1u : 0u;
                });
            },
            "Include generated vegetation mesh in shadow maps.");
    }

    // Wind section
    if (Foldout* section = AddNativeSection(ctx.Parent, "wind", "Wind & Sway", false))
    {
        UIElement* body = section->GetContentContainer();
        AddFloatSlider(body, target, ctx.Undo, "Wind X", comp.WindX, -5.0f, 5.0f,
                       defaults.WindX, "Horizontal wind velocity X component.",
                       [](Comp& c, float v) { c.WindX = v; });
        AddFloatSlider(body, target, ctx.Undo, "Wind Z", comp.WindZ, -5.0f, 5.0f,
                       defaults.WindZ, "Horizontal wind velocity Z component.",
                       [](Comp& c, float v) { c.WindZ = v; });
        AddFloatSlider(body, target, ctx.Undo, "Gust Strength", comp.GustStrength, 0.0f, 2.0f,
                       defaults.GustStrength, "Traveling gust wave modulation amplitude.",
                       [](Comp& c, float v) { c.GustStrength = v; });
        AddFloatSlider(body, target, ctx.Undo, "Wind Time", comp.WindTime, 0.0f, 60.0f,
                       defaults.WindTime, "Elapsed wind wave phase offset in seconds.",
                       [](Comp& c, float v) { c.WindTime = v; });
    }

    // Neutral reset action (no manual regenerate button, no bright accent fill).
    InspectorUI::AddActionButton(
        ctx.Parent,
        "weeds-js-actions-row",
        "Reset Defaults",
        [target, undo = ctx.Undo, refresh = ctx.RequestInspectorRefresh]() {
            ApplyDiscreteEdit(target, undo, "Reset Vegetation Defaults", [](Comp& c) {
                c = Comp{};
            });
            if (refresh)
                refresh();
        },
        "Restore default procedural vegetation settings.");

    // Live Readout
    if (Foldout* section = AddNativeSection(ctx.Parent, "readout", "Field Readout", true))
    {
        UIElement* body = section->GetContentContainer();
        Label* profileLabel = InspectorUI::AddReadoutRow(body, "Profile", nullptr, "-", nullptr);
        Label* instLabel = InspectorUI::AddReadoutRow(body, "Instances", nullptr, "-", nullptr);
        Label* windLabel = InspectorUI::AddReadoutRow(body, "Wind", nullptr, "-", nullptr);
        Label* condLabel = InspectorUI::AddReadoutRow(body, "Condition", nullptr, "-", nullptr);
        readout->Profile = UIElement::MakeWeakRef(profileLabel);
        readout->Instances = UIElement::MakeWeakRef(instLabel);
        readout->Wind = UIElement::MakeWeakRef(windLabel);
        readout->Condition = UIElement::MakeWeakRef(condLabel);
        readout->Refresh(comp);
    }
}

} // namespace GameEngine::WeedsJs
