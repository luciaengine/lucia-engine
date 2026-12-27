#include "RavineInspector.h"

#include "RavineComponent.h"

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
#include "UI/Controls/Label.h"
#include "UI/Controls/Toggle.h"
#include "UI/UIManager.h"
#include "UI/UIManagerRef.h"
#include "UndoRedo/UndoRedoService.h"

#include <cstdio>
#include <cstring>
#include <functional>
#include <map>
#include <memory>
#include <string>
#include <string_view>
#include <vector>

namespace GameEngine::RavineEditor
{
namespace
{

using Comp = Components::RavineGorge;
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
    const std::string fullKey = "RavineGorge/" + std::string(key);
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

void ApplyImmediate(const InspectorContext& ctx, const std::string& label,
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

    ComponentEditTarget target{world, ctx.Entity, ctx.ChangeNotifications};
    auto edit = ctx.Undo->BeginInteractiveEdit(
        label,
        History::SnapshotTarget(target, ComponentEditTarget::Capture,
                                ComponentEditTarget::Restore, ComponentEditTarget::Notify));
    if (!edit)
    {
        write();
        ComponentEditTarget::Notify(target, Editor::EditChangeKind::Commit);
        return;
    }
    write();
    edit.Commit();
}

void ApplyPreviewOrCommit(const InspectorContext& ctx,
                          const std::shared_ptr<History::InteractiveEdit>& edit,
                          const std::string& label,
                          bool commit,
                          const std::function<void(Comp&)>& mutate)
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

    ComponentEditTarget target{world, ctx.Entity, ctx.ChangeNotifications};
    if (!*edit)
    {
        *edit = ctx.Undo->BeginInteractiveEdit(
            label,
            History::SnapshotTarget(target, ComponentEditTarget::Capture,
                                    ComponentEditTarget::Restore, ComponentEditTarget::Notify));
    }
    if (!*edit)
    {
        writeValue();
        ComponentEditTarget::Notify(target, commit ? Editor::EditChangeKind::Commit : Editor::EditChangeKind::Preview);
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

void AddToggle(UIElement* parent, const InspectorContext& ctx, const std::string& label,
               bool initial, std::function<void(Comp&, bool)> setter)
{
    UIElement* row = InspectorUI::AddRow(parent);
    InspectorUI::AddLabel(row, label);
    UIElement* cell = InspectorUI::AddFieldContainer(row);
    auto toggle = std::make_unique<Toggle>();
    toggle->SetValueWithoutNotify(initial);
    toggle->SetOnValueChanged([ctx, label, setter](bool v) {
        ApplyImmediate(ctx, "Toggle " + label, [setter, v](Comp& c) { setter(c, v); });
    });
    cell->AddChild(std::move(toggle));
}

void AddFloatSlider(UIElement* parent, const InspectorContext& ctx, const std::string& label,
                    float initial, float minValue, float maxValue, float defaultValue,
                    std::function<void(Comp&, float)> setter)
{
    auto edit = std::make_shared<History::InteractiveEdit>();
    auto apply = [ctx, edit, label, setter](float value, bool commit) {
        ApplyPreviewOrCommit(ctx, edit, "Change " + label, commit,
                             [setter, value](Comp& c) { setter(c, value); });
    };

    const auto row = InspectorDrag::AddFloatSliderRow(
        parent, label, initial, minValue, maxValue,
        [apply](float v) { apply(v, false); },
        [apply](float v) { apply(v, true); });
    InspectorDrag::SetupLabelDragSlider(row.Label, row.Slider, nullptr, nullptr, defaultValue);
}

void AddChoiceDropdown(UIElement* parent, const InspectorContext& ctx, const std::string& label,
                       const std::vector<std::string>& options, int selectedIndex,
                       std::function<void(Comp&, int)> setter)
{
    UIElement* row = InspectorUI::AddRow(parent);
    InspectorUI::AddLabel(row, label);
    UIElement* cell = InspectorUI::AddFieldContainer(row);
    auto dd = std::make_unique<Dropdown>();
    dd->SetOptionsFromLabels(options, selectedIndex);
    dd->SetOnValueChanged([ctx, label, setter, options](const std::string& val) {
        for (std::size_t i = 0; i < options.size(); ++i)
        {
            if (options[i] == val)
            {
                ApplyImmediate(ctx, "Change " + label,
                               [setter, idx = static_cast<int>(i)](Comp& c) { setter(c, idx); });
                break;
            }
        }
    });
    cell->AddChild(std::move(dd));
}

std::string FormatStatusText(ECS::World* world, ECS::EntityHandle entity)
{
    if (!world || !entity.IsValid() || !world->IsValid(entity))
        return "Unavailable";
    const auto* status = world->GetComponent<Components::RavineGorgeStatus>(entity);
    if (!status)
        return "Waiting for runtime...";

    const std::string_view stage = status->Stage[0] != '\0' ? std::string_view(status->Stage) : "";
    switch (status->State)
    {
    case 1u:
        if (!stage.empty())
            return "Initializing (" + std::to_string(status->ProgressPercent) + "%): " + std::string(stage);
        return "Initializing (" + std::to_string(status->ProgressPercent) + "%)";
    case 2u:
    {
        char buf[160]{};
        const char* pathLabel = status->ZeroCopyActive ? "Zero-Copy Metal" : "Staging Upload";
        if (status->RenderWidth > 0u && status->RenderHeight > 0u)
        {
            std::snprintf(buf, sizeof(buf), "Ready · %ux%u · %.1f ms · %s",
                          status->RenderWidth, status->RenderHeight, status->LatencyMs, pathLabel);
        }
        else
        {
            std::snprintf(buf, sizeof(buf), "Ready · %.1f ms · %s", status->LatencyMs, pathLabel);
        }
        return std::string(buf);
    }
    case 3u:
        return stage.empty() ? "Failed" : ("Failed: " + std::string(stage));
    default:
        return "Waiting for runtime...";
    }
}

class RavineStatusLabel final : public Label
{
public:
    RavineStatusLabel(InspectorContext ctx)
        : m_Ctx(std::move(ctx))
    {
        AddClass("inspector-note");
        UpdateText();
        if (UIManager* mgr = m_Ctx.Parent ? m_Ctx.Parent->GetOwnerManager() : nullptr)
        {
            m_RefreshManager = UIManagerRef(mgr);
            m_RefreshToken = mgr->RegisterPeriodicRefresh([this]() { UpdateText(); });
        }
    }

    ~RavineStatusLabel() override
    {
        if (UIManager* mgr = m_RefreshManager.Get(); mgr && m_RefreshToken != 0u)
            mgr->UnregisterPeriodicRefresh(m_RefreshToken);
    }

private:
    void UpdateText()
    {
        SetText(FormatStatusText(ResolveWorld(m_Ctx), m_Ctx.Entity));
    }

    InspectorContext m_Ctx;
    UIManagerRef m_RefreshManager;
    std::uint64_t m_RefreshToken = 0u;
};

} // namespace

void BuildRavineInspector(const InspectorContext& ctx)
{
    ECS::World* world = ResolveWorld(ctx);
    if (!ctx.Parent || !world || !ctx.Entity.IsValid() || !world->HasComponent<Comp>(ctx.Entity))
        return;

    const Comp c = *world->GetComponent<Comp>(ctx.Entity);
    const Comp d{};

    if (Foldout* playback = AddSection(ctx.Parent, "Playback", "Playback", true))
    {
        UIElement* body = playback->GetContentContainer();
        if (UIElement* statusRow = InspectorUI::AddRow(body))
        {
            InspectorUI::AddLabel(statusRow, "Status");
            UIElement* cell = InspectorUI::AddFieldContainer(statusRow);
            cell->AddChild(std::make_unique<RavineStatusLabel>(ctx));
        }

        auto actionsRow = std::make_unique<UIElement>();
        actionsRow->AddClass("ravine-transport-row");
        auto resetBtn = std::make_unique<Button>();
        resetBtn->SetText("Reset Time");
        resetBtn->SetOnClick([ctx](UIEvent&) {
            ApplyImmediate(ctx, "Ravine Reset Time", [](Comp& x) { ++x.ResetRequestNonce; });
        });
        actionsRow->AddChild(std::move(resetBtn));
        body->AddChild(std::move(actionsRow));

        AddToggle(body, ctx, "Enabled", c.Enabled, [](Comp& x, bool v) { x.Enabled = v; });
        AddToggle(body, ctx, "Render in Scene View", c.RenderInSceneView,
                  [](Comp& x, bool v) { x.RenderInSceneView = v; });
        AddToggle(body, ctx, "Paused", c.Paused, [](Comp& x, bool v) { x.Paused = v; });
        AddFloatSlider(body, ctx, "Playback Speed", c.PlaybackSpeed, 0.0f, 4.0f, d.PlaybackSpeed,
                       [](Comp& x, float v) { x.PlaybackSpeed = v; });
    }

    if (Foldout* rendering = AddSection(ctx.Parent, "Rendering", "Rendering", true))
    {
        UIElement* body = rendering->GetContentContainer();
        AddFloatSlider(body, ctx, "Resolution Scale", c.ResolutionScale, 0.25f, 1.0f, d.ResolutionScale,
                       [](Comp& x, float v) { x.ResolutionScale = v; });
        AddFloatSlider(body, ctx, "Exposure Scale", c.ExposureScale, 0.1f, 4.0f, d.ExposureScale,
                       [](Comp& x, float v) { x.ExposureScale = v; });
        AddToggle(body, ctx, "Include Sky", c.IncludeSky, [](Comp& x, bool v) { x.IncludeSky = v; });
        AddChoiceDropdown(body, ctx, "Look Mode", {"Scene HDR", "Upstream Filmic"},
                          c.UpstreamFilmicLook ? 1 : 0,
                          [](Comp& x, int idx) { x.UpstreamFilmicLook = (idx == 1); });

        auto note = std::make_unique<Label>();
        note->SetText("Procedural limestone gorge, rainforest canopy, waterfall, and 3D plunge pool.");
        note->AddClass("inspector-note");
        body->AddChild(std::move(note));
    }
}

} // namespace GameEngine::RavineEditor
