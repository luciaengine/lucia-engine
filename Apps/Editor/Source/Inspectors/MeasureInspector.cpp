#include "Inspectors/MeasureInspector.h"

#include "InspectorRegistry.h"
#include "Editor/Entities/EditorComponentTraits.h"
#include "Inspectors/InspectorColorSwatchRow.h"
#include "Platform/SystemMetrics.h"

#include "Components/Measure/MeasureComponent.h"
#include "Editor/Entities/EditorECSHelpers.h"
#include "EditorChangeNotifications.h"
#include "Inspectors/InspectorComponent/InspectorComponentRowHelpers.h"
#include "Inspectors/InspectorComponent/InspectorColorPickerEdit.h"
#include "Inspectors/InspectorDragHelpers.h"
#include "Inspectors/InspectorUIHelpers.h"
#include "UI/Controls/Label.h"
#include "UI/StyleProperties.h"
#include "UI/UIEvents.h"
#include "UndoRedo/UndoRedoService.h"

#include <algorithm>
#include <chrono>
#include <cstdint>
#include <cstdio>
#include <memory>
#include <string>
#include <utility>

namespace GameEngine
{
namespace
{

constexpr float kSwatchSize = 20.0f;
constexpr float kSwatchBorderRadius = 3.0f;
constexpr uint32_t kSwatchBorderColor = 0xFF555555u;
constexpr float kDefaultMeasureColor[4] = {1.0f, 0.78f, 0.22f, 1.0f};

uint32_t MeasureColorToArgb(const float (&c)[4])
{
    auto clamp01 = [](float v) { return std::max(0.0f, std::min(1.0f, v)); };
    const uint8_t r = static_cast<uint8_t>(clamp01(c[0]) * 255.0f + 0.5f);
    const uint8_t g = static_cast<uint8_t>(clamp01(c[1]) * 255.0f + 0.5f);
    const uint8_t b = static_cast<uint8_t>(clamp01(c[2]) * 255.0f + 0.5f);
    const uint8_t a = static_cast<uint8_t>(clamp01(c[3]) * 255.0f + 0.5f);
    return (static_cast<uint32_t>(a) << 24) | (static_cast<uint32_t>(r) << 16) |
           (static_cast<uint32_t>(g) << 8) | static_cast<uint32_t>(b);
}

void ArgbToMeasureColor(uint32_t argb, float (&out)[4])
{
    out[0] = ((argb >> 16) & 0xFF) / 255.0f;
    out[1] = ((argb >> 8) & 0xFF) / 255.0f;
    out[2] = (argb & 0xFF) / 255.0f;
    out[3] = ((argb >> 24) & 0xFF) / 255.0f;
}

InspectorUI::ColorPickerState ReadMeasurePickerState(const Components::MeasureComponent& component)
{
    return {MeasureColorToArgb(component.Color), 1.0f};
}

void WriteMeasurePickerColor(Components::MeasureComponent& component, std::uint32_t argb, float)
{
    ArgbToMeasureColor(argb, component.Color);
}

std::string FormatRgb(const float (&c)[4])
{
    char buf[48];
    std::snprintf(buf, sizeof(buf), "(%.2f, %.2f, %.2f)", c[0], c[1], c[2]);
    return buf;
}

void StyleSwatch(UIElement* swatch, uint32_t argb)
{
    if (!swatch)
        return;

    swatch->Style()
        .Set(Style::Width, StyleLength::Px(kSwatchSize))
        .Set(Style::Height, StyleLength::Px(kSwatchSize))
        .Set(Style::MinWidth, StyleLength::Px(kSwatchSize))
        .Set(Style::MinHeight, StyleLength::Px(kSwatchSize))
        .Set(Style::BorderRadius, CornerRadiiTLTRBRBL{kSwatchBorderRadius, kSwatchBorderRadius, kSwatchBorderRadius, kSwatchBorderRadius})
        .Set(Style::BorderWidth, Box4{1.0f, 1.0f, 1.0f, 1.0f})
        .Set(Style::BorderColor, BorderColorsTRBL{kSwatchBorderColor, kSwatchBorderColor, kSwatchBorderColor, kSwatchBorderColor})
        .Set(Style::BackgroundColor, argb)
        .Set(Style::Cursor, CursorStyle::Pointer);
}

} // namespace

void RegisterMeasureInspector()
{
    {
        Editor::EditorComponentTraits traits;
        traits.InspectorCategory = "Tools";
        traits.InspectorIconClass = "inspector-section-icon-measure";
        Editor::EditorComponentTraitsRegistry::Get().Register(
            ECS::GetComponentTypeId<Components::MeasureComponent>(), std::move(traits));
    }

    InspectorFn fn = [](const InspectorContext& ctx)
    {
        if (!ctx.Parent || !ctx.World || !ctx.Entity.IsValid())
            return;

        auto* measure = ctx.World->GetComponent<Components::MeasureComponent>(ctx.Entity);
        if (!measure)
        {
            InspectorUI::AddLine(ctx.Parent, "(Measure missing)");
            return;
        }

        ECS::World* w = ctx.World;
        ECS::EntityHandle e = ctx.Entity;
        Editor::EditorChangeNotifications* n = ctx.ChangeNotifications;
        Editor::UndoRedoService* undo = ctx.Undo;

        using namespace InspectorDrag;

        const InspectorUI::ColorSwatchRow swatchRow = InspectorUI::AddColorSwatchRow(
            ctx.Parent, "Color", "Measure color (click to open color picker; double-click to reset)",
            MeasureColorToArgb(measure->Color),
            InspectorUI::FormatColorRgb(measure->Color[0], measure->Color[1], measure->Color[2]));
        Label* colorLabel = swatchRow.Name;
        UIElement* swatchRaw = swatchRow.Swatch;
        Label* rgbLabelRaw = swatchRow.Value;

        // The picker's callbacks outlive an inspector rebuild: resolve the row through weak
        // refs instead of holding the freed widgets.
        auto updateUI = [swatchRef = UIElement::MakeWeakRef(swatchRaw),
                         rgbLabelRef = UIElement::MakeWeakRef(rgbLabelRaw), w, e]()
        {
            auto* c = w->GetComponent<Components::MeasureComponent>(e);
            UIElement* swatch = swatchRef.Get();
            Label* rgbLabel = rgbLabelRef.Get();
            if (!c || !swatch || !rgbLabel)
                return;
            InspectorUI::StyleColorSwatch(swatch, MeasureColorToArgb(c->Color));
            rgbLabel->SetText(InspectorUI::FormatColorRgb(c->Color[0], c->Color[1], c->Color[2]));
        };

        auto clickHandler = InspectorUI::InspectorColorPickerEdit::MakeComponentPressHandler<Components::MeasureComponent>(
            ctx, "Change Measure Color", ReadMeasurePickerState, WriteMeasurePickerColor, updateUI);

        swatchRaw->RegisterEventHandler(kEventMouseDown, clickHandler);
        rgbLabelRaw->RegisterEventHandler(kEventMouseDown, clickHandler);

        auto lastColorClickTime = std::make_shared<std::chrono::steady_clock::time_point>();
        colorLabel->RegisterEventHandler(kEventMouseDown, [w, e, n, undo, updateUI, lastColorClickTime](UIEvent& ev)
        {
            if (ev.Button != 0)
                return;

            const auto now = std::chrono::steady_clock::now();
            const auto elapsed = std::chrono::duration_cast<std::chrono::milliseconds>(now - *lastColorClickTime);
            if (elapsed > std::chrono::milliseconds::zero() && elapsed < GameEngine::Platform::GetDoubleClickInterval())
            {
                ev.Stop();
                CommitComponentWithUndo<Components::MeasureComponent>(w, e, n, undo, "Reset Measure Color",
                    [](Components::MeasureComponent& u)
                    {
                        u.Color[0] = kDefaultMeasureColor[0];
                        u.Color[1] = kDefaultMeasureColor[1];
                        u.Color[2] = kDefaultMeasureColor[2];
                        u.Color[3] = kDefaultMeasureColor[3];
                    });
                updateUI();
                *lastColorClickTime = std::chrono::steady_clock::time_point{};
                return;
            }
            *lastColorClickTime = now;
        });
    };

    InspectorRegistry::Get().RegisterComponentInspector<Components::MeasureComponent>(std::move(fn));
}

} // namespace GameEngine
