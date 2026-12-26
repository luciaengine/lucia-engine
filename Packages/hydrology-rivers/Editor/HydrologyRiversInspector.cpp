#include "HydrologyRiversInspector.h"

#include "ECS/ECSTemplates.h"
#include "ECS/World.h"
#include "ECS/WorldTemplateImplementations.inl"
#include "EditorChangeNotifications.h"
#include "HydrologyRiversComponent.h"
#include "HydrologySolver.h"
#include "InspectorRegistry.h"
#include "Inspectors/InspectorDragHelpers.h"
#include "Inspectors/InspectorUIHelpers.h"
#include "Types/FormatNumber.h"
#include "UI/Controls/Button.h"
#include "UI/Controls/Dropdown.h"
#include "UI/Controls/Foldout.h"
#include "UI/Controls/IntField.h"
#include "UI/Controls/Label.h"
#include "UI/Controls/Slider.h"
#include "UndoRedo/History/HistorySnapshotCommand.h"
#include "UndoRedo/UndoRedoService.h"
#include "VectorRiverNetwork.h"

#include <algorithm>
#include <cstdint>
#include <cstring>
#include <functional>
#include <map>
#include <memory>
#include <string>
#include <string_view>
#include <vector>

namespace GameEngine::HydrologyRivers
{
namespace
{

using Comp = Components::HydrologyRiver;
using History = Editor::UndoRedoService;
using Snapshot = History::SnapshotTarget::Snapshot;

bool& SectionExpandedState(std::string_view key, bool expandedByDefault)
{
    static std::map<std::string, bool, std::less<>> s_Flags;
    if (auto it = s_Flags.find(key); it != s_Flags.end())
        return it->second;
    return s_Flags.emplace(std::string(key), expandedByDefault).first->second;
}

Foldout* AddNativeSection(UIElement* parent, std::string_view key, std::string_view title, bool expandedByDefault)
{
    if (!parent)
        return nullptr;

    const std::string fullKey = "HydrologyRiver/" + std::string(key);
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

struct ReadoutState
{
    UIElement::WeakRef<Label> Lakes;
    UIElement::WeakRef<Label> Rivers;
    UIElement::WeakRef<Label> Flow;
    Heightfield CachedTerrain;
    RiverNetworkResult CachedNetwork;
    bool HasCachedResult = false;
    BasinPreset CachedPreset = BasinPreset::MountainValley;
    Comp LastSettings{};

    void UpdateLabels(const HydrologyResult& hydro, const RiverNetworkResult& network)
    {
        if (auto* lakes = Lakes.Get())
        {
            lakes->SetText(
                std::to_string(hydro.SpillingLakeCount) + " spilling | " +
                std::to_string(hydro.EndorheicLakeCount) + " endorheic | " +
                std::to_string(hydro.DryBasinCount) + " dry");
        }
        if (auto* rivers = Rivers.Get())
        {
            rivers->SetText(
                std::to_string(network.Rivers.size()) + " polylines | " +
                FormatFixed(network.TotalLength, 1) + " m | Order " +
                std::to_string(network.MaxStrahlerOrder));
        }
        if (auto* flow = Flow.Get())
        {
            flow->SetText(
                "Max Discharge: " + FormatFixed(hydro.MaxDischarge, 0) + " m3/yr | Carved: " +
                FormatFixed(network.CarvedVolume, 0) + " m3");
        }
    }

    void Recompute(const Comp& settings)
    {
        Comp clean = settings;
        clean.Sanitize();

        CachedTerrain = GenerateBasinPreset(clean.Preset, 64u, 64u, 10.0f);
        CachedPreset = clean.Preset;
        const HydrologyResult hydro = SolveHydrology(CachedTerrain, clean.BuildHydrologyParams());
        const RiverParams riverParams = clean.BuildRiverParams();
        CachedNetwork = ExtractVectorRivers(hydro, riverParams);
        if (riverParams.MeanderIterations > 0u)
            MigrateRiverMeanders(CachedNetwork, riverParams);
        float carvedVolume = 0.0f;
        (void)CarveRiverValleys(CachedTerrain, CachedNetwork, riverParams, &carvedVolume);
        CachedNetwork.CarvedVolume = carvedVolume;
        HasCachedResult = true;
        LastSettings = clean;

        UpdateLabels(hydro, CachedNetwork);
    }

    void StepMeanders(const Comp& settings)
    {
        Comp clean = settings;
        clean.Sanitize();
        if (!HasCachedResult || CachedPreset != clean.Preset)
        {
            Recompute(clean);
            return;
        }
        RiverParams riverParams = clean.BuildRiverParams();
        if (riverParams.MeanderIterations == 0u)
            riverParams.MeanderIterations = 4u;
        MigrateRiverMeanders(CachedNetwork, riverParams);
        float carvedVolume = 0.0f;
        (void)CarveRiverValleys(CachedTerrain, CachedNetwork, riverParams, &carvedVolume);
        CachedNetwork.CarvedVolume = carvedVolume;
        if (auto* rivers = Rivers.Get())
        {
            rivers->SetText(
                std::to_string(CachedNetwork.Rivers.size()) + " polylines | " +
                FormatFixed(CachedNetwork.TotalLength, 1) + " m | Order " +
                std::to_string(CachedNetwork.MaxStrahlerOrder));
        }
        if (auto* flow = Flow.Get())
        {
            flow->SetText(
                "Cutoffs: " + std::to_string(CachedNetwork.TotalCutoffs) + " | Carved: " +
                FormatFixed(CachedNetwork.CarvedVolume, 0) + " m3");
        }
    }
};

struct HydrologyEditTarget
{
    ECS::World* World = nullptr;
    std::function<ECS::World*()> GetWorld;
    ECS::EntityHandle Entity{};
    Editor::EditorChangeNotifications* Notifications = nullptr;
    std::weak_ptr<ReadoutState> Readout;

    ECS::World* ResolveWorld() const { return GetWorld ? GetWorld() : World; }

    static bool Capture(const HydrologyEditTarget& target, Snapshot& outBytes)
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

    static bool Restore(const HydrologyEditTarget& target, const Snapshot& bytes)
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

    static void Notify(const HydrologyEditTarget& target, Editor::EditChangeKind kind)
    {
        ECS::World* world = target.ResolveWorld();
        if (!world || !target.Entity.IsValid() || !world->IsValid(target.Entity))
            return;
        if (target.Notifications)
            target.Notifications->NotifyComponentChange<Comp>(world, target.Entity, kind);
        if (auto readout = target.Readout.lock())
        {
            if (const auto* comp = world->GetComponent<Comp>(target.Entity))
                readout->Recompute(*comp);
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
        world->AddComponentImmediate(Entity, updated);
        return true;
    }
};

void ApplyDiscreteEdit(const HydrologyEditTarget& target,
                       History* undo,
                       const std::string& label,
                       const std::function<void(Comp&)>& mutate)
{
    Snapshot before;
    if (!HydrologyEditTarget::Capture(target, before))
        return;

    Comp afterComp{};
    std::memcpy(&afterComp, before.data(), sizeof(Comp));
    mutate(afterComp);
    afterComp.Sanitize();

    Snapshot after(sizeof(Comp));
    std::memcpy(after.data(), &afterComp, sizeof(Comp));
    if (before == after)
        return;

    if (undo)
    {
        undo->Execute(std::make_unique<Editor::HistorySnapshotCommand>(
            label,
            History::SnapshotTarget(target,
                                    &HydrologyEditTarget::Capture,
                                    &HydrologyEditTarget::Restore,
                                    &HydrologyEditTarget::Notify),
            std::move(before),
            std::move(after)));
    }
    else
    {
        if (HydrologyEditTarget::Restore(target, after))
            HydrologyEditTarget::Notify(target, Editor::EditChangeKind::Commit);
    }
}

void AddFloatSlider(UIElement* body,
                    const HydrologyEditTarget& target,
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
                HydrologyEditTarget::Notify(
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
                                        &HydrologyEditTarget::Capture,
                                        &HydrologyEditTarget::Restore,
                                        &HydrologyEditTarget::Notify));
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
                  const HydrologyEditTarget& target,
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
                HydrologyEditTarget::Notify(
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
                                        &HydrologyEditTarget::Capture,
                                        &HydrologyEditTarget::Restore,
                                        &HydrologyEditTarget::Notify));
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

} // namespace

void BuildHydrologyRiversInspector(const InspectorContext& ctx)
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
    const HydrologyEditTarget target{ctx.World, ctx.GetWorld, ctx.Entity, ctx.ChangeNotifications, readout};

    // Basin Preset
    if (Foldout* section = AddNativeSection(ctx.Parent, "basin", "Terrain Basin", true))
    {
        UIElement* body = section->GetContentContainer();
        const std::vector<Dropdown::Option> presetOptions = {
            {"0", std::string(BasinPresetLabel(BasinPreset::MountainValley))},
            {"1", std::string(BasinPresetLabel(BasinPreset::TwinLakes))},
            {"2", std::string(BasinPresetLabel(BasinPreset::AridPlateau))},
        };
        if (Dropdown* dd = InspectorUI::AddDropdownRow(
                body,
                "Basin Preset",
                presetOptions,
                static_cast<int>(comp.Preset),
                "Select a synthetic 64x64 elevation basin for drainage and river simulation."))
        {
            dd->SetOnValueChanged([target, undo = ctx.Undo](const std::string& value) {
                ApplyDiscreteEdit(target, undo, "Change Basin Preset", [value](Comp& c) {
                    if (value == "0")
                        c.Preset = BasinPreset::MountainValley;
                    else if (value == "1")
                        c.Preset = BasinPreset::TwinLakes;
                    else if (value == "2")
                        c.Preset = BasinPreset::AridPlateau;
                });
            });
        }
    }

    // Drainage & Lake Balance
    if (Foldout* section = AddNativeSection(ctx.Parent, "hydrology", "Drainage & Lake Balance", true))
    {
        UIElement* body = section->GetContentContainer();
        AddFloatSlider(body, target, ctx.Undo, "Runoff (m/yr)", comp.AnnualRunoff, 0.05f, 4.0f,
                       defaults.AnnualRunoff, "Annual surface runoff generated per unit catchment area.",
                       [](Comp& c, float v) { c.AnnualRunoff = v; });
        AddFloatSlider(body, target, ctx.Undo, "Evaporation (m/yr)", comp.AnnualEvaporation, 0.05f, 5.0f,
                       defaults.AnnualEvaporation, "Annual open-water evaporation over lake surfaces.",
                       [](Comp& c, float v) { c.AnnualEvaporation = v; });
    }

    // Vector Rivers & Carving
    if (Foldout* section = AddNativeSection(ctx.Parent, "rivers", "Vector Rivers & Carving", true))
    {
        UIElement* body = section->GetContentContainer();
        AddFloatSlider(body, target, ctx.Undo, "Stream Threshold", comp.StreamThresholdArea, 200.0f, 8000.0f,
                       defaults.StreamThresholdArea, "Minimum upstream drainage area (m2) to initiate a river reach.",
                       [](Comp& c, float v) { c.StreamThresholdArea = v; });
        AddIntSlider(body, target, ctx.Undo, "Meander Iterations", static_cast<int>(comp.MeanderIterations), 0, 30,
                     static_cast<int>(defaults.MeanderIterations),
                     "Number of curvature-driven meander migration iterations.",
                     [](Comp& c, int v) { c.MeanderIterations = static_cast<std::uint32_t>(v); });
        AddFloatSlider(body, target, ctx.Undo, "Carve Depth", comp.CarveDepth, 0.5f, 20.0f,
                       defaults.CarveDepth, "Base vertical incision depth (m) applied when carving valleys.",
                       [](Comp& c, float v) { c.CarveDepth = v; });

        const std::vector<Dropdown::Option> profileOptions = {
            {"0", std::string(ValleyProfileLabel(ValleyProfile::VShaped))},
            {"1", std::string(ValleyProfileLabel(ValleyProfile::UShaped))},
            {"2", std::string(ValleyProfileLabel(ValleyProfile::Terraced))},
        };
        if (Dropdown* dd = InspectorUI::AddDropdownRow(
                body,
                "Valley Profile",
                profileOptions,
                static_cast<int>(comp.Profile),
                "Cross-sectional valley shape carved along vector river reaches."))
        {
            dd->SetOnValueChanged([target, undo = ctx.Undo](const std::string& value) {
                ApplyDiscreteEdit(target, undo, "Change Valley Profile", [value](Comp& c) {
                    if (value == "0")
                        c.Profile = ValleyProfile::VShaped;
                    else if (value == "1")
                        c.Profile = ValleyProfile::UShaped;
                    else if (value == "2")
                        c.Profile = ValleyProfile::Terraced;
                });
            });
        }
    }

    // Actions
    InspectorUI::AddActionRowButtons(
        ctx.Parent,
        "hydrology-rivers-actions-row",
        {
            {
                "Run Hydrology",
                "Solve drainage, lake balance, river network, and valley carving.",
                [target, readout]() {
                    ECS::World* w = target.ResolveWorld();
                    if (!w || !target.Entity.IsValid() || !w->IsValid(target.Entity))
                        return;
                    if (const auto* c = w->GetComponent<Comp>(target.Entity))
                        readout->Recompute(*c);
                }
            },
            {
                "Migrate Meanders",
                "Advance confined curvature-driven meander migration preview and re-carve valleys.",
                [target, readout]() {
                    ECS::World* w = target.ResolveWorld();
                    if (!w || !target.Entity.IsValid() || !w->IsValid(target.Entity))
                        return;
                    if (const auto* c = w->GetComponent<Comp>(target.Entity))
                        readout->StepMeanders(*c);
                }
            },
            {
                "Reset",
                "Restore default hydrology and river parameters.",
                [target, undo = ctx.Undo, refresh = ctx.RequestInspectorRefresh]() {
                    ApplyDiscreteEdit(target, undo, "Reset Hydrology Defaults", [](Comp& c) {
                        c = Comp{};
                    });
                    if (refresh)
                        refresh();
                }
            },
        });

    // Solver Readout (read-only preview)
    if (Foldout* section = AddNativeSection(ctx.Parent, "readout", "Solver Readout", true))
    {
        UIElement* body = section->GetContentContainer();
        Label* lakesLabel = InspectorUI::AddReadoutRow(body, "Lakes", nullptr, "-", nullptr);
        Label* riversLabel = InspectorUI::AddReadoutRow(body, "Rivers", nullptr, "-", nullptr);
        Label* flowLabel = InspectorUI::AddReadoutRow(body, "Flow", nullptr, "-", nullptr);
        readout->Lakes = UIElement::MakeWeakRef(lakesLabel);
        readout->Rivers = UIElement::MakeWeakRef(riversLabel);
        readout->Flow = UIElement::MakeWeakRef(flowLabel);
        readout->Recompute(comp);
    }
}

} // namespace GameEngine::HydrologyRivers
