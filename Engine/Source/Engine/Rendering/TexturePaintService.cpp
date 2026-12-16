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

bool UploadTexelSpanToBuffer(
    RenderGraph::RGFrame& frame,
    const RenderGraph::RGBuffer dstRG,
    const std::span<const Mathematics::Vector4> src,
    const char* passName)
{
    if (!dstRG.IsValid() || src.empty())
        return false;

    const size_t bytes = src.size() * sizeof(Mathematics::Vector4);
    const RenderGraph::RGUploadRing::Alloc upload = frame.AllocUpload(bytes, 16u);
    if (!upload.Valid())
        return false;
    std::memcpy(upload.Ptr, src.data(), bytes);

    const RenderGraph::RGPass pass = frame.AddPass(
        passName,
        static_cast<int32_t>(PassPhase::kEarlySetup),
        [dstRG](RenderGraph::RGPassBuilder& builder)
        {
            builder.Write(dstRG, RenderGraph::RGBufferWrite::CopyDst);
        },
        [dstRG, upload, bytes](RenderGraph::RGContext& ctx)
        {
            if (!ctx.Cmd)
                return;
            const BufferHandle dstH = ctx.GetBuffer(dstRG);
            if (!dstH.IsValid())
                return;
            ctx.Cmd->CopyBuffer(upload.Buffer, dstH, bytes, upload.Offset, 0u);
        });
    return pass.IsValid();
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

TexturePaintFeature::~TexturePaintFeature()
{
    EndSession();
}

void TexturePaintFeature::OnDeviceRebuilt(IDevice* const device)
{
    m_UploadRing.reset();
    m_TransientPool.reset();
    m_PersistentPool.reset();
    m_Pass.Shutdown();
    m_Device = device;
    if (m_Active)
    {
        m_CanvasDirty = true;
        m_GeomDirty = true;
    }
}

bool TexturePaintFeature::EnsureGpuResources(IDevice& device)
{
    if (m_Device != &device)
        OnDeviceRebuilt(&device);

    if (!m_Pass.IsInitialized() && !m_Pass.Initialize(device))
        return false;

    if (!m_PersistentPool)
        m_PersistentPool = std::make_unique<RenderGraph::RGResourcePool>(&device);
    if (!m_TransientPool)
        m_TransientPool = std::make_unique<RenderGraph::RGTransientPool>(&device);
    if (!m_UploadRing)
    {
        const size_t texelCount = static_cast<size_t>(std::max(m_Width, 1u)) * std::max(m_Height, 1u);
        const size_t canvasBytes = texelCount * sizeof(Mathematics::Vector4);
        const size_t ringBytes = std::max<size_t>(512u * 1024u, canvasBytes * 4u + 128u * 1024u);
        m_UploadRing = std::make_unique<RenderGraph::RGUploadRing>(&device, 2u, ringBytes);
    }

    m_Device = &device;
    return true;
}

bool TexturePaintFeature::BeginSession(
    IDevice& device,
    const uint32 width,
    const uint32 height,
    const uint32 tileSize,
    const uint32 maxHistory,
    const Mathematics::Vector4 clearColor)
{
    if (width == 0u || height == 0u || width > 2048u || height > 2048u)
        return false;

    EndSession();

    m_Width = width;
    m_Height = height;
    m_TileSize = std::max(tileSize, 1u);

    if (!EnsureGpuResources(device))
    {
        m_Width = 0u;
        m_Height = 0u;
        return false;
    }

    const size_t texelCount = static_cast<size_t>(m_Width) * m_Height;
    m_CpuCanvas.assign(texelCount, clearColor);
    m_WorldPosMask.resize(texelCount);
    for (uint32 y = 0u; y < m_Height; ++y)
    {
        for (uint32 x = 0u; x < m_Width; ++x)
        {
            const float u = (static_cast<float>(x) + 0.5f) / static_cast<float>(m_Width);
            const float v = (static_cast<float>(y) + 0.5f) / static_cast<float>(m_Height);
            m_WorldPosMask[static_cast<size_t>(y) * m_Width + x] = Mathematics::Vector4(u, v, 0.0f, 1.0f);
        }
    }
    m_WorldNormals.assign(texelCount, Mathematics::Vector4(0.0f, 1.0f, 0.0f, 0.0f));

    m_UndoStack.Configure(m_Width, m_Height, m_TileSize, maxHistory);
    ++m_SessionGeneration;
    m_FrameIndex = 0u;
    m_ActivePingPong = 0u;
    m_StrokesApplied = 0u;
    m_SeamDilationPasses = 0u;
    m_CanvasDirty = true;
    m_GeomDirty = true;
    m_Active = true;
    return true;
}

bool TexturePaintFeature::SetMeshProjectionBuffers(
    const std::span<const Mathematics::Vector4> worldPosMask,
    const std::span<const Mathematics::Vector4> worldNormals)
{
    const size_t required = static_cast<size_t>(m_Width) * m_Height;
    if (!m_Active || required == 0u || worldPosMask.size() != required || worldNormals.size() != required)
        return false;

    m_WorldPosMask.assign(worldPosMask.begin(), worldPosMask.end());
    m_WorldNormals.assign(worldNormals.begin(), worldNormals.end());
    m_GeomDirty = true;
    return true;
}

bool TexturePaintFeature::ApplyStroke(
    IDevice& device,
    const TexturePaintBrushStroke& stroke,
    const TexturePaintTileRect tile,
    const uint32 seamDilationIterations)
{
    if (!m_Active || m_Width == 0u || m_Height == 0u)
        return false;

    if (!EnsureGpuResources(device))
        return false;

    const TexturePaintTileRect resolvedTile = ResolveTileRect(m_Width, m_Height, tile);
    if (resolvedTile.width == 0u || resolvedTile.height == 0u)
        return false;

    const uint32 minTileX = resolvedTile.minX / m_TileSize;
    const uint32 minTileY = resolvedTile.minY / m_TileSize;
    const uint32 maxTileX = (resolvedTile.minX + resolvedTile.width - 1u) / m_TileSize;
    const uint32 maxTileY = (resolvedTile.minY + resolvedTile.height - 1u) / m_TileSize;

    m_UndoStack.BeginStroke();
    for (uint32 ty = minTileY; ty <= maxTileY; ++ty)
    {
        for (uint32 tx = minTileX; tx <= maxTileX; ++tx)
            m_UndoStack.CaptureTileBeforeWrite(tx, ty, m_CpuCanvas);
    }

    const size_t texelCount = static_cast<size_t>(m_Width) * m_Height;
    const size_t canvasBytes = texelCount * sizeof(Mathematics::Vector4);

    BufferDesc persistDesc{
        canvasBytes,
        static_cast<uint32>(BufferUsage::Storage | BufferUsage::TransferSrc | BufferUsage::TransferDst),
        BufferMemoryUsage::Readback};
    persistDesc.flags = BufferCreateFlags::PersistentlyMapped;

    const std::string genPrefix = "TP.G" + std::to_string(m_SessionGeneration) + ".";
    const std::string posName = genPrefix + "Pos";
    const std::string normName = genPrefix + "Norm";
    const std::string canvas0Name = genPrefix + "Canvas0";
    const std::string canvas1Name = genPrefix + "Canvas1";

    RenderGraph::RGFrame frame(m_Device, m_PersistentPool.get(), m_TransientPool.get(), m_UploadRing.get());
    frame.BeginFrame(m_FrameIndex++);

    bool needInitPos = false;
    bool needInitNorm = false;
    bool needInitC0 = false;
    bool needInitC1 = false;
    const RenderGraph::RGBuffer posRG = frame.ImportPersistentBuffer(posName.c_str(), persistDesc, &needInitPos);
    const RenderGraph::RGBuffer normRG = frame.ImportPersistentBuffer(normName.c_str(), persistDesc, &needInitNorm);
    const RenderGraph::RGBuffer canvas0RG =
        frame.ImportPersistentBuffer(canvas0Name.c_str(), persistDesc, &needInitC0);
    const RenderGraph::RGBuffer canvas1RG =
        frame.ImportPersistentBuffer(canvas1Name.c_str(), persistDesc, &needInitC1);
    if (!posRG.IsValid() || !normRG.IsValid() || !canvas0RG.IsValid() || !canvas1RG.IsValid())
        return false;

    if ((needInitPos || m_GeomDirty) &&
        !UploadTexelSpanToBuffer(frame, posRG, m_WorldPosMask, "TexturePaintUploadPos"))
        return false;
    if ((needInitNorm || m_GeomDirty) &&
        !UploadTexelSpanToBuffer(frame, normRG, m_WorldNormals, "TexturePaintUploadNorm"))
        return false;

    const RenderGraph::RGBuffer srcCanvasRG = (m_ActivePingPong == 0u) ? canvas0RG : canvas1RG;
    const RenderGraph::RGBuffer dstCanvasRG = (m_ActivePingPong == 0u) ? canvas1RG : canvas0RG;
    if ((needInitC0 || needInitC1 || m_CanvasDirty) &&
        !UploadTexelSpanToBuffer(frame, srcCanvasRG, m_CpuCanvas, "TexturePaintUploadCanvas"))
        return false;

    const TexturePaintBrushParamsGPU brushParams = BuildTexturePaintBrushParams(stroke, m_Width, m_Height, resolvedTile);
    if (!m_Pass.DeclareBrushStroke(frame, posRG, normRG, srcCanvasRG, dstCanvasRG, brushParams))
        return false;

    RenderGraph::RGBuffer currentColorRG = dstCanvasRG;
    uint32 currentPingPong = 1u - m_ActivePingPong;

    const uint32 dilateIters = std::min(seamDilationIterations, 16u);
    if (dilateIters > 0u)
    {
        const TexturePaintSeamParamsGPU seamParams = BuildTexturePaintSeamParams(m_Width, m_Height, resolvedTile);
        const BufferDesc maskDesc{
            canvasBytes,
            static_cast<uint32>(BufferUsage::Storage),
            BufferMemoryUsage::DeviceLocal};
        RenderGraph::RGBuffer currentMaskRG = posRG;
        for (uint32 iter = 0u; iter < dilateIters; ++iter)
        {
            const RenderGraph::RGBuffer nextColorRG = (currentPingPong == 0u) ? canvas1RG : canvas0RG;
            const std::string maskName = genPrefix + "DilMask." + std::to_string(iter);
            const RenderGraph::RGBuffer nextMaskRG = frame.CreateBuffer(maskName.c_str(), maskDesc);
            if (!nextMaskRG.IsValid() ||
                !m_Pass.DeclareSeamDilate(frame, currentColorRG, currentMaskRG, nextColorRG, nextMaskRG, seamParams))
                return false;
            currentColorRG = nextColorRG;
            currentMaskRG = nextMaskRG;
            currentPingPong = 1u - currentPingPong;
        }
    }

    frame.MarkOutput(currentColorRG);
    frame.Execute();
    device.WaitForIdle();

    const BufferHandle outHandle = frame.PhysicalBuffer(currentColorRG);
    if (!outHandle.IsValid())
        return false;

    void* const mapped = device.MapBuffer(outHandle);
    if (!mapped)
        return false;
    std::memcpy(m_CpuCanvas.data(), mapped, canvasBytes);
    device.UnmapBuffer(outHandle);

    m_UndoStack.CommitStroke(m_CpuCanvas);
    m_ActivePingPong = currentPingPong;
    m_CanvasDirty = false;
    m_GeomDirty = false;
    ++m_StrokesApplied;
    m_SeamDilationPasses += dilateIters;
    return true;
}

bool TexturePaintFeature::Undo()
{
    if (!m_Active || !m_UndoStack.Undo(m_CpuCanvas))
        return false;
    m_CanvasDirty = true;
    return true;
}

bool TexturePaintFeature::Redo()
{
    if (!m_Active || !m_UndoStack.Redo(m_CpuCanvas))
        return false;
    m_CanvasDirty = true;
    return true;
}

void TexturePaintFeature::EndSession()
{
    m_Active = false;
    m_Width = 0u;
    m_Height = 0u;
    m_ActivePingPong = 0u;
    m_StrokesApplied = 0u;
    m_SeamDilationPasses = 0u;
    m_CanvasDirty = true;
    m_GeomDirty = true;
    m_CpuCanvas.clear();
    m_WorldPosMask.clear();
    m_WorldNormals.clear();
    m_UndoStack.Clear();
    m_UploadRing.reset();
    m_TransientPool.reset();
    m_PersistentPool.reset();
    m_Pass.Shutdown();
    m_Device = nullptr;
}

TexturePaintSessionStatus TexturePaintFeature::GetStatus() const
{
    TexturePaintSessionStatus status{};
    status.active = m_Active;
    status.width = m_Width;
    status.height = m_Height;
    status.tileSize = m_TileSize;
    status.undoCount = m_UndoStack.UndoCount();
    status.redoCount = m_UndoStack.RedoCount();
    status.strokesApplied = m_StrokesApplied;
    status.seamDilationPasses = m_SeamDilationPasses;
    return status;
}

std::span<const Mathematics::Vector4> TexturePaintFeature::GetCanvasTexels() const
{
    return m_CpuCanvas;
}

Mathematics::Vector4 TexturePaintFeature::SampleTexel(const uint32 x, const uint32 y) const
{
    if (!m_Active || x >= m_Width || y >= m_Height)
        return Mathematics::Vector4(0.0f, 0.0f, 0.0f, 0.0f);
    return m_CpuCanvas[static_cast<size_t>(y) * m_Width + x];
}

} // namespace GameEngine::Engine::Renderer
