#include "Inspectors/AtmosphericCloudLayerInspector.h"

#include "InspectorRegistry.h"
#include "Inspectors/InspectorColorSwatchRow.h"
#include "Platform/SystemMetrics.h"

#include "Components/Rendering/PostProcessEffects/AtmosphericCloudLayer.h"
#include "Editor/Entities/EditorECSHelpers.h"

#include "Inspectors/InspectorComponent/InspectorColorPickerEdit.h"
#include "Inspectors/InspectorComponent/InspectorComponentRowHelpers.h"
#include "Inspectors/InspectorDragHelpers.h"
#include "Inspectors/InspectorUIHelpers.h"
#include "UndoRedo/UndoRedoService.h"
#include "UI/StyleProperties.h"

#include <algorithm>
#include <chrono>
#include <cstdint>
#include <cstdio>
#include <functional>
#include <memory>
#include <string>
#include <utility>

namespace GameEngine
{

namespace
{

static void CloudRgbToPickerState(const float (&c)[3], uint32_t& outArgb, float& outIntensity)
{
    auto clamp01 = [](float v) { return std::max(0.0f, std::min(1.0f, v)); };
    const float maxChannel = std::max(std::max(c[0], c[1]), c[2]);
    outIntensity = std::clamp(maxChannel, 1.0f,
                              Components::kAtmosphericCloudColorMaxIntensity);
    const float invIntensity = 1.0f / outIntensity;
    const uint8_t r = static_cast<uint8_t>(clamp01(c[0] * invIntensity) * 255.0f + 0.5f);
    const uint8_t g = static_cast<uint8_t>(clamp01(c[1] * invIntensity) * 255.0f + 0.5f);
    const uint8_t b = static_cast<uint8_t>(clamp01(c[2] * invIntensity) * 255.0f + 0.5f);
    outArgb = (0xFFu << 24) | (static_cast<uint32_t>(r) << 16) |
              (static_cast<uint32_t>(g) << 8) | static_cast<uint32_t>(b);
}

static void PickerStateToCloudRgb(uint32_t argb, float intensity, float (&out)[3])
{
    const float resolvedIntensity = std::clamp(
        intensity, 1.0f, Components::kAtmosphericCloudColorMaxIntensity);
    out[0] = static_cast<float>((argb >> 16) & 0xFFu) / 255.0f * resolvedIntensity;
    out[1] = static_cast<float>((argb >> 8) & 0xFFu) / 255.0f * resolvedIntensity;
    out[2] = static_cast<float>(argb & 0xFFu) / 255.0f * resolvedIntensity;
}

static uint32_t CloudRgbToArgb(const float (&c)[3])
{
    uint32_t argb = 0;
    float intensity = 1.0f;
    CloudRgbToPickerState(c, argb, intensity);
    return argb;
}

void WriteCloudPickerColor(Components::AtmosphericCloudLayer& cloud, uint32_t argb, float intensity)
{
    PickerStateToCloudRgb(argb, intensity, cloud.CloudColor);
}

void OpenCloudColorPicker(const InspectorContext& context, UIEvent& event, const std::function<void()>& refresh)
{
    if (event.Button != 0)
        return;
    event.Stop();
    const auto* cloud = context.World->GetComponent<Components::AtmosphericCloudLayer>(context.Entity);
    if (!context.OpenColorPickerWindow || !cloud)
        return;
    uint32_t argb = 0;
    float intensity = 1.0f;
    CloudRgbToPickerState(cloud->CloudColor, argb, intensity);
    auto binding = InspectorUI::InspectorColorPickerEdit::ForComponent<Components::AtmosphericCloudLayer>(
        context, "Change Atmospheric Cloud Color", WriteCloudPickerColor, refresh);
    context.OpenColorPickerWindow(argb, intensity, InspectorUI::InspectorColorPickerEdit::Bind(std::move(binding)));
}

} // namespace

void RegisterAtmosphericCloudLayerInspector()
{
    using namespace InspectorDrag;
    using Layer = Components::AtmosphericCloudLayer;

    InspectorFn fn = [](const InspectorContext& ctx)
    {
        if (!ctx.Parent || !ctx.World || !ctx.Entity.IsValid())
            return;

        auto* layer = ctx.World->GetComponent<Layer>(ctx.Entity);
        if (!layer)
        {
            InspectorUI::AddLine(ctx.Parent, "(AtmosphericCloudLayer missing)");
            return;
        }

        ECS::World* w = ctx.World;
        ECS::EntityHandle e = ctx.Entity;
        Editor::EditorChangeNotifications* n = ctx.ChangeNotifications;
        Editor::UndoRedoService* undo = ctx.Undo;

        AddComponentFloatRowWithDrag<Layer>(ctx.Parent, "Sky Fill", layer->SkyFill, w, e, n,
            undo, "Change Cloud Sky Fill",
            [](Layer& u, float v) { u.SkyFill = Math::Clamp01(v); },
            0.50f, "How much of the open sky can be occupied", {}, 0.0f, 1.0f);

        AddComponentFloatRowWithDrag<Layer>(ctx.Parent, "Vapor Mass", layer->VaporMass, w, e, n,
            undo, "Change Cloud Vapor Mass",
            [](Layer& u, float v) { u.VaporMass = Math::Clamp01(v); },
            0.58f, "Overall visual weight of the layer", {}, 0.0f, 1.0f);

        {
            const InspectorUI::ColorSwatchRow swatchRow = InspectorUI::AddColorSwatchRow(
                ctx.Parent, "Cloud Color", "HDR cloud scattering color (click to open color picker; double-click to reset to white)",
                CloudRgbToArgb(layer->CloudColor),
                InspectorUI::FormatColorRgb(layer->CloudColor[0], layer->CloudColor[1], layer->CloudColor[2]));
            Label* colorLabel = swatchRow.Name;
            UIElement* swatchRaw = swatchRow.Swatch;
            Label* rgbLabelRaw = swatchRow.Value;

            // The picker's callbacks outlive an inspector rebuild: resolve the row through
            // weak refs instead of holding the freed widgets.
            auto updateUI = [swatchRef = UIElement::MakeWeakRef(swatchRaw),
                             rgbLabelRef = UIElement::MakeWeakRef(rgbLabelRaw), w, e]() {
                auto* c = w->GetComponent<Layer>(e);
                UIElement* swatch = swatchRef.Get();
                Label* rgbLabel = rgbLabelRef.Get();
                if (!c || !swatch || !rgbLabel) return;
                InspectorUI::StyleColorSwatch(swatch, CloudRgbToArgb(c->CloudColor));
                rgbLabel->SetText(InspectorUI::FormatColorRgb(c->CloudColor[0], c->CloudColor[1], c->CloudColor[2]));
            };
            auto clickHandler = [ctx, updateUI](UIEvent& event)
            {
                OpenCloudColorPicker(ctx, event, updateUI);
            };

            swatchRaw->RegisterEventHandler(kEventMouseDown, clickHandler);
            rgbLabelRaw->RegisterEventHandler(kEventMouseDown, clickHandler);

            auto lastColorClickTime = std::make_shared<std::chrono::steady_clock::time_point>();
            if (colorLabel)
            {
                colorLabel->RegisterEventHandler(kEventMouseDown, [w, e, n, undo, updateUI, lastColorClickTime](UIEvent& ev) {
                    if (ev.Button != 0)
                        return;
                    auto now = std::chrono::steady_clock::now();
                    auto elapsed = std::chrono::duration_cast<std::chrono::milliseconds>(now - *lastColorClickTime);
                    if (elapsed > std::chrono::milliseconds::zero() && elapsed < GameEngine::Platform::GetDoubleClickInterval())
                    {
                        ev.Stop();
                        CommitComponentWithUndo<Layer>(w, e, n, undo, "Reset Atmospheric Cloud Color",
                            [](Layer& u) { u.CloudColor[0] = 1.0f; u.CloudColor[1] = 1.0f; u.CloudColor[2] = 1.0f; });
                        updateUI();
                        *lastColorClickTime = std::chrono::steady_clock::time_point{};
                        return;
                    }
                    *lastColorClickTime = now;
                });
            }
        }

        AddComponentFloatRowWithDrag<Layer>(ctx.Parent, "Opacity", layer->Opacity, w, e, n,
            undo, "Change Cloud Opacity",
            [](Layer& u, float v) { u.Opacity = std::clamp(v, 0.0f, 8.0f); },
            1.0f, "Optical thickness independent of coverage; raise it to suppress background color showing through the clouds", {}, 0.0f, 8.0f);

        AddComponentFloatRowWithDrag<Layer>(ctx.Parent, "Floor Height (m)", layer->FloorHeight, w, e, n,
            undo, "Change Cloud Floor Height",
            [](Layer& u, float v) { u.FloorHeight = std::max(0.0f, v); },
            1100.0f, "Lower visual altitude for the volume", {}, 0.0f, 20000.0f);

        AddComponentFloatRowWithDrag<Layer>(ctx.Parent, "Layer Depth (m)", layer->LayerDepth, w, e, n,
            undo, "Change Cloud Layer Depth",
            [](Layer& u, float v) { u.LayerDepth = std::max(1.0f, v); },
            1600.0f, "Vertical span of the volume", {}, 1.0f, 40000.0f);

        AddComponentFloatRowWithDrag<Layer>(ctx.Parent, "Body Frequency", layer->BodyFrequency, w, e, n,
            undo, "Change Cloud Body Frequency",
            [](Layer& u, float v) { u.BodyFrequency = std::max(0.01f, v); },
            0.68f, "Large form pattern frequency", {}, 0.01f, 12.0f);

        AddComponentFloatRowWithDrag<Layer>(ctx.Parent, "Edge Frequency", layer->EdgeFrequency, w, e, n,
            undo, "Change Cloud Edge Frequency",
            [](Layer& u, float v) { u.EdgeFrequency = std::max(0.01f, v); },
            2.8f, "Smaller breakup pattern frequency", {}, 0.01f, 24.0f);

        AddComponentFloatRowWithDrag<Layer>(ctx.Parent, "Edge Breakup", layer->EdgeBreakup, w, e, n,
            undo, "Change Cloud Edge Breakup",
            [](Layer& u, float v) { u.EdgeBreakup = Math::Clamp01(v); },
            0.62f, "How strongly small patterns carve the edges", {}, 0.0f, 1.0f);

        AddComponentFloatRowWithDrag<Layer>(ctx.Parent, "Drift Angle (deg)", layer->DriftAngle, w, e, n,
            undo, "Change Cloud Drift Angle",
            [](Layer& u, float v) { u.DriftAngle = v; },
            24.0f, "Direction of procedural layer drift");

        AddComponentFloatRowWithDrag<Layer>(ctx.Parent, "Drift Rate", layer->DriftRate, w, e, n,
            undo, "Change Cloud Drift Rate",
            [](Layer& u, float v) { u.DriftRate = v; },
            0.08f, "Amount of drift offset applied to the pattern");

        AddComponentFloatRowWithDrag<Layer>(ctx.Parent, "Sun Fade", layer->SunFade, w, e, n,
            undo, "Change Cloud Sun Fade",
            [](Layer& u, float v) { u.SunFade = Math::Clamp01(v); },
            0.55f, "Backlit fade near the upper sky direction", {}, 0.0f, 1.0f);

        AddComponentFloatRowWithDrag<Layer>(ctx.Parent, "Sky Bounce", layer->SkyBounce, w, e, n,
            undo, "Change Cloud Sky Bounce",
            [](Layer& u, float v) { u.SkyBounce = std::clamp(v, 0.0f, 2.0f); },
            0.45f, "Ambient sky light mixed into the cloud color", {}, 0.0f, 2.0f);

        AddComponentFloatRowWithDrag<Layer>(ctx.Parent, "Rim Boost", layer->RimBoost, w, e, n,
            undo, "Change Cloud Rim Boost",
            [](Layer& u, float v) { u.RimBoost = std::clamp(v, 0.0f, 2.0f); },
            0.55f, "Brightening on thinner lit edges", {}, 0.0f, 2.0f);

        AddComponentFloatRowWithDrag<Layer>(ctx.Parent, "Occlusion", layer->Occlusion, w, e, n,
            undo, "Change Cloud Occlusion",
            [](Layer& u, float v) { u.Occlusion = Math::Clamp01(v); },
            0.52f, "Self-shadowing amount for heavier regions", {}, 0.0f, 1.0f);

        AddComponentFloatRowWithDrag<Layer>(ctx.Parent, "History Weight", layer->HistoryWeight, w, e, n,
            undo, "Change Cloud History Weight",
            [](Layer& u, float v) { u.HistoryWeight = std::clamp(v, 0.0f, 0.99f); },
            0.90f, "Reserved blend weight for temporal smoothing", {}, 0.0f, 0.99f);

        AddComponentFloatRowWithDrag<Layer>(ctx.Parent, "Pixel Scale", layer->PixelScale, w, e, n,
            undo, "Change Cloud Pixel Scale",
            [](Layer& u, float v) { u.PixelScale = std::clamp(v, 0.25f, 1.0f); },
            0.75f, "Reserved internal resolution scale", {}, 0.25f, 1.0f);
    };

    InspectorRegistry::Get().RegisterComponentInspector<Layer>(std::move(fn));
}

} // namespace GameEngine
