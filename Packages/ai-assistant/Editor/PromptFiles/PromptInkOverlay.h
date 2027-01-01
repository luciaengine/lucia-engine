#pragma once

#include "PromptFiles/PromptInk.h"
#include "UI/UIElement.h"
#include "UI/UIPrimitive.h"

#include <algorithm>
#include <memory>
#include <utility>

namespace GameEngine
{
/// A drawing follows the centered, contained image through changes of
/// aspect ratio. The pointer uses exactly the same fit as the renderer.
class PromptInkOverlay : public UIElement
{
public:
    void SetPage(std::shared_ptr<const Editor::PenPage> page, uint32_t width, uint32_t height)
    {
        if (m_Page == page)
            return;
        m_Page = std::move(page);
        SetExtent(width, height);
        MarkDirty(VisualDirty);
    }

    void OnGeneratePrimitives(UI::PrimitiveEmitContext& ctx, const ResolvedStyle&, float x, float y, float w, float h) override
    {
        if (m_Page)
            Draw(ctx, m_Page->Strokes, x, y, w, h);
    }

protected:
    void SetExtent(uint32_t width, uint32_t height)
    {
        m_Width = static_cast<float>(width);
        m_Height = static_cast<float>(height);
    }

    bool Fit(float& x, float& y, float& w, float& h) const
    {
        if (w <= 1 || h <= 1 || m_Width <= 0 || m_Height <= 0)
            return false;
        const float scale = std::min(w / m_Width, h / m_Height);
        x += (w - m_Width * scale) * 0.5f;
        y += (h - m_Height * scale) * 0.5f;
        w = m_Width * scale;
        h = m_Height * scale;
        return true;
    }

    void Draw(UI::PrimitiveEmitContext& ctx, const std::vector<Editor::PenStroke>& strokes,
              float x, float y, float w, float h) const
    {
        if (!Fit(x, y, w, h))
            return;
        const auto scale = std::max(w, h);
        for (const auto& stroke : strokes)
        {
            if (stroke.Points.empty())
                continue;
            for (const bool rim : {true, false})
            {
                const auto color = rim ? PromptInk::kRim : stroke.Color;
                const auto widthAt = [&](size_t i) {
                    const float size = stroke.Sizes.empty() ? 1.0f : stroke.Sizes[i];
                    return scale * (stroke.Width * size + (rim ? PromptInk::kOutline : 0.0f));
                };
                auto from = stroke.Points.front();
                if (stroke.Points.size() == 1)
                {
                    const float width = widthAt(0);
                    const float r = width * 0.5f;
                    ctx.Emit(UI::MakeRect(x + w * from.x - r, y + h * from.y - r, width, width, color, r, r, r, r));
                }
                for (size_t i = 1; i < stroke.Points.size(); ++i)
                {
                    const auto to = stroke.Points[i];
                    ctx.Emit(UI::MakeLine(x + w * from.x, y + h * from.y, x + w * to.x, y + h * to.y, widthAt(i), color));
                    from = to;
                }
            }
        }
    }

private:
    std::shared_ptr<const Editor::PenPage> m_Page;
    float m_Width = 0, m_Height = 0;
};
} // namespace GameEngine
