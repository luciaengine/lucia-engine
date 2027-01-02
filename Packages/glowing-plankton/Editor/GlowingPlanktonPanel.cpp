#include "GlowingPlanktonPanel.h"

#include "GlowingPlanktonComponent.h"
#include "GlowingPlanktonService.h"
#include "GlowingPlanktonSim.h"

#include "Components/Name.h"
#include "Components/Transform.h"
#include "Core/Engine.h"
#include "ECS/ECSTemplates.h"
#include "ECS/World.h"
#include "ECS/WorldTemplateImplementations.inl"
#include "Inspectors/InspectorDragHelpers.h"
#include "Inspectors/InspectorUIHelpers.h"
#include "UI/Controls/Button.h"
#include "UI/Controls/Dropdown.h"
#include "UI/Controls/Label.h"
#include "UI/Controls/ScrollView.h"
#include "UI/Controls/Toggle.h"
#include "UI/UIManager.h"
#include "UI/UIPrimitive.h"
#include "UndoRedo/IEditorCommand.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <memory>
#include <string>
#include <vector>

namespace GameEngine::GlowingPlanktonEditor
{
namespace
{

using Comp = Components::GlowingPlankton;
using History = Editor::UndoRedoService;
using Snapshot = History::SnapshotTarget::Snapshot;

constexpr std::uint64_t kPadPointerId = 0x70A057120001ULL;

void MountScrollContent(ScrollView* scroll, UIElement* content)
{
    if (!scroll)
        return;
    scroll->AddClass("inspector-scrollview");
    if (content && content->GetParent() == scroll)
    {
        if (auto owned = scroll->TakeChild(content))
            scroll->AddContent(std::move(owned));
    }
}

struct PanelComponentTarget
{
    ECS::World* World = nullptr;
    ECS::EntityHandle Entity{};

    bool IsValid() const
    {
        return World && Entity.IsValid() && World->IsValid(Entity) && World->HasComponent<Comp>(Entity);
    }

    static bool Capture(const PanelComponentTarget& target, Snapshot& bytes)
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

    static bool Restore(const PanelComponentTarget& target, const Snapshot& bytes)
    {
        if (!target.IsValid() || bytes.size() != sizeof(Comp))
            return false;
        Comp restored{};
        std::memcpy(&restored, bytes.data(), sizeof(Comp));
        target.World->AddComponentImmediate(target.Entity, restored);
        return true;
    }

    static void Notify(const PanelComponentTarget&, Editor::EditChangeKind) {}
};

class SpawnCoveCommand final : public Editor::IEditorCommand
{
public:
    explicit SpawnCoveCommand(std::function<void()> onChanged)
        : m_OnChanged(std::move(onChanged))
    {
    }

    const char* GetName() const override { return "Spawn Glowing Plankton Cove"; }

    void Do() override
    {
        ECS::World* world = EngineCore::GetInstance().EnsurePrimaryWorld();
        if (!world)
            return;
        m_Created = world->CreateEntity();
        Components::Name name{};
        std::strncpy(name.value, "Glowing Plankton Cove", sizeof(name.value) - 1u);
        world->AddComponent<Components::Name>(m_Created, name);
        world->AddComponent<Components::Transform>(m_Created, Components::Transform{});
        world->AddComponent<Comp>(m_Created, Comp{});
        FocusGlowingPlanktonCove(*world, m_Created);
        if (m_OnChanged)
            m_OnChanged();
    }

    void Undo() override
    {
        ECS::World* world = EngineCore::GetInstance().EnsurePrimaryWorld();
        if (!world || !m_Created.IsValid() || !world->IsValid(m_Created))
            return;
        world->DestroyEntity(m_Created);
        m_Created = {};
        if (m_OnChanged)
            m_OnChanged();
    }

private:
    ECS::EntityHandle m_Created{};
    std::function<void()> m_OnChanged;
};

class GlowingPlanktonPad final : public UIElement
{
public:
    GlowingPlanktonPad()
    {
        auto hint = std::make_unique<Label>();
        hint->SetText("Interactive Cove Pad (click/drag to stir & splash)");
        hint->AddClass("gp-pad-caption");
        AddChild(std::move(hint));

        RegisterEventHandler(kEventMouseDown, [this](UIEvent& ev) {
            if (ev.Button != 0)
                return;
            m_Dragging = true;
            SendPointer(ev, true);
            ev.Stop();
        });
        RegisterEventHandler(kEventMouseMove, [this](UIEvent& ev) {
            if (!m_Dragging)
                return;
            SendPointer(ev, false);
            ev.Stop();
        });
        RegisterEventHandler(kEventMouseUp, [this](UIEvent& ev) {
            if (m_Dragging)
            {
                m_Dragging = false;
                Release();
                ev.Stop();
            }
        });
    }

    ~GlowingPlanktonPad() override { Release(); }

    void SetTelemetry(const GlowingPlankton::PlanktonTelemetry& t)
    {
        m_Telemetry = t;
        m_HasTelemetry = true;
    }

    void OnGeneratePrimitives(UI::PrimitiveEmitContext& ctx, const ResolvedStyle& /*style*/,
                              float x, float y, float w, float h) override
    {
        if (w < 20.0f || h < 20.0f)
            return;
        const float cs = std::max(0.01f, ctx.ContentScale);
        const float lx = x / cs;
        const float ly = y / cs;
        const float lw = w / cs;
        const float lh = h / cs;
        m_LastRectX = lx;
        m_LastRectY = ly;
        m_LastRectW = lw;
        m_LastRectH = lh;

        const uint32_t bg = UI::PackFromARGB(0xFF071324u);
        const uint32_t grid = UI::PackFromARGB(0x284DA6FFu);
        const uint32_t ripBox = UI::PackFromARGB(0x6640E0FFu);
        const uint32_t fishCol = UI::PackFromARGB(0xFF93E6FFu);
        const uint32_t touchCol = UI::PackFromARGB(0xFF5CF6FFu);
        const uint32_t camCol = UI::PackFromARGB(0xFFF3C66Eu);

        ctx.Emit(UI::MakeRect(lx * cs, ly * cs, lw * cs, lh * cs, bg));

        for (int i = 1; i < 4; ++i)
        {
            const float f = static_cast<float>(i) * 0.25f;
            ctx.Emit(UI::MakeLine((lx + lw * f) * cs, ly * cs, (lx + lw * f) * cs, (ly + lh) * cs, 1.0f * cs, grid));
            ctx.Emit(UI::MakeLine(lx * cs, (ly + lh * f) * cs, (lx + lw) * cs, (ly + lh * f) * cs, 1.0f * cs, grid));
        }

        auto toPad = [&](float px, float pz, float& outX, float& outY) {
            const float u = (px - GlowingPlankton::kDomCenterX) / GlowingPlankton::kDomSize + 0.5f;
            const float v = (pz - GlowingPlankton::kDomCenterZ) / GlowingPlankton::kDomSize + 0.5f;
            outX = lx + std::clamp(u, 0.0f, 1.0f) * lw;
            outY = ly + std::clamp(v, 0.0f, 1.0f) * lh;
        };
        float rx0, ry0, rx1, ry1;
        toPad(-3.6f, -4.6f - 3.6f, rx0, ry0);
        toPad(3.6f, -4.6f + 3.6f, rx1, ry1);
        ctx.Emit(UI::MakeLine(rx0 * cs, ry0 * cs, rx1 * cs, ry0 * cs, 1.2f * cs, ripBox));
        ctx.Emit(UI::MakeLine(rx1 * cs, ry0 * cs, rx1 * cs, ry1 * cs, 1.2f * cs, ripBox));
        ctx.Emit(UI::MakeLine(rx1 * cs, ry1 * cs, rx0 * cs, ry1 * cs, 1.2f * cs, ripBox));
        ctx.Emit(UI::MakeLine(rx0 * cs, ry1 * cs, rx0 * cs, ry0 * cs, 1.2f * cs, ripBox));

        float cx, cy;
        toPad(0.0f, 0.0f, cx, cy);
        ctx.Emit(UI::MakeRect((cx - 3.0f) * cs, (cy - 3.0f) * cs, 6.0f * cs, 6.0f * cs, camCol));

        if (m_HasTelemetry)
        {
            for (std::size_t i = 0u; i < GlowingPlankton::kMaxFish; ++i)
            {
                float fx, fy;
                toPad(m_Telemetry.FishXZAngle[i * 3u + 0u], m_Telemetry.FishXZAngle[i * 3u + 1u], fx, fy);
                ctx.Emit(UI::MakeRect((fx - 2.5f) * cs, (fy - 2.5f) * cs, 5.0f * cs, 5.0f * cs, fishCol));
            }
            if (m_Telemetry.TouchActive)
            {
                float tx, ty;
                toPad(m_Telemetry.TouchX, m_Telemetry.TouchZ, tx, ty);
                ctx.Emit(UI::MakeRect((tx - 4.0f) * cs, (ty - 4.0f) * cs, 8.0f * cs, 8.0f * cs, touchCol));
            }
        }
    }

private:
    void SendPointer(const UIEvent& ev, bool down)
    {
        auto* svc = GlowingPlankton::FindGlowingPlanktonService();
        ECS::World* world = EngineCore::GetInstance().EnsurePrimaryWorld();
        if (!svc || !world)
            return;

        ECS::EntityHandle target{};
        world->Query<ECS::Read<Comp>>().Each(
            [&target](ECS::EntityHandle e, const Comp&) {
                if (!target.IsValid())
                    target = e;
            });
        if (!target.IsValid())
            return;

        const float u = std::clamp((ev.X - m_LastRectX) / std::max(m_LastRectW, 1.0f), 0.0f, 1.0f);
        const float v = std::clamp((ev.Y - m_LastRectY) / std::max(m_LastRectH, 1.0f), 0.0f, 1.0f);
        const float px = (u - 0.5f) * GlowingPlankton::kDomSize + GlowingPlankton::kDomCenterX;
        const float pz = (v - 0.5f) * GlowingPlankton::kDomSize + GlowingPlankton::kDomCenterZ;
        const float dist = std::sqrt(px * px + pz * pz + 1.38f * 1.38f);
        svc->SetInteractivePointer(world->GetWorldId(), target.Bits(), kPadPointerId, px, pz, dist, down);
    }

    void Release()
    {
        auto* svc = GlowingPlankton::FindGlowingPlanktonService();
        ECS::World* world = EngineCore::GetInstance().EnsurePrimaryWorld();
        if (!svc || !world)
            return;
        world->Query<ECS::Read<Comp>>().Each(
            [svc, world](ECS::EntityHandle e, const Comp&) {
                svc->ReleaseInteractivePointer(world->GetWorldId(), e.Bits(), kPadPointerId);
            });
    }

    bool m_Dragging = false;
    bool m_HasTelemetry = false;
    float m_LastRectX = 0.0f;
    float m_LastRectY = 0.0f;
    float m_LastRectW = 200.0f;
    float m_LastRectH = 160.0f;
    GlowingPlankton::PlanktonTelemetry m_Telemetry{};
};

void ApplyPanelMutate(Editor::UndoRedoService* undo,
                      ECS::World* world,
                      ECS::EntityHandle entity,
                      const std::string& label,
                      bool commit,
                      const std::shared_ptr<History::InteractiveEdit>& edit,
                      const std::function<void(Comp&)>& mutate)
{
    if (!world || !entity.IsValid() || !world->IsValid(entity) || !world->HasComponent<Comp>(entity))
        return;

    auto writeValue = [world, entity, mutate]() {
        if (const Comp* cur = world->GetComponent<Comp>(entity))
        {
            Comp next = *cur;
            mutate(next);
            world->AddComponentImmediate(entity, next);
        }
    };

    if (!undo)
    {
        writeValue();
        return;
    }

    PanelComponentTarget target{world, entity};
    if (!*edit)
    {
        *edit = undo->BeginInteractiveEdit(
            label,
            History::SnapshotTarget(target, PanelComponentTarget::Capture,
                                    PanelComponentTarget::Restore, PanelComponentTarget::Notify));
    }
    if (!*edit)
    {
        writeValue();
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

void ApplyPanelImmediate(Editor::UndoRedoService* undo,
                         ECS::World* world,
                         ECS::EntityHandle entity,
                         const std::string& label,
                         const std::function<void(Comp&)>& mutate)
{
    auto edit = std::make_shared<History::InteractiveEdit>();
    ApplyPanelMutate(undo, world, entity, label, true, edit, mutate);
}

} // namespace

GlowingPlanktonPanel::GlowingPlanktonPanel()
    : AssetBoundDockPanel("Glowing Plankton", kAssetSourceAlias, kLayoutAssetPath, kStyleAssetPath)
    , m_Alive(std::make_shared<bool>(true))
{
}

GlowingPlanktonPanel::~GlowingPlanktonPanel()
{
    if (m_RefreshToken != 0u)
    {
        if (UIManager* ui = GetOwnerManager())
            ui->UnregisterPeriodicRefresh(m_RefreshToken);
        m_RefreshToken = 0u;
    }
    if (m_Alive)
        *m_Alive = false;
}

void GlowingPlanktonPanel::OnLayoutBound()
{
    MountScrollContent(FindById<ScrollView>("GpScroll"_sid).Get(),
                       FindById<UIElement>("GpControlsHost"_sid).Get());

    m_StatusLabel = FindById<UIElement>("GpStatusLabel"_sid).Get();
    m_PadHost = FindById<UIElement>("GpStirPadHost"_sid).Get();
    m_ControlsHost = FindById<UIElement>("GpControlsHost"_sid).Get();

    if (m_PadHost)
    {
        m_PadHost->RemoveAllChildren();
        m_PadHost->AddChild(std::make_unique<GlowingPlanktonPad>());
    }

    auto bindBtn = [this](const char* id, std::function<void()> fn) {
        if (auto* btn = FindById<Button>(HashStringId(id)).Get())
        {
            btn->SetOnClick([fn = std::move(fn)](UIEvent&) { fn(); });
        }
    };

    bindBtn("GpSpawnButton", [this] { SpawnCove(); });
    bindBtn("GpFocusButton", [this] {
        if (ECS::World* world = EngineCore::GetInstance().EnsurePrimaryWorld())
        {
            const ECS::EntityHandle target = ResolveTargetEntity(world);
            if (target.IsValid())
                FocusGlowingPlanktonCove(*world, target);
        }
    });
    bindBtn("GpSplashButton", [this] {
        auto* svc = GlowingPlankton::FindGlowingPlanktonService();
        if (ECS::World* world = EngineCore::GetInstance().EnsurePrimaryWorld())
        {
            const ECS::EntityHandle target = ResolveTargetEntity(world);
            if (svc && target.IsValid())
                svc->TriggerRandomSplash(world->GetWorldId(), target.Bits());
        }
    });
    bindBtn("GpSwirlButton", [this] {
        auto* svc = GlowingPlankton::FindGlowingPlanktonService();
        if (ECS::World* world = EngineCore::GetInstance().EnsurePrimaryWorld())
        {
            const ECS::EntityHandle target = ResolveTargetEntity(world);
            if (svc && target.IsValid())
                svc->TriggerDemoSwirl(world->GetWorldId(), target.Bits());
        }
    });

    bindBtn("GpPresetUpstream", [this] { ApplyPreset(0); });
    bindBtn("GpPresetElectric", [this] { ApplyPreset(1); });
    bindBtn("GpPresetMidnight", [this] { ApplyPreset(2); });
    bindBtn("GpPresetStormy", [this] { ApplyPreset(3); });
    bindBtn("GpPresetCyan", [this] { ApplyPreset(4); });

    if (m_RefreshToken == 0u)
    {
        if (UIManager* ui = GetOwnerManager())
        {
            std::weak_ptr<bool> alive = m_Alive;
            m_RefreshToken = ui->RegisterPeriodicRefresh([this, alive] {
                if (alive.lock())
                    RefreshTelemetry();
            });
        }
    }
    RebuildQuickControls();
    RefreshTelemetry();
}

void GlowingPlanktonPanel::OnLayoutReconciled()
{
    m_StatusLabel = FindById<UIElement>("GpStatusLabel"_sid).Get();
    m_PadHost = FindById<UIElement>("GpStirPadHost"_sid).Get();
    m_ControlsHost = FindById<UIElement>("GpControlsHost"_sid).Get();
    RebuildQuickControls();
    RefreshTelemetry();
}

ECS::EntityHandle GlowingPlanktonPanel::ResolveTargetEntity(ECS::World* world) const
{
    if (!world)
        return {};
    ECS::EntityHandle first{};
    world->Query<ECS::Read<Comp>>().Each(
        [&first](ECS::EntityHandle e, const Comp&) {
            if (!first.IsValid())
                first = e;
        });
    return first;
}

void GlowingPlanktonPanel::SpawnCove()
{
    std::weak_ptr<bool> alive = m_Alive;
    auto cmd = std::make_unique<SpawnCoveCommand>([this, alive] {
        if (!alive.lock())
            return;
        m_ControlsEntityKey = 0u;
        RebuildQuickControls();
        RefreshTelemetry();
    });
    if (m_Undo)
        m_Undo->Execute(std::move(cmd));
    else
        cmd->Do();
}

void GlowingPlanktonPanel::ApplyPreset(int presetIndex)
{
    ECS::World* world = EngineCore::GetInstance().EnsurePrimaryWorld();
    if (!world)
        return;
    const ECS::EntityHandle target = ResolveTargetEntity(world);
    if (!target.IsValid())
        return;

    const char* presetName = "Apply Upstream Cove Preset";
    switch (presetIndex)
    {
    case 1: presetName = "Apply Electric Bloom Preset"; break;
    case 2: presetName = "Apply Calm Midnight Preset"; break;
    case 3: presetName = "Apply Stormy Glow Preset"; break;
    case 4: presetName = "Apply Tropical Cyan Preset"; break;
    default: break;
    }

    ApplyPanelImmediate(m_Undo, world, target, presetName, [presetIndex](Comp& next) {
        const auto keepStep = next.StepRequestNonce;
        const auto keepRestart = next.RestartRequestNonce;
        const auto keepSplash = next.SplashRequestNonce;
        const auto keepSwirl = next.SwirlRequestNonce;
        const bool keepAudio = next.EnableAudio;
        next = Comp{};
        next.StepRequestNonce = keepStep;
        next.RestartRequestNonce = keepRestart;
        next.SplashRequestNonce = keepSplash;
        next.SwirlRequestNonce = keepSwirl;
        next.EnableAudio = keepAudio;

        switch (presetIndex)
        {
        case 1: // Electric Bloom
            next.GlowIntensity = 1.65f;
            next.AfterglowDuration = 2.0f;
            next.BloomStrength = 0.14f;
            next.ParticleGain = 6.5f;
            next.Exposure = 1.95f;
            next.Activity = GlowingPlankton::AmbientActivity::ActiveSwirls;
            break;
        case 2: // Calm Midnight
            next.GlowIntensity = 0.72f;
            next.SwellScale = 0.65f;
            next.RollerStrength = 0.35f;
            next.MilkyWayIntensity = 1.85f;
            next.StarBrightness = 1.5f;
            next.Activity = GlowingPlankton::AmbientActivity::Calm;
            break;
        case 3: // Stormy Glow
            next.SwellScale = 1.65f;
            next.RollerStrength = 1.9f;
            next.VorticityStrength = 9.0f;
            next.GlowIntensity = 1.25f;
            next.Activity = GlowingPlankton::AmbientActivity::GentleSplashes;
            break;
        case 4: // Tropical Cyan
            next.GlowColorR = 0.02f;
            next.GlowColorG = 0.72f;
            next.GlowColorB = 0.92f;
            next.GlowIntensity = 1.2f;
            next.WaterAbsorption = 0.6f;
            break;
        default:
            break;
        }
    });
    m_ControlsEntityKey = 0u;
    RebuildQuickControls();
}

void GlowingPlanktonPanel::RebuildQuickControls()
{
    if (!m_ControlsHost)
        return;
    m_ControlsHost->RemoveAllChildren();

    ECS::World* world = EngineCore::GetInstance().EnsurePrimaryWorld();
    const ECS::EntityHandle target = ResolveTargetEntity(world);
    if (!world || !target.IsValid())
    {
        auto hint = std::make_unique<Label>();
        hint->SetText("Click Spawn Cove to add a Glowing Plankton Cove and tune live parameters here.");
        hint->AddClass("gp-status");
        m_ControlsHost->AddChild(std::move(hint));
        m_ControlsEntityKey = 0u;
        return;
    }

    const Comp* compPtr = world->GetComponent<Comp>(target);
    if (!compPtr)
        return;
    const Comp c = *compPtr;
    const Comp d{};
    m_ControlsEntityKey = target.Bits();

    auto addToggle = [&](const std::string& label, bool initial, std::function<void(Comp&, bool)> setter) {
        UIElement* row = InspectorUI::AddRow(m_ControlsHost);
        InspectorUI::AddLabel(row, label);
        UIElement* cell = InspectorUI::AddFieldContainer(row);
        auto toggle = std::make_unique<Toggle>();
        toggle->SetValueWithoutNotify(initial);
        toggle->SetOnValueChanged([this, world, target, label, setter](bool v) {
            ApplyPanelImmediate(m_Undo, world, target, "Toggle " + label,
                                [setter, v](Comp& x) { setter(x, v); });
        });
        cell->AddChild(std::move(toggle));
    };

    auto addSlider = [&](const std::string& label, float initial, float lo, float hi, float defVal,
                         std::function<void(Comp&, float)> setter, const char* unit = nullptr) {
        auto edit = std::make_shared<History::InteractiveEdit>();
        auto apply = [this, world, target, edit, label, setter](float v, bool commit) {
            ApplyPanelMutate(m_Undo, world, target, "Change " + label, commit, edit,
                             [setter, v](Comp& x) { setter(x, v); });
        };
        const auto row = InspectorDrag::AddFloatSliderRow(
            m_ControlsHost, label, initial, lo, hi,
            [apply](float v) { apply(v, false); },
            [apply](float v) { apply(v, true); },
            nullptr, unit);
        InspectorDrag::SetupLabelDragSlider(row.Label, row.Slider, nullptr, nullptr, defVal);
    };

    auto addChoice = [&](const std::string& label, const std::vector<std::string>& opts, int selected,
                         std::function<void(Comp&, int)> setter) {
        UIElement* row = InspectorUI::AddRow(m_ControlsHost);
        InspectorUI::AddLabel(row, label);
        UIElement* cell = InspectorUI::AddFieldContainer(row);
        auto dd = std::make_unique<Dropdown>();
        dd->SetOptionsFromLabels(opts, selected);
        dd->SetOnValueChanged([this, world, target, label, opts, setter](const std::string& val) {
            for (std::size_t i = 0u; i < opts.size(); ++i)
            {
                if (opts[i] == val)
                {
                    ApplyPanelImmediate(m_Undo, world, target, "Change " + label,
                                        [setter, idx = static_cast<int>(i)](Comp& x) { setter(x, idx); });
                    break;
                }
            }
        });
        cell->AddChild(std::move(dd));
    };

    addChoice("Quality Tier", {"Balanced", "High"}, static_cast<int>(c.Quality),
              [](Comp& x, int i) { x.Quality = static_cast<GlowingPlankton::QualityTier>(i); });
    addChoice("Ambient Activity", {"Calm", "Gentle Splashes", "Active Swirls"}, static_cast<int>(c.Activity),
              [](Comp& x, int i) { x.Activity = static_cast<GlowingPlankton::AmbientActivity>(i); });
    addSlider("Glow Intensity", c.GlowIntensity, 0.0f, 3.0f, d.GlowIntensity,
              [](Comp& x, float v) { x.GlowIntensity = v; });
    addSlider("Spark Gain", c.ParticleGain, 0.0f, 10.0f, d.ParticleGain,
              [](Comp& x, float v) { x.ParticleGain = v; });
    addSlider("Exposure", c.Exposure, 0.2f, 4.0f, d.Exposure,
              [](Comp& x, float v) { x.Exposure = v; });
    addSlider("Bloom Strength", c.BloomStrength, 0.0f, 0.35f, d.BloomStrength,
              [](Comp& x, float v) { x.BloomStrength = v; });
    addSlider("Swell Scale", c.SwellScale, 0.0f, 2.5f, d.SwellScale,
              [](Comp& x, float v) { x.SwellScale = v; });
    addToggle("Include Night Sky", c.IncludeSky, [](Comp& x, bool v) { x.IncludeSky = v; });
    addToggle("Upstream Filmic Look", c.UpstreamFilmicLook, [](Comp& x, bool v) { x.UpstreamFilmicLook = v; });
    addToggle("Enable Water Audio", c.EnableAudio, [](Comp& x, bool v) { x.EnableAudio = v; });
}

void GlowingPlanktonPanel::RefreshTelemetry()
{
    ECS::World* world = EngineCore::GetInstance().EnsurePrimaryWorld();
    const ECS::EntityHandle target = ResolveTargetEntity(world);
    const std::uint64_t key = target.IsValid() ? target.Bits() : 0u;
    if (key != m_ControlsEntityKey)
    {
        RebuildQuickControls();
    }

    auto* label = dynamic_cast<Label*>(m_StatusLabel);
    if (!world || !target.IsValid())
    {
        if (label)
            label->SetText("No Glowing Plankton Cove in scene. Click Spawn Cove to create one.");
        return;
    }

    auto* svc = GlowingPlankton::FindGlowingPlanktonService();
    GlowingPlankton::PlanktonTelemetry tel{};
    if (svc && svc->GetTelemetry(world->GetWorldId(), target.Bits(), tel))
    {
        if (label)
        {
            char buf[160]{};
            std::snprintf(buf, sizeof(buf),
                          "t=%.1fs | %s | Drops=%u Rings=%u Fish fleeing=%u | Stir=%.2f m/s",
                          tel.Time,
                          tel.WaveSleeping ? "Waves sleeping" : "Waves active",
                          tel.ActiveDrops,
                          tel.ActiveRings,
                          tel.FleeingFishCount,
                          tel.StirSpeed);
            label->SetText(buf);
        }
        if (m_PadHost)
        {
            for (const auto& child : m_PadHost->GetChildren())
            {
                if (auto* pad = dynamic_cast<GlowingPlanktonPad*>(child.get()))
                    pad->SetTelemetry(tel);
            }
        }
    }
}

} // namespace GameEngine::GlowingPlanktonEditor
