#include "PromptFiles/PromptInk.h"

#include "Image/Encode.h"
#include "PromptFiles/PromptMarks.h"

#include <algorithm>
#include <cmath>

namespace GameEngine
{
namespace
{
constexpr size_t kMaxPoints = 8192;
constexpr size_t kMaxStrokes = 128;

bool Inside(PromptInk::Point point)
{
    return point.x >= 0.0f && point.x <= 1.0f && point.y >= 0.0f && point.y <= 1.0f;
}

void Dab(Image::Image8& picture, PromptInk::Point center, float radius, uint32_t color)
{
    const int left = std::max(0, static_cast<int>(center.x - radius - 1));
    const int top = std::max(0, static_cast<int>(center.y - radius - 1));
    const int right = std::min(static_cast<int>(picture.Width), static_cast<int>(center.x + radius + 1));
    const int bottom = std::min(static_cast<int>(picture.Height), static_cast<int>(center.y + radius + 1));
    for (int y = top; y < bottom; ++y)
    {
        for (int x = left; x < right; ++x)
        {
            const float dx = static_cast<float>(x) + 0.5f - center.x;
            const float dy = static_cast<float>(y) + 0.5f - center.y;
            const float coverage = std::clamp(radius + 0.5f - std::sqrt(dx * dx + dy * dy), 0.0f, 1.0f);
            auto* p = picture.Pixels.data() + (static_cast<size_t>(y) * picture.Width + static_cast<size_t>(x)) * 4;
            for (int channel = 0; channel < 4; ++channel)
            {
                const auto ink = static_cast<uint8_t>(color >> (8 * channel));
                p[channel] = static_cast<uint8_t>(std::lerp(static_cast<float>(p[channel]), static_cast<float>(ink), coverage));
            }
        }
    }
}

// Closely spaced round dabs along the path also cover a click with no drag.
// Finish the rim before starting the colored stroke to avoid dark joins.
void Paint(Image::Image8& picture, const PromptInk::Stroke& stroke, float width, uint32_t color)
{
    const float longEdge = static_cast<float>(std::max(picture.Width, picture.Height));
    const float radius = std::max(1.0f, width * longEdge * 0.5f);
    const auto pixel = [&](PromptInk::Point p) {
        return PromptInk::Point{p.x * static_cast<float>(picture.Width), p.y * static_cast<float>(picture.Height)};
    };
    auto start = pixel(stroke.Points.front());
    Dab(picture, start, radius, color);
    for (size_t i = 1; i < stroke.Points.size(); ++i)
    {
        const auto end = pixel(stroke.Points[i]);
        const auto line = end - start;
        const int steps = std::max(1, static_cast<int>(std::ceil(line.Length() / std::max(0.75f, radius * 0.5f))));
        for (int step = 1; step <= steps; ++step)
            Dab(picture, start + line * (static_cast<float>(step) / static_cast<float>(steps)), radius, color);
        start = end;
    }
}
} // namespace

bool PromptInk::Begin(Point point, uint32_t color, float width)
{
    if (!Inside(point) || !(width >= 0.001f && width <= 0.03f) || m_Strokes.size() >= kMaxStrokes ||
        m_Points >= kMaxPoints)
        return false;
    m_Strokes.push_back({color, width, {point}, {}});
    ++m_Points;
    return true;
}

bool PromptInk::Extend(Point point)
{
    if (Empty() || !Inside(point) || m_Points >= kMaxPoints)
        return false;
    auto& points = m_Strokes.back().Points;
    if ((points.back() - point).Length() < 0.0005f)
        return false;
    points.push_back(point);
    ++m_Points;
    return true;
}

void PromptInk::Undo()
{
    if (!Empty())
    {
        m_Points -= m_Strokes.back().Points.size();
        m_Strokes.pop_back();
    }
}

void PromptInk::Clear()
{
    m_Strokes.clear();
    m_Points = 0;
}

PromptFileLoad PromptInk::Apply(const Image::Image8& picture, std::string name,
                                const std::vector<uint32_t>& timesMs, const PromptFile* source) const
{
    if (!picture.Valid || picture.Channels != 4 || !picture.Width || !picture.Height ||
        std::max(picture.Width, picture.Height) > 1536 || picture.Pixels.size() != picture.Width * picture.Height * 4)
        return {std::nullopt, "The preview is incomplete. Choose the reference again."};
    auto copy = picture;
    for (const auto& stroke : m_Strokes)
    {
        Paint(copy, stroke, stroke.Width + kOutline, kRim);
        Paint(copy, stroke, stroke.Width, stroke.Color);
    }
    const auto png = Image::EncodePng(copy.Pixels, copy.Width, copy.Height);
    auto result = PromptFiles::FromClipboard(std::move(name), png);
    if (result.File)
    {
        result.File->FrameTimesMs = timesMs;
        if (source)
            result.File->Marks = source->Marks;
        if (!Empty())
        {
            auto marks = std::make_shared<PromptMarks>();
            if (source && source->Marks)
                *marks = *source->Marks;
            else if (source && !source->Bytes.empty())
            {
                marks->SourceName = source->Name;
                marks->SourceBytes = source->Bytes;
            }
            else
            {
                const auto base = Image::EncodePng(picture.Pixels, picture.Width, picture.Height);
                marks->SourceName = result.File->Name;
                marks->SourceBytes.assign(reinterpret_cast<const char*>(base.data()), base.size());
            }
            marks->Layers.push_back(m_Strokes);
            result.File->Marks = std::move(marks);
        }
    }
    return result;
}
} // namespace GameEngine
