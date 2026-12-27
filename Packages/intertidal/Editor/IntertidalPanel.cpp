#include "IntertidalPanel.h"

#include "IntertidalComponent.h"
#include "IntertidalSystem.h"

#include "Components/Name.h"
#include "Components/Transform.h"
#include "Core/Engine.h"
#include "ECS/ECSTemplates.h"
#include "Editor/Registries/EditorSceneCommands.h"
#include "Inspectors/InspectorDragHelpers.h"
#include "Inspectors/InspectorUIHelpers.h"
#include "Logger/Logger.h"
#include "Rendering/Core/RenderGraph/RGFrame.h"
#include "UI/Controls/Button.h"
#include "UI/Controls/Dropdown.h"
#include "UI/Controls/Foldout.h"
#include "UI/Controls/Label.h"
#include "UI/Controls/ScrollView.h"
#include "UI/Controls/Toggle.h"
#include "UI/UIEvents.h"
#include "UI/UIManager.h"
#include "UI/UITextureSpace.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <memory>
#include <mutex>
#include <string>
#include <vector>

namespace GameEngine::IntertidalEditor
{
namespace
{

std::mutex g_PanelsMutex;
std::vector<IntertidalPanel*> g_ActivePanels;

void RegisterActivePanel(IntertidalPanel* panel)
{
    std::lock_guard<std::mutex> lock(g_PanelsMutex);
    if (std::find(g_ActivePanels.begin(), g_ActivePanels.end(), panel) == g_ActivePanels.end())
        g_ActivePanels.push_back(panel);
}

void UnregisterActivePanel(IntertidalPanel* panel)
{
    std::lock_guard<std::mutex> lock(g_PanelsMutex);
    g_ActivePanels.erase(std::remove(g_ActivePanels.begin(), g_ActivePanels.end(), panel),
                         g_ActivePanels.end());
}

void MountScrollContent(ScrollView* scroll, UIElement* content)
{
    if (!scroll)
        return;
    scroll->AddClass("inspector-scrollview");
    if (auto* hbar = scroll->GetHorizontalScrollbar())
        hbar->AddClass("inspector-scroll-horizontal-bar");
    if (content && content->GetParent() == scroll)
    {
        if (auto owned = scroll->TakeChild(content))
            scroll->AddContent(std::move(owned));
    }
}

Foldout* AddSection(UIElement* parent, const std::string& title, bool expandedByDefault)
{
    if (!parent)
        return nullptr;
    auto section = std::make_unique<Foldout>();
    Foldout* raw = section.get();
    raw->SetTitle(title);
    raw->AddClass("rp-foldout");
    raw->AddClass("inspector-component-section");
    if (UIElement* titleEl = InspectorDrag::FindChildByClass(raw->GetHeader(), "foldout-title"))
        titleEl->AddClass("inspector-component-section-title");
    raw->SetExpanded(expandedByDefault);
    parent->AddChild(std::move(section));
    return raw;
}

void AddPanelSlider(UIElement* parent, const std::string& label, float initial,
                    float minValue, float maxValue, float defaultValue,
                    std::function<void(float)> onChange, const char* unit = nullptr)
{
    const auto row = InspectorDrag::AddFloatSliderRow(
        parent, label, initial, minValue, maxValue,
        onChange, onChange, nullptr, unit);
    InspectorDrag::SetupLabelDragSlider(row.Label, row.Slider, nullptr, nullptr, defaultValue);
}

void AddPanelToggle(UIElement* parent, const std::string& label, bool initial,
                    std::function<void(bool)> onChange)
{
    UIElement* row = InspectorUI::AddRow(parent);
    InspectorUI::AddLabel(row, label);
    UIElement* cell = InspectorUI::AddFieldContainer(row);
    auto toggle = std::make_unique<Toggle>();
    toggle->SetValueWithoutNotify(initial);
    toggle->SetOnValueChanged(std::move(onChange));
    cell->AddChild(std::move(toggle));
}

void AddPanelDropdown(UIElement* parent, const std::string& label,
                      const std::vector<std::string>& items, int selected,
                      std::function<void(int)> onChange)
{
    UIElement* row = InspectorUI::AddRow(parent);
    InspectorUI::AddLabel(row, label);
    UIElement* cell = InspectorUI::AddFieldContainer(row);
    auto dd = std::make_unique<Dropdown>();
    dd->SetOptionsFromLabels(items, selected);
    dd->SetOnValueChanged([cb = std::move(onChange), items](const std::string& val) {
        if (!cb)
            return;
        for (std::size_t i = 0; i < items.size(); ++i)
        {
            if (items[i] == val)
            {
                cb(static_cast<int>(i));
                break;
            }
        }
    });
    cell->AddChild(std::move(dd));
}

std::string FormatStatusText(const Intertidal::IntertidalSession& session)
{
    char buf[160];
    std::snprintf(buf, sizeof(buf), "%s · %s · t=%.2fs · step %u%s",
                  Intertidal::SolverName(session.Solver()),
                  Intertidal::GetQualitySpec(session.Quality()).Name,
                  session.SimTime(),
                  session.StepCount(),
                  session.IsPaused() ? " · PAUSED" : "");
    return std::string(buf);
}

} // namespace

IntertidalPanel::IntertidalPanel()
    : AssetBoundDockPanel("Intertidal Water", kAssetSourceAlias, kLayoutAssetPath, kStyleAssetPath)
    , m_Alive(std::make_shared<bool>(true))
{
    m_LastTickTime = std::chrono::steady_clock::now();
    RegisterActivePanel(this);
}

IntertidalPanel::~IntertidalPanel()
{
    *m_Alive = false;
    UnregisterActivePanel(this);
    m_Session.Shutdown();
}

void IntertidalPanel::TickActivePanels(std::uint64_t /*windowId*/, UIManager* ui,
                                       Rendering::RenderGraph::RGFrame& frame)
{
    std::vector<IntertidalPanel*> snapshot;
    {
        std::lock_guard<std::mutex> lock(g_PanelsMutex);
        snapshot = g_ActivePanels;
    }
    for (IntertidalPanel* panel : snapshot)
    {
        if (panel && panel->GetOwnerManager() == ui)
            panel->RenderTick(ui, frame);
    }
}

void IntertidalPanel::NotifyEditorShutdown()
{
    std::vector<IntertidalPanel*> snapshot;
    {
        std::lock_guard<std::mutex> lock(g_PanelsMutex);
        snapshot = g_ActivePanels;
    }
    for (IntertidalPanel* panel : snapshot)
    {
        if (panel)
            panel->m_Session.Shutdown();
    }
}

void IntertidalPanel::OnLayoutBound()
{
    m_Viewport = FindById("IntertidalViewport"_sid);
    m_StatusLabel = dynamic_cast<Label*>(FindById("IntertidalStatus"_sid));
    MountScrollContent(dynamic_cast<ScrollView*>(FindById("IntertidalScroll"_sid)),
                       FindById("IntertidalFields"_sid));

    if (m_Viewport)
        BindViewportEvents(*m_Viewport);

    auto wireButton = [&](StringId id, std::function<void()> fn) {
        if (auto* btn = dynamic_cast<Button*>(FindById(id)))
            btn->SetOnClick([cb = std::move(fn)](UIEvent&) { cb(); });
    };

    wireButton("IntertidalPlayPauseButton"_sid, [this] {
        m_Paused = !m_Paused;
        m_Session.SetPaused(m_Paused);
        if (auto* btn = dynamic_cast<Button*>(FindById("IntertidalPlayPauseButton"_sid)))
            btn->SetText(m_Paused ? "Play" : "Pause");
        UpdateStatusLabel();
    });
    wireButton("IntertidalStepButton"_sid, [this] {
        m_Paused = true;
        m_Session.SetPaused(true);
        m_Session.StepOnce();
        if (auto* btn = dynamic_cast<Button*>(FindById("IntertidalPlayPauseButton"_sid)))
            btn->SetText("Play");
        UpdateStatusLabel();
    });
    wireButton("IntertidalRestartButton"_sid, [this] {
        m_Session.Restart(true);
        UpdateStatusLabel();
    });
    wireButton("IntertidalCameraButton"_sid, [this] {
        m_Session.Camera().Home();
    });
    wireButton("IntertidalSpawnButton"_sid, [this] { SpawnEntityInScene(); });
    wireButton("IntertidalResetSettingsButton"_sid, [this] { ApplyImmediateReset(); });

    RebuildControls();
    UpdateStatusLabel();
}

void IntertidalPanel::OnLayoutReconciled()
{
    OnLayoutBound();
}

void IntertidalPanel::BindViewportEvents(UIElement& viewport)
{
    viewport.RegisterEventHandler(kEventMouseDown, [this, &viewport](UIEvent& e) {
        const float w = std::max(1.0f, viewport.GetLayoutWidth());
        const float h = std::max(1.0f, viewport.GetLayoutHeight());
        const auto now = std::chrono::steady_clock::now();

        // Double-click left button resets camera to home framing.
        if (e.Button == 0 && m_LastClickTime.time_since_epoch().count() != 0)
        {
            const float sinceMs = std::chrono::duration<float, std::milli>(now - m_LastClickTime).count();
            if (sinceMs < 320.0f)
            {
                m_Session.Camera().Home();
                m_LastClickTime = {};
                m_Dragging = false;
                return;
            }
        }
        if (e.Button == 0)
            m_LastClickTime = now;

        // Grab slanted comparison divider when within 18 px in non-Beauty views.
        m_DraggingSplit = false;
        if (e.Button == 0 && m_ViewMode != Intertidal::IntertidalViewMode::Beauty)
        {
            const float aspect = w / h;
            const float most = 2.0f * aspect * std::min(m_Split, 1.0f - m_Split);
            const float lean = 0.30573068f * std::sin(6.28318530717958647692f * m_Split);
            const float slope = std::clamp(lean, -most, most);
            const float lineX = m_Split * w + (0.5f * h - e.Y) * slope;
            if (std::abs(e.X - lineX) <= 18.0f)
                m_DraggingSplit = true;
        }

        m_Dragging = true;
        m_Stirring = !m_DraggingSplit && (e.Button == 1 || e.Button == 2 || (e.Mods & 1) != 0);
        m_LastPointerX = e.X;
        m_LastPointerY = e.Y;
        m_HasLastStir = false;
    });

    viewport.RegisterEventHandler(kEventMouseMove, [this, &viewport](UIEvent& e) {
        if (!m_Dragging)
            return;
        const float dx = e.X - m_LastPointerX;
        const float dy = e.Y - m_LastPointerY;
        m_LastPointerX = e.X;
        m_LastPointerY = e.Y;

        if (m_DraggingSplit)
        {
            const float w = std::max(1.0f, viewport.GetLayoutWidth());
            const float h = std::max(1.0f, viewport.GetLayoutHeight());
            const float aspect = w / h;
            const float most = 2.0f * aspect * std::min(m_Split, 1.0f - m_Split);
            const float lean = 0.30573068f * std::sin(6.28318530717958647692f * m_Split);
            const float slope = std::clamp(lean, -most, most);
            m_Split = std::clamp((e.X - (0.5f * h - e.Y) * slope) / w, 0.0f, 1.0f);
            m_Session.SetSplit(m_Split);
            return;
        }

        if (m_Stirring)
        {
            const float w = std::max(1.0f, viewport.GetLayoutWidth());
            const float h = std::max(1.0f, viewport.GetLayoutHeight());
            const float ndcX = (e.X / w) * 2.0f - 1.0f;
            const float ndcY = 1.0f - (e.Y / h) * 2.0f;
            if (const auto hit = m_Session.Camera().Hit(ndcX, ndcY, w / h, Intertidal::kSeaLevelMeters))
            {
                const auto now = std::chrono::steady_clock::now();
                if (m_HasLastStir)
                {
                    const float dt = std::chrono::duration<float>(now - m_LastStirTime).count();
                    if (dt > 1e-4f)
                    {
                        const float perSecond = 1.0f / dt / std::max(m_PlaybackSpeed * Intertidal::kFilmSpeed, 0.25f);
                        const float vx = (hit->x - m_LastStirPoint.x) * perSecond;
                        const float vy = (hit->y - m_LastStirPoint.y) * perSecond;
                        const float mag = std::hypot(vx, vy);
                        const float limit = std::min(1.0f, 1.5f / std::max(mag, 1e-6f));
                        m_Session.SetStir(
                            {hit->x, hit->y, Intertidal::kSeaLevelMeters - 0.01f},
                            {vx * limit, vy * limit, 0.2f * std::min(mag, 1.5f)},
                            0.5f);
                    }
                }
                m_LastStirPoint = *hit;
                m_LastStirTime = now;
                m_HasLastStir = true;
            }
        }
        else
        {
            m_Session.Camera().Orbit(dx, dy);
        }
    });

    auto endDrag = [this](UIEvent&) {
        m_Dragging = false;
        m_Stirring = false;
        m_DraggingSplit = false;
        m_HasLastStir = false;
        m_Session.SetStir({}, {}, 0.0f);
    };
    viewport.RegisterEventHandler(kEventMouseUp, endDrag);
    viewport.RegisterEventHandler(kEventMouseCancel, endDrag);
    viewport.RegisterEventHandler(kEventScroll, [this](UIEvent& e) {
        m_Session.Camera().Zoom(std::exp(-e.ScrollY * 0.08f));
    });
}

void IntertidalPanel::EnsureSessionInitialized()
{
    if (m_InitAttempted)
        return;
    m_InitAttempted = true;

    std::string err;
    if (!m_Session.Initialize(m_Quality, m_Solver, {}, &err))
    {
        m_InitError = err.empty() ? "Intertidal GPU init failed." : err;
        Logger::Log::Warning("[IntertidalPanel] {}", m_InitError);
        UpdateStatusLabel();
        return;
    }

    m_Session.SetSettings(m_Settings);
    m_Session.SetViewMode(m_ViewMode);
    m_Session.SetSplit(m_Split);
    m_Session.SetPlaybackSpeed(m_PlaybackSpeed);
    m_Session.SetResolutionScale(m_ResolutionScale);
    m_Session.SetDayCycle(m_DayCycle);
    m_Session.SetPaused(m_Paused);
    m_Session.Warmup(Intertidal::kWarmupSeconds);
    UpdateStatusLabel();
}

void IntertidalPanel::RenderTick(UIManager* ui, Rendering::RenderGraph::RGFrame& frame)
{
    if (!ui || !m_Viewport)
        return;

    const float layoutW = m_Viewport->GetLayoutWidth();
    const float layoutH = m_Viewport->GetLayoutHeight();
    if (layoutW < 32.0f || layoutH < 32.0f)
        return;

    EnsureSessionInitialized();
    if (!m_Session.IsReady())
        return;

    const auto now = std::chrono::steady_clock::now();
    const float dt = std::clamp(std::chrono::duration<float>(now - m_LastTickTime).count(), 0.001f, 0.05f);
    m_LastTickTime = now;

    const float scale = ui->GetContentScale();
    const auto vpW = std::clamp(static_cast<std::uint32_t>(std::lround(layoutW * scale)), 128u, 1920u);
    const auto vpH = std::clamp(static_cast<std::uint32_t>(std::lround(layoutH * scale)), 128u, 1080u);

    m_Session.Tick(dt, vpW, vpH);
    m_Session.EnqueueFrameReadback();

    std::vector<std::uint8_t> newPixels;
    std::uint32_t newW = 0u;
    std::uint32_t newH = 0u;
    if (m_Session.TryConsumeFrameReadback(newPixels, newW, newH) && newW > 0u && newH > 0u)
    {
        std::lock_guard<std::mutex> lock(m_PixelMutex);
        m_Pixels = std::move(newPixels);
        m_PixelWidth = newW;
        m_PixelHeight = newH;
        ++m_FrameRevision;
    }

    std::uint32_t texW = 0u;
    std::uint32_t texH = 0u;
    const std::uint8_t* ptr = nullptr;
    {
        std::lock_guard<std::mutex> lock(m_PixelMutex);
        texW = m_PixelWidth;
        texH = m_PixelHeight;
        ptr = m_Pixels.empty() ? nullptr : m_Pixels.data();
    }
    if (!ptr || texW == 0u || texH == 0u)
        return;

    Rendering::TextureDesc desc{};
    desc.width = texW;
    desc.height = texH;
    desc.depth = 1u;
    desc.mipLevels = 1u;
    desc.arrayLayers = 1u;
    desc.sampleCount = 1u;
    desc.format = static_cast<std::uint32_t>(Rendering::TextureFormat::RGBA8_UNORM);
    desc.usage = static_cast<std::uint32_t>(Rendering::TextureUsage::TransferDst |
                                            Rendering::TextureUsage::ShaderResource);
    desc.debugName = "Intertidal.StudioViewport";

    const Rendering::RenderGraph::RGTexture rgTex =
        frame.ImportPersistentTexture("Intertidal.StudioViewport", desc);
    if (!rgTex.IsValid())
        return;

    {
        std::lock_guard<std::mutex> lock(m_PixelMutex);
        if (!Intertidal::UploadRgba8ToRGTexture(frame, "Intertidal.StudioUpload", rgTex,
                                                m_Pixels.data(), m_PixelWidth, m_PixelHeight))
        {
            return;
        }
    }
    frame.MarkPersistentTextureInitialized(rgTex);

    ui->SetExternalTextureRG(kViewportTextureName, texW, texH,
                             UI::UITextureSpace::SdrFinalized(), Rendering::TextureFormat::RGBA8_UNORM);
    ui->PublishExternalTextureRG(kViewportTextureName, frame, rgTex);
    UpdateStatusLabel();
}

void IntertidalPanel::UpdateStatusLabel()
{
    if (!m_StatusLabel)
        return;
    if (!m_InitError.empty())
        m_StatusLabel->SetText("Error: " + m_InitError);
    else if (!m_Session.IsReady())
        m_StatusLabel->SetText("Initializing Intertidal WebGPU simulation...");
    else
        m_StatusLabel->SetText(FormatStatusText(m_Session));
}

void IntertidalPanel::SpawnEntityInScene()
{
    ECS::World* world = EngineCore::GetInstance().EnsurePrimaryWorld();
    if (!world)
        return;
    ECS::EntityHandle entity = world->CreateEntity();
    world->AddComponentImmediate(entity, Components::Name{"Intertidal Water"});
    Components::Transform xf{};
    xf.Position = {0.0f, 0.0f, 0.0f};
    xf.SetScale(5.0f, 5.0f, 5.0f);
    world->AddComponentImmediate(entity, xf);

    Components::IntertidalWater comp{};
    comp.Solver = m_Solver;
    comp.Quality = m_Quality;
    comp.ViewMode = m_ViewMode;
    comp.SplitRatio = m_Split;
    comp.PlaybackSpeed = m_PlaybackSpeed;
    comp.ResolutionScale = m_ResolutionScale;
    comp.Paused = m_Paused;
    comp.DayCycle = m_DayCycle;
    comp.ApplySettings(m_Settings);
    world->AddComponentImmediate(entity, comp);

    Editor::EditorSceneCommands::Get().NotifyWorldStructureChanged(world);
    Editor::EditorSceneCommands::Get().SelectEntity(entity);
}

void IntertidalPanel::ApplyImmediateReset()
{
    m_Settings = Intertidal::IntertidalSettings{};
    m_Split = 0.36f;
    m_PlaybackSpeed = 1.0f;
    m_ResolutionScale = 0.0f;
    m_DayCycle = false;
    m_Session.SetSettings(m_Settings);
    m_Session.SetSplit(m_Split);
    m_Session.SetPlaybackSpeed(m_PlaybackSpeed);
    m_Session.SetResolutionScale(m_ResolutionScale);
    m_Session.SetDayCycle(m_DayCycle);
    RebuildControls();
}

void IntertidalPanel::RebuildControls()
{
    UIElement* fields = FindById("IntertidalFields"_sid);
    if (!fields)
        return;
    fields->RemoveAllChildren();

    const Intertidal::IntertidalSettings d{};

    if (Foldout* general = AddSection(fields, "View & Solver", true))
    {
        UIElement* body = general->GetContentContainer();
        AddPanelDropdown(body, "View", {"Beauty", "Clay", "Particles", "Wetness", "Mesh"},
                         static_cast<int>(m_ViewMode), [this](int idx) {
                             m_ViewMode = static_cast<Intertidal::IntertidalViewMode>(idx);
                             m_Session.SetViewMode(m_ViewMode);
                         });
        AddPanelSlider(body, "Split", m_Split, 0.0f, 1.0f, 0.36f, [this](float v) {
            m_Split = v;
            m_Session.SetSplit(v);
        });
        AddPanelDropdown(body, "Solver", {"Adaptive", "PIC / APIC", "SPH"},
                         static_cast<int>(m_Solver), [this](int idx) {
                             m_Solver = static_cast<Intertidal::IntertidalSolver>(idx);
                             std::string err;
                             if (!m_Session.SetSolver(m_Solver, &err))
                                 m_InitError = err;
                             UpdateStatusLabel();
                         });
        AddPanelDropdown(body, "Detail", {"Lite", "Low", "Medium", "High", "Ultra"},
                         static_cast<int>(m_Quality), [this](int idx) {
                             m_Quality = static_cast<Intertidal::IntertidalQuality>(idx);
                             std::string err;
                             if (!m_Session.SetQuality(m_Quality, &err))
                                 m_InitError = err;
                             UpdateStatusLabel();
                         });
        AddPanelSlider(body, "Speed", m_PlaybackSpeed, 0.25f, 2.0f, 1.0f, [this](float v) {
            m_PlaybackSpeed = v;
            m_Session.SetPlaybackSpeed(v);
        }, "x");
        AddPanelDropdown(body, "Resolution", {"Auto", "50%", "75%", "100%"}, 0, [this](int idx) {
            static constexpr float kScales[4]{0.0f, 0.5f, 0.75f, 1.0f};
            m_ResolutionScale = kScales[std::clamp(idx, 0, 3)];
            m_Session.SetResolutionScale(m_ResolutionScale);
        });
        AddPanelToggle(body, "Day Cycle", m_DayCycle, [this](bool v) {
            m_DayCycle = v;
            m_Session.SetDayCycle(v);
        });
    }

    auto sync = [this]() { m_Session.SetSettings(m_Settings); };

    if (Foldout* water = AddSection(fields, "Water", true))
    {
        UIElement* body = water->GetContentContainer();
        AddPanelSlider(body, "Color R", m_Settings.WaterColor.x, 0.0f, 1.0f, d.WaterColor.x,
                       [this, sync](float v) { m_Settings.WaterColor.x = v; sync(); });
        AddPanelSlider(body, "Color G", m_Settings.WaterColor.y, 0.0f, 1.0f, d.WaterColor.y,
                       [this, sync](float v) { m_Settings.WaterColor.y = v; sync(); });
        AddPanelSlider(body, "Color B", m_Settings.WaterColor.z, 0.0f, 1.0f, d.WaterColor.z,
                       [this, sync](float v) { m_Settings.WaterColor.z = v; sync(); });
        AddPanelSlider(body, "Clarity", m_Settings.WaterClarity, 0.2f, 3.0f, d.WaterClarity,
                       [this, sync](float v) { m_Settings.WaterClarity = v; sync(); });
        AddPanelSlider(body, "Ripples", m_Settings.WaterRipples, 0.0f, 2.0f, d.WaterRipples,
                       [this, sync](float v) { m_Settings.WaterRipples = v; sync(); });
        AddPanelSlider(body, "Reflections", m_Settings.WaterReflections, 0.0f, 2.0f, d.WaterReflections,
                       [this, sync](float v) { m_Settings.WaterReflections = v; sync(); });
    }

    if (Foldout* light = AddSection(fields, "Light", false))
    {
        UIElement* body = light->GetContentContainer();
        AddPanelSlider(body, "Direction", m_Settings.LightDirectionDeg, -180.0f, 180.0f, d.LightDirectionDeg,
                       [this, sync](float v) { m_Settings.LightDirectionDeg = v; sync(); }, "deg");
        AddPanelSlider(body, "Height", m_Settings.LightHeightDeg, 0.0f, 89.0f, d.LightHeightDeg,
                       [this, sync](float v) { m_Settings.LightHeightDeg = v; sync(); }, "deg");
        AddPanelSlider(body, "Sun", m_Settings.LightSun, 0.0f, 2.5f, d.LightSun,
                       [this, sync](float v) { m_Settings.LightSun = v; sync(); });
        AddPanelSlider(body, "Sky", m_Settings.LightSky, 0.0f, 2.5f, d.LightSky,
                       [this, sync](float v) { m_Settings.LightSky = v; sync(); });
    }

    if (Foldout* motion = AddSection(fields, "Motion", false))
    {
        UIElement* body = motion->GetContentContainer();
        AddPanelSlider(body, "Waves", m_Settings.MotionWaves, 0.0f, 2.0f, d.MotionWaves,
                       [this, sync](float v) { m_Settings.MotionWaves = v; sync(); });
        AddPanelSlider(body, "PIC to APIC", m_Settings.MotionApic, 0.0f, 1.0f, d.MotionApic,
                       [this, sync](float v) { m_Settings.MotionApic = v; sync(); });
        AddPanelSlider(body, "Stiffness (SPH)", m_Settings.MotionStiffness, 1.0f, 12.0f, d.MotionStiffness,
                       [this, sync](float v) { m_Settings.MotionStiffness = v; sync(); });
        AddPanelSlider(body, "Viscosity (SPH)", m_Settings.MotionViscosity, 0.0f, 10.0f, d.MotionViscosity,
                       [this, sync](float v) { m_Settings.MotionViscosity = v; sync(); });
    }

    if (Foldout* emission = AddSection(fields, "Emission", false))
    {
        UIElement* body = emission->GetContentContainer();
        AddPanelSlider(body, "Amount", m_Settings.EmissionAmount, 0.0f, 2.5f, d.EmissionAmount,
                       [this, sync](float v) { m_Settings.EmissionAmount = v; sync(); });
        AddPanelSlider(body, "Open Sea", m_Settings.EmissionOpenSea, 0.0f, 2.5f, d.EmissionOpenSea,
                       [this, sync](float v) { m_Settings.EmissionOpenSea = v; sync(); });
        AddPanelSlider(body, "Shear", m_Settings.EmissionShear, 0.0f, 2.5f, d.EmissionShear,
                       [this, sync](float v) { m_Settings.EmissionShear = v; sync(); });
        AddPanelSlider(body, "Speed", m_Settings.EmissionSpeed, 0.0f, 2.5f, d.EmissionSpeed,
                       [this, sync](float v) { m_Settings.EmissionSpeed = v; sync(); });
    }

    if (Foldout* foam = AddSection(fields, "Foam", false))
    {
        UIElement* body = foam->GetContentContainer();
        AddPanelSlider(body, "Color R", m_Settings.FoamColor.x, 0.0f, 1.0f, d.FoamColor.x,
                       [this, sync](float v) { m_Settings.FoamColor.x = v; sync(); });
        AddPanelSlider(body, "Color G", m_Settings.FoamColor.y, 0.0f, 1.0f, d.FoamColor.y,
                       [this, sync](float v) { m_Settings.FoamColor.y = v; sync(); });
        AddPanelSlider(body, "Color B", m_Settings.FoamColor.z, 0.0f, 1.0f, d.FoamColor.z,
                       [this, sync](float v) { m_Settings.FoamColor.z = v; sync(); });
        AddPanelSlider(body, "Coverage", m_Settings.FoamCoverage, 0.0f, 2.5f, d.FoamCoverage,
                       [this, sync](float v) { m_Settings.FoamCoverage = v; sync(); });
        AddPanelSlider(body, "Size", m_Settings.FoamSize, 0.2f, 2.5f, d.FoamSize,
                       [this, sync](float v) { m_Settings.FoamSize = v; sync(); });
        AddPanelSlider(body, "Bubbles", m_Settings.FoamBubbles, 0.0f, 2.5f, d.FoamBubbles,
                       [this, sync](float v) { m_Settings.FoamBubbles = v; sync(); });
        AddPanelSlider(body, "Cohesion", m_Settings.FoamCohesion, 0.0f, 3.0f, d.FoamCohesion,
                       [this, sync](float v) { m_Settings.FoamCohesion = v; sync(); });
        AddPanelSlider(body, "Lifetime", m_Settings.FoamLifetime, 0.1f, 3.0f, d.FoamLifetime,
                       [this, sync](float v) { m_Settings.FoamLifetime = v; sync(); });
        AddPanelSlider(body, "Spread", m_Settings.FoamSpread, 0.0f, 3.0f, d.FoamSpread,
                       [this, sync](float v) { m_Settings.FoamSpread = v; sync(); });
    }

    if (Foldout* bubbles = AddSection(fields, "Bubbles", false))
    {
        UIElement* body = bubbles->GetContentContainer();
        AddPanelSlider(body, "Brightness", m_Settings.BubblesBrightness, 0.0f, 2.5f, d.BubblesBrightness,
                       [this, sync](float v) { m_Settings.BubblesBrightness = v; sync(); });
        AddPanelSlider(body, "Rise", m_Settings.BubblesRise, 0.0f, 3.0f, d.BubblesRise,
                       [this, sync](float v) { m_Settings.BubblesRise = v; sync(); });
        AddPanelSlider(body, "Lifetime", m_Settings.BubblesLifetime, 0.1f, 3.0f, d.BubblesLifetime,
                       [this, sync](float v) { m_Settings.BubblesLifetime = v; sync(); });
    }

    if (Foldout* spray = AddSection(fields, "Spray", false))
    {
        UIElement* body = spray->GetContentContainer();
        AddPanelSlider(body, "Amount", m_Settings.SprayAmount, 0.0f, 2.5f, d.SprayAmount,
                       [this, sync](float v) { m_Settings.SprayAmount = v; sync(); });
        AddPanelSlider(body, "Size", m_Settings.SpraySize, 0.2f, 2.5f, d.SpraySize,
                       [this, sync](float v) { m_Settings.SpraySize = v; sync(); });
        AddPanelSlider(body, "Drag", m_Settings.SprayDrag, 0.0f, 3.0f, d.SprayDrag,
                       [this, sync](float v) { m_Settings.SprayDrag = v; sync(); });
    }
}

void IntertidalPanel::BeginEdit(const std::string& /*label*/) {}
void IntertidalPanel::CommitEdit() {}

} // namespace GameEngine::IntertidalEditor
