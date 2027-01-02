#include "NedoBakerInspector.h"
#include "NedoBakerComponent.h"
#include "NedoBakerService.h"

#include "ECS/ECSTemplates.h"
#include "ECS/World.h"
#include "ECS/WorldTemplateImplementations.inl"
#include "EditorChangeNotifications.h"
#include "InspectorRegistry.h"
#include "Inspectors/InspectorDragHelpers.h"
#include "Inspectors/InspectorUIHelpers.h"
#include "UI/Controls/Button.h"
#include "UI/Controls/Dropdown.h"
#include "UI/Controls/Label.h"
#include "UI/Controls/Slider.h"
#include "UI/Controls/TextField.h"
#include "UI/Controls/Toggle.h"
#include "UI/StyleProperties.h"
#include "UndoRedo/IEditorCommand.h"
#include "UndoRedo/UndoRedoService.h"

#include <algorithm>
#include <atomic>
#include <cstring>
#include <filesystem>
#include <iomanip>
#include <memory>
#include <mutex>
#include <sstream>
#include <string>
#include <thread>
#include <unordered_map>

namespace GameEngine::NedoBakerEditor
{
namespace
{

struct EntityStatus
{
    std::string Text;
    EditorUI::InspectorNotice::Kind Kind = EditorUI::InspectorNotice::Kind::Information;
    bool Busy = false;
};

std::mutex g_StatusMutex;
std::unordered_map<std::uint64_t, EntityStatus> g_EntityStatuses;

EntityStatus GetStatus(std::uint64_t bits)
{
    std::lock_guard<std::mutex> lock(g_StatusMutex);
    auto it = g_EntityStatuses.find(bits);
    return (it != g_EntityStatuses.end()) ? it->second : EntityStatus{};
}

void SetStatus(std::uint64_t bits, const std::string& text,
               EditorUI::InspectorNotice::Kind kind = EditorUI::InspectorNotice::Kind::Information,
               bool busy = false)
{
    std::lock_guard<std::mutex> lock(g_StatusMutex);
    g_EntityStatuses[bits] = EntityStatus{text, kind, busy};
}

void NotifyChanged(Editor::EditorChangeNotifications* notifications,
                   ECS::World* world,
                   ECS::EntityHandle entity,
                   bool preview)
{
    if (!notifications || !world)
        return;
    Editor::EditorChangeNotifications::ComponentChangedEvent ev{};
    ev.world = world;
    ev.entity = entity;
    ev.componentType = ECS::GetComponentTypeId<Components::NedoBaker>();
    ev.kind = preview ? Editor::EditorChangeNotifications::ChangeKind::Preview
                      : Editor::EditorChangeNotifications::ChangeKind::Commit;
    notifications->NotifyComponentChanged(ev);
}

class ModifyNedoBakerCommand final : public Editor::IEditorCommand
{
  public:
    ModifyNedoBakerCommand(ECS::World* world,
                           ECS::EntityHandle entity,
                           Components::NedoBaker before,
                           Components::NedoBaker after,
                           std::string label,
                           Editor::EditorChangeNotifications* notifications)
        : m_World(world)
        , m_Entity(entity)
        , m_Before(before)
        , m_After(after)
        , m_Label(std::move(label))
        , m_Notifications(notifications)
    {
    }

    const char* GetName() const override { return m_Label.c_str(); }
    std::string GetDescription() const override { return m_Label; }
    void Do() override { Apply(m_After); }
    void Undo() override { Apply(m_Before); }

  private:
    void Apply(const Components::NedoBaker& value)
    {
        if (!m_World || !m_Entity.IsValid() || !m_World->IsValid(m_Entity))
            return;
        m_World->AddComponentImmediate(m_Entity, value);
        NotifyChanged(m_Notifications, m_World, m_Entity, false);
    }

    ECS::World* m_World = nullptr;
    ECS::EntityHandle m_Entity{};
    Components::NedoBaker m_Before{};
    Components::NedoBaker m_After{};
    std::string m_Label;
    Editor::EditorChangeNotifications* m_Notifications = nullptr;
};

void CommitComponent(const InspectorContext& ctx,
                     const Components::NedoBaker& before,
                     const Components::NedoBaker& after,
                     const std::string& label,
                     bool refresh = false)
{
    ECS::World* world = ctx.GetWorld ? ctx.GetWorld() : ctx.World;
    if (!world || !ctx.Entity.IsValid() || !world->IsValid(ctx.Entity) || after == before)
        return;

    if (ctx.Undo)
    {
        ctx.Undo->Execute(std::make_unique<ModifyNedoBakerCommand>(
            world, ctx.Entity, before, after, label, ctx.ChangeNotifications));
    }
    else
    {
        world->AddComponentImmediate(ctx.Entity, after);
        NotifyChanged(ctx.ChangeNotifications, world, ctx.Entity, false);
    }
    if (refresh && ctx.RequestInspectorRefresh)
        ctx.RequestInspectorRefresh();
}

void PreviewComponent(const InspectorContext& ctx, const Components::NedoBaker& after)
{
    ECS::World* world = ctx.GetWorld ? ctx.GetWorld() : ctx.World;
    if (!world || !ctx.Entity.IsValid() || !world->IsValid(ctx.Entity))
        return;
    world->AddComponentImmediate(ctx.Entity, after);
    NotifyChanged(ctx.ChangeNotifications, world, ctx.Entity, true);
}

std::filesystem::path ResolveBakeOutputDir(const std::string& tag)
{
    const auto base = std::filesystem::temp_directory_path() / "lucia-nedo-bakes" / tag;
    std::error_code ec;
    std::filesystem::remove_all(base, ec);
    std::filesystem::create_directories(base.parent_path(), ec);
    return base;
}

std::unique_ptr<Button> MakeButton(const char* label, std::function<void()> onClick)
{
    auto btn = std::make_unique<Button>();
    btn->SetText(label);
    btn->AddClass("inspector-action-button");
    btn->Style().Set(Style::FlexGrow, 1.0f);
    btn->SetOnClick([cb = std::move(onClick)](UIEvent&) { cb(); });
    return btn;
}

std::string FormatInfoCard(const Components::NedoBaker& c)
{
    std::ostringstream ss;
    ss << "WebGPU neural cloth baker using 44 WGSL compute shaders and Apache-2.0 checkpoints (05 / 08).";
    if (c.LastOutputDir[0] != '\0' && c.LastFrameCount > 0u)
    {
        ss << "\nBaked: " << c.LastFrameCount << " frames · " << c.LastVertexCount
           << " verts @ " << static_cast<int>(c.Fps + 0.5f) << " fps ("
           << NedoBaker::NedoBakerService::PresetLabel(c.Preset) << ")";
    }
    else
    {
        ss << "\nShowing live rest-pose preview for "
           << NedoBaker::NedoBakerService::PresetLabel(c.Preset)
           << ". Click Bake Cloth to simulate on GPU.";
    }
    return ss.str();
}

} // namespace

void BuildNedoBakerInspector(const InspectorContext& ctx)
{
    ECS::World* world = ctx.GetWorld ? ctx.GetWorld() : ctx.World;
    if (!ctx.Parent || !world || !ctx.Entity.IsValid() || !world->HasComponent<Components::NedoBaker>(ctx.Entity))
        return;

    const Components::NedoBaker snapshot = *world->GetComponent<Components::NedoBaker>(ctx.Entity);
    const std::uint64_t entityBits = ctx.Entity.Bits();

    InspectorUI::AddInfoCard(ctx.Parent, FormatInfoCard(snapshot));

    // Scene Preset dropdown
    {
        UIElement* row = InspectorUI::AddRow(ctx.Parent);
        InspectorUI::AddLabel(row, "Scene Preset", "Cloth simulation preset rendered live in Scene View.");
        UIElement* cell = InspectorUI::AddFieldContainer(row);
        auto dd = std::make_unique<Dropdown>();
        dd->AddClass("inspector-dropdown");
        dd->SetOptions({
            {"swatch", "Hanging Swatch"},
            {"sleeve", "Sleeve"},
            {"contacts", "Contacts"},
            {"gust", "Wind Gust"},
            {"custom", "Custom JSON Scene"},
        }, static_cast<int>(snapshot.Preset));
        Dropdown* raw = dd.get();
        dd->SetOnValueChanged([ctx, raw](const std::string&) {
            ECS::World* w = ctx.GetWorld ? ctx.GetWorld() : ctx.World;
            if (!w || !w->IsValid(ctx.Entity)) return;
            const auto* cur = w->GetComponent<Components::NedoBaker>(ctx.Entity);
            if (!cur) return;
            Components::NedoBaker next = *cur;
            next.Preset = static_cast<Components::NedoPresetId>(raw->GetSelectedIndex());
            next.LastOutputDir[0] = '\0';
            next.LastFrameCount = 0u;
            next.CurrentFrame = 0.0f;
            next.BakeRevision = cur->BakeRevision + 1u;
            CommitComponent(ctx, *cur, next, "Change NeDO Preset", true);
        });
        cell->AddChild(std::move(dd));
    }

    if (snapshot.Preset == Components::NedoPresetId::CustomJson)
    {
        auto field = std::make_unique<TextField>();
        field->AddClass("inspector-text-field");
        field->SetPlaceholder("Path to nedo.scene/1 JSON");
        field->SetValueWithoutNotify(snapshot.CustomScenePath);
        TextField* raw = field.get();
        field->SetOnValueChanged([ctx, raw](const std::string&) {
            ECS::World* w = ctx.GetWorld ? ctx.GetWorld() : ctx.World;
            if (!w || !w->IsValid(ctx.Entity)) return;
            const auto* cur = w->GetComponent<Components::NedoBaker>(ctx.Entity);
            if (!cur) return;
            Components::NedoBaker next = *cur;
            const std::string val = raw->GetValue();
            std::memset(next.CustomScenePath, 0, sizeof(next.CustomScenePath));
            std::strncpy(next.CustomScenePath, val.c_str(), sizeof(next.CustomScenePath) - 1u);
            next.BakeRevision = cur->BakeRevision + 1u;
            CommitComponent(ctx, *cur, next, "Edit NeDO Custom Scene");
        });
        InspectorUI::AddFieldRow(ctx.Parent, "Custom Scene", std::move(field));
    }

    // Checkpoint dropdown
    {
        UIElement* row = InspectorUI::AddRow(ctx.Parent);
        InspectorUI::AddLabel(row, "Checkpoint", "Pretrained Apache-2.0 neural solver checkpoint.");
        UIElement* cell = InspectorUI::AddFieldContainer(row);
        auto dd = std::make_unique<Dropdown>();
        dd->AddClass("inspector-dropdown");
        dd->SetOptions({{"05", "2026-12-05 (Default)"}, {"08", "2026-12-08"}},
                       static_cast<int>(snapshot.Checkpoint));
        Dropdown* raw = dd.get();
        dd->SetOnValueChanged([ctx, raw](const std::string&) {
            ECS::World* w = ctx.GetWorld ? ctx.GetWorld() : ctx.World;
            if (!w || !w->IsValid(ctx.Entity)) return;
            const auto* cur = w->GetComponent<Components::NedoBaker>(ctx.Entity);
            if (!cur) return;
            Components::NedoBaker next = *cur;
            next.Checkpoint = static_cast<Components::NedoCheckpointId>(raw->GetSelectedIndex());
            CommitComponent(ctx, *cur, next, "Change NeDO Checkpoint");
        });
        cell->AddChild(std::move(dd));
    }

    // Precision dropdown
    {
        UIElement* row = InspectorUI::AddRow(ctx.Parent);
        InspectorUI::AddLabel(row, "Precision", "Auto uses Metal/WebGPU FP16 acceleration when supported.");
        UIElement* cell = InspectorUI::AddFieldContainer(row);
        auto dd = std::make_unique<Dropdown>();
        dd->AddClass("inspector-dropdown");
        dd->SetOptions({{"auto", "Auto (Metal/WebGPU FP16)"}, {"fp32", "FP32 Full Precision"}},
                       static_cast<int>(snapshot.Precision));
        Dropdown* raw = dd.get();
        dd->SetOnValueChanged([ctx, raw](const std::string&) {
            ECS::World* w = ctx.GetWorld ? ctx.GetWorld() : ctx.World;
            if (!w || !w->IsValid(ctx.Entity)) return;
            const auto* cur = w->GetComponent<Components::NedoBaker>(ctx.Entity);
            if (!cur) return;
            Components::NedoBaker next = *cur;
            next.Precision = static_cast<Components::NedoPrecisionId>(raw->GetSelectedIndex());
            CommitComponent(ctx, *cur, next, "Change NeDO Precision");
        });
        cell->AddChild(std::move(dd));
    }

    auto addToggle = [&](const char* label, bool value, const char* tooltip, auto setter) {
        UIElement* row = InspectorUI::AddRow(ctx.Parent);
        InspectorUI::AddLabel(row, label, tooltip);
        UIElement* cell = InspectorUI::AddFieldContainer(row);
        auto toggle = std::make_unique<Toggle>();
        toggle->SetChecked(value);
        toggle->SetOnValueChanged([ctx, label, setter](const bool& v) {
            ECS::World* w = ctx.GetWorld ? ctx.GetWorld() : ctx.World;
            if (!w || !w->IsValid(ctx.Entity)) return;
            const auto* cur = w->GetComponent<Components::NedoBaker>(ctx.Entity);
            if (!cur) return;
            Components::NedoBaker next = *cur;
            setter(next, v);
            CommitComponent(ctx, *cur, next, std::string("Toggle NeDO ") + label);
        });
        cell->AddChild(std::move(toggle));
    };

    addToggle("Deterministic", snapshot.Deterministic,
              "Use deterministic fixed-point accumulation across GPU workgroups.",
              [](Components::NedoBaker& c, bool v) { c.Deterministic = v; });

    // Primary simulation actions inline
    {
        UIElement* row = InspectorUI::AddRow(ctx.Parent);
        row->Style().Set(Style::Gap, StyleLength::Px(6.0f));
        auto post = ctx.Parent->GetPostHandle();

        row->AddChild(MakeButton("Bake Cloth", [ctx, post, entityBits]() {
            if (GetStatus(entityBits).Busy)
                return;
            ECS::World* w = ctx.GetWorld ? ctx.GetWorld() : ctx.World;
            if (!w || !w->IsValid(ctx.Entity)) return;
            const auto* cur = w->GetComponent<Components::NedoBaker>(ctx.Entity);
            if (!cur) return;
            const Components::NedoBaker settings = *cur;
            const std::uint32_t nextRev = cur->BakeRevision + 1u;
            const auto outDir = ResolveBakeOutputDir(
                "entity-" + std::to_string(entityBits) + "-" + std::to_string(nextRev));
            SetStatus(entityBits,
                      std::string("Baking ") + NedoBaker::NedoBakerService::PresetLabel(settings.Preset) + "...",
                      EditorUI::InspectorNotice::Kind::Information,
                      true);
            if (ctx.RequestInspectorRefresh)
                ctx.RequestInspectorRefresh();

            std::thread([ctx, post, entityBits, settings, outDir, nextRev]() {
                const auto summary = NedoBaker::NedoBakerService::BakeToDirectory(settings, outDir);
                post.Post([ctx, entityBits, summary, nextRev]() {
                    if (!summary.Success)
                    {
                        SetStatus(entityBits, "Bake failed: " + summary.Error,
                                  EditorUI::InspectorNotice::Kind::Error, false);
                        if (ctx.RequestInspectorRefresh)
                            ctx.RequestInspectorRefresh();
                        return;
                    }
                    ECS::World* w = ctx.GetWorld ? ctx.GetWorld() : ctx.World;
                    if (w && w->IsValid(ctx.Entity) && w->HasComponent<Components::NedoBaker>(ctx.Entity))
                    {
                        Components::NedoBaker next = *w->GetComponent<Components::NedoBaker>(ctx.Entity);
                        std::memset(next.LastOutputDir, 0, sizeof(next.LastOutputDir));
                        std::strncpy(next.LastOutputDir, summary.OutputDir.c_str(), sizeof(next.LastOutputDir) - 1u);
                        next.LastFrameCount = summary.Frames;
                        next.LastVertexCount = summary.Vertices;
                        next.Fps = summary.Fps;
                        next.CurrentFrame = 0.0f;
                        next.Playing = true;
                        next.BakeRevision = nextRev;
                        w->AddComponentImmediate(ctx.Entity, next);
                        NotifyChanged(ctx.ChangeNotifications, w, ctx.Entity, false);
                    }
                    std::ostringstream ss;
                    ss << std::fixed << std::setprecision(2)
                       << "Baked on " << summary.AdapterName << (summary.UsedFp32 ? " [FP32]" : " [FP16]")
                       << " · " << summary.Frames << " frames, " << summary.Vertices << " verts, "
                       << summary.SimSeconds << "s, max pin drift " << summary.MaxPinDriftMm << " mm";
                    SetStatus(entityBits, ss.str(), EditorUI::InspectorNotice::Kind::Information, false);
                    if (ctx.RequestInspectorRefresh)
                        ctx.RequestInspectorRefresh();
                });
            }).detach();
        }));

        row->AddChild(MakeButton("Probe GPU", [ctx, post, entityBits]() {
            if (GetStatus(entityBits).Busy)
                return;
            SetStatus(entityBits, "Probing WebGPU adapter...",
                      EditorUI::InspectorNotice::Kind::Information, true);
            if (ctx.RequestInspectorRefresh)
                ctx.RequestInspectorRefresh();

            std::thread([ctx, post, entityBits]() {
                const auto res = NedoBaker::NedoBakerService::ProbeGpu();
                post.Post([ctx, entityBits, res]() {
                    if (res.Available)
                    {
                        SetStatus(entityBits,
                                  "GPU ready: " + res.AdapterName +
                                      (res.SupportsFp16 ? " (FP16 enabled)" : " (FP32)"),
                                  EditorUI::InspectorNotice::Kind::Information, false);
                    }
                    else
                    {
                        SetStatus(entityBits, "GPU probe failed: " + res.Error,
                                  EditorUI::InspectorNotice::Kind::Warning, false);
                    }
                    if (ctx.RequestInspectorRefresh)
                        ctx.RequestInspectorRefresh();
                });
            }).detach();
        }));

        row->AddChild(MakeButton("Reset Pose", [ctx, entityBits]() {
            ECS::World* w = ctx.GetWorld ? ctx.GetWorld() : ctx.World;
            if (!w || !w->IsValid(ctx.Entity)) return;
            const auto* cur = w->GetComponent<Components::NedoBaker>(ctx.Entity);
            if (!cur) return;
            Components::NedoBaker next = *cur;
            next.LastOutputDir[0] = '\0';
            next.LastFrameCount = 0u;
            next.LastVertexCount = 0u;
            next.CurrentFrame = 0.0f;
            next.BakeRevision = cur->BakeRevision + 1u;
            SetStatus(entityBits, "Reset to preset rest pose.");
            CommitComponent(ctx, *cur, next, "Reset NeDO Pose", true);
        }));
    }

    // Inline playback & shading controls
    addToggle("Playing", snapshot.Playing, "Play baked cloth frames live in Scene View.",
              [](Components::NedoBaker& c, bool v) { c.Playing = v; });
    addToggle("Loop", snapshot.LoopPlayback, "Loop playback when reaching the final frame.",
              [](Components::NedoBaker& c, bool v) { c.LoopPlayback = v; });
    addToggle("Casts Shadows", snapshot.CastsShadows, "Include this cloth mesh in shadow maps.",
              [](Components::NedoBaker& c, bool v) { c.CastsShadows = v; });

    auto addFloatRow = [&](const char* label, float current, float defaultValue, float low, float high,
                           const char* tooltip, auto setter) {
        auto initial = std::make_shared<Components::NedoBaker>(snapshot);
        auto dragging = std::make_shared<bool>(false);
        auto onPreview = [ctx, setter, initial, dragging](float value) {
            ECS::World* w = ctx.GetWorld ? ctx.GetWorld() : ctx.World;
            if (!w || !w->IsValid(ctx.Entity)) return;
            const auto* cur = w->GetComponent<Components::NedoBaker>(ctx.Entity);
            if (!cur) return;
            if (!*dragging)
            {
                *initial = *cur;
                *dragging = true;
            }
            Components::NedoBaker next = *cur;
            setter(next, value);
            PreviewComponent(ctx, next);
        };
        auto onCommit = [ctx, label, setter, initial, dragging](float value) {
            ECS::World* w = ctx.GetWorld ? ctx.GetWorld() : ctx.World;
            if (!w || !w->IsValid(ctx.Entity)) return;
            const auto* cur = w->GetComponent<Components::NedoBaker>(ctx.Entity);
            if (!cur) return;
            const Components::NedoBaker before = *dragging ? *initial : *cur;
            *dragging = false;
            Components::NedoBaker next = before;
            setter(next, value);
            CommitComponent(ctx, before, next, std::string("Edit NeDO ") + label);
        };
        auto row = InspectorDrag::AddFloatSliderRow(
            ctx.Parent, label, current, low, high, onPreview, onCommit, tooltip);
        if (row.Slider)
        {
            row.Slider->SetOnCancel([ctx, initial, dragging]() {
                if (!*dragging)
                    return;
                *dragging = false;
                PreviewComponent(ctx, *initial);
            });
        }
        InspectorDrag::SetupLabelDragSlider(row.Label, row.Slider, nullptr, nullptr, defaultValue);
    };

    const float maxFrame = (snapshot.LastFrameCount > 1u)
                               ? static_cast<float>(snapshot.LastFrameCount - 1u)
                               : 1.0f;
    addFloatRow("Frame", std::clamp(snapshot.CurrentFrame, 0.0f, maxFrame), 0.0f, 0.0f, maxFrame,
                "Scrub baked cloth frame directly in Scene View.",
                [](Components::NedoBaker& c, float v) { c.CurrentFrame = v; });
    addFloatRow("Playback Speed", snapshot.PlaybackSpeed, 1.0f, 0.1f, 3.0f,
                "Multiplier for baked cloth playback rate.",
                [](Components::NedoBaker& c, float v) { c.PlaybackSpeed = v; });

    // Inline analysis & export controls
    {
        auto runExport = [ctx, entityBits](const char* format) {
            ECS::World* w = ctx.GetWorld ? ctx.GetWorld() : ctx.World;
            if (!w || !w->IsValid(ctx.Entity)) return;
            const auto* cur = w->GetComponent<Components::NedoBaker>(ctx.Entity);
            if (!cur || cur->LastOutputDir[0] == '\0')
            {
                SetStatus(entityBits, "Run Bake Cloth before exporting.",
                          EditorUI::InspectorNotice::Kind::Warning, false);
                if (ctx.RequestInspectorRefresh)
                    ctx.RequestInspectorRefresh();
                return;
            }
            const auto exportDir = ResolveBakeOutputDir(
                std::string("export-") + std::to_string(entityBits) + "-" + format);
            const auto res = NedoBaker::NedoBakerService::ExportBake(
                cur->Preset, cur->CustomScenePath, cur->LastOutputDir, exportDir, format);
            SetStatus(entityBits,
                      res.Success ? ("Exported " + std::string(format) + " to " + res.OutputDir)
                                  : ("Export failed: " + res.Error),
                      res.Success ? EditorUI::InspectorNotice::Kind::Information
                                  : EditorUI::InspectorNotice::Kind::Error,
                      false);
            if (ctx.RequestInspectorRefresh)
                ctx.RequestInspectorRefresh();
        };

        UIElement* exportRow = InspectorUI::AddRow(ctx.Parent);
        exportRow->Style().Set(Style::Gap, StyleLength::Px(6.0f));
        exportRow->AddChild(MakeButton("Export OBJ", [runExport]() { runExport("obj"); }));
        exportRow->AddChild(MakeButton("Export PC2", [runExport]() { runExport("pc2"); }));
        exportRow->AddChild(MakeButton("Export Rollout", [runExport]() { runExport("rollout"); }));
        exportRow->AddChild(MakeButton("Analyze", [ctx, entityBits]() {
            ECS::World* w = ctx.GetWorld ? ctx.GetWorld() : ctx.World;
            if (!w || !w->IsValid(ctx.Entity)) return;
            const auto* cur = w->GetComponent<Components::NedoBaker>(ctx.Entity);
            if (!cur || cur->LastOutputDir[0] == '\0')
            {
                SetStatus(entityBits, "Run Bake Cloth before analyzing.",
                          EditorUI::InspectorNotice::Kind::Warning, false);
                if (ctx.RequestInspectorRefresh)
                    ctx.RequestInspectorRefresh();
                return;
            }
            const auto res = NedoBaker::NedoBakerService::AnalyzeBake(
                cur->Preset, cur->CustomScenePath, cur->LastOutputDir);
            SetStatus(entityBits,
                      res.Success ? res.ReportJson : ("Analyze failed: " + res.Error),
                      res.Success ? EditorUI::InspectorNotice::Kind::Information
                                  : EditorUI::InspectorNotice::Kind::Error,
                      false);
            if (ctx.RequestInspectorRefresh)
                ctx.RequestInspectorRefresh();
        }));
    }

    // Inline compare row
    {
        UIElement* row = InspectorUI::AddRow(ctx.Parent);
        row->Style().Set(Style::Gap, StyleLength::Px(6.0f));
        auto field = std::make_unique<TextField>();
        field->AddClass("inspector-text-field");
        field->SetPlaceholder("Reference bake directory to compare");
        field->Style().Set(Style::FlexGrow, 1.0f);
        TextField* rawField = field.get();
        row->AddChild(std::move(field));
        auto cmpBtn = MakeButton("Compare", [ctx, entityBits, rawField]() {
            ECS::World* w = ctx.GetWorld ? ctx.GetWorld() : ctx.World;
            if (!w || !w->IsValid(ctx.Entity)) return;
            const auto* cur = w->GetComponent<Components::NedoBaker>(ctx.Entity);
            const std::string refDir = rawField ? rawField->GetValue() : std::string{};
            if (!cur || cur->LastOutputDir[0] == '\0' || refDir.empty())
            {
                SetStatus(entityBits, "Bake first and enter a reference bake directory.",
                          EditorUI::InspectorNotice::Kind::Warning, false);
                if (ctx.RequestInspectorRefresh)
                    ctx.RequestInspectorRefresh();
                return;
            }
            const auto res = NedoBaker::NedoBakerService::CompareBakes(cur->LastOutputDir, refDir);
            SetStatus(entityBits,
                      res.Success ? res.ReportJson : ("Compare failed: " + res.Error),
                      res.Success ? EditorUI::InspectorNotice::Kind::Information
                                  : EditorUI::InspectorNotice::Kind::Error,
                      false);
            if (ctx.RequestInspectorRefresh)
                ctx.RequestInspectorRefresh();
        });
        cmpBtn->Style().Set(Style::FlexGrow, 0.0f);
        row->AddChild(std::move(cmpBtn));
    }

    const EntityStatus st = GetStatus(entityBits);
    if (!st.Text.empty())
        InspectorUI::AddNotice(ctx.Parent, st.Text, st.Kind);
}

} // namespace GameEngine::NedoBakerEditor
