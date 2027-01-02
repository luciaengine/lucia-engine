#include "NekoAnimatorPanel.h"

#include "Components/HierarchyQueries.h"
#include "Core/Engine.h"
#include "ECS/ECSTemplates.h"
#include "Editor/Registries/EditorSceneCommands.h"
#include "Inspectors/InspectorDragHelpers.h"
#include "NekoAnimatorDemoRig.h"
#include "NekoAnimatorRuntimeBridge.h"
#include "NekoAnimatorSections.h"
#include "UI/Controls/Button.h"
#include "UI/Controls/Label.h"
#include "UI/Controls/ScrollView.h"
#include "UI/UIPrimitive.h"
#include "UI/UIManager.h"
#include "UndoRedo/IEditorCommand.h"

#include <algorithm>
#include <array>
#include <chrono>
#include <cmath>
#include <cstring>
#include <memory>
#include <string>

namespace GameEngine::NekoAnimator
{
namespace
{

using Comp = Components::NekoAnimator;
using History = Editor::UndoRedoService;
using Snapshot = History::SnapshotTarget::Snapshot;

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

struct PanelEditTarget
{
    ECS::World* World = nullptr;
    ECS::EntityHandle Entity{};

    static bool Capture(const PanelEditTarget& t, Snapshot& bytes)
    {
        if (!t.World || !t.Entity.IsValid() || !t.World->IsValid(t.Entity))
            return false;
        const Comp* c = t.World->GetComponent<Comp>(t.Entity);
        if (!c)
            return false;
        bytes.resize(sizeof(Comp));
        std::memcpy(bytes.data(), c, sizeof(Comp));
        return true;
    }

    static bool Restore(const PanelEditTarget& t, const Snapshot& bytes)
    {
        if (!t.World || !t.Entity.IsValid() || !t.World->IsValid(t.Entity) || bytes.size() != sizeof(Comp))
            return false;
        Comp restored{};
        std::memcpy(&restored, bytes.data(), sizeof(Comp));
        t.World->AddComponentImmediate(t.Entity, restored);
        return true;
    }

    static void Notify(const PanelEditTarget&, Editor::EditChangeKind) {}
};

/// Multi-track visual keyframe timeline & limb-pin dopesheet modeled on upstream Neko Animator.
class NekoTimelineCanvas final : public UIElement
{
  public:
    using TargetResolver = std::function<ECS::EntityHandle(ECS::World*)>;
    using FrameScrubFn = std::function<void(int frame)>;
    using AddKeyFn = std::function<void(int frame)>;

    NekoTimelineCanvas(TargetResolver resolveTarget, FrameScrubFn onScrub, AddKeyFn onAddKey)
        : m_ResolveTarget(std::move(resolveTarget)),
          m_OnScrub(std::move(onScrub)),
          m_OnAddKey(std::move(onAddKey))
    {
        Style().Set(Style::Width, StyleLength::Percent(100.f));
        Style().Set(Style::Height, StyleLength::Percent(100.f));
        SetFocusable(false);

        auto scrubAt = [this](float screenX) {
            const float x0 = GetLayoutX() + kGutterW;
            const float trackW = std::max(1.f, GetLayoutWidth() - kGutterW - 10.f);
            const float u = std::clamp((screenX - x0) / trackW, 0.f, 1.f);
            const int total = std::max(1, m_LastTotalFrames);
            const int frame = std::clamp(static_cast<int>(std::lround(u * static_cast<float>(total))), 0, total);
            if (m_OnScrub)
                m_OnScrub(frame);
            MarkDirty(VisualDirty);
        };

        RegisterEventHandler(kEventMouseDown, [this, scrubAt](UIEvent& e) {
            if (e.Button != 0)
                return;
            const auto now = std::chrono::steady_clock::now();
            const bool isDouble = (m_LastClickTime.time_since_epoch().count() != 0) &&
                                  (now - m_LastClickTime < std::chrono::milliseconds(320));
            m_LastClickTime = now;
            if (isDouble && m_OnAddKey)
            {
                const float x0 = GetLayoutX() + kGutterW;
                const float trackW = std::max(1.f, GetLayoutWidth() - kGutterW - 10.f);
                const float u = std::clamp((e.X - x0) / trackW, 0.f, 1.f);
                const int total = std::max(1, m_LastTotalFrames);
                m_OnAddKey(std::clamp(static_cast<int>(std::lround(u * static_cast<float>(total))), 0, total));
                e.Stop();
                return;
            }
            m_Dragging = true;
            e.Capture(this);
            scrubAt(e.X);
            e.Stop();
        });
        RegisterEventHandler(kEventMouseMove, [this, scrubAt](UIEvent& e) {
            if (!m_Dragging)
                return;
            scrubAt(e.X);
            e.Stop();
        });
        RegisterEventHandler(kEventMouseUp, [this](UIEvent& e) {
            if (!m_Dragging)
                return;
            m_Dragging = false;
            e.Stop();
        });
        RegisterEventHandler(kEventMouseCancel, [this](UIEvent&) { m_Dragging = false; });

        // Static left gutter track labels matching upstream dopesheet rows.
        static constexpr std::array<const char*, 8> kTrackLabels = {{
            "All keys", "L hand pin", "R hand pin", "L foot pin",
            "R foot pin", "Body", "Arms", "Legs"
        }};
        for (std::size_t i = 0; i < kTrackLabels.size(); ++i)
        {
            auto lbl = std::make_unique<Label>();
            lbl->SetText(kTrackLabels[i]);
            lbl->Style()
                .Set(Style::Position, PositionType::Absolute)
                .Set(Style::PositionLeft, StyleLength::Px(6.f))
                .Set(Style::PositionTop, StyleLength::Px(kRulerH + static_cast<float>(i) * kRowH + 1.f))
                .Set(Style::Width, StyleLength::Px(kGutterW - 10.f))
                .Set(Style::FontSize, StyleLength::Px(12.f));
            AddChild(std::move(lbl));
        }
    }

    void OnGeneratePrimitives(UI::PrimitiveEmitContext& ctx, const ResolvedStyle& /*style*/,
                              float x, float y, float w, float h) override
    {
        if (w <= kGutterW + 8.f || h <= kRulerH + 8.f)
            return;

        NekoEntityReadoutPod pod{};
        bool hasPod = false;
        std::uint8_t fallbackPinMask = 0x0Cu; // feet pinned by default
        if (ECS::World* world = EngineCore::GetInstance().EnsurePrimaryWorld())
        {
            const ECS::EntityHandle entity = m_ResolveTarget ? m_ResolveTarget(world) : ECS::EntityHandle{};
            if (entity.IsValid())
            {
                if (const auto* api = ResolveNekoRuntimeApi(world, entity); api && api->GetReadoutPod)
                    hasPod = api->GetReadoutPod(world->GetWorldId(), entity, &pod);
                if (const auto* c = world->GetComponent<Comp>(entity))
                {
                    m_LastTotalFrames = std::max(1, c->ClipLengthFrames);
                    fallbackPinMask = static_cast<std::uint8_t>(
                        (c->PinLeftHand ? 1u : 0u) | (c->PinRightHand ? 2u : 0u) |
                        (c->PinLeftFoot ? 4u : 0u) | (c->PinRightFoot ? 8u : 0u));
                }
            }
        }
        const int totalFrames = hasPod ? std::max(1, pod.TotalFrames) : std::max(1, m_LastTotalFrames);
        m_LastTotalFrames = totalFrames;
        const int currentFrame = hasPod ? std::clamp(pod.CurrentFrame, 0, totalFrames) : 0;

        const float cs = std::max(0.01f, ctx.ContentScale);
        const float lx = x / cs;
        const float ly = y / cs;
        const float lw = w / cs;
        const float lh = h / cs;
        const float tx0 = lx + kGutterW;
        const float tw = std::max(1.f, lw - kGutterW - 10.f);
        auto frameX = [&](float f) { return tx0 + std::clamp(f / static_cast<float>(totalFrames), 0.f, 1.f) * tw; };

        const uint32_t bgGutter = UI::PackFromARGB(0xFF1E2026u);
        const uint32_t bgRuler = UI::PackFromARGB(0xFF252830u);
        const uint32_t rowEven = UI::PackFromARGB(0xFF191B20u);
        const uint32_t rowOdd = UI::PackFromARGB(0xFF1E2127u);
        const uint32_t gridCol = UI::PackFromARGB(0x33FFFFFFu);
        const uint32_t tickCol = UI::PackFromARGB(0x88FFFFFFu);
        const uint32_t pinLeftCol = UI::PackFromARGB(0xCC38BDF8u);
        const uint32_t pinRightCol = UI::PackFromARGB(0xCCF5A623u);
        const uint32_t keyCol = UI::PackFromARGB(0xFFF5F5F7u);
        const uint32_t curveCol = UI::PackFromARGB(0xAAF472B6u);
        const uint32_t playheadCol = UI::PackFromARGB(0xFFF472B6u);

        // Gutter, ruler, and alternating rows.
        ctx.Emit(UI::MakeRect(lx * cs, ly * cs, kGutterW * cs, lh * cs, bgGutter));
        ctx.Emit(UI::MakeRect(tx0 * cs, ly * cs, (lw - kGutterW) * cs, kRulerH * cs, bgRuler));
        for (int r = 0; r < 8; ++r)
        {
            const float ry = ly + kRulerH + static_cast<float>(r) * kRowH;
            ctx.Emit(UI::MakeRect(tx0 * cs, ry * cs, (lw - kGutterW) * cs, kRowH * cs, (r % 2 == 0) ? rowEven : rowOdd));
        }

        // Ruler ticks & vertical gridlines.
        const int step = std::max(1, totalFrames / 12);
        for (int f = 0; f <= totalFrames; f += step)
        {
            const float gx = frameX(static_cast<float>(f));
            ctx.Emit(UI::MakeLine(gx * cs, (ly + kRulerH - 6.f) * cs, gx * cs, (ly + kRulerH) * cs, 1.f * cs, tickCol));
            ctx.Emit(UI::MakeLine(gx * cs, (ly + kRulerH) * cs, gx * cs, (ly + lh) * cs, 1.f * cs, gridCol));
        }

        // Colored limb-pin bars (rows 1..4).
        for (int li = 0; li < 4; ++li)
        {
            const bool pinned = hasPod ? pod.LimbPinned[static_cast<std::size_t>(li)]
                                       : ((fallbackPinMask & (1u << li)) != 0u);
            if (!pinned)
                continue;
            const float ry = ly + kRulerH + static_cast<float>(1 + li) * kRowH + 3.f;
            const uint32_t barCol = (li == 0 || li == 2) ? pinLeftCol : pinRightCol;
            ctx.Emit(UI::MakeRect(tx0 * cs, ry * cs, tw * cs, (kRowH - 6.f) * cs, barCol, 3.f * cs, 3.f * cs, 3.f * cs, 3.f * cs));
        }

        // Keyframe diamonds & easing curves on All keys (0), Body (5), Arms (6), Legs (7).
        std::vector<int> keyFrames;
        if (hasPod && pod.KeyframeFrameCount > 0u)
        {
            const std::uint32_t n = std::min(pod.KeyframeFrameCount, static_cast<std::uint32_t>(NekoEntityReadoutPod::kMaxKeyframeSlots));
            keyFrames.reserve(n);
            for (std::uint32_t i = 0; i < n; ++i)
                keyFrames.push_back(pod.KeyframeFrames[i]);
            std::sort(keyFrames.begin(), keyFrames.end());
        }
        else
        {
            keyFrames = {0, totalFrames / 2, totalFrames};
        }

        constexpr std::array<int, 4> kKeyRows = {{0, 5, 6, 7}};
        for (int r : kKeyRows)
        {
            const float cy = ly + kRulerH + static_cast<float>(r) * kRowH + kRowH * 0.5f;
            for (std::size_t i = 0; i + 1 < keyFrames.size(); ++i)
            {
                const float x0 = frameX(static_cast<float>(keyFrames[i]));
                const float x1 = frameX(static_cast<float>(keyFrames[i + 1]));
                ctx.Emit(UI::MakeBezier(x0 * cs, (cy + 3.f) * cs,
                                        (x0 + (x1 - x0) * 0.42f) * cs, (cy + 3.f) * cs,
                                        (x0 + (x1 - x0) * 0.58f) * cs, (cy - 3.f) * cs,
                                        x1 * cs, (cy - 3.f) * cs,
                                        1.25f * cs, curveCol));
            }
            for (int kf : keyFrames)
            {
                const float kx = frameX(static_cast<float>(kf));
                // Diamond keyframe glyph rendered as two crisp crossed segments / square.
                ctx.Emit(UI::MakeLine((kx - 3.5f) * cs, cy * cs, kx * cs, (cy - 3.5f) * cs, 1.8f * cs, keyCol));
                ctx.Emit(UI::MakeLine(kx * cs, (cy - 3.5f) * cs, (kx + 3.5f) * cs, cy * cs, 1.8f * cs, keyCol));
                ctx.Emit(UI::MakeLine((kx + 3.5f) * cs, cy * cs, kx * cs, (cy + 3.5f) * cs, 1.8f * cs, keyCol));
                ctx.Emit(UI::MakeLine(kx * cs, (cy + 3.5f) * cs, (kx - 3.5f) * cs, cy * cs, 1.8f * cs, keyCol));
            }
        }

        // Playhead line + top cap.
        const float px = frameX(static_cast<float>(currentFrame));
        ctx.Emit(UI::MakeRect((px - 5.f) * cs, (ly + 2.f) * cs, 10.f * cs, (kRulerH - 4.f) * cs, playheadCol, 3.f * cs, 3.f * cs, 3.f * cs, 3.f * cs));
        ctx.Emit(UI::MakeLine(px * cs, (ly + kRulerH) * cs, px * cs, (ly + lh) * cs, 1.5f * cs, playheadCol));
    }

  private:
    static constexpr float kGutterW = 92.f;
    static constexpr float kRulerH = 20.f;
    static constexpr float kRowH = 16.5f;

    TargetResolver m_ResolveTarget;
    FrameScrubFn m_OnScrub;
    AddKeyFn m_OnAddKey;
    bool m_Dragging = false;
    int m_LastTotalFrames = 72;
    std::chrono::steady_clock::time_point m_LastClickTime{};
};

} // namespace

struct NekoAnimatorPanel::SpawnCommand final : public Editor::IEditorCommand
{
    std::weak_ptr<bool> Alive;
    NekoAnimatorPanel* Panel = nullptr;
    Comp InitialState{};
    ECS::EntityHandle Spawned{};

    const char* GetName() const override { return "Spawn Neko Animator Rig"; }
    std::string GetDescription() const override { return "Spawn Neko Animator Rig"; }

    void Do() override
    {
        ECS::World* world = EngineCore::GetInstance().EnsurePrimaryWorld();
        if (!world)
            return;
        const NekoDemoSpawnReport report = SpawnNekoDemoEntity(*world, {}, InitialState);
        Spawned = report.RootEntity;
        if (Alive.lock() && Panel)
        {
            Panel->m_SpawnedRoot = Spawned;
            Panel->SetStatus(report.Message);
        }
    }

    void Undo() override
    {
        ECS::World* world = EngineCore::GetInstance().EnsurePrimaryWorld();
        if (world && Spawned.IsValid() && world->IsValid(Spawned))
        {
            Components::DestroySubtree(*world, Spawned);
            Editor::EditorSceneCommands::Get().NotifyWorldStructureChanged(world);
        }
        Spawned = {};
        if (Alive.lock() && Panel)
        {
            Panel->m_SpawnedRoot = {};
            Panel->SetStatus("Removed Neko Animator rig.");
        }
    }
};

struct NekoAnimatorPanel::ClearCommand final : public Editor::IEditorCommand
{
    std::weak_ptr<bool> Alive;
    NekoAnimatorPanel* Panel = nullptr;
    ECS::EntityHandle Target{};
    Comp SavedState{};

    const char* GetName() const override { return "Clear Neko Animator Rig"; }
    std::string GetDescription() const override { return "Clear Neko Animator Rig"; }

    void Do() override
    {
        ECS::World* world = EngineCore::GetInstance().EnsurePrimaryWorld();
        if (world && Target.IsValid() && world->IsValid(Target))
        {
            if (const Comp* c = world->GetComponent<Comp>(Target))
                SavedState = *c;
            Components::DestroySubtree(*world, Target);
            Editor::EditorSceneCommands::Get().NotifyWorldStructureChanged(world);
        }
        Target = {};
        if (Alive.lock() && Panel)
        {
            Panel->m_SpawnedRoot = {};
            Panel->SetStatus("Cleared Neko Animator rig.");
        }
    }

    void Undo() override
    {
        ECS::World* world = EngineCore::GetInstance().EnsurePrimaryWorld();
        if (!world)
            return;
        const NekoDemoSpawnReport report = SpawnNekoDemoEntity(*world, {}, SavedState);
        Target = report.RootEntity;
        if (Alive.lock() && Panel)
        {
            Panel->m_SpawnedRoot = Target;
            Panel->SetStatus("Restored Neko Animator rig.");
        }
    }
};

NekoAnimatorPanel::NekoAnimatorPanel()
    : AssetBoundDockPanel("Neko Animator", kAssetSourceAlias, kLayoutAssetPath, kStyleAssetPath),
      m_Alive(std::make_shared<bool>(true))
{
}

NekoAnimatorPanel::~NekoAnimatorPanel()
{
    if (m_TimelineRefreshToken != 0u)
    {
        if (UIManager* ui = GetOwnerManager())
            ui->UnregisterPeriodicRefresh(m_TimelineRefreshToken);
        m_TimelineRefreshToken = 0u;
    }
    if (m_Alive)
        *m_Alive = false;
}

void NekoAnimatorPanel::OnLayoutBound()
{
    MountScrollContent(FindById<ScrollView>("NekoScroll"_sid).Get(),
                       FindById<UIElement>("NekoControlsHost"_sid).Get());

    if (auto* btn = FindById<Button>("NekoSpawnButton"_sid).Get())
        btn->SetOnClick([this](UIEvent&) { SpawnDemoRig(); });
    if (auto* btn = FindById<Button>("NekoClearButton"_sid).Get())
        btn->SetOnClick([this](UIEvent&) { ClearDemoRig(); });
    if (auto* btn = FindById<Button>("NekoFirstFrameButton"_sid).Get())
        btn->SetOnClick([this](UIEvent&) { JumpFirstFrame(); });
    if (auto* btn = FindById<Button>("NekoPrevKeyButton"_sid).Get())
        btn->SetOnClick([this](UIEvent&) { JumpPrevKey(); });
    if (auto* btn = FindById<Button>("NekoStepBackButton"_sid).Get())
        btn->SetOnClick([this](UIEvent&) { StepFrames(-1); });
    if (auto* btn = FindById<Button>("NekoPlayPauseButton"_sid).Get())
        btn->SetOnClick([this](UIEvent&) { TogglePlayPause(); });
    if (auto* btn = FindById<Button>("NekoStepFwdButton"_sid).Get())
        btn->SetOnClick([this](UIEvent&) { StepFrames(1); });
    if (auto* btn = FindById<Button>("NekoNextKeyButton"_sid).Get())
        btn->SetOnClick([this](UIEvent&) { JumpNextKey(); });
    if (auto* btn = FindById<Button>("NekoLastFrameButton"_sid).Get())
        btn->SetOnClick([this](UIEvent&) { JumpLastFrame(); });
    if (auto* btn = FindById<Button>("NekoAddKeyButton"_sid).Get())
        btn->SetOnClick([this](UIEvent&) { AddKeyframe(); });
    if (auto* btn = FindById<Button>("NekoDeleteKeyButton"_sid).Get())
        btn->SetOnClick([this](UIEvent&) { DeleteKeyframe(); });

    if (auto* btn = FindById<Button>("NekoCamFrontButton"_sid).Get())
        btn->SetOnClick([this](UIEvent&) { FocusCameraPreset(CameraPreset::Front); });
    if (auto* btn = FindById<Button>("NekoCamSideButton"_sid).Get())
        btn->SetOnClick([this](UIEvent&) { FocusCameraPreset(CameraPreset::Side); });
    if (auto* btn = FindById<Button>("NekoCamBackButton"_sid).Get())
        btn->SetOnClick([this](UIEvent&) { FocusCameraPreset(CameraPreset::Back); });
    if (auto* btn = FindById<Button>("NekoCamTopButton"_sid).Get())
        btn->SetOnClick([this](UIEvent&) { FocusCameraPreset(CameraPreset::Top); });
    if (auto* btn = FindById<Button>("NekoCamFitButton"_sid).Get())
        btn->SetOnClick([this](UIEvent&) { FocusCameraPreset(CameraPreset::Fit); });

    if (auto* btn = FindById<Button>("NekoDispBonesButton"_sid).Get())
        btn->SetOnClick([this](UIEvent&) { ToggleDisplayFlag(Components::kNekoDisplayBones, "Bones"); });
    if (auto* btn = FindById<Button>("NekoDispBodyButton"_sid).Get())
        btn->SetOnClick([this](UIEvent&) { ToggleDisplayFlag(Components::kNekoDisplayBody, "Body"); });
    if (auto* btn = FindById<Button>("NekoDispGhostsButton"_sid).Get())
        btn->SetOnClick([this](UIEvent&) { ToggleDisplayFlag(Components::kNekoDisplayGhosts, "Ghosts"); });
    if (auto* btn = FindById<Button>("NekoDispTrailButton"_sid).Get())
        btn->SetOnClick([this](UIEvent&) { ToggleDisplayFlag(Components::kNekoDisplayTrail, "Trail"); });
    if (auto* btn = FindById<Button>("NekoDispSkeletonButton"_sid).Get())
        btn->SetOnClick([this](UIEvent&) { ToggleDisplayFlag(Components::kNekoDisplaySkeleton, "Skeleton"); });

    if (auto* host = FindById<UIElement>("NekoTimelineHost"_sid).Get())
    {
        m_TimelineHost = host;
        host->RemoveAllChildren();
        auto timeline = std::make_unique<NekoTimelineCanvas>(
            [this](ECS::World* world) { return ResolveTargetEntity(world); },
            [this](int frame) {
                ECS::World* world = EngineCore::GetInstance().EnsurePrimaryWorld();
                const ECS::EntityHandle entity = ResolveTargetEntity(world);
                if (!world || !entity.IsValid())
                    return;
                const float fps = std::max(1.f, ReadEffectiveComponent().FrameRate);
                const float t = static_cast<float>(frame) / fps;
                ApplyParamEdit("Scrub Timeline", [t](Comp& c) {
                    c.Playing = false;
                    c.ScrubTimeSeconds = t;
                    ++c.ScrubSerial;
                }, false);
                if (const auto* api = ResolveNekoRuntimeApi(world, entity); api && api->SetCurrentFrame)
                    api->SetCurrentFrame(world->GetWorldId(), entity, frame);
                if (auto* playBtn = FindById<Button>("NekoPlayPauseButton"_sid).Get())
                    playBtn->SetText("Play");
            },
            [this](int frame) {
                ECS::World* world = EngineCore::GetInstance().EnsurePrimaryWorld();
                const ECS::EntityHandle entity = ResolveTargetEntity(world);
                if (!world || !entity.IsValid())
                    return;
                if (const auto* api = ResolveNekoRuntimeApi(world, entity); api && api->SetCurrentFrame)
                    api->SetCurrentFrame(world->GetWorldId(), entity, frame);
                AddKeyframe();
            });
        UIElement* timelineRaw = timeline.get();
        host->AddChild(std::move(timeline));
        if (UIManager* ui = GetOwnerManager())
        {
            if (m_TimelineRefreshToken != 0u)
                ui->UnregisterPeriodicRefresh(m_TimelineRefreshToken);
            WeakRef<UIElement> timelineRef = MakeWeakRef(timelineRaw);
            m_TimelineRefreshToken = ui->RegisterPeriodicRefresh([timelineRef] {
                if (auto* el = timelineRef.Get())
                    el->MarkDirty(UIElement::VisualDirty);
            });
        }
    }

    RefreshDisplayButtons();
    RebuildControls();
}

void NekoAnimatorPanel::OnLayoutReconciled()
{
    OnLayoutBound();
}

void NekoAnimatorPanel::SetStatus(const std::string& message)
{
    if (auto* label = FindById<Label>("NekoStatusLabel"_sid).Get())
        label->SetText(message);
}

ECS::EntityHandle NekoAnimatorPanel::ResolveTargetEntity(ECS::World* world)
{
    if (!world)
        return {};
    if (m_SpawnedRoot.IsValid() && world->IsValid(m_SpawnedRoot) && world->HasComponent<Comp>(m_SpawnedRoot))
        return m_SpawnedRoot;
    ECS::EntityHandle found{};
    world->Query<ECS::Read<Comp>>().Each([&](ECS::EntityHandle e, const Comp&) {
        if (!found.IsValid())
            found = e;
    });
    return found;
}

Comp NekoAnimatorPanel::ReadEffectiveComponent()
{
    if (ECS::World* world = EngineCore::GetInstance().EnsurePrimaryWorld())
    {
        const ECS::EntityHandle entity = ResolveTargetEntity(world);
        if (entity.IsValid())
        {
            if (const Comp* c = world->GetComponent<Comp>(entity))
            {
                m_Draft = *c;
                return *c;
            }
        }
    }
    return m_Draft;
}

void NekoAnimatorPanel::ApplyParamEdit(const std::string& label,
                                       const std::function<void(Comp&)>& mutate,
                                       bool commit)
{
    mutate(m_Draft);
    ECS::World* world = EngineCore::GetInstance().EnsurePrimaryWorld();
    const ECS::EntityHandle entity = ResolveTargetEntity(world);
    if (!world || !entity.IsValid())
        return;

    auto write = [world, entity, mutate]() {
        if (const Comp* cur = world->GetComponent<Comp>(entity))
        {
            Comp next = *cur;
            mutate(next);
            world->AddComponentImmediate(entity, next);
        }
    };
    if (!m_Undo)
    {
        write();
        return;
    }

    PanelEditTarget target{world, entity};
    if (!m_ActiveEdit)
    {
        m_ActiveEdit = m_Undo->BeginInteractiveEdit(
            label,
            History::SnapshotTarget(target, PanelEditTarget::Capture,
                                    PanelEditTarget::Restore, PanelEditTarget::Notify));
    }
    if (!m_ActiveEdit)
    {
        write();
        return;
    }
    if (commit)
    {
        write();
        m_ActiveEdit.Commit();
        m_ActiveEdit = History::InteractiveEdit{};
    }
    else
    {
        m_ActiveEdit.Preview([write] { write(); });
    }
}

void NekoAnimatorPanel::SpawnDemoRig()
{
    auto cmd = std::make_unique<SpawnCommand>();
    cmd->Alive = m_Alive;
    cmd->Panel = this;
    cmd->InitialState = m_Draft;
    if (m_Undo)
        m_Undo->Execute(std::move(cmd));
    else
        cmd->Do();
}

void NekoAnimatorPanel::ClearDemoRig()
{
    ECS::World* world = EngineCore::GetInstance().EnsurePrimaryWorld();
    const ECS::EntityHandle target = ResolveTargetEntity(world);
    if (!world || !target.IsValid())
    {
        SetStatus("No Neko Animator rig found to clear.");
        return;
    }
    auto cmd = std::make_unique<ClearCommand>();
    cmd->Alive = m_Alive;
    cmd->Panel = this;
    cmd->Target = target;
    if (m_Undo)
        m_Undo->Execute(std::move(cmd));
    else
        cmd->Do();
}

void NekoAnimatorPanel::TogglePlayPause()
{
    const bool nextPlaying = !ReadEffectiveComponent().Playing;
    ApplyParamEdit("Toggle Neko Playback", [nextPlaying](Comp& c) { c.Playing = nextPlaying; }, true);
    if (auto* btn = FindById<Button>("NekoPlayPauseButton"_sid).Get())
        btn->SetText(nextPlaying ? "Pause" : "Play");
    SetStatus(nextPlaying ? "Timeline playing." : "Timeline paused.");
}

void NekoAnimatorPanel::StepFrames(int delta)
{
    ECS::World* world = EngineCore::GetInstance().EnsurePrimaryWorld();
    const ECS::EntityHandle entity = ResolveTargetEntity(world);
    if (!world || !entity.IsValid())
    {
        SetStatus("Spawn or select a NekoAnimator entity first.");
        return;
    }
    ApplyParamEdit("Pause for Frame Step", [delta](Comp& c) {
        c.Playing = false;
        c.StepFramesDelta = delta;
        ++c.StepSerial;
    }, true);
    if (auto* btn = FindById<Button>("NekoPlayPauseButton"_sid).Get())
        btn->SetText("Play");
    SetStatus(std::string("Stepped ") + (delta >= 0 ? "+" : "") + std::to_string(delta) + " frame(s).");
}

void NekoAnimatorPanel::JumpFirstFrame()
{
    ECS::World* world = EngineCore::GetInstance().EnsurePrimaryWorld();
    const ECS::EntityHandle entity = ResolveTargetEntity(world);
    if (!world || !entity.IsValid())
        return;
    ApplyParamEdit("Jump First Frame", [](Comp& c) { c.Playing = false; c.ScrubTimeSeconds = 0.0f; ++c.ScrubSerial; }, true);
    if (const auto* api = ResolveNekoRuntimeApi(world, entity); api && api->JumpFirstFrame)
        api->JumpFirstFrame(world->GetWorldId(), entity);
    if (auto* btn = FindById<Button>("NekoPlayPauseButton"_sid).Get())
        btn->SetText("Play");
    SetStatus("Jumped to first frame.");
}

void NekoAnimatorPanel::JumpLastFrame()
{
    ECS::World* world = EngineCore::GetInstance().EnsurePrimaryWorld();
    const ECS::EntityHandle entity = ResolveTargetEntity(world);
    if (!world || !entity.IsValid())
        return;
    ApplyParamEdit("Jump Last Frame", [](Comp& c) { c.Playing = false; }, true);
    if (const auto* api = ResolveNekoRuntimeApi(world, entity); api && api->JumpLastFrame)
        api->JumpLastFrame(world->GetWorldId(), entity);
    if (auto* btn = FindById<Button>("NekoPlayPauseButton"_sid).Get())
        btn->SetText("Play");
    SetStatus("Jumped to last frame.");
}

void NekoAnimatorPanel::JumpPrevKey()
{
    ECS::World* world = EngineCore::GetInstance().EnsurePrimaryWorld();
    const ECS::EntityHandle entity = ResolveTargetEntity(world);
    if (!world || !entity.IsValid())
        return;
    ApplyParamEdit("Jump Previous Key", [](Comp& c) { c.Playing = false; }, true);
    if (const auto* api = ResolveNekoRuntimeApi(world, entity); api && api->JumpPrevKey)
        api->JumpPrevKey(world->GetWorldId(), entity);
    if (auto* btn = FindById<Button>("NekoPlayPauseButton"_sid).Get())
        btn->SetText("Play");
    SetStatus("Jumped to previous keyframe.");
}

void NekoAnimatorPanel::JumpNextKey()
{
    ECS::World* world = EngineCore::GetInstance().EnsurePrimaryWorld();
    const ECS::EntityHandle entity = ResolveTargetEntity(world);
    if (!world || !entity.IsValid())
        return;
    ApplyParamEdit("Jump Next Key", [](Comp& c) { c.Playing = false; }, true);
    if (const auto* api = ResolveNekoRuntimeApi(world, entity); api && api->JumpNextKey)
        api->JumpNextKey(world->GetWorldId(), entity);
    if (auto* btn = FindById<Button>("NekoPlayPauseButton"_sid).Get())
        btn->SetText("Play");
    SetStatus("Jumped to next keyframe.");
}

void NekoAnimatorPanel::AddKeyframe()
{
    ECS::World* world = EngineCore::GetInstance().EnsurePrimaryWorld();
    const ECS::EntityHandle entity = ResolveTargetEntity(world);
    if (!world || !entity.IsValid())
    {
        SetStatus("Spawn or select a NekoAnimator entity first.");
        return;
    }
    ApplyParamEdit("Add Timeline Keyframe", [](Comp& c) { ++c.AddKeyframeSerial; }, true);
    SetStatus("Queued keyframe at current playback time.");
}

void NekoAnimatorPanel::DeleteKeyframe()
{
    ECS::World* world = EngineCore::GetInstance().EnsurePrimaryWorld();
    const ECS::EntityHandle entity = ResolveTargetEntity(world);
    if (!world || !entity.IsValid())
    {
        SetStatus("Spawn or select a NekoAnimator entity first.");
        return;
    }
    ApplyParamEdit("Delete Nearest Keyframe", [](Comp& c) { ++c.DeleteKeyframeSerial; }, true);
    SetStatus("Removed nearest keyframe at current playback time.");
}

void NekoAnimatorPanel::FocusCameraPreset(CameraPreset preset)
{
    ECS::World* world = EngineCore::GetInstance().EnsurePrimaryWorld();
    const ECS::EntityHandle entity = ResolveTargetEntity(world);
    if (!world || !entity.IsValid())
    {
        SetStatus("Spawn or select a NekoAnimator entity to frame.");
        return;
    }
    FocusNekoRigInSceneView(*world, entity, preset);
    static constexpr const char* kNames[] = {"Front", "Side", "Back", "Top", "Fit"};
    SetStatus(std::string("Framed rig: ") + kNames[static_cast<std::size_t>(preset)] + " view.");
}

void NekoAnimatorPanel::ToggleDisplayFlag(std::uint8_t flag, const char* label)
{
    bool nowOn = false;
    ApplyParamEdit(std::string("Toggle ") + label, [flag, &nowOn](Comp& c) {
        c.DisplayFlags ^= flag;
        nowOn = (c.DisplayFlags & flag) != 0u;
    }, true);
    RefreshDisplayButtons();
    SetStatus(std::string(label) + (nowOn ? " shown." : " hidden."));
}

void NekoAnimatorPanel::RefreshDisplayButtons()
{
    const std::uint8_t flags = ReadEffectiveComponent().DisplayFlags;
    auto sync = [this, flags](StringId id, std::uint8_t bit) {
        if (auto* btn = FindById<Button>(id).Get())
        {
            if ((flags & bit) != 0u) btn->AddClass("neko-btn-active");
            else btn->RemoveClass("neko-btn-active");
        }
    };
    sync("NekoDispBonesButton"_sid, Components::kNekoDisplayBones);
    sync("NekoDispBodyButton"_sid, Components::kNekoDisplayBody);
    sync("NekoDispGhostsButton"_sid, Components::kNekoDisplayGhosts);
    sync("NekoDispTrailButton"_sid, Components::kNekoDisplayTrail);
    sync("NekoDispSkeletonButton"_sid, Components::kNekoDisplaySkeleton);
}

void NekoAnimatorPanel::RebuildControls()
{
    auto* hostEl = FindById<UIElement>("NekoControlsHost"_sid).Get();
    if (!hostEl)
        return;
    InspectorDrag::FinalizeAndClearLabelDragState();
    hostEl->RemoveAllChildren();

    NekoSectionHost sectionHost;
    sectionHost.SectionKeyPrefix = "NekoAnimatorPanel";
    sectionHost.ResolveWorld = []() { return EngineCore::GetInstance().EnsurePrimaryWorld(); };
    sectionHost.ResolveEntity = [this](ECS::World* world) { return ResolveTargetEntity(world); };
    sectionHost.ReadComponent = [this]() { return ReadEffectiveComponent(); };
    sectionHost.ApplyEdit = [this](const std::string& label, const std::function<void(Comp&)>& mutate, bool commit) {
        ApplyParamEdit(label, mutate, commit);
    };
    sectionHost.ReportStatus = [this](const std::string& msg) { SetStatus(msg); };
    sectionHost.OnRigReplaced = [this](ECS::EntityHandle newRoot) { m_SpawnedRoot = newRoot; };

    BuildNekoAnimatorSections(hostEl, sectionHost);
}

} // namespace GameEngine::NekoAnimator
