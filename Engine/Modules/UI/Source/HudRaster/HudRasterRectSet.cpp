#include "HudRasterRectSet.h"

#include <algorithm>
#include <iterator>
#include <limits>

namespace GameEngine
{
namespace UI
{
namespace
{

using Mathematics::RectInt;

bool IsEmpty(const RectInt& r)
{
    return r.Width <= 0 || r.Height <= 0;
}

uint64_t AreaOf(const RectInt& r)
{
    return IsEmpty(r) ? 0u : static_cast<uint64_t>(r.Width) * static_cast<uint64_t>(r.Height);
}

bool Intersects(const RectInt& a, const RectInt& b)
{
    return a.X < b.Right() && b.X < a.Right() && a.Y < b.Bottom() && b.Y < a.Bottom();
}

RectInt Unite(const RectInt& a, const RectInt& b)
{
    const int32_t x0 = std::min(a.X, b.X);
    const int32_t y0 = std::min(a.Y, b.Y);
    return RectInt{x0, y0, std::max(a.Right(), b.Right()) - x0, std::max(a.Bottom(), b.Bottom()) - y0};
}

} // namespace

void HudRasterRectSet::Add(RectInt rect)
{
    if (IsEmpty(rect))
        return;
    // A rect is stored only when no stored rect intersects it, so the set stays
    // pairwise disjoint. Each merge removes a stored rect, so the loop ends.
    for (bool merged = true; merged;)
    {
        merged = false;
        for (auto it = m_Rects.begin(); it != m_Rects.end(); ++it)
        {
            if (!Intersects(*it, rect))
                continue;
            rect = Unite(*it, rect);
            m_Rects.erase(it);
            merged = true;
            break;
        }
    }
    m_Rects.push_back(rect);
    if (m_Rects.size() > m_MaxRects)
        MergeClosestPair();
}

void HudRasterRectSet::MergeClosestPair()
{
    size_t bestA = 0;
    size_t bestB = 1;
    uint64_t bestWaste = std::numeric_limits<uint64_t>::max();
    for (size_t a = 0; a < m_Rects.size(); ++a)
    {
        for (size_t b = a + 1; b < m_Rects.size(); ++b)
        {
            const uint64_t waste =
                AreaOf(Unite(m_Rects[a], m_Rects[b])) - AreaOf(m_Rects[a]) - AreaOf(m_Rects[b]);
            if (waste < bestWaste)
            {
                bestWaste = waste;
                bestA = a;
                bestB = b;
            }
        }
    }
    const RectInt united = Unite(m_Rects[bestA], m_Rects[bestB]);
    m_Rects.erase(m_Rects.begin() + static_cast<std::ptrdiff_t>(bestB));
    m_Rects.erase(m_Rects.begin() + static_cast<std::ptrdiff_t>(bestA));
    // The union can reach other rects; Add merges those and recurses with one
    // rect fewer than before, so it ends.
    Add(united);
}

uint64_t HudRasterRectSet::Area() const
{
    uint64_t area = 0;
    for (const RectInt& r : m_Rects)
        area += AreaOf(r);
    return area;
}

} // namespace UI
} // namespace GameEngine
