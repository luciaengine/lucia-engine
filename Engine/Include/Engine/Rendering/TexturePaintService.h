#pragma once

#include "Engine/Rendering/IRenderFeature.h"
#include "Mathematics/Vector3.h"
#include "Mathematics/Vector4.h"
#include "Rendering/Core/Device.h"
#include "Rendering/Core/RenderGraph/RGFrame.h"
#include "Types/Types.h"

#include <cstdint>
#include <memory>
#include <span>
#include <vector>

namespace GameEngine::Engine::Renderer
{

enum class TexturePaintProjectionMode : uint32
{
    WorldSpace3D = 0u,
    UVSpace2D = 1u,
};

enum class TexturePaintBlendMode : uint32
{
    AlphaOver = 0u,
    Additive = 1u,
    Multiply = 2u,
    Erase = 3u,
};

struct TexturePaintTileRect
{
    uint32 minX = 0u;
    uint32 minY = 0u;
    uint32 width = 0u;
    uint32 height = 0u;
};

/// Compute-shader uniform payload matching texture_paint_brush.comp (112 bytes).
struct alignas(16) TexturePaintBrushParamsGPU
{
    Mathematics::Vector4 canvasAndMode{};          // width, height, projectionMode, blendMode
    Mathematics::Vector4 strokeStartAndRadius{};   // xyz start, w radius
    Mathematics::Vector4 strokeEndAndHardness{};   // xyz end, w hardness
    Mathematics::Vector4 brushColor{};             // rgba (a = opacity)
    Mathematics::Vector4 strokeNormalAndFalloff{}; // xyz normal, w exponent
    Mathematics::Vector4 channelWriteMask{};       // rgba mask
    Mathematics::Vector4 tileRect{};               // minX, minY, tileW, tileH
};
static_assert(sizeof(TexturePaintBrushParamsGPU) == 112u, "TexturePaintBrushParamsGPU must be 112 bytes");

/// Compute-shader uniform payload matching texture_paint_seam_dilate.comp (32 bytes).
struct alignas(16) TexturePaintSeamParamsGPU
{
    Mathematics::Vector4 canvasAndOrigin{};  // width, height, minX, minY
    Mathematics::Vector4 tileSizeAndFlags{}; // tileW, tileH, pad, pad
};
static_assert(sizeof(TexturePaintSeamParamsGPU) == 32u, "TexturePaintSeamParamsGPU must be 32 bytes");

struct TexturePaintBrushStroke
{
    TexturePaintProjectionMode projection = TexturePaintProjectionMode::WorldSpace3D;
    TexturePaintBlendMode blend = TexturePaintBlendMode::AlphaOver;
    Mathematics::Vector3 strokeStart{0.0f, 0.0f, 0.0f};
    Mathematics::Vector3 strokeEnd{0.0f, 0.0f, 0.0f};
    Mathematics::Vector3 strokeNormal{0.0f, 1.0f, 0.0f};
    float radius = 0.25f;
    float hardness = 0.5f;
    float normalFalloffExponent = 1.0f;
    Mathematics::Vector4 color{1.0f, 1.0f, 1.0f, 1.0f};
    Mathematics::Vector4 channelMask{1.0f, 1.0f, 1.0f, 1.0f};
};

TexturePaintBrushParamsGPU BuildTexturePaintBrushParams(
    const TexturePaintBrushStroke& stroke,
    uint32 canvasWidth,
    uint32 canvasHeight,
    TexturePaintTileRect tile = {});

TexturePaintSeamParamsGPU BuildTexturePaintSeamParams(
    uint32 canvasWidth,
    uint32 canvasHeight,
    TexturePaintTileRect tile = {});

/// Fixed-tile undo/redo history capturing before-and-after canvas regions per stroke.
class TexturePaintTileUndoStack
{
public:
    struct TileEntry
    {
        uint32 tileX = 0u;
        uint32 tileY = 0u;
        uint32 width = 0u;
        uint32 height = 0u;
        std::vector<Mathematics::Vector4> beforeTexels;
        std::vector<Mathematics::Vector4> afterTexels;
    };

    void Configure(uint32 canvasWidth, uint32 canvasHeight, uint32 tileSize = 64u, uint32 maxHistory = 32u);
    void Clear();

    void BeginStroke();
    void CaptureTileBeforeWrite(
        uint32 tileX,
        uint32 tileY,
        std::span<const Mathematics::Vector4> canvasTexels);
    bool CommitStroke(std::span<const Mathematics::Vector4> finalCanvasTexels);

    bool Undo(std::span<Mathematics::Vector4> ioCanvasTexels);
    bool Redo(std::span<Mathematics::Vector4> ioCanvasTexels);

    uint32 UndoCount() const;
    uint32 RedoCount() const;

private:
    struct StrokeRecord
    {
        std::vector<TileEntry> tiles;
    };

    void CopyRectFromCanvas(
        uint32 tileX,
        uint32 tileY,
        uint32 tileW,
        uint32 tileH,
        std::span<const Mathematics::Vector4> canvasTexels,
        std::vector<Mathematics::Vector4>& outTile) const;

    void WriteRectToCanvas(
        const TileEntry& tile,
        std::span<const Mathematics::Vector4> srcTile,
        std::span<Mathematics::Vector4> ioCanvasTexels) const;

    uint32 m_CanvasWidth = 0u;
    uint32 m_CanvasHeight = 0u;
    uint32 m_TileSize = 64u;
    uint32 m_MaxHistory = 32u;

    bool m_InStroke = false;
    StrokeRecord m_ActiveStroke{};
    std::vector<uint64> m_ActiveTileKeys;
    std::vector<StrokeRecord> m_UndoStack;
    std::vector<StrokeRecord> m_RedoStack;
};

/// RenderGraph compute pass declaring GPU 3D mesh texture brush projection and UV seam dilation.
class TexturePaintPass
{
public:
    TexturePaintPass() = default;
    ~TexturePaintPass();

    bool Initialize(Rendering::IDevice& device);
    void Shutdown();
    bool IsInitialized() const { return m_Initialized; }

    bool DeclareBrushStroke(
        Rendering::RenderGraph::RGFrame& frame,
        Rendering::RenderGraph::RGBuffer worldPosMaskBuf,
        Rendering::RenderGraph::RGBuffer worldNormalBuf,
        Rendering::RenderGraph::RGBuffer srcCanvasBuf,
        Rendering::RenderGraph::RGBuffer dstCanvasBuf,
        const TexturePaintBrushParamsGPU& params) const;

    bool DeclareSeamDilate(
        Rendering::RenderGraph::RGFrame& frame,
        Rendering::RenderGraph::RGBuffer srcColorBuf,
        Rendering::RenderGraph::RGBuffer srcMaskBuf,
        Rendering::RenderGraph::RGBuffer dstColorBuf,
        Rendering::RenderGraph::RGBuffer dstMaskBuf,
        const TexturePaintSeamParamsGPU& params) const;

private:
    Rendering::IDevice* m_Device = nullptr;
    Rendering::DescriptorSetLayoutDesc m_BrushLayout{};
    Rendering::DescriptorSetLayoutDesc m_DilateLayout{};
    Rendering::ComputePipelineId m_BrushPipe{};
    Rendering::ComputePipelineId m_DilatePipe{};
    bool m_Initialized = false;
};

struct TexturePaintSessionStatus
{
    bool active = false;
    uint32 width = 0u;
    uint32 height = 0u;
    uint32 tileSize = 64u;
    uint32 undoCount = 0u;
    uint32 redoCount = 0u;
    uint32 strokesApplied = 0u;
    uint32 seamDilationPasses = 0u;
};

/// RenderServices feature owning an active interactive GPU texture-paint canvas,
/// stroke execution through RenderGraph, seam dilation, and tiled undo/redo history.
class TexturePaintFeature final : public IRenderFeature
{
public:
    TexturePaintFeature() = default;
    ~TexturePaintFeature() override;

    void OnDeviceRebuilt(Rendering::IDevice* device) override;

    bool BeginSession(
        Rendering::IDevice& device,
        uint32 width,
        uint32 height,
        uint32 tileSize = 64u,
        uint32 maxHistory = 32u,
        Mathematics::Vector4 clearColor = {0.0f, 0.0f, 0.0f, 1.0f});

    bool SetMeshProjectionBuffers(
        std::span<const Mathematics::Vector4> worldPosMask,
        std::span<const Mathematics::Vector4> worldNormals);

    bool ApplyStroke(
        Rendering::IDevice& device,
        const TexturePaintBrushStroke& stroke,
        TexturePaintTileRect tile = {},
        uint32 seamDilationIterations = 0u);

    bool Undo();
    bool Redo();
    void EndSession();

    TexturePaintSessionStatus GetStatus() const;
    std::span<const Mathematics::Vector4> GetCanvasTexels() const;
    Mathematics::Vector4 SampleTexel(uint32 x, uint32 y) const;

private:
    bool EnsureGpuResources(Rendering::IDevice& device);

    Rendering::IDevice* m_Device = nullptr;
    TexturePaintPass m_Pass{};
    std::unique_ptr<Rendering::RenderGraph::RGResourcePool> m_PersistentPool;
    std::unique_ptr<Rendering::RenderGraph::RGTransientPool> m_TransientPool;
    std::unique_ptr<Rendering::RenderGraph::RGUploadRing> m_UploadRing;

    bool m_Active = false;
    uint32 m_Width = 0u;
    uint32 m_Height = 0u;
    uint32 m_TileSize = 64u;
    uint32 m_ActivePingPong = 0u;
    uint32 m_StrokesApplied = 0u;
    uint32 m_SeamDilationPasses = 0u;
    uint64 m_SessionGeneration = 0u;
    uint64 m_FrameIndex = 0u;
    bool m_CanvasDirty = true;
    bool m_GeomDirty = true;

    std::vector<Mathematics::Vector4> m_CpuCanvas;
    std::vector<Mathematics::Vector4> m_WorldPosMask;
    std::vector<Mathematics::Vector4> m_WorldNormals;
    TexturePaintTileUndoStack m_UndoStack{};
};

} // namespace GameEngine::Engine::Renderer
