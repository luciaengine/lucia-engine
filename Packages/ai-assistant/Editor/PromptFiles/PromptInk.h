#pragma once

#include "Image/PixelImage.h"
#include "Collaboration/Session/SessionInk.h"
#include "PromptFiles/PromptFiles.h"

#include <cstdint>
#include <span>
#include <vector>

namespace GameEngine
{
/// Keep strokes in picture coordinates so resizing the editor, letterboxing
/// the preview and rendering the attachment all use the same positions.
class PromptInk
{
public:
    using Point = Mathematics::Vector2;
    using Stroke = Editor::PenStroke;

    bool Begin(Point point, uint32_t color, float width);
    bool Extend(Point point);
    void Undo();
    void Clear();
    bool Empty() const { return m_Strokes.empty(); }
    const std::vector<Stroke>& Strokes() const { return m_Strokes; }

    /// Flatten a fresh copy. The resulting image has no link to the original path.
    PromptFileLoad Apply(const Image::Image8& picture, std::string name,
                         const std::vector<uint32_t>& timesMs, const PromptFile* source = nullptr) const;
    static constexpr uint32_t kRim = 0xff312015;
    static constexpr float kOutline = 0.0034f;

private:
    size_t m_Points = 0;
    std::vector<Stroke> m_Strokes;
};
} // namespace GameEngine
