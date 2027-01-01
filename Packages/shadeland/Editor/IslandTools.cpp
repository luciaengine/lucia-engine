#include "IslandTools.h"
#include "IslandPresetStroke.h"

#include "ECS/ECSTemplates.h"
#include "ECS/World.h"
#include "ECS/WorldTemplateImplementations.inl"
#include "Input/KeyCodes.h"
#include "Inspectors/InspectorDragHelpers.h"
#include "Inspectors/InspectorUIHelpers.h"
#include "SceneView/SceneViewController.h"
#include "SceneView/SceneViewToolStripRegistry.h"
#include "SceneView/SceneViewTools.h"
#include "SceneView/ISceneToolToolbar.h"
#include "UI/Controls/Button.h"
#include "UI/Controls/Dropdown.h"
#include "UI/Controls/Label.h"
#include "UndoRedo/CompoundScope.h"

#include <algorithm>
#include <memory>

namespace GameEngine::Shadeland
{
namespace
{
using namespace Editor::SceneTools;
using Island = Components::ShadelandIsland;

struct Tool
{
    const char* Key;
    const char* Label;
    const char* Group;
    int Shortcut;
};

constexpr Tool kTools[] = {
    {"raise", "Raise", "Sculpt", 1}, {"lower", "Lower", "Sculpt", 2}, {"push", "Push", "Sculpt", 3},
    {"smooth", "Smooth", "Sculpt", 4}, {"flatten", "Flatten", "Sculpt", 5}, {"cliff", "Cliff", "Sculpt", 6},
    {"noise", "Roughen", "Sculpt", 7}, {"paint-sand", "Sand", "Paint", 8},
    {"paint-grass", "Grass", "Paint", 8}, {"paint-rock", "Bare rock", "Paint", 8},
    {"paint-auto", "Natural", "Paint", 8}, {"waterfall", "Waterfall", "Paint", 8},
    {"rock", "Rock", "Place", 9},
    {"stack", "Sea stack", "Place", 9}, {"palm", "Palm", "Place", 9}, {"tree", "Tree", "Place", 9},
    {"bush", "Bush", "Place", 9}, {"plant", "Plant", "Place", 9}, {"shell", "Shell", "Place", 9},
    {"preset", "Preset", "Place", 9}, {"erase", "Erase", "Place", 0}
};

struct Option
{
    const char* Label;
    float Brush::* Field;
    float Min;
    float Max;
};
constexpr Option kOptions[] = {{"Size", &Brush::Size, 0, 1}, {"Strength", &Brush::Strength, 0.05f, 1},
                               {"Density", &Brush::Density, 0, 1}, {"Cliff height", &Brush::CliffHeight, 1, 20}};

Brush g_Brush;
BrushPreset g_Preset;
constexpr size_t kPresetTool = std::find_if(std::begin(kTools), std::end(kTools),
                                            [](const Tool& tool) { return std::string_view(tool.Key) == "preset"; }) - std::begin(kTools);
size_t g_Tool = 0;
constexpr int kPaintGroup = 8;
constexpr int kPlaceGroup = 9;
constexpr int kErase = 0;
constexpr float kSizeStep = 0.05f;
constexpr const char* kBrushKeys = "B paints or places with the last brush. V erases. Use + or - to resize.";
size_t g_PaintTool = std::find_if(std::begin(kTools), std::end(kTools),
                                  [](const Tool& tool) { return tool.Shortcut == kPaintGroup; }) - std::begin(kTools);

std::string ToolKeys(const Tool& tool)
{
    if (tool.Shortcut == kErase)
        return "V, 0";
    return std::to_string(tool.Shortcut);
}

void SyncInspectors();
void Select(size_t index)
{
    if (index == kPresetTool && g_Preset.Uri.empty())
    {
        const auto presets = LibraryPresets();
        if (presets.empty())
            return;
        g_Preset = presets.front();
    }
    if (kTools[index].Shortcut == kPaintGroup || kTools[index].Shortcut == kPlaceGroup)
        g_PaintTool = index;
    g_Tool = index;
    g_Brush.Tool = kTools[index].Key;
    SyncInspectors();
}

struct InspectorBrush
{
    UIElement::WeakRef<Dropdown> Choice;
    UIElement::WeakRef<Dropdown> Collection;
    UIElement::WeakRef<Dropdown> Preset;
    std::array<UIElement::WeakRef<Slider>, std::size(kOptions)> Sliders;
    std::array<UIElement::WeakRef<FloatField>, std::size(kOptions)> Fields;
};
std::vector<InspectorBrush> g_Inspectors;

void SetPresetOptions(Dropdown& collection, Dropdown& preset)
{
    const auto presets = LibraryPresets();
    if (presets.empty())
        return;
    if (std::ranges::find(presets, g_Preset.Uri, &BrushPreset::Uri) == presets.end())
        g_Preset = presets.front();
    std::vector<Dropdown::Option> groups, choices;
    int groupIndex = 0, choiceIndex = 0;
    for (const auto& entry : presets)
    {
        if (groups.empty() || groups.back().value != entry.Group)
            groups.push_back({entry.Group, entry.Group});
        if (entry.Group != g_Preset.Group)
            continue;
        groupIndex = static_cast<int>(groups.size()) - 1;
        if (entry.Uri == g_Preset.Uri)
            choiceIndex = static_cast<int>(choices.size());
        choices.push_back({entry.Uri, entry.Label});
    }
    collection.SetOptions(groups, groupIndex);
    preset.SetOptions(choices, choiceIndex);
}

void SyncInspectors()
{
    std::erase_if(g_Inspectors, [](const auto& controls) { return !controls.Choice.Get(); });
    for (auto& controls : g_Inspectors)
    {
        controls.Choice.Get()->SetSelectedIndexWithoutNotify(static_cast<int>(g_Tool));
        if (auto* preset = controls.Preset.Get(); preset && controls.Collection.Get() && preset->GetSelectedValue() != g_Preset.Uri)
            SetPresetOptions(*controls.Collection.Get(), *preset);
        for (size_t i = 0; i < std::size(kOptions); ++i)
        {
            const float value = g_Brush.*kOptions[i].Field;
            if (auto* slider = controls.Sliders[i].Get())
                slider->SetValueWithoutNotify(value);
            if (auto* field = controls.Fields[i].Get())
                field->SetValueWithoutNotify(value);
        }
    }
}

class BrushToolbar
{
public:
    void Refresh()
    {
        if (auto* host = m_Host.Get(); host && m_Name.Get())
            Update(*host);
    }

    void Update(UIElement& toolbar)
    {
        if (!m_Name.Get() || m_Host.Get() != &toolbar)
        {
            toolbar.RemoveAllChildren();
            Build(toolbar);
        }
        if (m_Selected != g_Tool || (g_Tool == kPresetTool && m_Preset != g_Preset.Uri))
        {
            if (m_Selected < std::size(kTools))
                m_Buttons[m_Selected].Get()->RemoveClass("icon-active");
            m_Selected = g_Tool;
            const auto& tool = kTools[g_Tool];
            m_Buttons[g_Tool].Get()->AddClass("icon-active");
            m_Preset = g_Preset.Uri;
            m_Name.Get()->SetText(g_Tool == kPresetTool ? g_Preset.Label : tool.Label);
            for (size_t i = 0; i < std::size(kOptions); ++i)
            {
                const auto field = kOptions[i].Field;
                const bool show = field == &Brush::Size || (field == &Brush::Strength && std::string_view(tool.Key) != "waterfall" && tool.Shortcut != kPlaceGroup && tool.Shortcut != kErase) ||
                                  (field == &Brush::Density && tool.Shortcut == kPlaceGroup) ||
                                  (field == &Brush::CliffHeight && std::string_view(tool.Key) == "cliff");
                if (show)
                    m_Rows[i].Get()->RemoveClass("hidden");
                else
                    m_Rows[i].Get()->AddClass("hidden");
            }
        }
        for (size_t i = 0; i < std::size(kOptions); ++i)
        {
            auto* slider = m_Sliders[i].Get();
            const auto value = g_Brush.*kOptions[i].Field;
            if (slider->GetValue() != value)
                slider->SetValueWithoutNotify(value);
        }
    }

private:
    void Build(UIElement& toolbar)
    {
        m_Host = UIElement::MakeWeakRef(&toolbar);
        m_Selected = std::size(kTools);
        UIElement* group = nullptr;
        for (size_t i = 0; i < std::size(kTools); ++i)
        {
            const auto& tool = kTools[i];
            if (!i || std::string_view(tool.Group) != kTools[i - 1].Group || !tool.Shortcut)
            {
                auto row = std::make_unique<UIElement>();
                group = row.get();
                group->AddClass("shadeland-tools");
                toolbar.AddChild(std::move(row));
            }
            auto button = std::make_unique<Button>();
            button->SetId(std::string("ShadelandBrush-") + tool.Key);
            button->AddClass("small");
            button->AddClass("secondary");
            button->AddClass("icon-button");
            button->AddClass(std::string("shadeland-") + tool.Key);
            button->SetTooltip(std::string_view(tool.Key) == "waterfall" ? "Waterfall (8) · Dab the top or paint across the lip. Water finds its own path downhill. Shift-drag to erase." : std::string(tool.Group) + " · " + tool.Label + " (" + ToolKeys(tool) + ")");
            button->SetOnClick([i](UIEvent&) { Select(i); });
            m_Buttons[i] = UIElement::MakeWeakRef(button.get());
            group->AddChild(std::move(button));
        }
        auto name = std::make_unique<Label>();
        name->AddClass("shadeland-active");
        m_Name = UIElement::MakeWeakRef(name.get());
        toolbar.AddChild(std::move(name));
        for (size_t i = 0; i < std::size(kOptions); ++i)
        {
            const auto& option = kOptions[i];
            auto row = std::make_unique<UIElement>();
            row->AddClass("shadeland-setting");
            auto label = std::make_unique<Label>();
            label->SetText(option.Label);
            row->AddChild(std::move(label));
            auto* slider = InspectorDrag::AddInspectorSlider(row.get(), g_Brush.*option.Field, option.Min, option.Max);
            if (option.Field == &Brush::Size)
                slider->SetTooltip("Use + or = to grow the brush and - to shrink it. Keypad + and - also work.");
            slider->SetId(std::string("ShadelandSetting-") + std::to_string(i));
            const auto change = [field = option.Field](float value) {
                g_Brush.*field = value;
                SyncInspectors();
            };
            slider->SetOnValueChanging(change);
            slider->SetOnValueChanged(change);
            m_Rows[i] = UIElement::MakeWeakRef(row.get());
            m_Sliders[i] = UIElement::MakeWeakRef(slider);
            toolbar.AddChild(std::move(row));
        }
    }

    size_t m_Selected = std::size(kTools);
    std::string m_Preset;
    UIElement::WeakRef<> m_Host;
    UIElement::WeakRef<Label> m_Name;
    std::array<UIElement::WeakRef<Button>, std::size(kTools)> m_Buttons;
    std::array<UIElement::WeakRef<>, std::size(kOptions)> m_Rows;
    std::array<UIElement::WeakRef<Slider>, std::size(kOptions)> m_Sliders;
};

class IslandTool final : public ISceneTool, public ISceneToolToolbar
{
public:
    explicit IslandTool(SceneViewController& view) : m_View(view) {}
    const char* GetName() const override { return "Shadeland"; }
    void OnFrame(std::chrono::steady_clock::time_point now) override
    {
        m_Toolbar.Refresh();
        if (!m_Dragging || std::string_view(g_Brush.Tool) == "waterfall" || now <= m_LastWork)
            return;
        const auto elapsed = std::chrono::duration<float>(now - m_LastWork).count();
        m_LastWork = now;
        Send("work", std::min(elapsed, .1f));
    }
    void UpdateToolbar(UIElement& toolbar) override { m_Toolbar.Update(toolbar); }
    void GatherGizmos(GizmoCollector&) override {}
    void OnDeactivated() override { OnPointerLeave(); }
    void OnPointerLeave() override
    {
        Send("leave");
        m_Dragging = false;
    }
    std::string_view StatusText() const override
    {
        if (std::string_view(g_Brush.Tool) == "waterfall")
            return "Waterfall  ·  Paint the top for automatic downhill flow  ·  +/- Width  ·  Shift-drag to erase";
        if (g_Tool == kPresetTool)
            m_Status = g_Preset.Label + "  ·  Right-click Shadeland to choose a preset  ·  +/- Size  ·  Shift erases painted presets";
        else
            m_Status = std::string(kTools[g_Tool].Label) + "  ·  +/- Size  ·  B Paint/Place  ·  V Erase  ·  Shift for alternate stroke";
        return m_Status;
    }

    bool OnKeyEvent(const SceneKeyEvent& event) override
    {
        if (!event.pressed || event.primary || event.ctrl || event.alt || m_Dragging)
            return false;
        const int key = static_cast<int>(event.keyCode);
        if (event.shift && key != Input::kKeyCode_Equal)
            return false;

        const bool grow = key == Input::kKeyCode_Equal || key == Input::kKeyCode_NumPadAdd;
        if (grow || key == Input::kKeyCode_Minus || key == Input::kKeyCode_NumPadSubtract)
        {
            g_Brush.Size = std::clamp(g_Brush.Size + (grow ? kSizeStep : -kSizeStep), 0.f, 1.f);
            SyncInspectors();
        }
        else if (key == Input::kKeyCode_B)
            Select(g_PaintTool);
        else if (key == Input::kKeyCode_V || (key >= Input::kKeyCode_0 && key <= Input::kKeyCode_9))
        {
            const int shortcut = key == Input::kKeyCode_V ? kErase : key - Input::kKeyCode_0;
            for (size_t offset = 1; offset <= std::size(kTools); ++offset)
            {
                const auto index = (g_Tool + offset) % std::size(kTools);
                if (kTools[index].Shortcut == shortcut)
                {
                    Select(index);
                    break;
                }
            }
        }
        else
            return false;
        m_Toolbar.Refresh();
        Send("move");
        return true;
    }

    void OnPointerEvent(const ScenePointerEvent& event) override
    {
        if (event.viewW <= 0 || event.viewH <= 0)
            return;
        if (event.phase != PointerPhase::Move && event.button != PointerButton::Left)
            return;
        if (event.alt && !m_Dragging)
            return OnPointerLeave();
        if (!m_Dragging)
        {
            m_Entity = {};
            m_View.GetWorld().Query<ECS::Read<Island>>().Each([this](ECS::EntityHandle entity, const Island&) {
                if (!m_Entity.IsValid()) m_Entity = entity;
            });
        }
        m_X = event.viewX / event.viewW;
        m_Y = event.viewY / event.viewH;
        m_Shift = event.shift;
        if (event.phase == PointerPhase::Down)
        {
            m_Dragging = true;
            // Down does a short tap immediately. The frame clock owns the
            // remaining duration, independent of mouse event frequency.
            m_LastWork = std::chrono::steady_clock::now() + std::chrono::milliseconds(60);
            Send("down");
        }
        else if (event.phase == PointerPhase::Up)
        {
            Send("up");
            m_Dragging = false;
        }
        else if (!m_Dragging || std::string_view(g_Brush.Tool) == "waterfall")
            Send("move");
    }

private:
    void Send(const char* phase, float seconds = .06f)
    {
        auto& world = m_View.GetWorld();
        if (!m_Entity.IsValid() || !world.IsValid(m_Entity))
            return;
        const auto* island = world.GetComponent<Island>(m_Entity);
        if (!island)
            return;
        for (auto* plugin : Plugins::EnginePluginRegistry::Get().GetEnabledPlugins())
        {
            if (std::string_view(plugin->GetDescriptor().Id) != "shadeland")
                continue;
            auto* runtime = static_cast<IslandPlugin*>(plugin);
            auto brush = g_Brush;
            brush.Seconds = seconds;
            InspectorContext context{};
            context.World = &world;
            context.Entity = m_Entity;
            context.Undo = m_View.GetUndoRedoService();
            context.ChangeNotifications = m_View.GetChangeNotifications();
            const auto before = island->Revision;
            PresetDab dab;
            if (g_Tool == kPresetTool || kTools[g_Tool].Shortcut == kErase)
            {
                if (std::string_view(phase) == "down")
                    m_Presets.Begin(context, g_Tool == kPresetTool ? g_Preset.Uri : std::string{});
                brush.Spacing = m_Presets.Spacing();
                brush.Placement = &dab;
            }
            const auto revision = runtime->Paint(world.GetWorldId(), m_Entity, m_View.GetViewId(),
                                                  before, brush, phase, m_X, m_Y, m_Shift);
            if (dab.Radius > 0)
                m_Presets.Apply(context, dab);
            if (std::string_view(phase) == "up" || std::string_view(phase) == "leave")
            {
                Editor::CompoundScope group(m_Presets.Changed() ? context.Undo : nullptr, "Paint Shadeland presets");
                if (revision != before)
                    CommitStroke(context, revision);
                m_Presets.Commit(context);
            }
            break;
        }
    }

    BrushToolbar m_Toolbar;
    IslandPresetStroke m_Presets;
    SceneViewController& m_View;
    ECS::EntityHandle m_Entity{};
    std::chrono::steady_clock::time_point m_LastWork{};
    bool m_Dragging = false;
    bool m_Shift = false;
    float m_X = 0, m_Y = 0;
    mutable std::string m_Status;
};

std::vector<ContextMenuManipulator::Item> Menu(const OpenColorPickerWindowFn&)
{
    std::vector<ContextMenuManipulator::Item> items;
    for (size_t i = 0; i < std::size(kTools); ++i)
    {
        const auto& tool = kTools[i];
        if (i == kPresetTool)
        {
            for (const auto& preset : LibraryPresets())
            {
                auto& item = items.emplace_back();
                item.Path = "Place/Presets/" + preset.Group + "/" + preset.Label;
                item.State = [uri = preset.Uri] {
                    ContextMenuManipulator::ItemState state{};
                    state.Checked = g_Tool == kPresetTool && g_Preset.Uri == uri;
                    return state;
                };
                item.OnActivate = [preset] {
                    g_Preset = preset;
                    Select(kPresetTool);
                };
            }
            continue;
        }
        auto& item = items.emplace_back();
        item.Path = std::string(tool.Group) + "/" + tool.Label + " (" + ToolKeys(tool) + ")";
        item.State = [i] {
            ContextMenuManipulator::ItemState state{};
            state.Checked = g_Tool == i;
            return state;
        };
        item.OnActivate = [i] { Select(i); };
    }
    for (const auto& option : kOptions)
    {
        for (int step = 1; step <= 5; ++step)
        {
            const float value = std::clamp(option.Max * step / 5.f, option.Min, option.Max);
            auto& item = items.emplace_back();
            const auto label = option.Max == 1 ? std::to_string(step * 20) + "%" : std::to_string(step * 4) + " m";
            item.Path = std::string(option.Label) + "/" + label;
            item.OnActivate = [field = option.Field, value] { g_Brush.*field = value; SyncInspectors(); };
        }
    }
    return items;
}
}

void AddBrushControls(UIElement* parent)
{
    auto choice = std::make_unique<Dropdown>();
    std::vector<Dropdown::Option> labels;
    for (const auto& tool : kTools)
        labels.push_back({tool.Key, tool.Label});
    choice->SetOptions(labels, static_cast<int>(g_Tool));
    choice->SetOnValueChanged([](const std::string& value) {
        for (size_t i = 0; i < std::size(kTools); ++i)
            if (kTools[i].Key == value)
                Select(i);
    });
    std::erase_if(g_Inspectors, [](const auto& controls) { return !controls.Choice.Get(); });
    auto& controls = g_Inspectors.emplace_back();
    controls.Choice = UIElement::MakeWeakRef(choice.get());
    InspectorUI::AddFieldRow(parent, "Tool", std::move(choice), kBrushKeys);
    auto collection = std::make_unique<Dropdown>();
    auto preset = std::make_unique<Dropdown>();
    SetPresetOptions(*collection, *preset);
    if (!preset->GetSelectedValue().empty())
    {
        collection->SetOnValueChanged([](const std::string& value) {
            // SetOptions also signals selection when synchronizing a second
            // inspector or choosing a preset from the Scene View menu.
            if (value == g_Preset.Group)
                return;
            for (const auto& entry : LibraryPresets())
                if (entry.Group == value)
                {
                    g_Preset = entry;
                    Select(kPresetTool);
                    break;
                }
        });
        preset->SetOnValueChanged([](const std::string& value) {
            if (value == g_Preset.Uri)
                return;
            for (const auto& entry : LibraryPresets())
                if (entry.Uri == value)
                {
                    g_Preset = entry;
                    Select(kPresetTool);
                    break;
                }
        });
        controls.Collection = UIElement::MakeWeakRef(collection.get());
        controls.Preset = UIElement::MakeWeakRef(preset.get());
        InspectorUI::AddFieldRow(parent, "Collection", std::move(collection), "Choose a habitat or your saved vegetation and rock presets.");
        InspectorUI::AddFieldRow(parent, "Preset", std::move(preset), "Paint an editable object on dry land. Shift erases painted presets.");
    }
    for (const auto& option : kOptions)
    {
        const auto change = [field = option.Field](float value) { g_Brush.*field = value; SyncInspectors(); };
        const auto row = InspectorDrag::AddFloatSliderRow(parent, option.Label, g_Brush.*option.Field,
                                                           option.Min, option.Max, change, change);
        controls.Sliders[&option - kOptions] = UIElement::MakeWeakRef(row.Slider);
        controls.Fields[&option - kOptions] = UIElement::MakeWeakRef(row.ValueField);
        InspectorDrag::SetupLabelDragSlider(row.Label, row.Slider, nullptr, nullptr, Brush{}.*option.Field);
    }
}

void RegisterTools()
{
    Editor::SceneViewToolStripEntry entry;
    entry.Id = kToolId;
    entry.PinToToolbar = true;
    entry.DisplayName = "Shadeland";
    entry.Icon = kIcon;
    entry.Tooltip = std::string("Shadeland brush. ") + kBrushKeys + " Right-click for tools and settings.";
    entry.IsAvailable = [](ECS::World* world) { return world && world->Query<ECS::Read<Island>>().Count() > 0; };
    entry.UnavailableReason = "Create a Shadeland Island to use the brush.";
    entry.CreateTool = [](SceneViewController& view) { return std::make_unique<IslandTool>(view); };
    entry.ContextMenuItems = Menu;
    entry.ActivatesForSelection = [](ECS::World& world, ECS::EntityHandle primary, const auto&) {
        return primary.IsValid() && world.IsValid(primary) && world.HasComponent<Island>(primary);
    };
    Editor::SceneViewToolStripRegistry::Get().Register(std::move(entry));
}
}
