#include "Engine/Rendering/TexturePaintService.h"

#include "Mathematics/Interpolation.h"
#include "Rendering/Core/CommandList.h"
#include "Rendering/Core/Pipeline/PipelineDescTranslator.h"
#include "Rendering/ShaderCache/ShaderPackageIO.h"

#include <algorithm>
#include <cstring>
#include <string>
#include <utility>

namespace GameEngine::Engine::Renderer
{

using namespace GameEngine::Rendering;

namespace
{

uint64 PackTileKey(const uint32 tileX, const uint32 tileY)
{
    return (static_cast<uint64>(tileY) << 32u) | static_cast<uint64>(tileX);
}

TexturePaintTileRect ResolveTileRect(
    const uint32 canvasWidth,
    const uint32 canvasHeight,
    const TexturePaintTileRect requested)
{
    if (requested.width == 0u || requested.height == 0u)
        return TexturePaintTileRect{0u, 0u, canvasWidth, canvasHeight};

    const uint32 minX = std::min(requested.minX, canvasWidth);
    const uint32 minY = std::min(requested.minY, canvasHeight);
    const uint32 maxX = std::min(minX + requested.width, canvasWidth);
    const uint32 maxY = std::min(minY + requested.height, canvasHeight);
    return TexturePaintTileRect{minX, minY, maxX - minX, maxY - minY};
}

} // namespace

TexturePaintBrushParamsGPU BuildTexturePaintBrushParams(
    const TexturePaintBrushStroke& stroke,
    const uint32 canvasWidth,
    const uint32 canvasHeight,
    const TexturePaintTileRect tile)
{
    const TexturePaintTileRect resolved = ResolveTileRect(canvasWidth, canvasHeight, tile);
    TexturePaintBrushParamsGPU p{};
    p.canvasAndMode = Mathematics::Vector4(
        static_cast<float>(canvasWidth),
        static_cast<float>(canvasHeight),
        static_cast<float>(static_cast<uint32>(stroke.projection)),
        static_cast<float>(static_cast<uint32>(stroke.blend)));
    p.strokeStartAndRadius = Mathematics::Vector4(
        stroke.strokeStart.x,
        stroke.strokeStart.y,
        stroke.strokeStart.z,
        std::max(stroke.radius, 1e-5f));
    p.strokeEndAndHardness = Mathematics::Vector4(
        stroke.strokeEnd.x,
        stroke.strokeEnd.y,
        stroke.strokeEnd.z,
        Math::Clamp01(stroke.hardness));
    p.brushColor = Mathematics::Vector4(
        stroke.color.x,
        stroke.color.y,
        stroke.color.z,
        Math::Clamp01(stroke.color.w));
    p.strokeNormalAndFalloff = Mathematics::Vector4(
        stroke.strokeNormal.x,
        stroke.strokeNormal.y,
        stroke.strokeNormal.z,
        std::max(stroke.normalFalloffExponent, 0.0f));
    p.channelWriteMask = Mathematics::Vector4(
        Math::Clamp01(stroke.channelMask.x),
        Math::Clamp01(stroke.channelMask.y),
        Math::Clamp01(stroke.channelMask.z),
        Math::Clamp01(stroke.channelMask.w));
    p.tileRect = Mathematics::Vector4(
        static_cast<float>(resolved.minX),
        static_cast<float>(resolved.minY),
        static_cast<float>(resolved.width),
        static_cast<float>(resolved.height));
    return p;
}

TexturePaintSeamParamsGPU BuildTexturePaintSeamParams(
    const uint32 canvasWidth,
    const uint32 canvasHeight,
    const TexturePaintTileRect tile)
{
    const TexturePaintTileRect resolved = ResolveTileRect(canvasWidth, canvasHeight, tile);
    TexturePaintSeamParamsGPU p{};
    p.canvasAndOrigin = Mathematics::Vector4(
        static_cast<float>(canvasWidth),
        static_cast<float>(canvasHeight),
        static_cast<float>(resolved.minX),
        static_cast<float>(resolved.minY));
    p.tileSizeAndFlags = Mathematics::Vector4(
        static_cast<float>(resolved.width),
        static_cast<float>(resolved.height),
        0.0f,
        0.0f);
    return p;
}

void TexturePaintTileUndoStack::Configure(
    const uint32 canvasWidth,
    const uint32 canvasHeight,
    const uint32 tileSize,
    const uint32 maxHistory)
{
    m_CanvasWidth = canvasWidth;
    m_CanvasHeight = canvasHeight;
    m_TileSize = std::max(tileSize, 1u);
    m_MaxHistory = std::max(maxHistory, 1u);
    Clear();
}

void TexturePaintTileUndoStack::Clear()
{
    m_InStroke = false;
    m_ActiveStroke.tiles.clear();
    m_ActiveTileKeys.clear();
    m_UndoStack.clear();
    m_RedoStack.clear();
}

void TexturePaintTileUndoStack::BeginStroke()
{
    m_InStroke = true;
    m_ActiveStroke.tiles.clear();
    m_ActiveTileKeys.clear();
}

void TexturePaintTileUndoStack::CaptureTileBeforeWrite(
    const uint32 tileX,
    const uint32 tileY,
    const std::span<const Mathematics::Vector4> canvasTexels)
{
    if (!m_InStroke || m_CanvasWidth == 0u || m_CanvasHeight == 0u)
        return;

    const uint32 originX = tileX * m_TileSize;
    const uint32 originY = tileY * m_TileSize;
    if (originX >= m_CanvasWidth || originY >= m_CanvasHeight)
        return;

    const uint64 key = PackTileKey(tileX, tileY);
    if (std::find(m_ActiveTileKeys.begin(), m_ActiveTileKeys.end(), key) != m_ActiveTileKeys.end())
        return;

    const uint32 tileW = std::min(m_TileSize, m_CanvasWidth - originX);
    const uint32 tileH = std::min(m_TileSize, m_CanvasHeight - originY);

    TileEntry entry{};
    entry.tileX = tileX;
    entry.tileY = tileY;
    entry.width = tileW;
    entry.height = tileH;
    CopyRectFromCanvas(tileX, tileY, tileW, tileH, canvasTexels, entry.beforeTexels);

    m_ActiveTileKeys.push_back(key);
    m_ActiveStroke.tiles.push_back(std::move(entry));
}

bool TexturePaintTileUndoStack::CommitStroke(const std::span<const Mathematics::Vector4> finalCanvasTexels)
{
    if (!m_InStroke)
        return false;

    m_InStroke = false;
    if (m_ActiveStroke.tiles.empty())
    {
        m_ActiveTileKeys.clear();
        return false;
    }

    for (TileEntry& tile : m_ActiveStroke.tiles)
        CopyRectFromCanvas(tile.tileX, tile.tileY, tile.width, tile.height, finalCanvasTexels, tile.afterTexels);

    if (m_UndoStack.size() >= m_MaxHistory)
        m_UndoStack.erase(m_UndoStack.begin());

    m_UndoStack.push_back(std::move(m_ActiveStroke));
    m_ActiveStroke.tiles.clear();
    m_ActiveTileKeys.clear();
    m_RedoStack.clear();
    return true;
}

bool TexturePaintTileUndoStack::Undo(const std::span<Mathematics::Vector4> ioCanvasTexels)
{
    if (m_UndoStack.empty())
        return false;

    StrokeRecord record = std::move(m_UndoStack.back());
    m_UndoStack.pop_back();

    for (const TileEntry& tile : record.tiles)
        WriteRectToCanvas(tile, tile.beforeTexels, ioCanvasTexels);

    m_RedoStack.push_back(std::move(record));
    return true;
}

bool TexturePaintTileUndoStack::Redo(const std::span<Mathematics::Vector4> ioCanvasTexels)
{
    if (m_RedoStack.empty())
        return false;

    StrokeRecord record = std::move(m_RedoStack.back());
    m_RedoStack.pop_back();

    for (const TileEntry& tile : record.tiles)
        WriteRectToCanvas(tile, tile.afterTexels, ioCanvasTexels);

    m_UndoStack.push_back(std::move(record));
    return true;
}

uint32 TexturePaintTileUndoStack::UndoCount() const
{
    return static_cast<uint32>(m_UndoStack.size());
}

uint32 TexturePaintTileUndoStack::RedoCount() const
{
    return static_cast<uint32>(m_RedoStack.size());
}

void TexturePaintTileUndoStack::CopyRectFromCanvas(
    const uint32 tileX,
    const uint32 tileY,
    const uint32 tileW,
    const uint32 tileH,
    const std::span<const Mathematics::Vector4> canvasTexels,
    std::vector<Mathematics::Vector4>& outTile) const
{
    const size_t required = static_cast<size_t>(m_CanvasWidth) * static_cast<size_t>(m_CanvasHeight);
    if (canvasTexels.size() < required)
        return;

    outTile.resize(static_cast<size_t>(tileW) * static_cast<size_t>(tileH));
    const uint32 originX = tileX * m_TileSize;
    const uint32 originY = tileY * m_TileSize;
    for (uint32 row = 0u; row < tileH; ++row)
    {
        const size_t srcOffset = static_cast<size_t>(originY + row) * m_CanvasWidth + originX;
        const size_t dstOffset = static_cast<size_t>(row) * tileW;
        std::copy_n(canvasTexels.data() + srcOffset, tileW, outTile.data() + dstOffset);
    }
}

void TexturePaintTileUndoStack::WriteRectToCanvas(
    const TileEntry& tile,
    const std::span<const Mathematics::Vector4> srcTile,
    const std::span<Mathematics::Vector4> ioCanvasTexels) const
{
    const size_t required = static_cast<size_t>(m_CanvasWidth) * static_cast<size_t>(m_CanvasHeight);
    if (ioCanvasTexels.size() < required || srcTile.size() < static_cast<size_t>(tile.width) * tile.height)
        return;

    const uint32 originX = tile.tileX * m_TileSize;
    const uint32 originY = tile.tileY * m_TileSize;
    for (uint32 row = 0u; row < tile.height; ++row)
    {
        const size_t dstOffset = static_cast<size_t>(originY + row) * m_CanvasWidth + originX;
        const size_t srcOffset = static_cast<size_t>(row) * tile.width;
        std::copy_n(srcTile.data() + srcOffset, tile.width, ioCanvasTexels.data() + dstOffset);
    }
}

TexturePaintPass::~TexturePaintPass()
{
    Shutdown();
}

void TexturePaintPass::Shutdown()
{
    m_BrushPipe = {};
    m_DilatePipe = {};
    m_BrushLayout = {};
    m_DilateLayout = {};
    m_Device = nullptr;
    m_Initialized = false;
}

bool TexturePaintPass::Initialize(IDevice& device)
{
    Shutdown();
    m_Device = &device;

    m_BrushLayout = {};
    m_BrushLayout.bindings = {
        {0u, DescriptorType::StorageBuffer, 1u, kShaderStageCompute},
        {1u, DescriptorType::StorageBuffer, 1u, kShaderStageCompute},
        {2u, DescriptorType::StorageBuffer, 1u, kShaderStageCompute},
        {3u, DescriptorType::StorageBuffer, 1u, kShaderStageCompute},
        {4u, DescriptorType::StorageBuffer, 1u, kShaderStageCompute},
    };
    m_BrushLayout.bindings[0].storageReadOnly = true;
    m_BrushLayout.bindings[1].storageReadOnly = true;
    m_BrushLayout.bindings[2].storageReadOnly = true;
    m_BrushLayout.bindings[4].storageReadOnly = true;
    m_BrushLayout.debugName = "TexturePaintBrush.Set0";

    m_DilateLayout = {};
    m_DilateLayout.bindings = {
        {0u, DescriptorType::StorageBuffer, 1u, kShaderStageCompute},
        {1u, DescriptorType::StorageBuffer, 1u, kShaderStageCompute},
        {2u, DescriptorType::StorageBuffer, 1u, kShaderStageCompute},
        {3u, DescriptorType::StorageBuffer, 1u, kShaderStageCompute},
        {4u, DescriptorType::StorageBuffer, 1u, kShaderStageCompute},
    };
    m_DilateLayout.bindings[0].storageReadOnly = true;
    m_DilateLayout.bindings[1].storageReadOnly = true;
    m_DilateLayout.bindings[4].storageReadOnly = true;
    m_DilateLayout.debugName = "TexturePaintDilate.Set0";

    std::vector<uint8_t> brushCs;
    std::vector<uint8_t> dilateCs;
    const std::pair<const char*, std::vector<uint8_t>*> stages[] = {
        {"Shaders/texture_paint_brush.shaderpkg", &brushCs},
        {"Shaders/texture_paint_seam_dilate.shaderpkg", &dilateCs},
    };
    for (const auto& [pkgPath, outBytes] : stages)
    {
        ShaderPackage pkg{};
        std::string err;
        if (!LoadShaderPkg(pkgPath, device.PreferredShaderSource(), pkg, &err))
        {
            Shutdown();
            return false;
        }
        const auto it = pkg.stageBytes.find("cs");
        if (it == pkg.stageBytes.end() || it->second.empty())
        {
            Shutdown();
            return false;
        }
        *outBytes = it->second;
    }

    PipelineDesc bp{};
    bp.type = PipelineType::Compute;
    bp.computeShader = std::move(brushCs);
    bp.descriptorSetLayouts.push_back(m_BrushLayout);
    bp.debugName = "TexturePaintBrush";
    m_BrushPipe = PipelineDescTranslator::InternCompute(device, bp);

    PipelineDesc dp{};
    dp.type = PipelineType::Compute;
    dp.computeShader = std::move(dilateCs);
    dp.descriptorSetLayouts.push_back(m_DilateLayout);
    dp.debugName = "TexturePaintSeamDilate";
    m_DilatePipe = PipelineDescTranslator::InternCompute(device, dp);

    m_Initialized = m_BrushPipe.IsValid() && m_DilatePipe.IsValid();
    if (!m_Initialized)
        Shutdown();
    return m_Initialized;
}

bool TexturePaintPass::DeclareBrushStroke(
    RenderGraph::RGFrame& frame,
    const RenderGraph::RGBuffer worldPosMaskBuf,
    const RenderGraph::RGBuffer worldNormalBuf,
    const RenderGraph::RGBuffer srcCanvasBuf,
    const RenderGraph::RGBuffer dstCanvasBuf,
    const TexturePaintBrushParamsGPU& params) const
{
    if (!m_Initialized || !m_Device || !worldPosMaskBuf.IsValid() || !worldNormalBuf.IsValid() ||
        !srcCanvasBuf.IsValid() || !dstCanvasBuf.IsValid())
        return false;

    const uint32 width = static_cast<uint32>(params.canvasAndMode.x);
    const uint32 height = static_cast<uint32>(params.canvasAndMode.y);
    if (width == 0u || height == 0u)
        return false;

    const RenderGraph::RGUploadRing::Alloc paramUpload = frame.AllocUpload(sizeof(TexturePaintBrushParamsGPU));
    if (!paramUpload.Valid())
        return false;
    std::memcpy(paramUpload.Ptr, &params, sizeof(TexturePaintBrushParamsGPU));

    const RenderGraph::RGPass pass = frame.AddPass(
        "TexturePaintBrush",
        static_cast<int32_t>(PassPhase::kEarlySetup),
        [this, worldPosMaskBuf, worldNormalBuf, srcCanvasBuf, dstCanvasBuf](RenderGraph::RGPassBuilder& builder)
        {
            builder.UsePipeline(m_BrushPipe);
            builder.Read(worldPosMaskBuf, RenderGraph::RGBufferRead::Storage);
            builder.Read(worldNormalBuf, RenderGraph::RGBufferRead::Storage);
            builder.Read(srcCanvasBuf, RenderGraph::RGBufferRead::Storage);
            builder.Write(dstCanvasBuf, RenderGraph::RGBufferWrite::Storage);
        },
        [this, worldPosMaskBuf, worldNormalBuf, srcCanvasBuf, dstCanvasBuf, paramUpload, width, height](
            RenderGraph::RGContext& ctx)
        {
            if (!ctx.Cmd)
                return;

            const PipelineHandle pipe = ctx.GetOrCreatePipelineVariant(m_BrushPipe);
            const BufferHandle posH = ctx.GetBuffer(worldPosMaskBuf);
            const BufferHandle normH = ctx.GetBuffer(worldNormalBuf);
            const BufferHandle srcH = ctx.GetBuffer(srcCanvasBuf);
            const BufferHandle dstH = ctx.GetBuffer(dstCanvasBuf);
            if (!pipe.IsValid() || !posH.IsValid() || !normH.IsValid() || !srcH.IsValid() || !dstH.IsValid())
                return;

            DescriptorSetDesc dsDesc{};
            dsDesc.layout = m_BrushLayout;
            dsDesc.transient = true;
            dsDesc.debugName = "TexturePaintBrush.DS0";
            const DescriptorSetHandle ds = m_Device->CreateDescriptorSet(dsDesc);
            if (!ds.IsValid())
                return;

            m_Device->UpdateStorageBufferBinding(ds, 0u, posH, 0u, 0u);
            m_Device->UpdateStorageBufferBinding(ds, 1u, normH, 0u, 0u);
            m_Device->UpdateStorageBufferBinding(ds, 2u, srcH, 0u, 0u);
            m_Device->UpdateStorageBufferBinding(ds, 3u, dstH, 0u, 0u);
            m_Device->UpdateStorageBufferBinding(ds, 4u, paramUpload.Buffer, paramUpload.Offset,
                                                 sizeof(TexturePaintBrushParamsGPU));

            ctx.Cmd->SetPipeline(pipe);
            ctx.Cmd->BindDescriptorSet(0u, ds, pipe);
            ctx.Cmd->Dispatch((width + 7u) / 8u, (height + 7u) / 8u, 1u);
        });
    return pass.IsValid();
}

bool TexturePaintPass::DeclareSeamDilate(
    RenderGraph::RGFrame& frame,
    const RenderGraph::RGBuffer srcColorBuf,
    const RenderGraph::RGBuffer srcMaskBuf,
    const RenderGraph::RGBuffer dstColorBuf,
    const RenderGraph::RGBuffer dstMaskBuf,
    const TexturePaintSeamParamsGPU& params) const
{
    if (!m_Initialized || !m_Device || !srcColorBuf.IsValid() || !srcMaskBuf.IsValid() ||
        !dstColorBuf.IsValid() || !dstMaskBuf.IsValid())
        return false;

    const uint32 width = static_cast<uint32>(params.canvasAndOrigin.x);
    const uint32 height = static_cast<uint32>(params.canvasAndOrigin.y);
    if (width == 0u || height == 0u)
        return false;

    const RenderGraph::RGUploadRing::Alloc paramUpload = frame.AllocUpload(sizeof(TexturePaintSeamParamsGPU));
    if (!paramUpload.Valid())
        return false;
    std::memcpy(paramUpload.Ptr, &params, sizeof(TexturePaintSeamParamsGPU));

    const RenderGraph::RGPass pass = frame.AddPass(
        "TexturePaintSeamDilate",
        static_cast<int32_t>(PassPhase::kEarlySetup) + 1,
        [this, srcColorBuf, srcMaskBuf, dstColorBuf, dstMaskBuf](RenderGraph::RGPassBuilder& builder)
        {
            builder.UsePipeline(m_DilatePipe);
            builder.Read(srcColorBuf, RenderGraph::RGBufferRead::Storage);
            builder.Read(srcMaskBuf, RenderGraph::RGBufferRead::Storage);
            builder.Write(dstColorBuf, RenderGraph::RGBufferWrite::Storage);
            builder.Write(dstMaskBuf, RenderGraph::RGBufferWrite::Storage);
        },
        [this, srcColorBuf, srcMaskBuf, dstColorBuf, dstMaskBuf, paramUpload, width, height](
            RenderGraph::RGContext& ctx)
        {
            if (!ctx.Cmd)
                return;

            const PipelineHandle pipe = ctx.GetOrCreatePipelineVariant(m_DilatePipe);
            const BufferHandle srcCH = ctx.GetBuffer(srcColorBuf);
            const BufferHandle srcMH = ctx.GetBuffer(srcMaskBuf);
            const BufferHandle dstCH = ctx.GetBuffer(dstColorBuf);
            const BufferHandle dstMH = ctx.GetBuffer(dstMaskBuf);
            if (!pipe.IsValid() || !srcCH.IsValid() || !srcMH.IsValid() || !dstCH.IsValid() || !dstMH.IsValid())
                return;

            DescriptorSetDesc dsDesc{};
            dsDesc.layout = m_DilateLayout;
            dsDesc.transient = true;
            dsDesc.debugName = "TexturePaintDilate.DS0";
            const DescriptorSetHandle ds = m_Device->CreateDescriptorSet(dsDesc);
            if (!ds.IsValid())
                return;

            m_Device->UpdateStorageBufferBinding(ds, 0u, srcCH, 0u, 0u);
            m_Device->UpdateStorageBufferBinding(ds, 1u, srcMH, 0u, 0u);
            m_Device->UpdateStorageBufferBinding(ds, 2u, dstCH, 0u, 0u);
            m_Device->UpdateStorageBufferBinding(ds, 3u, dstMH, 0u, 0u);
            m_Device->UpdateStorageBufferBinding(ds, 4u, paramUpload.Buffer, paramUpload.Offset,
                                                 sizeof(TexturePaintSeamParamsGPU));

            ctx.Cmd->SetPipeline(pipe);
            ctx.Cmd->BindDescriptorSet(0u, ds, pipe);
            ctx.Cmd->Dispatch((width + 7u) / 8u, (height + 7u) / 8u, 1u);
        });
    return pass.IsValid();
}

} // namespace GameEngine::Engine::Renderer
