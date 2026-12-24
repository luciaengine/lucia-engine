#include "Sprite2D/PixelCanvas.h"

#include "Image/Encode.h"
#include "Sprite2D/SpriteFrames.h"

#include <algorithm>
#include <cmath>
#include <cstdlib>
#include <queue>
#include <system_error>

namespace GameEngine::Sprite2D
{

namespace
{

void BlendPixelOver(uint8* dst, uint8 sr, uint8 sg, uint8 sb, float32 sa)
{
    const float32 da = static_cast<float32>(dst[3]) / 255.0f;
    const float32 outA = sa + da * (1.0f - sa);
    if (outA <= 1e-6f)
    {
        dst[0] = dst[1] = dst[2] = dst[3] = 0u;
        return;
    }
    const float32 invOutA = 1.0f / outA;
    for (int c = 0; c < 3; ++c)
    {
        const float32 srcC = static_cast<float32>(c == 0 ? sr : (c == 1 ? sg : sb)) / 255.0f;
        const float32 dstC = static_cast<float32>(dst[c]) / 255.0f;
        const float32 outC = (srcC * sa + dstC * da * (1.0f - sa)) * invOutA;
        dst[c] = static_cast<uint8>(std::clamp(std::lround(outC * 255.0f), 0l, 255l));
    }
    dst[3] = static_cast<uint8>(std::clamp(std::lround(outA * 255.0f), 0l, 255l));
}

} // namespace

PixelCanvas::PixelCanvas(uint32 width, uint32 height)
{
    InitDefaultPalette();
    Reset(width, height);
}

void PixelCanvas::InitDefaultPalette()
{
    m_Palette = {
        {0, 0, 0, 255},       {255, 255, 255, 255}, {235, 64, 52, 255},  {255, 165, 0, 255},
        {255, 224, 64, 255},  {76, 175, 80, 255},   {33, 150, 243, 255}, {156, 39, 176, 255},
        {121, 85, 72, 255},   {96, 125, 139, 255},  {255, 192, 203, 255},{0, 188, 212, 255},
        {139, 195, 74, 255},  {255, 87, 34, 255},   {63, 81, 181, 255},  {0, 0, 0, 0},
    };
}

void PixelCanvas::Reset(uint32 width, uint32 height)
{
    m_Width = std::max(1u, width);
    m_Height = std::max(1u, height);
    m_Frames.clear();
    m_UndoStack.clear();
    m_RedoStack.clear();
    m_InStroke = false;

    PixelFrame frame;
    PixelLayer base;
    base.Name = "Layer 1";
    base.Visible = true;
    base.Opacity = 1.0f;
    base.Pixels.assign(static_cast<size_t>(m_Width) * m_Height * 4u, 0u);
    frame.Layers.push_back(std::move(base));
    m_Frames.push_back(std::move(frame));
    m_ActiveFrame = 0;
    m_ActiveLayer = 0;
}

bool PixelCanvas::SetActiveFrame(size_t index)
{
    if (index >= m_Frames.size())
        return false;
    m_ActiveFrame = index;
    if (m_ActiveLayer >= m_Frames[m_ActiveFrame].Layers.size())
        m_ActiveLayer = m_Frames[m_ActiveFrame].Layers.empty() ? 0 : m_Frames[m_ActiveFrame].Layers.size() - 1;
    return true;
}

size_t PixelCanvas::AddFrame(float32 durationSeconds)
{
    PushUndoSnapshot();
    PixelFrame frame;
    frame.DurationSeconds = std::max(0.01f, durationSeconds);
    PixelLayer base;
    base.Name = "Layer 1";
    base.Pixels.assign(static_cast<size_t>(m_Width) * m_Height * 4u, 0u);
    frame.Layers.push_back(std::move(base));
    m_Frames.push_back(std::move(frame));
    m_ActiveFrame = m_Frames.size() - 1;
    m_ActiveLayer = 0;
    return m_ActiveFrame;
}

size_t PixelCanvas::DuplicateActiveFrame()
{
    PushUndoSnapshot();
    PixelFrame copy = m_Frames[m_ActiveFrame];
    const size_t insertIndex = m_ActiveFrame + 1;
    m_Frames.insert(m_Frames.begin() + static_cast<std::ptrdiff_t>(insertIndex), std::move(copy));
    m_ActiveFrame = insertIndex;
    return m_ActiveFrame;
}

bool PixelCanvas::RemoveFrame(size_t index)
{
    if (m_Frames.size() <= 1 || index >= m_Frames.size())
        return false;
    PushUndoSnapshot();
    m_Frames.erase(m_Frames.begin() + static_cast<std::ptrdiff_t>(index));
    if (m_ActiveFrame >= m_Frames.size())
        m_ActiveFrame = m_Frames.size() - 1;
    if (m_ActiveLayer >= m_Frames[m_ActiveFrame].Layers.size())
        m_ActiveLayer = m_Frames[m_ActiveFrame].Layers.size() - 1;
    return true;
}

PixelFrame* PixelCanvas::ActiveFrame()
{
    return m_ActiveFrame < m_Frames.size() ? &m_Frames[m_ActiveFrame] : nullptr;
}

const PixelFrame* PixelCanvas::ActiveFrame() const
{
    return m_ActiveFrame < m_Frames.size() ? &m_Frames[m_ActiveFrame] : nullptr;
}

bool PixelCanvas::SetActiveLayer(size_t index)
{
    const auto* frame = ActiveFrame();
    if (!frame || index >= frame->Layers.size())
        return false;
    m_ActiveLayer = index;
    return true;
}

size_t PixelCanvas::AddLayer(const std::string& name)
{
    auto* frame = ActiveFrame();
    if (!frame)
        return 0;
    PushUndoSnapshot();
    PixelLayer layer;
    layer.Name = name.empty() ? ("Layer " + std::to_string(frame->Layers.size() + 1)) : name;
    layer.Pixels.assign(static_cast<size_t>(m_Width) * m_Height * 4u, 0u);
    frame->Layers.push_back(std::move(layer));
    m_ActiveLayer = frame->Layers.size() - 1;
    return m_ActiveLayer;
}

bool PixelCanvas::RemoveLayer(size_t index)
{
    auto* frame = ActiveFrame();
    if (!frame || frame->Layers.size() <= 1 || index >= frame->Layers.size())
        return false;
    PushUndoSnapshot();
    frame->Layers.erase(frame->Layers.begin() + static_cast<std::ptrdiff_t>(index));
    if (m_ActiveLayer >= frame->Layers.size())
        m_ActiveLayer = frame->Layers.size() - 1;
    return true;
}

bool PixelCanvas::SetLayerVisible(size_t index, bool visible)
{
    auto* frame = ActiveFrame();
    if (!frame || index >= frame->Layers.size())
        return false;
    frame->Layers[index].Visible = visible;
    return true;
}

bool PixelCanvas::SetLayerOpacity(size_t index, float32 opacity)
{
    auto* frame = ActiveFrame();
    if (!frame || index >= frame->Layers.size())
        return false;
    frame->Layers[index].Opacity = std::clamp(opacity, 0.0f, 1.0f);
    return true;
}

PixelLayer* PixelCanvas::ActiveLayer()
{
    auto* frame = ActiveFrame();
    return (frame && m_ActiveLayer < frame->Layers.size()) ? &frame->Layers[m_ActiveLayer] : nullptr;
}

const PixelLayer* PixelCanvas::ActiveLayer() const
{
    const auto* frame = ActiveFrame();
    return (frame && m_ActiveLayer < frame->Layers.size()) ? &frame->Layers[m_ActiveLayer] : nullptr;
}

void PixelCanvas::PushUndoSnapshot()
{
    if (m_UndoStack.size() >= kMaxUndoSnapshots)
        m_UndoStack.erase(m_UndoStack.begin());
    m_UndoStack.push_back({m_Frames, m_ActiveFrame, m_ActiveLayer});
    m_RedoStack.clear();
}

void PixelCanvas::BeginStroke()
{
    if (m_InStroke)
        return;
    PushUndoSnapshot();
    m_InStroke = true;
}

void PixelCanvas::EndStroke()
{
    m_InStroke = false;
}

bool PixelCanvas::Undo()
{
    if (m_UndoStack.empty())
        return false;
    m_RedoStack.push_back({m_Frames, m_ActiveFrame, m_ActiveLayer});
    Snapshot prev = std::move(m_UndoStack.back());
    m_UndoStack.pop_back();
    m_Frames = std::move(prev.Frames);
    m_ActiveFrame = std::min(prev.ActiveFrame, m_Frames.size() - 1);
    m_ActiveLayer = std::min(prev.ActiveLayer, m_Frames[m_ActiveFrame].Layers.size() - 1);
    m_InStroke = false;
    return true;
}

bool PixelCanvas::Redo()
{
    if (m_RedoStack.empty())
        return false;
    m_UndoStack.push_back({m_Frames, m_ActiveFrame, m_ActiveLayer});
    Snapshot next = std::move(m_RedoStack.back());
    m_RedoStack.pop_back();
    m_Frames = std::move(next.Frames);
    m_ActiveFrame = std::min(next.ActiveFrame, m_Frames.size() - 1);
    m_ActiveLayer = std::min(next.ActiveLayer, m_Frames[m_ActiveFrame].Layers.size() - 1);
    m_InStroke = false;
    return true;
}

void PixelCanvas::PlotSingleRaw(PixelLayer& layer, int32 x, int32 y, const PixelColor& color)
{
    if (x < 0 || y < 0 || static_cast<uint32>(x) >= m_Width || static_cast<uint32>(y) >= m_Height)
        return;
    const size_t idx = (static_cast<size_t>(y) * m_Width + static_cast<size_t>(x)) * 4u;
    layer.Pixels[idx + 0] = color.R;
    layer.Pixels[idx + 1] = color.G;
    layer.Pixels[idx + 2] = color.B;
    layer.Pixels[idx + 3] = color.A;
}

void PixelCanvas::PlotWithSymmetry(PixelLayer& layer, int32 x, int32 y, const PixelColor& color)
{
    PlotSingleRaw(layer, x, y, color);
    const int32 mx = static_cast<int32>(m_Width) - 1 - x;
    const int32 my = static_cast<int32>(m_Height) - 1 - y;
    if (m_Symmetry == PixelSymmetry::Horizontal || m_Symmetry == PixelSymmetry::Both)
        PlotSingleRaw(layer, mx, y, color);
    if (m_Symmetry == PixelSymmetry::Vertical || m_Symmetry == PixelSymmetry::Both)
        PlotSingleRaw(layer, x, my, color);
    if (m_Symmetry == PixelSymmetry::Both)
        PlotSingleRaw(layer, mx, my, color);
}

void PixelCanvas::PlotPixel(int32 x, int32 y, const PixelColor& color, bool recordUndo)
{
    auto* layer = ActiveLayer();
    if (!layer)
        return;
    if (recordUndo && !m_InStroke)
        PushUndoSnapshot();
    PlotWithSymmetry(*layer, x, y, color);
}

void PixelCanvas::DrawLine(int32 x0, int32 y0, int32 x1, int32 y1, const PixelColor& color, bool recordUndo)
{
    auto* layer = ActiveLayer();
    if (!layer)
        return;
    if (recordUndo && !m_InStroke)
        PushUndoSnapshot();

    int32 dx = std::abs(x1 - x0);
    int32 sx = x0 < x1 ? 1 : -1;
    int32 dy = -std::abs(y1 - y0);
    int32 sy = y0 < y1 ? 1 : -1;
    int32 err = dx + dy;

    while (true)
    {
        PlotWithSymmetry(*layer, x0, y0, color);
        if (x0 == x1 && y0 == y1)
            break;
        const int32 e2 = 2 * err;
        if (e2 >= dy)
        {
            err += dy;
            x0 += sx;
        }
        if (e2 <= dx)
        {
            err += dx;
            y0 += sy;
        }
    }
}

void PixelCanvas::DrawRect(int32 x0, int32 y0, int32 x1, int32 y1, const PixelColor& color, bool filled, bool recordUndo)
{
    auto* layer = ActiveLayer();
    if (!layer)
        return;
    if (recordUndo && !m_InStroke)
        PushUndoSnapshot();

    const int32 minX = std::min(x0, x1);
    const int32 maxX = std::max(x0, x1);
    const int32 minY = std::min(y0, y1);
    const int32 maxY = std::max(y0, y1);
    for (int32 y = minY; y <= maxY; ++y)
    {
        for (int32 x = minX; x <= maxX; ++x)
        {
            if (filled || x == minX || x == maxX || y == minY || y == maxY)
                PlotWithSymmetry(*layer, x, y, color);
        }
    }
}

uint32 PixelCanvas::FloodFill(int32 x, int32 y, const PixelColor& color, bool recordUndo)
{
    auto* layer = ActiveLayer();
    if (!layer || x < 0 || y < 0 || static_cast<uint32>(x) >= m_Width || static_cast<uint32>(y) >= m_Height)
        return 0;

    const PixelColor target = GetLayerPixel(m_ActiveFrame, m_ActiveLayer, x, y);
    if (target == color)
        return 0;

    if (recordUndo && !m_InStroke)
        PushUndoSnapshot();

    uint32 filledCount = 0;
    std::queue<std::pair<int32, int32>> queue;
    std::vector<uint8> visited(static_cast<size_t>(m_Width) * m_Height, 0u);
    queue.push({x, y});
    visited[static_cast<size_t>(y) * m_Width + static_cast<size_t>(x)] = 1u;

    while (!queue.empty())
    {
        const auto [cx, cy] = queue.front();
        queue.pop();
        if (GetLayerPixel(m_ActiveFrame, m_ActiveLayer, cx, cy) != target)
            continue;
        PlotWithSymmetry(*layer, cx, cy, color);
        ++filledCount;

        constexpr int32 kDx[4] = {-1, 1, 0, 0};
        constexpr int32 kDy[4] = {0, 0, -1, 1};
        for (int d = 0; d < 4; ++d)
        {
            const int32 nx = cx + kDx[d];
            const int32 ny = cy + kDy[d];
            if (nx < 0 || ny < 0 || static_cast<uint32>(nx) >= m_Width || static_cast<uint32>(ny) >= m_Height)
                continue;
            const size_t vi = static_cast<size_t>(ny) * m_Width + static_cast<size_t>(nx);
            if (!visited[vi])
            {
                visited[vi] = 1u;
                queue.push({nx, ny});
            }
        }
    }
    return filledCount;
}

PixelColor PixelCanvas::GetLayerPixel(size_t frameIndex, size_t layerIndex, int32 x, int32 y) const
{
    if (frameIndex >= m_Frames.size() || layerIndex >= m_Frames[frameIndex].Layers.size())
        return {0, 0, 0, 0};
    if (x < 0 || y < 0 || static_cast<uint32>(x) >= m_Width || static_cast<uint32>(y) >= m_Height)
        return {0, 0, 0, 0};
    const auto& pixels = m_Frames[frameIndex].Layers[layerIndex].Pixels;
    const size_t idx = (static_cast<size_t>(y) * m_Width + static_cast<size_t>(x)) * 4u;
    return {pixels[idx + 0], pixels[idx + 1], pixels[idx + 2], pixels[idx + 3]};
}

PixelColor PixelCanvas::SamplePixel(size_t frameIndex, int32 x, int32 y) const
{
    if (frameIndex >= m_Frames.size() || x < 0 || y < 0 || static_cast<uint32>(x) >= m_Width || static_cast<uint32>(y) >= m_Height)
        return {0, 0, 0, 0};
    std::vector<uint8> comp;
    CompositeFrame(frameIndex, comp);
    const size_t idx = (static_cast<size_t>(y) * m_Width + static_cast<size_t>(x)) * 4u;
    return {comp[idx + 0], comp[idx + 1], comp[idx + 2], comp[idx + 3]};
}

void PixelCanvas::AddPaletteColor(const PixelColor& color)
{
    m_Palette.push_back(color);
}

bool PixelCanvas::RemovePaletteColor(size_t index)
{
    if (index >= m_Palette.size())
        return false;
    m_Palette.erase(m_Palette.begin() + static_cast<std::ptrdiff_t>(index));
    return true;
}

void PixelCanvas::CompositeFrame(size_t frameIndex, std::vector<uint8>& outRgba) const
{
    outRgba.assign(static_cast<size_t>(m_Width) * m_Height * 4u, 0u);
    if (frameIndex >= m_Frames.size())
        return;

    const size_t pixelCount = static_cast<size_t>(m_Width) * m_Height;
    for (const auto& layer : m_Frames[frameIndex].Layers)
    {
        if (!layer.Visible || layer.Opacity <= 0.0f)
            continue;
        for (size_t p = 0; p < pixelCount; ++p)
        {
            const size_t idx = p * 4u;
            const float32 sa = (static_cast<float32>(layer.Pixels[idx + 3]) / 255.0f) * layer.Opacity;
            if (sa <= 0.0f)
                continue;
            BlendPixelOver(&outRgba[idx], layer.Pixels[idx + 0], layer.Pixels[idx + 1], layer.Pixels[idx + 2], sa);
        }
    }
}

void PixelCanvas::CompositeWithOnionSkin(size_t frameIndex,
                                         bool showPrevious,
                                         bool showNext,
                                         float32 onionAlpha,
                                         std::vector<uint8>& outRgba) const
{
    const size_t pixelCount = static_cast<size_t>(m_Width) * m_Height;
    outRgba.assign(pixelCount * 4u, 0u);
    const float32 alphaScale = std::clamp(onionAlpha, 0.0f, 1.0f);

    if (showPrevious && frameIndex > 0 && frameIndex - 1 < m_Frames.size() && alphaScale > 0.0f)
    {
        std::vector<uint8> prev;
        CompositeFrame(frameIndex - 1, prev);
        for (size_t p = 0; p < pixelCount; ++p)
        {
            const size_t idx = p * 4u;
            const float32 sa = (static_cast<float32>(prev[idx + 3]) / 255.0f) * alphaScale;
            if (sa > 0.0f)
                BlendPixelOver(&outRgba[idx], 64u, 180u, 255u, sa); // cool cyan tint
        }
    }

    if (showNext && frameIndex + 1 < m_Frames.size() && alphaScale > 0.0f)
    {
        std::vector<uint8> next;
        CompositeFrame(frameIndex + 1, next);
        for (size_t p = 0; p < pixelCount; ++p)
        {
            const size_t idx = p * 4u;
            const float32 sa = (static_cast<float32>(next[idx + 3]) / 255.0f) * alphaScale;
            if (sa > 0.0f)
                BlendPixelOver(&outRgba[idx], 120u, 235u, 110u, sa); // warm green tint
        }
    }

    if (frameIndex < m_Frames.size())
    {
        std::vector<uint8> current;
        CompositeFrame(frameIndex, current);
        for (size_t p = 0; p < pixelCount; ++p)
        {
            const size_t idx = p * 4u;
            const float32 sa = static_cast<float32>(current[idx + 3]) / 255.0f;
            if (sa > 0.0f)
                BlendPixelOver(&outRgba[idx], current[idx + 0], current[idx + 1], current[idx + 2], sa);
        }
    }
}

bool PixelCanvas::ExportFramePng(size_t frameIndex, const std::filesystem::path& pngPath) const
{
    if (frameIndex >= m_Frames.size() || pngPath.empty())
        return false;
    std::vector<uint8> comp;
    CompositeFrame(frameIndex, comp);
    std::error_code ec;
    if (pngPath.has_parent_path())
        std::filesystem::create_directories(pngPath.parent_path(), ec);
    return Image::WritePngFile(pngPath, comp, m_Width, m_Height);
}

bool PixelCanvas::ExportToSpriteFrames(const std::filesystem::path& atlasPngPath,
                                       const std::filesystem::path& spriteFramesPath,
                                       const std::string& animName,
                                       const GUID& sheetGuid,
                                       const AtlasPackOptions& packOptions) const
{
    if (m_Frames.empty() || atlasPngPath.empty() || spriteFramesPath.empty())
        return false;

    std::vector<AtlasPackInput> inputs;
    inputs.reserve(m_Frames.size());
    for (size_t i = 0; i < m_Frames.size(); ++i)
    {
        AtlasPackInput input;
        input.Name = "frame_" + std::to_string(i);
        input.DurationSeconds = m_Frames[i].DurationSeconds;
        input.Image.Width = m_Width;
        input.Image.Height = m_Height;
        input.Image.Channels = 4;
        input.Image.Valid = true;
        CompositeFrame(i, input.Image.Pixels);
        inputs.push_back(std::move(input));
    }

    const AtlasPackResult packed = PackSpriteAtlas(inputs, packOptions);
    if (!packed.Success)
        return false;

    std::error_code ec;
    if (atlasPngPath.has_parent_path())
        std::filesystem::create_directories(atlasPngPath.parent_path(), ec);
    if (!Image::WritePngFile(atlasPngPath, packed.AtlasImage.Pixels, packed.AtlasImage.Width, packed.AtlasImage.Height))
        return false;

    SpriteFrames asset(GUID::Null(), spriteFramesPath);
    asset.AddOrReplaceAnimation(
        BuildAnimationFromPackedAtlas(animName.empty() ? std::string("default") : animName, true, sheetGuid, packed.Entries));
    if (spriteFramesPath.has_parent_path())
        std::filesystem::create_directories(spriteFramesPath.parent_path(), ec);
    return asset.SaveToFile(spriteFramesPath);
}

} // namespace GameEngine::Sprite2D
