#include "Panels/VfxGraph/VfxGraphPreviewHost.h"

#include "Assets/TextureCook.h"
#include "Core/Engine.h"
#include "EditorContext.h"
#include "Engine/Rendering/RenderServices.h"
#include "Engine/Rendering/TextureMipUpload.h"
#include "Mathematics/Angle.h"
#include "Mathematics/Interpolation.h"
#include "Platform/SystemMetrics.h"
#include "UI/ControlLayoutLoader.h"
#include "UI/Controls/Label.h"
#include "UI/Layout/ElementOverrideHelpers.h"
#include "UI/StyleProperties.h"
#include "UI/UIEvents.h"
#include "UI/UIManager.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <string>
#include <string_view>
#include <utility>

namespace GameEngine
{
namespace
{

constexpr uint32_t kPreviewResolution = 256u;
constexpr size_t kMaxPreviewParticles = 512u;
constexpr float kPreviewMarginPx = 24.0f;
constexpr float kPreviewMinSizePx = 160.0f;
constexpr float kPreviewFallbackSizePx = 220.0f;
constexpr float kPreviewCollapsedHeightPx = 48.0f;
constexpr float kPi = 3.14159265f;
constexpr float kTwoPi = 6.28318530f;
constexpr float kUploadIntervalSec = 1.0f / 30.0f;
constexpr const char* kPreviewLayoutPath = "UI/panels/VfxGraph/VfxGraphPreviewHost.uxml";
constexpr std::array<std::string_view, 6> kPreviewRequiredIds = {
    "VfxGraphPreviewTitle",
    "VfxGraphPreviewImage",
    "VfxGraphPreviewMoveTop",
    "VfxGraphPreviewResizeLeft",
    "VfxGraphPreviewResizeRight",
    "VfxGraphPreviewResizeBottom",
};

float ReadFloatParam(const Particles::VfxNode& node, const char* name, float fallback) noexcept
{
    if (const Particles::VfxValue* value = node.Parameters.Find(name))
    {
        if (const auto* f = std::get_if<float>(value))
            return std::isfinite(*f) ? *f : fallback;
    }
    return fallback;
}

Mathematics::Vector3 ReadVec3Param(const Particles::VfxNode& node,
                                   const char* name,
                                   const Mathematics::Vector3& fallback) noexcept
{
    if (const Particles::VfxValue* value = node.Parameters.Find(name))
    {
        if (const auto* v = std::get_if<Mathematics::Vector3>(value))
            return (std::isfinite(v->x) && std::isfinite(v->y) && std::isfinite(v->z)) ? *v : fallback;
    }
    return fallback;
}

ColorLinear ReadColorParam(const Particles::VfxNode& node,
                           const char* name,
                           const ColorLinear& fallback) noexcept
{
    if (const Particles::VfxValue* value = node.Parameters.Find(name))
    {
        if (const auto* c = std::get_if<ColorLinear>(value))
            return *c;
    }
    return fallback;
}

Mathematics::Vector3 SafeNormalize(const Mathematics::Vector3& v,
                                   const Mathematics::Vector3& fallback) noexcept
{
    const float lenSq = v.x * v.x + v.y * v.y + v.z * v.z;
    if (lenSq <= 1.0e-8f)
        return fallback;
    const float invLen = 1.0f / std::sqrt(lenSq);
    return {v.x * invLen, v.y * invLen, v.z * invLen};
}

Mathematics::Vector3 Cross3(const Mathematics::Vector3& a, const Mathematics::Vector3& b) noexcept
{
    return {
        a.y * b.z - a.z * b.y,
        a.z * b.x - a.x * b.z,
        a.x * b.y - a.y * b.x,
    };
}

uint8_t LinearToSrgbByte(float linear) noexcept
{
    const float c = Math::Clamp01(linear);
    const float s = c <= 0.0031308f ? c * 12.92f : 1.055f * std::pow(c, 1.0f / 2.4f) - 0.055f;
    return static_cast<uint8_t>(std::clamp(std::lround(s * 255.0f), 0L, 255L));
}

void BlendPixel(std::vector<uint8_t>& rgba,
                uint32_t width,
                uint32_t height,
                int x,
                int y,
                float r,
                float g,
                float b,
                float a) noexcept
{
    if (x < 0 || y < 0 || x >= static_cast<int>(width) || y >= static_cast<int>(height) || a <= 0.001f)
        return;
    const size_t idx = (static_cast<size_t>(y) * width + static_cast<size_t>(x)) * 4u;
    const float alpha = Math::Clamp01(a);
    const float invA = 1.0f - alpha;
    // Slight additive boost for hot particles keeps fire/sparks luminous over the dark studio backdrop.
    const float dstR = static_cast<float>(rgba[idx + 0u]) / 255.0f;
    const float dstG = static_cast<float>(rgba[idx + 1u]) / 255.0f;
    const float dstB = static_cast<float>(rgba[idx + 2u]) / 255.0f;
    const float outR = Math::Clamp01(dstR * invA + r * alpha + r * alpha * 0.28f);
    const float outG = Math::Clamp01(dstG * invA + g * alpha + g * alpha * 0.28f);
    const float outB = Math::Clamp01(dstB * invA + b * alpha + b * alpha * 0.28f);
    rgba[idx + 0u] = static_cast<uint8_t>(std::lround(outR * 255.0f));
    rgba[idx + 1u] = static_cast<uint8_t>(std::lround(outG * 255.0f));
    rgba[idx + 2u] = static_cast<uint8_t>(std::lround(outB * 255.0f));
    rgba[idx + 3u] = 255u;
}

void DrawLine(std::vector<uint8_t>& rgba,
              uint32_t width,
              uint32_t height,
              float x0,
              float y0,
              float x1,
              float y1,
              float r,
              float g,
              float b,
              float a,
              float halfWidth) noexcept
{
    const float dx = x1 - x0;
    const float dy = y1 - y0;
    const float dist = std::sqrt(dx * dx + dy * dy);
    const int steps = std::max(1, static_cast<int>(std::ceil(dist)));
    const int radius = std::max(0, static_cast<int>(std::ceil(halfWidth)));
    for (int i = 0; i <= steps; ++i)
    {
        const float t = static_cast<float>(i) / static_cast<float>(steps);
        const float px = x0 + dx * t;
        const float py = y0 + dy * t;
        const int cx = static_cast<int>(std::lround(px));
        const int cy = static_cast<int>(std::lround(py));
        for (int oy = -radius; oy <= radius; ++oy)
        {
            for (int ox = -radius; ox <= radius; ++ox)
            {
                const float falloff =
                    radius == 0 ? 1.0f : std::max(0.0f, 1.0f - std::sqrt(static_cast<float>(ox * ox + oy * oy)) / (halfWidth + 0.75f));
                BlendPixel(rgba, width, height, cx + ox, cy + oy, r, g, b, a * falloff);
            }
        }
    }
}

struct CameraBasis
{
    Mathematics::Vector3 Eye{};
    Mathematics::Vector3 Right{};
    Mathematics::Vector3 Up{};
    Mathematics::Vector3 Forward{};
    float Focal = 1.65f;
};

CameraBasis MakeOrbitCamera(float yaw, float pitch) noexcept
{
    constexpr float kDist = 6.2f;
    const Mathematics::Vector3 target{0.0f, 1.0f, 0.0f};
    const float cp = std::cos(pitch);
    const float sp = std::sin(pitch);
    const float cy = std::cos(yaw);
    const float sy = std::sin(yaw);

    CameraBasis cam{};
    cam.Eye = {target.x + kDist * cp * sy, target.y + kDist * sp, target.z + kDist * cp * cy};
    cam.Forward = SafeNormalize({target.x - cam.Eye.x, target.y - cam.Eye.y, target.z - cam.Eye.z}, {0.0f, 0.0f, -1.0f});
    cam.Right = SafeNormalize(Cross3(cam.Forward, {0.0f, 1.0f, 0.0f}), {1.0f, 0.0f, 0.0f});
    cam.Up = Cross3(cam.Right, cam.Forward);
    return cam;
}

bool ProjectPoint(const CameraBasis& cam,
                  const Mathematics::Vector3& world,
                  uint32_t width,
                  uint32_t height,
                  float& outX,
                  float& outY,
                  float& outDepth) noexcept
{
    const Mathematics::Vector3 d{world.x - cam.Eye.x, world.y - cam.Eye.y, world.z - cam.Eye.z};
    const float z = Mathematics::Vector3::Dot(d, cam.Forward);
    if (z <= 0.1f)
        return false;
    const float invZ = 1.0f / z;
    const float nx = Mathematics::Vector3::Dot(d, cam.Right) * cam.Focal * invZ;
    const float ny = Mathematics::Vector3::Dot(d, cam.Up) * cam.Focal * invZ;
    const float scale = static_cast<float>(std::min(width, height)) * 0.5f;
    outX = static_cast<float>(width) * 0.5f + nx * scale;
    outY = static_cast<float>(height) * 0.5f - ny * scale;
    outDepth = z;
    return true;
}

} // namespace

VfxGraphPreviewHost::VfxGraphPreviewHost(UIElement& parent)
{
    EnsureUi(parent);
}

VfxGraphPreviewHost::~VfxGraphPreviewHost()
{
    ReleaseTexture();
}

void VfxGraphPreviewHost::SetContext(const EditorContext* ctx)
{
    m_Context = ctx;
}

void VfxGraphPreviewHost::SetPreviewVisible(bool visible)
{
    m_Active = visible;
    UIElement* root = Root();
    if (!root)
        return;
    root->Style().Set(Style::Display, visible ? DisplayMode::Flex : DisplayMode::None);
    if (visible)
    {
        EnsurePreviewBoundsInitialized();
        m_FrameDirty = true;
        if (m_HasGraph)
            UploadFrame();
    }
    root->MarkDirty(UIElement::LayoutDirty | UIElement::VisualDirty);
}

void VfxGraphPreviewHost::EnsureUi(UIElement& parent)
{
    if (Root())
        return;

    UIElement* root = Editor::ControlLayoutLoader::Mount(parent, kPreviewLayoutPath, kPreviewRequiredIds);
    if (!root)
        return;
    m_Root = UIElement::MakeWeakRef(root);
    m_ExternalTextureName = "vfx_graph_preview_" + std::to_string(root->GetInstanceId());

    m_Title = dynamic_cast<Label*>(root->FindById("VfxGraphPreviewTitle"_sid));
    if (m_Title)
        m_Title->SetTooltip("Drag top edge to move. Double-click to collapse. Drag image to orbit, click to pause.");

    m_Image = root->FindById("VfxGraphPreviewImage"_sid);
    if (m_Image)
    {
        m_Image->Style()
            .Set(Style::BackgroundSize, BackgroundSizeValue{BackgroundSizeMode::Contain})
            .Set(Style::BackgroundRepeatProp, BackgroundRepeat::NoRepeat)
            .Set(Style::BackgroundPosition, BackgroundPositionValue::Percent(50.0f, 50.0f));

        m_Image->RegisterEventHandler(kEventMouseDown, [this](UIEvent& e) {
            if (e.Button != 0 || !m_Active || !m_Image)
                return;
            m_IsDragging = true;
            m_DidDrag = false;
            m_LastDragX = e.X;
            m_LastDragY = e.Y;
            e.Capture(m_Image);
            e.Stop();
        });
        m_Image->RegisterEventHandler(kEventMouseMove, [this](UIEvent& e) {
            if (!m_IsDragging || !m_Active)
                return;
            const float dx = e.X - m_LastDragX;
            const float dy = e.Y - m_LastDragY;
            m_LastDragX = e.X;
            m_LastDragY = e.Y;
            if (std::fabs(dx) > 0.5f || std::fabs(dy) > 0.5f)
                m_DidDrag = true;
            m_OrbitYaw = Mathematics::WrapAngle(m_OrbitYaw - dx * 0.01f);
            m_OrbitPitch = std::clamp(m_OrbitPitch + dy * 0.008f, -0.35f, 1.25f);
            m_FrameDirty = true;
            UploadFrame();
            e.Stop();
        });
        m_Image->RegisterEventHandler(kEventMouseUp, [this](UIEvent& e) {
            if (e.Button != 0 || !m_IsDragging)
                return;
            m_IsDragging = false;
            if (!m_DidDrag)
                m_Paused = !m_Paused;
            e.Stop();
        });
    }

    AddMoveHandle("VfxGraphPreviewMoveTop");
    AddResizeZone(ResizeAnchor::Left, "VfxGraphPreviewResizeLeft");
    AddResizeZone(ResizeAnchor::Right, "VfxGraphPreviewResizeRight");
    AddResizeZone(ResizeAnchor::Bottom, "VfxGraphPreviewResizeBottom");
}

void VfxGraphPreviewHost::AddMoveHandle(const char* elementId)
{
    UIElement* root = Root();
    UIElement* handle = root ? root->FindById(HashStringId(elementId)) : nullptr;
    if (!handle)
        return;
    handle->SetTooltip("Drag to move. Double-click to collapse or expand.");
    handle->SetTooltipPlacement(UIElement::TooltipPlacement::Left);
    handle->RegisterEventHandler(kEventMouseEnter, [this](UIEvent&) { SetMoveHint(true); });
    handle->RegisterEventHandler(kEventMouseLeave, [this](UIEvent&) { SetMoveHint(m_IsMovingPreview); });
    handle->RegisterEventHandler(kEventMouseDown, [this, handle](UIEvent& e) {
        if (e.Button != 0 || !m_Active)
            return;
        BeginMove(e.X, e.Y);
        SetMoveHint(true);
        e.Capture(handle);
        e.Stop();
    });
    handle->RegisterEventHandler(kEventMouseMove, [this](UIEvent& e) {
        if (!m_IsMovingPreview)
            return;
        UpdateMove(e.X, e.Y);
        e.Stop();
    });
    handle->RegisterEventHandler(kEventMouseUp, [this](UIEvent& e) {
        if (e.Button != 0 || !m_IsMovingPreview)
            return;
        m_IsMovingPreview = false;
        SetMoveHint(false);
        if (!m_MoveDidDrag)
        {
            using clock = std::chrono::steady_clock;
            const auto now = clock::now();
            const bool isDoubleClick = (now - m_MoveHandleLastClickTime) < Platform::GetDoubleClickInterval();
            m_MoveHandleLastClickTime = now;
            if (isDoubleClick)
                ToggleCollapsed();
        }
        e.Stop();
    });
}

void VfxGraphPreviewHost::SetMoveHint(bool on)
{
    if (!Root() || !m_Title)
        return;
    if (on)
        m_Title->AddClass("move-hint");
    else
        m_Title->RemoveClass("move-hint");
    m_Title->MarkDirty(UIElement::VisualDirty);
}

void VfxGraphPreviewHost::AddResizeZone(ResizeAnchor anchor, const char* elementId)
{
    UIElement* root = Root();
    UIElement* handle = root ? root->FindById(HashStringId(elementId)) : nullptr;
    if (!handle)
        return;
    handle->RegisterEventHandler(kEventMouseDown, [this, anchor, handle](UIEvent& e) {
        if (e.Button != 0 || !m_Active)
            return;
        BeginResize(anchor, e.X, e.Y);
        e.Capture(handle);
        e.Stop();
    });
    handle->RegisterEventHandler(kEventMouseMove, [this](UIEvent& e) {
        if (!m_IsResizingPreview)
            return;
        UpdateResize(e.X, e.Y);
        e.Stop();
    });
    handle->RegisterEventHandler(kEventMouseUp, [this](UIEvent& e) {
        if (e.Button != 0 || !m_IsResizingPreview)
            return;
        m_IsResizingPreview = false;
        m_ResizeAnchor = ResizeAnchor::None;
        e.Stop();
    });
}

bool VfxGraphPreviewHost::EnsurePreviewBoundsInitialized()
{
    if (m_HasPreviewBounds)
        return true;
    UIElement* root = Root();
    UIElement* bodyEl = root ? root->GetParent() : nullptr;
    if (!bodyEl)
        return false;
    const float bodyW = bodyEl->GetLayoutWidth();
    const float bodyH = bodyEl->GetLayoutHeight();
    if (bodyW <= 1.0f || bodyH <= 1.0f)
        return false;
    const float maxSize = std::max(kPreviewMinSizePx, std::min(bodyW, bodyH) - kPreviewMarginPx * 2.0f);
    const float layoutSize = std::max({root->GetLayoutWidth(), root->GetLayoutHeight(), kPreviewFallbackSizePx});
    const float size = std::clamp(layoutSize, kPreviewMinSizePx, maxSize);
    ApplyPreviewBounds(bodyW - size - kPreviewMarginPx, kPreviewMarginPx, size, size);
    return m_HasPreviewBounds;
}

void VfxGraphPreviewHost::ApplyPreviewBounds(float left, float top, float width, float height)
{
    UIElement* root = Root();
    UIElement* bodyEl = root ? root->GetParent() : nullptr;
    if (!bodyEl)
        return;
    const float bodyW = bodyEl->GetLayoutWidth();
    const float bodyH = bodyEl->GetLayoutHeight();
    if (bodyW <= 1.0f || bodyH <= 1.0f)
        return;

    const float maxSize = std::max(kPreviewMinSizePx, std::min(bodyW, bodyH) - kPreviewMarginPx * 2.0f);
    const float requestedSize = std::max(width, height);
    m_PreferredPreviewLeft = left;
    m_PreferredPreviewTop = top;
    m_PreferredPreviewSize = std::max(requestedSize, kPreviewMinSizePx);

    const float size = std::clamp(requestedSize, kPreviewMinSizePx, maxSize);
    left = std::clamp(left, kPreviewMarginPx, std::max(kPreviewMarginPx, bodyW - size - kPreviewMarginPx));
    top = std::clamp(top, kPreviewMarginPx, std::max(kPreviewMarginPx, bodyH - size - kPreviewMarginPx));
    const float roundedLeft = std::round(left);
    const float roundedTop = std::round(top);
    const float roundedSize = std::round(size);

    root->Style()
        .Set(Style::Position, PositionType::Absolute)
        .Set(Style::PositionLeft, StyleLength::Px(roundedLeft))
        .Set(Style::PositionTop, StyleLength::Px(roundedTop))
        .Set(Style::PositionRight, StyleLength::Auto())
        .Set(Style::PositionBottom, StyleLength::Auto())
        .Set(Style::Width, StyleLength::Px(roundedSize))
        .Set(Style::Height, StyleLength::Px(m_Collapsed ? kPreviewCollapsedHeightPx : roundedSize))
        .Set(Style::ZIndex, 10);

    m_HasPreviewBounds = true;
    m_PreviewLeft = roundedLeft;
    m_PreviewTop = roundedTop;
    m_PreviewSize = roundedSize;
    m_LastParentWidth = bodyW;
    m_LastParentHeight = bodyH;

    root->MarkDirty(UIElement::LayoutDirty | UIElement::VisualDirty);
    root->RequestRelayout();
}

void VfxGraphPreviewHost::BeginMove(float x, float y)
{
    UIElement* root = Root();
    UIElement* bodyEl = root ? root->GetParent() : nullptr;
    if (!bodyEl)
        return;
    EnsurePreviewBoundsInitialized();
    m_IsMovingPreview = true;
    m_UserPlacedPreview = true;
    m_MoveDidDrag = false;
    m_GestureStartX = x;
    m_GestureStartY = y;
    m_GestureStartLeft = m_HasPreviewBounds ? m_PreviewLeft : root->GetLayoutX() - bodyEl->GetLayoutX();
    m_GestureStartTop = m_HasPreviewBounds ? m_PreviewTop : root->GetLayoutY() - bodyEl->GetLayoutY();
    const float size = m_HasPreviewBounds
                           ? std::max(m_PreviewSize, kPreviewMinSizePx)
                           : std::max({root->GetLayoutWidth(), root->GetLayoutHeight(), kPreviewFallbackSizePx});
    m_GestureStartWidth = size;
    m_GestureStartHeight = size;
}

void VfxGraphPreviewHost::UpdateMove(float x, float y)
{
    if (!m_IsMovingPreview)
        return;
    constexpr float kDragThresholdPx = 3.0f;
    const float dx = x - m_GestureStartX;
    const float dy = y - m_GestureStartY;
    if (dx * dx + dy * dy > kDragThresholdPx * kDragThresholdPx)
        m_MoveDidDrag = true;
    ApplyPreviewBounds(m_GestureStartLeft + dx, m_GestureStartTop + dy,
                       m_GestureStartWidth, m_GestureStartHeight);
}

void VfxGraphPreviewHost::ToggleCollapsed()
{
    m_Collapsed = !m_Collapsed;
    ApplyCollapsedState();
}

void VfxGraphPreviewHost::ApplyCollapsedState()
{
    UIElement* root = Root();
    if (!root)
        return;
    if (m_Collapsed)
        root->AddClass("node-graph-preview-collapsed");
    else
        root->RemoveClass("node-graph-preview-collapsed");
    EnsurePreviewBoundsInitialized();
    const float size = m_HasPreviewBounds ? std::max(m_PreviewSize, kPreviewMinSizePx) : kPreviewFallbackSizePx;
    ApplyPreviewBounds(m_HasPreviewBounds ? m_PreviewLeft : 0.0f,
                       m_HasPreviewBounds ? m_PreviewTop : 0.0f,
                       size, size);
}

void VfxGraphPreviewHost::BeginResize(ResizeAnchor anchor, float x, float y)
{
    if (m_Collapsed)
        return;
    UIElement* root = Root();
    UIElement* bodyEl = root ? root->GetParent() : nullptr;
    if (!bodyEl)
        return;
    EnsurePreviewBoundsInitialized();
    m_IsMovingPreview = false;
    m_IsDragging = false;
    m_IsResizingPreview = true;
    m_UserPlacedPreview = true;
    m_ResizeAnchor = anchor;
    m_GestureStartX = x;
    m_GestureStartY = y;
    m_GestureStartLeft = m_HasPreviewBounds ? m_PreviewLeft : root->GetLayoutX() - bodyEl->GetLayoutX();
    m_GestureStartTop = m_HasPreviewBounds ? m_PreviewTop : root->GetLayoutY() - bodyEl->GetLayoutY();
    const float size = m_HasPreviewBounds ? std::max(m_PreviewSize, kPreviewMinSizePx) : kPreviewFallbackSizePx;
    m_GestureStartWidth = size;
    m_GestureStartHeight = size;
}

void VfxGraphPreviewHost::UpdateResize(float x, float y)
{
    if (!m_IsResizingPreview || m_Collapsed)
        return;
    const float dx = x - m_GestureStartX;
    const float dy = y - m_GestureStartY;
    float newLeft = m_GestureStartLeft;
    float newSize = m_GestureStartWidth;
    if (m_ResizeAnchor == ResizeAnchor::Left)
    {
        newSize = std::max(kPreviewMinSizePx, m_GestureStartWidth - dx);
        newLeft = m_GestureStartLeft + (m_GestureStartWidth - newSize);
    }
    else if (m_ResizeAnchor == ResizeAnchor::Right)
    {
        newSize = std::max(kPreviewMinSizePx, m_GestureStartWidth + dx);
    }
    else if (m_ResizeAnchor == ResizeAnchor::Bottom)
    {
        newSize = std::max(kPreviewMinSizePx, m_GestureStartHeight + dy);
    }
    ApplyPreviewBounds(newLeft, m_GestureStartTop, newSize, newSize);
}

void VfxGraphPreviewHost::OnParentLayoutReady()
{
    UIElement* root = Root();
    UIElement* bodyEl = root ? root->GetParent() : nullptr;
    if (!bodyEl || !m_Active)
        return;
    const float bodyW = bodyEl->GetLayoutWidth();
    const float bodyH = bodyEl->GetLayoutHeight();
    if (bodyW <= 1.0f || bodyH <= 1.0f)
        return;
    if (!m_HasPreviewBounds)
    {
        EnsurePreviewBoundsInitialized();
        return;
    }
    if (std::fabs(bodyW - m_LastParentWidth) > 0.5f || std::fabs(bodyH - m_LastParentHeight) > 0.5f)
    {
        const float size = std::max(m_PreferredPreviewSize, kPreviewMinSizePx);
        const float left = m_UserPlacedPreview ? m_PreferredPreviewLeft : (bodyW - size - kPreviewMarginPx);
        const float top = m_UserPlacedPreview ? m_PreferredPreviewTop : kPreviewMarginPx;
        ApplyPreviewBounds(left, top, size, size);
    }
}

void VfxGraphPreviewHost::SetGraph(const Particles::VfxGraph& graph, bool compiledOk)
{
    m_HasGraph = !graph.Nodes().empty();
    m_CompiledOk = compiledOk;
    ExtractParams(graph);
    ResetSimulation();
    // Pre-warm slightly so the preview already shows a rich plume immediately on open.
    constexpr float kWarmStep = 1.0f / 60.0f;
    for (int i = 0; i < 60; ++i)
        StepSimulation(kWarmStep);
    m_FrameDirty = true;
    if (m_Active)
        UploadFrame();
}

void VfxGraphPreviewHost::ClearPreview()
{
    m_HasGraph = false;
    m_CompiledOk = false;
    m_Particles.clear();
    ReleaseTexture();
}

void VfxGraphPreviewHost::Update(float dt)
{
    if (!m_Active || !m_HasGraph || m_Collapsed)
        return;
    const float clampedDt = std::clamp(dt, 0.0f, 0.05f);
    if (!m_Paused && clampedDt > 0.0f)
    {
        StepSimulation(clampedDt);
        m_FrameDirty = true;
    }
    m_UploadAccum += clampedDt;
    if (m_FrameDirty && m_UploadAccum >= kUploadIntervalSec)
    {
        m_UploadAccum = 0.0f;
        UploadFrame();
    }
}

void VfxGraphPreviewHost::ExtractParams(const Particles::VfxGraph& graph)
{
    CompiledPreviewParams params{};
    for (const Particles::VfxNode& node : graph.Nodes())
    {
        switch (node.Type)
        {
        case Particles::VfxNodeType::SpawnRate:
            params.HasSpawnRate = true;
            params.SpawnRate = std::clamp(ReadFloatParam(node, "rate", 48.0f), 1.0f, 240.0f);
            break;
        case Particles::VfxNodeType::SpawnBurst:
            params.HasSpawnBurst = true;
            params.BurstCount = std::clamp(ReadFloatParam(node, "count", 32.0f), 0.0f, 256.0f);
            params.BurstDelay = std::max(0.0f, ReadFloatParam(node, "delay", 0.0f));
            break;
        case Particles::VfxNodeType::SpawnPeriodic:
            params.HasSpawnPeriodic = true;
            params.PeriodicCount = std::clamp(ReadFloatParam(node, "count", 16.0f), 0.0f, 128.0f);
            params.PeriodicPeriod = std::max(0.05f, ReadFloatParam(node, "period", 0.5f));
            break;
        case Particles::VfxNodeType::SpawnOnDistance:
            params.HasSpawnOnDistance = true;
            break;
        case Particles::VfxNodeType::InitPositionSphere:
            params.HasSphere = true;
            params.SphereCenter = ReadVec3Param(node, "center", {0.0f, 0.0f, 0.0f});
            params.SphereRadius = std::max(0.0f, ReadFloatParam(node, "radius", 0.5f));
            break;
        case Particles::VfxNodeType::InitPositionBox:
            params.HasBox = true;
            params.BoxCenter = ReadVec3Param(node, "center", {0.0f, 0.0f, 0.0f});
            params.BoxExtents = ReadVec3Param(node, "extents", {0.5f, 0.5f, 0.5f});
            break;
        case Particles::VfxNodeType::InitPositionCone:
            params.HasConePos = true;
            params.ConeOrigin = ReadVec3Param(node, "origin", {0.0f, 0.0f, 0.0f});
            params.ConeRadius = std::max(0.0f, ReadFloatParam(node, "radius", 0.5f));
            params.ConeHeight = std::max(0.0f, ReadFloatParam(node, "height", 1.0f));
            break;
        case Particles::VfxNodeType::InitPositionRing:
            params.HasRing = true;
            params.RingCenter = ReadVec3Param(node, "center", {0.0f, 0.0f, 0.0f});
            params.RingRadius = std::max(0.0f, ReadFloatParam(node, "radius", 1.0f));
            params.RingThickness = std::max(0.0f, ReadFloatParam(node, "thickness", 0.1f));
            break;
        case Particles::VfxNodeType::InitVelocity:
            params.HasInitVelocity = true;
            params.InitVelDir = ReadVec3Param(node, "direction", {0.0f, 1.0f, 0.0f});
            params.InitVelSpeed = ReadFloatParam(node, "speed", 3.0f);
            params.InitVelSpread = ReadFloatParam(node, "spread", 0.25f);
            break;
        case Particles::VfxNodeType::InitVelocityCone:
            params.HasInitVelocityCone = true;
            params.InitVelConeAxis = ReadVec3Param(node, "axis", {0.0f, 1.0f, 0.0f});
            params.InitVelConeAngle = ReadFloatParam(node, "angle", 0.45f);
            params.InitVelConeSpeed = ReadFloatParam(node, "speed", 3.0f);
            break;
        case Particles::VfxNodeType::InitLifetime:
            params.MinLife = std::max(0.1f, ReadFloatParam(node, "minLife", 1.0f));
            params.MaxLife = std::max(params.MinLife, ReadFloatParam(node, "maxLife", 2.5f));
            break;
        case Particles::VfxNodeType::InitSize:
            params.MinSize = std::max(0.02f, ReadFloatParam(node, "minSize", 0.15f));
            params.MaxSize = std::max(params.MinSize, ReadFloatParam(node, "maxSize", 0.35f));
            break;
        case Particles::VfxNodeType::InitColor:
            params.HasInitColor = true;
            params.InitColor = ReadColorParam(node, "color", {1.0f, 0.85f, 0.4f, 1.0f});
            break;
        case Particles::VfxNodeType::InitRotation:
            params.MinRot = ReadFloatParam(node, "minAngle", 0.0f);
            params.MaxRot = ReadFloatParam(node, "maxAngle", kTwoPi);
            break;
        case Particles::VfxNodeType::ForceGravity:
            params.HasGravity = true;
            params.Gravity = ReadVec3Param(node, "acceleration", {0.0f, -9.81f, 0.0f});
            break;
        case Particles::VfxNodeType::ForceCurlNoise:
            params.HasCurlNoise = true;
            params.CurlStrength = ReadFloatParam(node, "strength", 2.0f);
            params.CurlFreq = std::max(0.01f, ReadFloatParam(node, "frequency", 0.75f));
            params.CurlScroll = ReadFloatParam(node, "scrollSpeed", 0.5f);
            break;
        case Particles::VfxNodeType::ForceDrag:
            params.Drag += std::max(0.0f, ReadFloatParam(node, "coefficient", 0.4f));
            break;
        case Particles::VfxNodeType::ForceVortex:
            params.HasVortex = true;
            params.VortexAxis = ReadVec3Param(node, "axis", {0.0f, 1.0f, 0.0f});
            params.VortexCenter = ReadVec3Param(node, "center", {0.0f, 0.0f, 0.0f});
            params.VortexStrength = ReadFloatParam(node, "strength", 3.0f);
            break;
        case Particles::VfxNodeType::ForcePointAttractor:
            params.HasAttractor = true;
            params.AttractorTarget = ReadVec3Param(node, "target", {0.0f, 1.0f, 0.0f});
            params.AttractorStrength = ReadFloatParam(node, "strength", 6.0f);
            params.AttractorRadius = std::max(0.1f, ReadFloatParam(node, "radius", 4.0f));
            break;
        case Particles::VfxNodeType::ForceWind:
            params.HasWind = true;
            params.WindDir = ReadVec3Param(node, "direction", {1.0f, 0.0f, 0.0f});
            params.WindStrength = ReadFloatParam(node, "strength", 2.0f);
            params.WindGust = std::max(0.0f, ReadFloatParam(node, "gustFrequency", 1.0f));
            break;
        case Particles::VfxNodeType::ForceTurbulence:
            params.HasTurbulence = true;
            params.TurbStrength = ReadFloatParam(node, "strength", 1.5f);
            params.TurbFreq = std::max(0.01f, ReadFloatParam(node, "frequency", 1.25f));
            params.TurbOctaves = std::clamp(static_cast<int>(ReadFloatParam(node, "octaves", 2.0f)), 1, 4);
            break;
        case Particles::VfxNodeType::ColorOverLife:
            params.HasColorOverLife = true;
            params.StartColor = ReadColorParam(node, "startColor", {1.0f, 0.6f, 0.2f, 1.0f});
            params.EndColor = ReadColorParam(node, "endColor", {0.8f, 0.1f, 0.05f, 0.0f});
            break;
        case Particles::VfxNodeType::SizeOverLife:
            params.HasSizeOverLife = true;
            params.StartSize = std::max(0.02f, ReadFloatParam(node, "startSize", 0.35f));
            params.EndSize = std::max(0.01f, ReadFloatParam(node, "endSize", 0.05f));
            break;
        case Particles::VfxNodeType::AlphaOverLife:
            params.HasAlphaOverLife = true;
            params.StartAlpha = Math::Clamp01(ReadFloatParam(node, "startAlpha", 1.0f));
            params.EndAlpha = Math::Clamp01(ReadFloatParam(node, "endAlpha", 0.0f));
            break;
        case Particles::VfxNodeType::VelocityOverLife:
            params.HasVelocityOverLife = true;
            params.StartVelScale = ReadFloatParam(node, "startScale", 1.0f);
            params.EndVelScale = ReadFloatParam(node, "endScale", 0.25f);
            break;
        case Particles::VfxNodeType::RotationOverLife:
            params.HasRotationOverLife = true;
            params.AngularSpeed = ReadFloatParam(node, "angularSpeed", 1.5f);
            break;
        case Particles::VfxNodeType::SubUvAnimation:
            params.HasSubUv = true;
            params.SubUvColumns = std::max(1.0f, ReadFloatParam(node, "columns", 4.0f));
            params.SubUvRows = std::max(1.0f, ReadFloatParam(node, "rows", 4.0f));
            params.SubUvSpeed = std::max(0.0f, ReadFloatParam(node, "speed", 1.0f));
            break;
        case Particles::VfxNodeType::CollisionPlane:
            params.HasCollisionPlane = true;
            params.PlanePoint = ReadVec3Param(node, "point", {0.0f, 0.0f, 0.0f});
            params.PlaneNormal = SafeNormalize(ReadVec3Param(node, "normal", {0.0f, 1.0f, 0.0f}), {0.0f, 1.0f, 0.0f});
            params.PlaneBounce = Math::Clamp01(ReadFloatParam(node, "bounce", 0.4f));
            params.PlaneFriction = Math::Clamp01(ReadFloatParam(node, "friction", 0.2f));
            break;
        case Particles::VfxNodeType::BillboardOutput:
            params.Output = OutputMode::Billboard;
            break;
        case Particles::VfxNodeType::RibbonOutput:
            params.Output = OutputMode::Ribbon;
            params.RibbonTailWidth = std::clamp(ReadFloatParam(node, "tailWidthFactor", 0.1f), 0.05f, 1.0f);
            break;
        case Particles::VfxNodeType::MeshOutput:
            params.Output = OutputMode::Mesh;
            break;
        }
    }
    if (!params.HasSpawnRate && !params.HasSpawnBurst && !params.HasSpawnPeriodic && !params.HasSpawnOnDistance)
    {
        params.HasSpawnRate = true;
        params.SpawnRate = 32.0f;
    }
    m_Params = params;
    m_OutputMode = params.Output;
}

void VfxGraphPreviewHost::ResetSimulation()
{
    m_Particles.clear();
    m_Particles.reserve(kMaxPreviewParticles);
    m_ElapsedTime = 0.0f;
    m_SpawnAccum = 0.0f;
    m_PeriodicTimer = 0.0f;
    m_BurstFired = false;
    m_RngState = 0x51F2A7C9u;
}

float VfxGraphPreviewHost::NextRand01() noexcept
{
    m_RngState ^= m_RngState << 13u;
    m_RngState ^= m_RngState >> 17u;
    m_RngState ^= m_RngState << 5u;
    return static_cast<float>(m_RngState & 0x00FFFFFFu) / static_cast<float>(0x01000000u);
}

void VfxGraphPreviewHost::SpawnOneParticle()
{
    if (m_Particles.size() >= kMaxPreviewParticles)
        return;

    SimParticle p{};
    p.Seed = NextRand01();

    const float u1 = NextRand01();
    const float u2 = NextRand01();
    const float u3 = NextRand01();
    const float theta = u1 * kTwoPi;
    const float z = u2 * 2.0f - 1.0f;
    const float rxy = std::sqrt(std::max(0.0f, 1.0f - z * z));
    const Mathematics::Vector3 randDir{rxy * std::cos(theta), z, rxy * std::sin(theta)};

    if (m_Params.HasSphere)
    {
        p.Pos = {
            m_Params.SphereCenter.x + randDir.x * m_Params.SphereRadius * 0.5f,
            m_Params.SphereCenter.y + randDir.y * m_Params.SphereRadius * 0.5f,
            m_Params.SphereCenter.z + randDir.z * m_Params.SphereRadius * 0.5f,
        };
    }
    else if (m_Params.HasBox)
    {
        p.Pos = {
            m_Params.BoxCenter.x + (u1 * 2.0f - 1.0f) * m_Params.BoxExtents.x,
            m_Params.BoxCenter.y + (u2 * 2.0f - 1.0f) * m_Params.BoxExtents.y,
            m_Params.BoxCenter.z + (u3 * 2.0f - 1.0f) * m_Params.BoxExtents.z,
        };
    }
    else if (m_Params.HasConePos)
    {
        const float h = u2;
        const float rad = m_Params.ConeRadius * h;
        p.Pos = {
            m_Params.ConeOrigin.x + std::cos(theta) * rad,
            m_Params.ConeOrigin.y + h * m_Params.ConeHeight,
            m_Params.ConeOrigin.z + std::sin(theta) * rad,
        };
    }
    else if (m_Params.HasRing)
    {
        const float rad = m_Params.RingRadius + (u2 * 2.0f - 1.0f) * m_Params.RingThickness;
        p.Pos = {
            m_Params.RingCenter.x + std::cos(theta) * rad,
            m_Params.RingCenter.y,
            m_Params.RingCenter.z + std::sin(theta) * rad,
        };
    }
    p.PrevPos = p.Pos;

    if (m_Params.HasInitVelocityCone)
    {
        const Mathematics::Vector3 axis = SafeNormalize(m_Params.InitVelConeAxis, {0.0f, 1.0f, 0.0f});
        const Mathematics::Vector3 ref =
            std::fabs(axis.y) > 0.9f ? Mathematics::Vector3{1.0f, 0.0f, 0.0f} : Mathematics::Vector3{0.0f, 1.0f, 0.0f};
        const Mathematics::Vector3 tangent = SafeNormalize(Cross3(axis, ref), {1.0f, 0.0f, 0.0f});
        const Mathematics::Vector3 bitangent = Cross3(axis, tangent);
        const float spread = std::tan(std::clamp(m_Params.InitVelConeAngle, 0.0f, 1.4f)) * std::sqrt(u3);
        const Mathematics::Vector3 dir = SafeNormalize({
            axis.x + (tangent.x * std::cos(theta) + bitangent.x * std::sin(theta)) * spread,
            axis.y + (tangent.y * std::cos(theta) + bitangent.y * std::sin(theta)) * spread,
            axis.z + (tangent.z * std::cos(theta) + bitangent.z * std::sin(theta)) * spread,
        }, {0.0f, 1.0f, 0.0f});
        p.Vel = {dir.x * m_Params.InitVelConeSpeed, dir.y * m_Params.InitVelConeSpeed, dir.z * m_Params.InitVelConeSpeed};
    }
    else if (m_Params.HasInitVelocity)
    {
        const Mathematics::Vector3 dir = SafeNormalize({
            m_Params.InitVelDir.x + randDir.x * m_Params.InitVelSpread,
            m_Params.InitVelDir.y + randDir.y * m_Params.InitVelSpread,
            m_Params.InitVelDir.z + randDir.z * m_Params.InitVelSpread,
        }, {0.0f, 1.0f, 0.0f});
        p.Vel = {dir.x * m_Params.InitVelSpeed, dir.y * m_Params.InitVelSpeed, dir.z * m_Params.InitVelSpeed};
    }
    else
    {
        p.Vel = {randDir.x * 1.1f, 1.8f + u3 * 0.9f, randDir.z * 1.1f};
    }

    p.Lifetime = m_Params.MinLife + (m_Params.MaxLife - m_Params.MinLife) * NextRand01();
    p.Size = m_Params.HasSizeOverLife
                 ? m_Params.StartSize
                 : m_Params.MinSize + (m_Params.MaxSize - m_Params.MinSize) * NextRand01();
    p.Color = m_Params.HasColorOverLife ? m_Params.StartColor
                                        : (m_Params.HasInitColor ? m_Params.InitColor : ColorLinear(1.0f, 0.72f, 0.25f, 1.0f));
    p.Rotation = m_Params.MinRot + (m_Params.MaxRot - m_Params.MinRot) * NextRand01();
    m_Particles.push_back(p);
}

void VfxGraphPreviewHost::StepSimulation(float dt)
{
    m_ElapsedTime += dt;

    if (m_Params.HasSpawnRate)
    {
        m_SpawnAccum += m_Params.SpawnRate * dt;
        const int count = static_cast<int>(m_SpawnAccum);
        m_SpawnAccum -= static_cast<float>(count);
        for (int i = 0; i < count; ++i)
            SpawnOneParticle();
    }
    if (m_Params.HasSpawnBurst && !m_BurstFired && m_ElapsedTime >= m_Params.BurstDelay)
    {
        m_BurstFired = true;
        for (int i = 0; i < static_cast<int>(m_Params.BurstCount); ++i)
            SpawnOneParticle();
    }
    if (m_Params.HasSpawnPeriodic)
    {
        m_PeriodicTimer += dt;
        if (m_PeriodicTimer >= m_Params.PeriodicPeriod)
        {
            m_PeriodicTimer -= m_Params.PeriodicPeriod;
            for (int i = 0; i < static_cast<int>(m_Params.PeriodicCount); ++i)
                SpawnOneParticle();
        }
    }
    if (m_Params.HasSpawnOnDistance && m_Particles.size() < 64u)
        SpawnOneParticle();

    const Mathematics::Vector3 vortexAxis = SafeNormalize(m_Params.VortexAxis, {0.0f, 1.0f, 0.0f});
    const Mathematics::Vector3 windDir = SafeNormalize(m_Params.WindDir, {1.0f, 0.0f, 0.0f});

    for (size_t i = 0; i < m_Particles.size();)
    {
        SimParticle& p = m_Particles[i];
        p.Age += dt;
        if (p.Age >= p.Lifetime)
        {
            m_Particles[i] = m_Particles.back();
            m_Particles.pop_back();
            continue;
        }
        const float t = Math::Clamp01(p.Age / std::max(p.Lifetime, 1.0e-4f));
        p.PrevPos = p.Pos;

        if (m_Params.HasGravity)
        {
            p.Vel.x += m_Params.Gravity.x * dt * 0.4f;
            p.Vel.y += m_Params.Gravity.y * dt * 0.4f;
            p.Vel.z += m_Params.Gravity.z * dt * 0.4f;
        }
        if (m_Params.HasCurlNoise)
        {
            const float ax = p.Pos.x * m_Params.CurlFreq + m_ElapsedTime * m_Params.CurlScroll;
            const float ay = p.Pos.y * m_Params.CurlFreq + m_ElapsedTime * m_Params.CurlScroll;
            const float az = p.Pos.z * m_Params.CurlFreq + m_ElapsedTime * m_Params.CurlScroll;
            p.Vel.x += std::sin(ay) * m_Params.CurlStrength * dt;
            p.Vel.y += std::cos(az) * m_Params.CurlStrength * dt;
            p.Vel.z += std::sin(ax) * m_Params.CurlStrength * dt;
        }
        if (m_Params.HasVortex)
        {
            const Mathematics::Vector3 delta{p.Pos.x - m_Params.VortexCenter.x,
                                             p.Pos.y - m_Params.VortexCenter.y,
                                             p.Pos.z - m_Params.VortexCenter.z};
            const Mathematics::Vector3 tang = SafeNormalize(Cross3(vortexAxis, delta), {1.0f, 0.0f, 0.0f});
            p.Vel.x += tang.x * m_Params.VortexStrength * dt;
            p.Vel.y += tang.y * m_Params.VortexStrength * dt;
            p.Vel.z += tang.z * m_Params.VortexStrength * dt;
        }
        if (m_Params.HasAttractor)
        {
            const Mathematics::Vector3 to{m_Params.AttractorTarget.x - p.Pos.x,
                                          m_Params.AttractorTarget.y - p.Pos.y,
                                          m_Params.AttractorTarget.z - p.Pos.z};
            const float dist = std::sqrt(Mathematics::Vector3::Dot(to, to));
            if (dist > 0.01f && dist < m_Params.AttractorRadius)
            {
                const float pull = m_Params.AttractorStrength * (1.0f - dist / m_Params.AttractorRadius) * dt / dist;
                p.Vel.x += to.x * pull;
                p.Vel.y += to.y * pull;
                p.Vel.z += to.z * pull;
            }
        }
        if (m_Params.HasWind)
        {
            const float gust = 0.65f + 0.35f * std::sin(m_ElapsedTime * m_Params.WindGust + p.Pos.x * 0.5f);
            const float push = m_Params.WindStrength * gust * dt;
            p.Vel.x += windDir.x * push;
            p.Vel.y += windDir.y * push;
            p.Vel.z += windDir.z * push;
        }
        if (m_Params.HasTurbulence)
        {
            float fx = 0.0f, fy = 0.0f, fz = 0.0f;
            float freq = m_Params.TurbFreq;
            float amp = 1.0f;
            for (int oct = 0; oct < m_Params.TurbOctaves; ++oct)
            {
                const float tx = p.Pos.x * freq + m_ElapsedTime * 0.4f;
                const float ty = p.Pos.y * freq + m_ElapsedTime * 0.4f;
                const float tz = p.Pos.z * freq + m_ElapsedTime * 0.4f;
                fx += std::sin(ty + tz) * amp;
                fy += std::cos(tz - tx) * amp;
                fz += std::sin(tx + ty) * amp;
                freq *= 2.0f;
                amp *= 0.5f;
            }
            p.Vel.x += fx * m_Params.TurbStrength * dt;
            p.Vel.y += fy * m_Params.TurbStrength * dt;
            p.Vel.z += fz * m_Params.TurbStrength * dt;
        }
        if (m_Params.Drag > 0.0f)
        {
            const float damp = std::exp(-m_Params.Drag * dt);
            p.Vel.x *= damp;
            p.Vel.y *= damp;
            p.Vel.z *= damp;
        }

        const float velScale = m_Params.HasVelocityOverLife
                                   ? (m_Params.StartVelScale + (m_Params.EndVelScale - m_Params.StartVelScale) * t)
                                   : 1.0f;
        p.Pos.x += p.Vel.x * velScale * dt;
        p.Pos.y += p.Vel.y * velScale * dt;
        p.Pos.z += p.Vel.z * velScale * dt;

        if (m_Params.HasCollisionPlane)
        {
            const Mathematics::Vector3 rel{p.Pos.x - m_Params.PlanePoint.x,
                                           p.Pos.y - m_Params.PlanePoint.y,
                                           p.Pos.z - m_Params.PlanePoint.z};
            const float d = Mathematics::Vector3::Dot(rel, m_Params.PlaneNormal);
            if (d < 0.0f)
            {
                p.Pos.x -= m_Params.PlaneNormal.x * d;
                p.Pos.y -= m_Params.PlaneNormal.y * d;
                p.Pos.z -= m_Params.PlaneNormal.z * d;
                const float vn = Mathematics::Vector3::Dot(p.Vel, m_Params.PlaneNormal);
                if (vn < 0.0f)
                {
                    const float vtX = p.Vel.x - m_Params.PlaneNormal.x * vn;
                    const float vtY = p.Vel.y - m_Params.PlaneNormal.y * vn;
                    const float vtZ = p.Vel.z - m_Params.PlaneNormal.z * vn;
                    const float keep = 1.0f - m_Params.PlaneFriction;
                    p.Vel.x = vtX * keep - m_Params.PlaneNormal.x * (vn * m_Params.PlaneBounce);
                    p.Vel.y = vtY * keep - m_Params.PlaneNormal.y * (vn * m_Params.PlaneBounce);
                    p.Vel.z = vtZ * keep - m_Params.PlaneNormal.z * (vn * m_Params.PlaneBounce);
                }
            }
        }

        if (m_Params.HasColorOverLife)
        {
            p.Color.r = m_Params.StartColor.r + (m_Params.EndColor.r - m_Params.StartColor.r) * t;
            p.Color.g = m_Params.StartColor.g + (m_Params.EndColor.g - m_Params.StartColor.g) * t;
            p.Color.b = m_Params.StartColor.b + (m_Params.EndColor.b - m_Params.StartColor.b) * t;
            p.Color.a = m_Params.StartColor.a + (m_Params.EndColor.a - m_Params.StartColor.a) * t;
        }
        if (m_Params.HasAlphaOverLife)
            p.Color.a = Math::Clamp01(m_Params.StartAlpha + (m_Params.EndAlpha - m_Params.StartAlpha) * t);
        if (m_Params.HasSizeOverLife)
            p.Size = std::max(0.02f, m_Params.StartSize + (m_Params.EndSize - m_Params.StartSize) * t);
        if (m_Params.HasRotationOverLife)
            p.Rotation += m_Params.AngularSpeed * dt;
        if (m_Params.HasSubUv)
        {
            const float totalFrames = m_Params.SubUvColumns * m_Params.SubUvRows;
            p.SubUvFrame = std::floor(std::fmod(t * m_Params.SubUvSpeed, 1.0f) * totalFrames);
        }
        ++i;
    }

    // Re-arm bursts periodically in the live preview so burst-only graphs remain visible.
    if (m_Params.HasSpawnBurst && !m_Params.HasSpawnRate && !m_Params.HasSpawnPeriodic && m_Particles.empty())
    {
        m_BurstFired = false;
        m_ElapsedTime = 0.0f;
    }
}

void VfxGraphPreviewHost::RenderFrameToRgba(std::vector<uint8_t>& outRgba, uint32_t width, uint32_t height) const
{
    outRgba.assign(static_cast<size_t>(width) * height * 4u, 255u);
    // Subtle dark vertical studio gradient backdrop.
    for (uint32_t y = 0; y < height; ++y)
    {
        const float fy = static_cast<float>(y) / static_cast<float>(std::max(1u, height - 1u));
        const uint8_t r = static_cast<uint8_t>(18.0f + fy * 10.0f);
        const uint8_t g = static_cast<uint8_t>(20.0f + fy * 11.0f);
        const uint8_t b = static_cast<uint8_t>(25.0f + fy * 13.0f);
        for (uint32_t x = 0; x < width; ++x)
        {
            const size_t idx = (static_cast<size_t>(y) * width + x) * 4u;
            outRgba[idx + 0u] = r;
            outRgba[idx + 1u] = g;
            outRgba[idx + 2u] = b;
            outRgba[idx + 3u] = 255u;
        }
    }

    const CameraBasis cam = MakeOrbitCamera(m_OrbitYaw, m_OrbitPitch);

    // Draw reference floor grid at y = 0.
    constexpr int kGridHalf = 3;
    for (int g = -kGridHalf; g <= kGridHalf; ++g)
    {
        const float coord = static_cast<float>(g);
        const float shade = g == 0 ? 0.42f : 0.24f;
        float x0 = 0.0f, y0 = 0.0f, z0 = 0.0f, x1 = 0.0f, y1 = 0.0f, z1 = 0.0f;
        if (ProjectPoint(cam, {coord, 0.0f, -static_cast<float>(kGridHalf)}, width, height, x0, y0, z0) &&
            ProjectPoint(cam, {coord, 0.0f, static_cast<float>(kGridHalf)}, width, height, x1, y1, z1))
        {
            DrawLine(outRgba, width, height, x0, y0, x1, y1, 0.36f, 0.40f, 0.48f, shade, 0.0f);
        }
        if (ProjectPoint(cam, {-static_cast<float>(kGridHalf), 0.0f, coord}, width, height, x0, y0, z0) &&
            ProjectPoint(cam, {static_cast<float>(kGridHalf), 0.0f, coord}, width, height, x1, y1, z1))
        {
            DrawLine(outRgba, width, height, x0, y0, x1, y1, 0.36f, 0.40f, 0.48f, shade, 0.0f);
        }
    }

    struct Projected
    {
        size_t Index;
        float X;
        float Y;
        float Depth;
    };
    std::vector<Projected> sorted;
    sorted.reserve(m_Particles.size());
    for (size_t i = 0; i < m_Particles.size(); ++i)
    {
        float sx = 0.0f, sy = 0.0f, depth = 0.0f;
        if (ProjectPoint(cam, m_Particles[i].Pos, width, height, sx, sy, depth))
            sorted.push_back({i, sx, sy, depth});
    }
    std::sort(sorted.begin(), sorted.end(),
              [](const Projected& a, const Projected& b) { return a.Depth > b.Depth; });

    const float pxScale = static_cast<float>(std::min(width, height)) * 0.5f * cam.Focal;
    for (const Projected& item : sorted)
    {
        const SimParticle& p = m_Particles[item.Index];
        const float r = static_cast<float>(LinearToSrgbByte(p.Color.r)) / 255.0f;
        const float g = static_cast<float>(LinearToSrgbByte(p.Color.g)) / 255.0f;
        const float b = static_cast<float>(LinearToSrgbByte(p.Color.b)) / 255.0f;
        const float alpha = Math::Clamp01(p.Color.a);
        const float screenRad = std::clamp(p.Size * pxScale / std::max(item.Depth, 0.25f), 2.0f, 22.0f);

        if (m_OutputMode == OutputMode::Ribbon)
        {
            float px = 0.0f, py = 0.0f, pz = 0.0f;
            const Mathematics::Vector3 tail{
                p.Pos.x - p.Vel.x * 0.14f,
                p.Pos.y - p.Vel.y * 0.14f,
                p.Pos.z - p.Vel.z * 0.14f,
            };
            if (ProjectPoint(cam, tail, width, height, px, py, pz))
            {
                DrawLine(outRgba, width, height, px, py, item.X, item.Y, r, g, b, alpha * 0.85f,
                         std::max(1.0f, screenRad * (0.35f + m_Params.RibbonTailWidth * 0.35f)));
                continue;
            }
        }
        else if (m_OutputMode == OutputMode::Mesh)
        {
            const int irad = static_cast<int>(std::ceil(screenRad));
            const float c = std::cos(p.Rotation);
            const float s = std::sin(p.Rotation);
            for (int oy = -irad; oy <= irad; ++oy)
            {
                for (int ox = -irad; ox <= irad; ++ox)
                {
                    const float rx = (static_cast<float>(ox) * c - static_cast<float>(oy) * s) / screenRad;
                    const float ry = (static_cast<float>(ox) * s + static_cast<float>(oy) * c) / screenRad;
                    if (std::fabs(rx) + std::fabs(ry) > 1.0f)
                        continue;
                    const float lit = std::clamp(0.65f - ry * 0.35f - rx * 0.2f, 0.25f, 1.25f);
                    BlendPixel(outRgba, width, height,
                               static_cast<int>(std::lround(item.X)) + ox,
                               static_cast<int>(std::lround(item.Y)) + oy,
                               r * lit, g * lit, b * lit, alpha);
                }
            }
            continue;
        }

        // Soft camera-facing radial billboard sprite.
        const int irad = static_cast<int>(std::ceil(screenRad));
        const float invR = 1.0f / screenRad;
        for (int oy = -irad; oy <= irad; ++oy)
        {
            for (int ox = -irad; ox <= irad; ++ox)
            {
                const float d2 = static_cast<float>(ox * ox + oy * oy) * invR * invR;
                if (d2 >= 1.0f)
                    continue;
                const float soft = (1.0f - d2) * (1.0f - d2);
                BlendPixel(outRgba, width, height,
                           static_cast<int>(std::lround(item.X)) + ox,
                           static_cast<int>(std::lround(item.Y)) + oy,
                           r, g, b, alpha * soft);
            }
        }
    }

    // Subtle red corner dot when the graph has compile errors.
    if (!m_CompiledOk)
    {
        for (int oy = 0; oy < 8; ++oy)
            for (int ox = 0; ox < 8; ++ox)
                if ((ox - 3.5f) * (ox - 3.5f) + (oy - 3.5f) * (oy - 3.5f) <= 12.25f)
                    BlendPixel(outRgba, width, height, static_cast<int>(width) - 16 + ox, 10 + oy, 0.96f, 0.32f, 0.32f, 0.95f);
    }
}

void VfxGraphPreviewHost::UploadFrame()
{
    m_FrameDirty = false;
    UIElement* root = Root();
    auto* ui = root ? root->GetOwnerManager() : nullptr;
    auto* services = (m_Context && m_Context->RenderServices)
                         ? m_Context->RenderServices
                         : EngineCore::GetInstance().GetRenderServices();
    auto* device = services ? services->GetDevice() : nullptr;
    if (!ui || !device || !m_Image)
        return;

    RenderFrameToRgba(m_RgbaBuffer, kPreviewResolution, kPreviewResolution);
    TextureCookSettings settings{};
    settings.MipsEnabled = false;
    uint32_t levels = 0u;
    const Rendering::TextureHandle nextTex = UploadRgbaWithMips(
        device,
        m_RgbaBuffer.data(),
        kPreviewResolution,
        kPreviewResolution,
        Rendering::TextureFormat::RGBA8_SRGB,
        settings,
        true,
        "VfxGraphPreview",
        "VfxGraphPreviewStaging",
        levels);
    if (!nextTex.IsValid())
        return;

    const Rendering::TextureHandle prevTex = m_Texture;
    m_Texture = nextTex;
    ui->SetExternalTexture(m_ExternalTextureName, m_Texture,
                           kPreviewResolution, kPreviewResolution,
                           UI::UITextureSpace::SrgbAuthored());
    UI::Layout::SetBackgroundResourceName(*m_Image, m_ExternalTextureName);
    m_Image->MarkDirty(UIElement::VisualDirty);

    if (prevTex.IsValid())
        services->Textures().DiscardTextureDeferred(prevTex);
}

void VfxGraphPreviewHost::ReleaseTexture()
{
    if (!m_ExternalTextureName.empty())
    {
        if (UIElement* root = Root())
        {
            if (auto* ui = root->GetOwnerManager())
                ui->RemoveExternalTexture(m_ExternalTextureName);
            if (m_Image)
                UI::Layout::DisableBackgroundOverride(*m_Image);
        }
    }
    if (m_Texture.IsValid())
    {
        auto* services = (m_Context && m_Context->RenderServices)
                             ? m_Context->RenderServices
                             : EngineCore::GetInstance().GetRenderServices();
        if (services && services->GetDevice())
            services->Textures().DiscardTextureDeferred(m_Texture);
        m_Texture = {};
    }
}

} // namespace GameEngine
