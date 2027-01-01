#include "ProcThreeTreeInspector.h"

#include "Editor/Registries/EditorPanelRegistry.h"
#include "EditorChangeNotifications.h"
#include "ECS/ECSTemplates.h"
#include "InspectorRegistry.h"
#include "Inspectors/InspectorDragHelpers.h"
#include "Inspectors/InspectorUIHelpers.h"
#include "ProcThreeTreeCommands.h"
#include "ProcThreeTreeComponent.h"
#include "ProcThreeTreeEditorPlugin.h"
#include "ProcThreeTreeMatsynth.h"
#include "ProcThreeTreeRuntime.h"
#include "ProcThreeTreeStudioPanel.h"
#include "ProcThreeTreeThumbnails.h"
#include "Stylized/Vegetation.h"
#include "Types/ParseNumber.h"
#include "UI/Controls/Button.h"
#include "UI/Controls/Dropdown.h"
#include "UI/Controls/FloatField.h"
#include "UI/Controls/Foldout.h"
#include "UI/Controls/IntField.h"
#include "UI/Controls/Label.h"
#include "UI/Controls/Slider.h"
#include "UI/Controls/TextField.h"
#include "UI/Controls/Toggle.h"
#include "UI/StyleProperties.h"
#include "UI/UIStyle.h"
#include "UndoRedo/History/HistoryWorldRef.h"
#include "UndoRedo/UndoRedoService.h"

#include <nlohmann/json.hpp>

#include <algorithm>
#include <cmath>
#include <cstring>
#include <map>
#include <memory>
#include <random>
#include <string>
#include <string_view>
#include <vector>

namespace GameEngine::ProcThreeTreeEditor
{
namespace
{

bool& SectionExpandedState(std::string_view key, bool expandedByDefault)
{
    static std::map<std::string, bool, std::less<>> s_Flags;
    if (auto it = s_Flags.find(key); it != s_Flags.end())
        return it->second;
    return s_Flags.emplace(std::string(key), expandedByDefault).first->second;
}

/// Builds a native Lucia inspector section header matching InspectorComponentSection.cpp:
/// full-width `.rp-foldout` / `.inspector-component-section` bar with persistent collapse state.
Foldout* AddNativeSection(UIElement* parent, std::string_view key, std::string_view title,
                          bool expandedByDefault)
{
    if (!parent)
        return nullptr;

    const std::string fullKey = "ProcThreeTree/" + std::string(key);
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

/// Builds a compact outlined icon+text button matching EditorUI::InspectorActionButton styling.
std::unique_ptr<Button> MakeCompactActionButton(const std::string& text,
                                                const std::string& iconClass,
                                                const std::string& tooltip)
{
    auto btn = std::make_unique<Button>();
    btn->AddClass("inspector-action-button");
    btn->RequestSubtreeStyleAssetPath("UI/controls/InspectorActionButton/InspectorActionButton.css", "editor");
    auto icon = std::make_unique<UIElement>();
    icon->AddClass("inspector-action-icon");
    if (!iconClass.empty())
        icon->AddClass(iconClass);
    btn->InsertChild(0, std::move(icon));
    btn->SetText(text);
    if (!tooltip.empty())
        btn->SetTooltip(tooltip);
    return btn;
}

void SetNestedJsonValue(nlohmann::json& obj, const std::string& key, const nlohmann::json& value)
{
    const size_t dot = key.find('.');
    if (dot == std::string::npos)
    {
        obj[key] = value;
        return;
    }
    const std::string head = key.substr(0, dot);
    const std::string tail = key.substr(dot + 1);
    if (tail == "_enabled")
    {
        if (value.get<bool>())
        {
            if (!obj.contains(head) || !obj[head].is_object())
                obj[head] = nlohmann::json::object();
        }
        else
        {
            obj.erase(head);
        }
        return;
    }
    if (!obj.contains(head) || !obj[head].is_object())
        obj[head] = nlohmann::json::object();
    SetNestedJsonValue(obj[head], tail, value);
}

bool KeyAffectsTreeGenTextures(std::string_view key)
{
    if (key == "output" || key == "pixels" || key == "influence" || key == "density" ||
        key == "size" || key == "shape" || key == "detail" || key == "season" ||
        key == "maturity" || key == "growSeconds" || key == "yearSeconds")
        return true;
    if (key == "branchCollarWeld" || key == "branchCollarWeldRadius" || key == "deadStubs" ||
        key == "epiphytes" || key == "growth" || key.starts_with("growth."))
        return false;
    if (key == "species" || key == "kind" || key == "variant" || key == "habit" ||
        key == "preset" || key == "resolution" || key == "barkResolution" ||
        key == "seed" || key == "veins" || key == "spots" ||
        key == "variation" || key == "autumn" || key == "weathering" || key == "scars" ||
        key == "lichen" || key == "ridges" || key == "roughness" || key == "moss" ||
        key == "snow" || key == "charred" || key == "clarity" || key == "facets" ||
        key == "cutHeight" || key == "matsynthMaterial" || key == "matsynthSize" ||
        key == "matsynthSeed")
        return true;
    if (key == "leafSize" || key == "leafWidth" || key == "leafBend" || key == "leafRibs" ||
        key == "leafTeeth" || key == "leafLobes" || key == "leafPairs" || key == "leafFingers" ||
        key == "leafSpacing" || key == "leafCurl" || key == "leafTwist" || key == "leafFold" ||
        key == "leafCup" || key == "leafOpacity" || key == "leafLow" || key == "leafHigh" ||
        key == "transmission" || key == "undersideMix" || key == "underside")
        return false;
    return key.starts_with("bark") || key.starts_with("leaf") ||
           key.starts_with("color") || key.starts_with("colour") ||
           key.starts_with("shader") || key.starts_with("mineral") ||
           key.find(".color") != std::string_view::npos ||
           key.find(".colour") != std::string_view::npos ||
           key.find("roughness") != std::string_view::npos;
}

void RestoreRecipeJson(const InspectorContext& ctx, const std::string& recipeJson)
{
    ECS::World* world = ctx.GetWorld ? ctx.GetWorld() : ctx.World;
    if (!world || !ctx.Entity.IsValid() || !world->IsValid(ctx.Entity))
        return;
    auto* comp = world->GetComponent<Components::ProcThreeTree>(ctx.Entity);
    if (!comp)
        return;
    Components::ProcThreeTree updated = *comp;
    ProcThreeTree::SetInteractivePreview(updated, false);
    ProcThreeTree::SetRecipeJson(updated, recipeJson);
    world->AddComponentImmediate(ctx.Entity, updated);
    NotifyProcThreeTreePreview(ctx.ChangeNotifications, world, ctx.Entity);
}

void CommitRecipePatch(const InspectorContext& ctx,
                       const std::string& key,
                       const nlohmann::json& value,
                       bool refreshInspector = false,
                       const std::string* undoOldJsonOverride = nullptr)
{
    ECS::World* world = ctx.GetWorld ? ctx.GetWorld() : ctx.World;
    if (!world || !ctx.Entity.IsValid() || !world->IsValid(ctx.Entity))
        return;
    auto* comp = world->GetComponent<Components::ProcThreeTree>(ctx.Entity);
    if (!comp)
        return;

    const std::string currentJson = ProcThreeTree::GetRecipeJson(*comp);
    const std::string oldJson = (undoOldJsonOverride && !undoOldJsonOverride->empty())
                                    ? *undoOldJsonOverride
                                    : currentJson;
    nlohmann::json recipe = nlohmann::json::parse(currentJson, nullptr, false);
    if (!recipe.is_object())
        recipe = nlohmann::json::object();
    SetNestedJsonValue(recipe, key, value);
    const std::string newJson = recipe.dump();

    Components::ProcThreeTree cleared = *comp;
    ProcThreeTree::SetInteractivePreview(cleared, false);
    world->AddComponentImmediate(ctx.Entity, cleared);

    if (newJson == oldJson)
        return;

    if (ctx.Undo)
    {
        ctx.Undo->Execute(std::make_unique<ModifyProcThreeTreeRecipeCommand>(
            world, ctx.Entity, oldJson, newJson, "Edit " + key, ctx.ChangeNotifications));
    }
    else
    {
        Components::ProcThreeTree updated = cleared;
        ProcThreeTree::SetRecipeJson(updated, newJson);
        world->AddComponentImmediate(ctx.Entity, updated);
        NotifyProcThreeTreeChanged(ctx.ChangeNotifications, world, ctx.Entity);
    }

    if (refreshInspector && ctx.RequestInspectorRefresh)
        ctx.RequestInspectorRefresh();
}

void PreviewRecipePatch(const InspectorContext& ctx, const std::string& key, const nlohmann::json& value)
{
    ECS::World* world = ctx.GetWorld ? ctx.GetWorld() : ctx.World;
    if (!world || !ctx.Entity.IsValid() || !world->IsValid(ctx.Entity))
        return;
    auto* comp = world->GetComponent<Components::ProcThreeTree>(ctx.Entity);
    if (!comp)
        return;
    nlohmann::json recipe = nlohmann::json::parse(ProcThreeTree::GetRecipeJson(*comp), nullptr, false);
    if (!recipe.is_object())
        recipe = nlohmann::json::object();
    SetNestedJsonValue(recipe, key, value);
    Components::ProcThreeTree updated = *comp;
    ProcThreeTree::SetInteractivePreview(updated, true, KeyAffectsTreeGenTextures(key));
    ProcThreeTree::SetRecipeJson(updated, recipe.dump());
    world->AddComponentImmediate(ctx.Entity, updated);
    NotifyProcThreeTreePreview(ctx.ChangeNotifications, world, ctx.Entity);
}

void AddFieldRow(UIElement* parent, const InspectorContext& ctx, const ProcThreeTree::InspectorField& f)
{
    if (!parent)
        return;

    if (f.Type == "info")
    {
        InspectorUI::AddReadoutRow(parent, f.Label, nullptr, f.StringValue, nullptr);
        return;
    }

    UIElement* row = InspectorUI::AddRow(parent);
    if (!row)
        return;
    Label* rowLabel = InspectorUI::AddLabel(row, f.Label);
    UIElement* fieldCell = InspectorUI::AddFieldContainer(row);
    if (rowLabel)
    {
        if (f.Key == "maturity")
            rowLabel->SetTooltip("Start below 1 and set a growth time to watch the plant grow in the scene.");
        else if (f.Key == "growSeconds")
            rowLabel->SetTooltip("Seconds to reach full maturity. Use 0 to hold the starting stage.");
        else if (f.Key == "season")
            rowLabel->SetTooltip("Original keeps the specimen’s palette. With a timed year, Original starts in summer.");
        else if (f.Key == "yearSeconds")
            rowLabel->SetTooltip("Seconds for a repeating cycle through all four seasons. Use 0 to hold one season.");
    }

    if (f.Type == "toggle")
    {
        auto toggle = std::make_unique<Toggle>();
        toggle->SetChecked(f.BoolValue);
        const std::string key = f.Key;
        const bool isEnableSwitch = key.find("._enabled") != std::string::npos;
        toggle->SetOnValueChanged([ctx, key, isEnableSwitch](const bool& v) {
            CommitRecipePatch(ctx, key, v, isEnableSwitch);
        });
        fieldCell->AddChild(std::move(toggle));
    }
    else if (f.Type == "choice")
    {
        auto dd = std::make_unique<Dropdown>();
        dd->AddClass("inspector-dropdown");
        std::vector<Dropdown::Option> opts;
        opts.reserve(f.Options.size());
        int selected = 0;
        for (size_t i = 0; i < f.Options.size(); ++i)
        {
            Dropdown::Option opt{f.Options[i].Value, f.Options[i].Label};
            if (f.Key == "preset")
            {
                if (const auto* visual = ProcThreeTree::FindGrassPresetVisual(f.Options[i].Value))
                {
                    opt.label = std::string(visual->Label);
                    opt.pictureClass = std::string(visual->PictureClass);
                    opt.description = std::string(visual->Description);
                }
            }
            opts.push_back(std::move(opt));
            if (f.Options[i].Value == f.StringValue)
                selected = static_cast<int>(i);
        }
        dd->SetOptions(opts, selected);
        const std::string key = f.Key;
        const bool refresh = (key == "habit" || key == "variant" || key == "detail" || key == "output");
        dd->SetOnValueChanged([ctx, key, refresh](const std::string& valStr) {
            if (key == "resolution" || key == "pixels")
            {
                const auto parsed = ParseInt(valStr);
                if (parsed.has_value())
                    CommitRecipePatch(ctx, key, static_cast<int>(*parsed), refresh);
            }
            else
            {
                CommitRecipePatch(ctx, key, valStr, refresh);
            }
        });
        fieldCell->AddChild(std::move(dd));
    }
    else if (f.Type == "color")
    {
        auto tf = std::make_unique<TextField>();
        tf->AddClass("inspector-text-field");
        tf->SetValueWithoutNotify(f.StringValue);
        const std::string key = f.Key;
        tf->SetOnValueChanged([ctx, key](const std::string& text) {
            if (text.size() == 7 && text[0] == '#')
                CommitRecipePatch(ctx, key, text);
        });
        fieldCell->AddChild(std::move(tf));
    }
    else if (f.Type == "int")
    {
        auto field = std::make_unique<IntField>();
        IntField* fieldRaw = field.get();
        const int defaultVal = static_cast<int>(std::llround(f.NumberValue));
        fieldRaw->SetValueWithoutNotify(defaultVal);
        const std::string key = f.Key;
        const double minV = f.Min;
        const double maxV = f.Max;
        const double scale = (f.Scale != 0.0) ? f.Scale : 1.0;
        if (key == "pixels" || key == "growSeconds" || key == "yearSeconds")
            fieldRaw->SetRange(static_cast<int>(minV), static_cast<int>(maxV));

        struct IntDragSession
        {
            bool Active = false;
            std::string InitialJson;
        };
        auto session = std::make_shared<IntDragSession>();

        auto applyPreview = [ctx, key, minV, maxV, scale, session, fieldRaw]() {
            if (!session->Active)
            {
                ECS::World* world = ctx.GetWorld ? ctx.GetWorld() : ctx.World;
                if (world && ctx.Entity.IsValid() && world->IsValid(ctx.Entity))
                {
                    if (const auto* comp = world->GetComponent<Components::ProcThreeTree>(ctx.Entity))
                        session->InitialJson = ProcThreeTree::GetRecipeJson(*comp);
                }
                session->Active = true;
            }
            const double clamped = std::clamp(static_cast<double>(fieldRaw->GetValue()), minV, maxV) / scale;
            PreviewRecipePatch(ctx, key, static_cast<int>(std::llround(clamped)));
        };
        auto commitValue = [ctx, key, minV, maxV, scale, session](int v) {
            const double clamped = std::clamp(static_cast<double>(v), minV, maxV) / scale;
            const std::string oldCopy = session->Active ? session->InitialJson : std::string{};
            session->Active = false;
            session->InitialJson.clear();
            CommitRecipePatch(ctx, key, static_cast<int>(std::llround(clamped)), false,
                              oldCopy.empty() ? nullptr : &oldCopy);
        };
        fieldRaw->SetOnValueChanged([commitValue](const int& v) { commitValue(v); });
        if (rowLabel)
        {
            InspectorDrag::SetupLabelDragInt(
                rowLabel, fieldRaw, applyPreview,
                [commitValue, fieldRaw]() { commitValue(fieldRaw->GetValue()); },
                defaultVal);
        }
        fieldCell->AddChild(std::move(field));
    }
    else // "slider"
    {
        const double scale = (f.Scale != 0.0) ? f.Scale : 1.0;
        const std::string key = f.Key;
        auto* slider = InspectorDrag::AddInspectorSlider(
            fieldCell,
            static_cast<float>(f.NumberValue),
            static_cast<float>(f.Min),
            static_cast<float>(f.Max),
            static_cast<float>(f.Step),
            true);
        if (slider)
        {
            struct SliderDragSession
            {
                bool Active = false;
                std::string InitialJson;
            };
            auto session = std::make_shared<SliderDragSession>();

            slider->SetOnValueChanging([ctx, key, scale, session](const float& v) {
                if (!session->Active)
                {
                    ECS::World* world = ctx.GetWorld ? ctx.GetWorld() : ctx.World;
                    if (world && ctx.Entity.IsValid() && world->IsValid(ctx.Entity))
                    {
                        if (const auto* comp = world->GetComponent<Components::ProcThreeTree>(ctx.Entity))
                            session->InitialJson = ProcThreeTree::GetRecipeJson(*comp);
                    }
                    session->Active = true;
                }
                PreviewRecipePatch(ctx, key, static_cast<double>(v) / scale);
            });
            slider->SetOnCancel([ctx, session]() {
                const std::string restore = session->InitialJson;
                const bool wasActive = session->Active;
                session->Active = false;
                session->InitialJson.clear();
                if (wasActive && !restore.empty())
                    RestoreRecipeJson(ctx, restore);
            });
            slider->SetOnValueChanged([ctx, key, scale, session](const float& v) {
                const std::string oldCopy = session->Active ? session->InitialJson : std::string{};
                session->Active = false;
                session->InitialJson.clear();
                CommitRecipePatch(ctx, key, static_cast<double>(v) / scale, false,
                                  oldCopy.empty() ? nullptr : &oldCopy);
            });
        }
    }
}

// Only the wind field belongs to the gesture. Restoring whole component bytes would also
// restore GPU handles and a recipe store ID that may have changed since the edit.
template<typename T>
auto HostFieldWriter(const InspectorContext& ctx, const char* label, T Components::ProcThreeTree::*member)
{
    using Target = Editor::HistorySnapshotTarget;
    struct State
    {
        Editor::HistoryWorldRef World;
        ECS::EntityHandle Entity;
        Editor::EditorChangeNotifications* Notifications;
        T Components::ProcThreeTree::*Member;

        bool Write(T value) const
        {
            ECS::World* world = World.Resolve();
            auto* plant = world ? world->GetComponentForWrite<Components::ProcThreeTree>(Entity) : nullptr;
            if (!plant)
                return false;
            plant->*Member = value;
            return true;
        }
    };
    const State state{Editor::HistoryWorldRef(ctx.GetWorld ? ctx.GetWorld() : ctx.World), ctx.Entity,
                      ctx.ChangeNotifications, member};
    const Target target(state,
        [](const State& s, Target::Snapshot& out) {
            ECS::World* world = s.World.Resolve();
            const auto* plant = world ? world->GetComponent<Components::ProcThreeTree>(s.Entity) : nullptr;
            if (!plant)
                return false;
            out.resize(sizeof(T));
            std::memcpy(out.data(), &(plant->*s.Member), sizeof(T));
            return true;
        },
        [](const State& s, const Target::Snapshot& bytes) {
            if (bytes.size() != sizeof(T))
                return false;
            T value{};
            std::memcpy(&value, bytes.data(), sizeof(T));
            return s.Write(value);
        },
        [](const State& s, Editor::EditChangeKind kind) {
            Editor::EditorChangeNotifications* changes = s.Notifications;
            if (ECS::World* world = s.World.Resolve(); world && changes)
                changes->NotifyComponentChange<Components::ProcThreeTree>(world, s.Entity, kind);
        });
    auto edit = std::make_shared<Editor::UndoRedoService::InteractiveEdit>();
    auto write = [undo = ctx.Undo, state, target, edit, label](T value, bool commit) {
        if (!undo)
        {
            if (commit && state.Write(value))
                target.Notify(Editor::EditChangeKind::Commit);
            return;
        }
        if (!*edit)
            *edit = undo->BeginInteractiveEdit(label, target);
        if (!*edit)
            return;
        if (!commit)
        {
            edit->Preview([&] { state.Write(value); });
            return;
        }
        auto gesture = std::move(*edit);
        state.Write(value);
        gesture.Commit();
    };
    return std::pair{write, [edit] { edit->Cancel(); }};
}

void AddHostWindSection(UIElement* parent, const InspectorContext& ctx, const Components::ProcThreeTree& comp,
                        bool windOnly = false)
{
    using Plant = Components::ProcThreeTree;
    Foldout* section = AddNativeSection(parent, "wind/host", windOnly ? "Wind" : "Host Wind & LODs", true);
    if (!section)
        return;
    UIElement* body = section->GetContentContainer();
    if (!body)
        return;

    auto makeToggle = [&](const char* label, bool Plant::*member) {
        const auto writer = HostFieldWriter(ctx, label, member).first;
        const auto commit = [writer](bool value) { writer(value, true); };
        InspectorDrag::AddToggleRow(body, label, comp.*member, commit);
    };
    auto makeFloat = [&](const char* label, float Plant::*member, float minValue, float maxValue) {
        const auto [writer, cancel] = HostFieldWriter(ctx, label, member);
        auto* slider = InspectorDrag::AddSliderRow(body, label, comp.*member, minValue, maxValue).second;
        slider->SetStep(0.01f);
        slider->SetOnValueChanging([writer](float value) { writer(value, false); });
        slider->SetOnValueChanged([writer](float value) { writer(value, true); });
        slider->SetOnCancel(cancel);
    };

    makeToggle("Wind Enabled", &Plant::WindEnabled);
    makeToggle("Use Scene Wind Volumes", &Plant::UseSceneWindVolumes);
    makeFloat("Wind Strength", &Plant::WindStrength, 0.0f, 2.0f);
    makeFloat("Wind Speed", &Plant::WindSpeed, 0.0f, 4.0f);
    makeFloat("Leaf Flutter", &Plant::WindFlutter, 0.0f, 2.0f);
    makeFloat("Wind Direction (deg)", &Plant::WindDirectionDeg, -180.0f, 180.0f);
    if (windOnly)
        return;
    makeToggle("Generate LODs", &Plant::GenerateLODs);
    {
        UIElement* row = InspectorUI::AddRow(body);
        InspectorUI::AddLabel(row, "Far Impostor");
        UIElement* fieldCell = InspectorUI::AddFieldContainer(row);
        auto t = std::make_unique<Toggle>();
        t->SetChecked(comp.ImpostorEnabled);
        t->SetTooltip("Far away, draw one baked octahedral impostor card for all parts of this tree.");
        t->SetOnValueChanged([ctx](const bool& v) {
            ECS::World* world = ctx.GetWorld ? ctx.GetWorld() : ctx.World;
            if (!world || !world->IsValid(ctx.Entity))
                return;
            if (const auto* c = world->GetComponent<Components::ProcThreeTree>(ctx.Entity))
            {
                Components::ProcThreeTree updated = *c;
                updated.ImpostorEnabled = v;
                world->AddComponentImmediate(ctx.Entity, updated);
                NotifyProcThreeTreeChanged(ctx.ChangeNotifications, world, ctx.Entity);
                if (ctx.RequestInspectorRefresh)
                    ctx.RequestInspectorRefresh();
            }
        });
        fieldCell->AddChild(std::move(t));
    }
    if (comp.ImpostorEnabled)
    {
        const auto row = InspectorDrag::AddSliderWithIntValueRow(
            body, "Impostor Screen Height (%)",
            static_cast<int>(comp.ImpostorScreenHeightPercent), 0, 100,
            "Set how small the tree must look before it draws its impostor card. Use 0 for automatic "
            "(one atlas pixel per screen pixel).");
        const auto applyPercent = [ctx](int value, bool preview) {
            ECS::World* world = ctx.GetWorld ? ctx.GetWorld() : ctx.World;
            if (!world || !world->IsValid(ctx.Entity))
                return;
            if (const auto* c = world->GetComponent<Components::ProcThreeTree>(ctx.Entity))
            {
                const auto clamped = static_cast<uint8_t>(std::clamp(value, 0, 100));
                if (c->ImpostorScreenHeightPercent == clamped)
                    return;
                Components::ProcThreeTree updated = *c;
                updated.ImpostorScreenHeightPercent = clamped;
                world->AddComponentImmediate(ctx.Entity, updated);
                if (preview)
                    NotifyProcThreeTreePreview(ctx.ChangeNotifications, world, ctx.Entity);
                else
                    NotifyProcThreeTreeChanged(ctx.ChangeNotifications, world, ctx.Entity);
            }
        };
        row.Slider->SetOnValueChanging([field = row.ValueField, applyPercent](const float& value) {
            const int pct = std::clamp(static_cast<int>(std::lround(value)), 0, 100);
            field->SetValueWithoutNotify(pct);
            applyPercent(pct, true);
        });
        row.Slider->SetOnValueChanged([slider = row.Slider, field = row.ValueField, applyPercent](const float& value) {
            const int pct = std::clamp(static_cast<int>(std::lround(value)), 0, 100);
            slider->SetValueWithoutNotify(static_cast<float>(pct));
            field->SetValueWithoutNotify(pct);
            applyPercent(pct, false);
        });
        row.ValueField->SetOnValueChanged([slider = row.Slider, field = row.ValueField, applyPercent](const int& value) {
            const int pct = std::clamp(value, 0, 100);
            slider->SetValueWithoutNotify(static_cast<float>(pct));
            field->SetValueWithoutNotify(pct);
            applyPercent(pct, false);
        });
    }
    makeToggle("Generate Colliders", &Plant::GenerateColliders);
    {
        UIElement* row = InspectorUI::AddRow(body);
        InspectorUI::AddLabel(row, "Collider Mode");
        UIElement* fieldCell = InspectorUI::AddFieldContainer(row);
        auto dd = std::make_unique<Dropdown>();
        dd->AddClass("inspector-dropdown");
        std::vector<Dropdown::Option> opts;
        opts.push_back(Dropdown::Option{"trunk", "Trunk"});
        opts.push_back(Dropdown::Option{"branches", "Trunk + Branches"});
        const int selected = (comp.ColliderMode == Components::ProcThreeTreeColliderMode::Branches) ? 1 : 0;
        dd->SetOptions(opts, selected);
        dd->SetOnValueChanged([ctx](const std::string& val) {
            ECS::World* world = ctx.GetWorld ? ctx.GetWorld() : ctx.World;
            if (!world || !world->IsValid(ctx.Entity))
                return;
            if (const auto* c = world->GetComponent<Components::ProcThreeTree>(ctx.Entity))
            {
                Components::ProcThreeTree updated = *c;
                updated.ColliderMode = (val == "branches")
                                           ? Components::ProcThreeTreeColliderMode::Branches
                                           : Components::ProcThreeTreeColliderMode::Trunk;
                world->AddComponentImmediate(ctx.Entity, updated);
                NotifyProcThreeTreeChanged(ctx.ChangeNotifications, world, ctx.Entity);
            }
        });
        fieldCell->AddChild(std::move(dd));
    }
}

} // namespace

void BuildProcThreeTreeInspector(const InspectorContext& ctx)
{
    ECS::World* world = ctx.GetWorld ? ctx.GetWorld() : ctx.World;
    if (!ctx.Parent || !world || !ctx.Entity.IsValid() || !world->IsValid(ctx.Entity))
        return;
    auto* comp = world->GetComponent<Components::ProcThreeTree>(ctx.Entity);
    if (!comp)
        return;

    SetLastActiveSelection(world, ctx.Entity, ctx.Undo, ctx.ChangeNotifications);

    std::string recipeJson = ProcThreeTree::GetRecipeJson(*comp);
    if (recipeJson.empty())
    {
        recipeJson = R"({"species":"English Oak","seed":334})";
        Components::ProcThreeTree updated = *comp;
        ProcThreeTree::SetRecipeJson(updated, recipeJson);
        world->AddComponentImmediate(ctx.Entity, updated);
    }

    ProcThreeTree::InspectorDescriptor desc{};
    std::string error;
    if (!ProcThreeTree::ProcThreeTreeRuntime::Get().GetInspectorDescriptor(recipeJson, desc, error))
    {
        InspectorUI::AddNotice(ctx.Parent, "Preset Library error: " + error,
                               EditorUI::InspectorNotice::Kind::Error);
        return;
    }

    const bool stylized = desc.Kind == "stylized";

    // Visual species/preset hero preview card
    auto hero = std::make_unique<UIElement>();
    hero->AddClass("procthreetree-inspector-hero");
    if (const auto slot = ProcThreeTree::TryResolveCatalogThumbSlot(desc.CatalogId))
    {
        auto thumb = std::make_unique<UIElement>();
        thumb->AddClass("procthreetree-inspector-hero-thumb");
        auto sprite = std::make_unique<UIElement>();
        sprite->AddClass("procthreetree-inspector-hero-sprite");
        sprite->AddClass(std::string(slot->AtlasClass));
        sprite->Style().Set(Style::BackgroundPosition,
                            BackgroundPositionValue::Percent(slot->PosXPercent, slot->PosYPercent));
        thumb->AddChild(std::move(sprite));
        hero->AddChild(std::move(thumb));
    }
    else if (desc.Kind == "grassTile")
    {
        if (const auto* visual = ProcThreeTree::FindGrassPresetVisual(desc.Species))
        {
            auto thumb = std::make_unique<UIElement>();
            thumb->AddClass("procthreetree-inspector-hero-preset");
            thumb->AddClass(std::string(visual->PictureClass));
            hero->AddChild(std::move(thumb));
        }
    }
    else if (desc.Kind == "hangingPlant")
    {
        if (const auto* visual = ProcThreeTree::FindHangingPlantVisual(desc.Species))
        {
            auto thumb = std::make_unique<UIElement>();
            thumb->AddClass("procthreetree-inspector-hero-preset");
            thumb->AddClass(std::string(visual->PictureClass));
            hero->AddChild(std::move(thumb));
        }
    }

    auto heroText = std::make_unique<UIElement>();
    heroText->AddClass("procthreetree-inspector-hero-text");
    auto heroName = std::make_unique<Label>();
    heroName->AddClass("procthreetree-inspector-hero-name");
    heroName->SetText(desc.Species);
    auto heroSub = std::make_unique<Label>();
    heroSub->AddClass("procthreetree-inspector-hero-sub");
    heroSub->SetText(desc.BotanicalName.empty() ? desc.Kind : (desc.BotanicalName + " · " + desc.Kind));
    heroText->AddChild(std::move(heroName));
    heroText->AddChild(std::move(heroSub));
    hero->AddChild(std::move(heroText));
    ctx.Parent->AddChild(std::move(hero));

    const std::string meshSummary =
        comp->RuntimeVertexCount > 0u
            ? (std::to_string(comp->RuntimeVertexCount) + " verts · " +
               std::to_string(comp->RuntimeTriangleCount) + " tris · " +
               std::to_string(comp->RuntimeLeafCount) + " leaves")
            : std::string("Pending generation...");
    InspectorUI::AddReadoutRow(ctx.Parent, "Mesh", nullptr, meshSummary, nullptr);

    // Seed row using native label/field layout
    auto seedField = std::make_unique<IntField>();
    seedField->SetRange(0, 999999);
    seedField->SetValueWithoutNotify(desc.Seed);
    seedField->SetOnValueChanged([ctx](const int& v) {
        CommitRecipePatch(ctx, "seed", std::clamp(v, 0, 999999));
    });
    InspectorUI::AddFieldRow(ctx.Parent, "Seed", std::move(seedField),
                             "Deterministic seed for procedural growth.");

    if (!stylized && !desc.IsRock && !desc.IsNature && !desc.IsCard)
    {
        bool weldEnabled = true;
        float weldRadius = 1.0f;
        const nlohmann::json parsedWeld = nlohmann::json::parse(recipeJson, nullptr, false);
        if (parsedWeld.is_object())
        {
            if (auto it = parsedWeld.find("branchCollarWeld"); it != parsedWeld.end() && it->is_boolean())
                weldEnabled = it->get<bool>();
            if (auto it = parsedWeld.find("branchCollarWeldRadius"); it != parsedWeld.end() && it->is_number())
                weldRadius = std::clamp(it->get<float>(), 0.3f, 2.5f);
        }
        UIElement* weldRow = InspectorUI::AddRow(ctx.Parent);
        InspectorUI::AddLabel(weldRow, "Branch Collar Welding");
        UIElement* weldCell = InspectorUI::AddFieldContainer(weldRow);
        auto weldToggle = std::make_unique<Toggle>();
        weldToggle->SetChecked(weldEnabled);
        weldToggle->SetTooltip("Weld primary branches into the trunk with smooth transition rings.");
        weldToggle->SetOnValueChanged([ctx](const bool& v) {
            CommitRecipePatch(ctx, "branchCollarWeld", v, false);
        });
        weldCell->AddChild(std::move(weldToggle));

        if (weldEnabled)
        {
            UIElement* radRow = InspectorUI::AddRow(ctx.Parent);
            InspectorUI::AddLabel(radRow, "Welding Radius");
            UIElement* radCell = InspectorUI::AddFieldContainer(radRow);
            auto* radSlider = InspectorDrag::AddInspectorSlider(radCell, weldRadius, 0.3f, 2.5f, 0.05f, true);
            if (radSlider)
            {
                radSlider->SetTooltip("Scale the branch collar cutout and blend radius (0.3x - 2.5x).");
                struct WeldSliderSession
                {
                    bool Active = false;
                    std::string InitialJson;
                };
                auto session = std::make_shared<WeldSliderSession>();
                radSlider->SetOnValueChanging([ctx, session](const float& v) {
                    if (!session->Active)
                    {
                        ECS::World* world = ctx.GetWorld ? ctx.GetWorld() : ctx.World;
                        if (world && ctx.Entity.IsValid() && world->IsValid(ctx.Entity))
                        {
                            if (const auto* comp = world->GetComponent<Components::ProcThreeTree>(ctx.Entity))
                                session->InitialJson = ProcThreeTree::GetRecipeJson(*comp);
                        }
                        session->Active = true;
                    }
                    PreviewRecipePatch(ctx, "branchCollarWeldRadius", static_cast<double>(std::clamp(v, 0.3f, 2.5f)));
                });
                radSlider->SetOnCancel([ctx, session]() {
                    const std::string restore = session->InitialJson;
                    const bool wasActive = session->Active;
                    session->Active = false;
                    session->InitialJson.clear();
                    if (wasActive && !restore.empty())
                        RestoreRecipeJson(ctx, restore);
                });
                radSlider->SetOnValueChanged([ctx, session](const float& v) {
                    const std::string oldCopy = session->Active ? session->InitialJson : std::string{};
                    session->Active = false;
                    session->InitialJson.clear();
                    CommitRecipePatch(ctx, "branchCollarWeldRadius", static_cast<double>(std::clamp(v, 0.3f, 2.5f)), false,
                                      oldCopy.empty() ? nullptr : &oldCopy);
                });
            }
        }
    }

    // Compact icon+text action button strip matching InspectorActionButton styling
    auto actionStrip = std::make_unique<UIElement>();
    actionStrip->AddClass("procthreetree-action-strip");

    auto openStudio = MakeCompactActionButton(
        stylized ? "Edit specimen" : "Open Preset Library", "procthreetree-action-studio",
        stylized ? "Edit the habitat, specimen, and style reference." : "Open the full Preset Library studio panel.");
    openStudio->SetOnClick([ctx, stylized](UIEvent&) {
        if (stylized)
        {
            auto* activeWorld = ctx.GetWorld ? ctx.GetWorld() : ctx.World;
            if (!activeWorld || !activeWorld->IsValid(ctx.Entity))
                return;
            const auto* plant = activeWorld->GetComponent<Components::ProcThreeTree>(ctx.Entity);
            if (!plant)
                return;
            ProcThreeTreeStudioPanel::RequestFocusPreset("stylized", ProcThreeTree::GetRecipeJson(*plant));
        }
        Editor::EditorPanelRegistry::Get().OpenPanel("ProcThreeTreeStudio");
    });

    auto randBtn = MakeCompactActionButton(
        "Randomize", "procthreetree-action-randomize",
        "Pick a new random seed as one undo step.");
    randBtn->SetOnClick([ctx](UIEvent&) {
        static std::mt19937 rng{std::random_device{}()};
        std::uniform_int_distribution<int> dist(0, 999999);
        CommitRecipePatch(ctx, "seed", dist(rng), true);
    });

    const std::string species = desc.Species;
    auto resetBtn = MakeCompactActionButton(
        "Reset", "inspector-action-restart",
        "Reset this recipe to its defaults.");
    resetBtn->SetOnClick([ctx, species, stylized](UIEvent&) {
        ECS::World* w = ctx.GetWorld ? ctx.GetWorld() : ctx.World;
        if (!w || !w->IsValid(ctx.Entity))
            return;
        auto* c = w->GetComponent<Components::ProcThreeTree>(ctx.Entity);
        if (!c)
            return;
        const std::string old = ProcThreeTree::GetRecipeJson(*c);
        std::string freshJson;
        std::string error;
        if (stylized)
        {
            const auto current = nlohmann::json::parse(old, nullptr, false);
            if (!current.is_object() || !current.contains("specimen") || !current.at("specimen").is_number_integer())
                return;
            freshJson = ProcThreeTree::VegetationRecipe(current.at("specimen").get<int>());
        }
        else if (!ProcThreeTree::ProcThreeTreeRuntime::Get().GetRecipeDefaults(species, "{}", freshJson, error))
            return;
        if (freshJson.empty() || freshJson == old)
            return;
        if (ctx.Undo)
            ctx.Undo->Execute(std::make_unique<ModifyProcThreeTreeRecipeCommand>(
                w, ctx.Entity, old, freshJson, "Reset Preset Library Recipe", ctx.ChangeNotifications));
        else
        {
            Components::ProcThreeTree updated = *c;
            ProcThreeTree::SetRecipeJson(updated, freshJson);
            w->AddComponentImmediate(ctx.Entity, updated);
        }
        if (ctx.RequestInspectorRefresh)
            ctx.RequestInspectorRefresh();
    });

    actionStrip->AddChild(std::move(openStudio));
    actionStrip->AddChild(std::move(randBtn));
    actionStrip->AddChild(std::move(resetBtn));
    InspectorUI::AddActionRow(ctx.Parent, "procthreetree-actions-row")->AddChild(std::move(actionStrip));

    // Matsynth procedural PBR surface material override
    if (!stylized && ProcThreeTree::IsMatsynthAvailable())
    {
        Foldout* matSection = AddNativeSection(ctx.Parent, "matsynth_surface", "Surface Material (Matsynth)", false);
        if (UIElement* matBody = matSection ? matSection->GetContentContainer() : nullptr)
        {
            const nlohmann::json parsedRecipe = nlohmann::json::parse(recipeJson, nullptr, false);
            const std::string currentMat =
                (parsedRecipe.is_object() && parsedRecipe.contains("matsynthMaterial") &&
                 parsedRecipe["matsynthMaterial"].is_string())
                    ? parsedRecipe["matsynthMaterial"].get<std::string>()
                    : std::string{};

            UIElement* row = InspectorUI::AddRow(matBody);
            InspectorUI::AddLabel(row, "Preset");
            UIElement* fieldCell = InspectorUI::AddFieldContainer(row);
            auto dd = std::make_unique<Dropdown>();
            dd->AddClass("inspector-dropdown");
            std::vector<Dropdown::Option> opts;
            opts.push_back(Dropdown::Option{"", "Default (TreeGen)"});
            int selectedIdx = 0;
            for (const auto& preset : ProcThreeTree::ListMatsynthPresets())
            {
                if (preset.Name == currentMat)
                    selectedIdx = static_cast<int>(opts.size());
                opts.push_back(Dropdown::Option{preset.Name, preset.DisplayName});
            }
            dd->SetOptions(opts, selectedIdx);
            dd->SetOnValueChanged([ctx](const std::string& val) {
                CommitRecipePatch(ctx, "matsynthMaterial", val, false);
            });
            fieldCell->AddChild(std::move(dd));

            auto clearBtn = MakeCompactActionButton("Clear", "inspector-action-restart",
                                                    "Revert to the default generated bark/rock material.");
            clearBtn->SetOnClick([ctx](UIEvent&) {
                CommitRecipePatch(ctx, "matsynthMaterial", "", true);
            });
            InspectorUI::AddActionRow(matBody, "procthreetree-matsynth-actions")->AddChild(std::move(clearBtn));
        }
    }

    // Show the sections supplied by this recipe.
    for (const auto& tab : desc.Tabs)
    {
        Foldout* tabSection = AddNativeSection(ctx.Parent, tab.Id, tab.Label, stylized || tab.Id == "shape");
        if (!tabSection)
            continue;
        UIElement* tabBody = tabSection->GetContentContainer();
        if (!tabBody)
            continue;

        for (const auto& sec : tab.Sections)
        {
            Foldout* subSection = AddNativeSection(tabBody, tab.Id + "/" + sec.Id, sec.Title, sec.Open);
            if (!subSection)
                continue;
            UIElement* subBody = subSection->GetContentContainer();
            if (!subBody)
                continue;
            for (const auto& field : sec.Fields)
                AddFieldRow(subBody, ctx, field);
        }
        if (tab.Id == "wind")
        {
            Components::ProcThreeTree compCopy = *comp;
            AddHostWindSection(tabBody, ctx, compCopy);
        }
    }
    if (stylized)
        AddHostWindSection(ctx.Parent, ctx, *comp, true);
}

} // namespace GameEngine::ProcThreeTreeEditor
