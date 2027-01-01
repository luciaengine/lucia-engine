#pragma once

#include "Mathematics/Matrix4x4.h"
#include "Mathematics/RectInt.h"
#include "Mathematics/Vector2.h"
#include "Mathematics/Vector4.h"
#include "Rendering/Core/Device.h"
#include "Rendering/Core/RenderGraph/RGFrame.h"
#include "Types/Color.h"

#include <array>
#include <cstdint>
#include <vector>

namespace GameEngine::Rendering::Passes
{

/// How one mesh of an outline mask covers pixels beyond its triangles: an alpha test of UV0 and the tree wind.
struct OutlineMaskSurface
{
    /// Valid: the mask keeps only the pixels where this texture's alpha passes AlphaCutoff.
    TextureHandle AlphaTexture{};
    float AlphaCutoff = 0.5f;
    Mathematics::Vector2 UvScale{1.0f, 1.0f};
    Mathematics::Vector2 UvOffset{0.0f, 0.0f};
    /// xyz: the local wind. w: 1 when the wind bends the mesh.
    Mathematics::Vector4 WindStrength{0.0f, 0.0f, 0.0f, 0.0f};
    /// x: frequency. y: spatial scale. z: height. w: base Y.
    Mathematics::Vector4 WindParams{0.0f, 1.0f, 1.0f, 0.0f};
    float WindSeed = 0.0f;
};

/// One indexed mesh draw of an outline mask.
struct OutlineMaskDraw
{
    /// The render-origin-relative view projection times the model matrix.
    Mathematics::Matrix4x4 ViewProjectionModel;
    OutlineMaskSurface Surface;
    /// Seconds of shader animation time, for the wind.
    float WindTime = 0.0f;
    /// The draw's bone palette offset in the skin palette atlas. 0 is the atlas's identity block.
    uint32_t PaletteOffset = 0;
    bool Skinned = false;
    // Plant masks fetch the live sector-local transform from the scene row.
    uint32_t PlantInstance = UINT32_MAX;
    uint32_t PlantFlags = 0;
    float PlantMotion = 0;
    float LeafOpacity = 1;
    std::array<int32_t, 3> OriginSector{};
    BufferHandle Instances{};
    BufferHandle RenderedLevels{};
    BufferHandle ImpostorOwners{};
    TextureHandle StripTable{};
    BufferHandle Colors{};
    BufferHandle UV1{};
    SamplerHandle PlantSampler{};
    BufferHandle CoreVertices{};
    BufferHandle Joints{};
    BufferHandle Weights{};
    BufferHandle Indices{};
    uint32_t IndexType = 0;
    uint32_t IndexCount = 0;
    uint32_t FirstIndex = 0;
    int32_t VertexOffset = 0;

    /// True when the silhouette moves with no change of the transform: a skinned or wind-bent mesh.
    bool Animates() const;
};

/// The look of an outline.
struct OutlineStyle
{
    /// Display-linear color. Its alpha scales both edges.
    ColorLinear Color{1.0f, 1.0f, 1.0f, 1.0f};
    /// Width of the outline in pixels of the target it draws into.
    float Thickness = 2.0f;
    /// Opacity of the outline around the parts of a mesh that are in front of the scene, 0 to 1.
    float VisibleStrength = 1.0f;
    /// Opacity of the outline around the parts of a mesh that the scene hides, 0 to 1.
    float HiddenStrength = 1.0f;
    /// Preserve fractional coverage when a plant dissolves into a card.
    bool BlendPlantEdges = false;

    /// True when the two strengths differ: only then does the mask test the scene depth.
    bool TestsOcclusion() const { return VisibleStrength != HiddenStrength; }
};

/// The textures and the rect of an outline mask pass.
struct OutlineMaskTargets
{
    /// A single-sample render target and shader resource of OutlineRenderer::MaskFormat.
    RenderGraph::RGTexture Mask{};
    /// The sample count of the draw. With SceneDepth valid, the sample count of SceneDepth.
    uint32_t Samples = 1;
    /// The scene depth that hides parts of the meshes, the size of Mask. Invalid: the mask has no visible channel.
    RenderGraph::RGTexture SceneDepth{};
    /// The pixels of Mask the camera draws into.
    Mathematics::RectInt Viewport{};
    /// The current view's deformation clock, weather and interaction capsules.
    BufferHandle PlantLight{};
};

/// The skin palette atlas that the skinned mask draws read.
struct OutlinePalette
{
    /// The atlas as this frame's graph knows it, so the mask runs after the skinning. Invalid: no ordering.
    RenderGraph::RGBuffer Graph{};
    /// The atlas buffer the skinned draws bind. Invalid: skinned meshes draw in bind pose.
    BufferHandle Buffer{};
};

/// Draws outlines around sets of meshes: a mask pass draws the meshes, a composite pass blends the outline around the
/// mask's coverage over a target. The engine's OutlineEffect and the editor's selection outline use it.
///
/// The mask's red channel is the coverage of the meshes through every surface. When the style tests occlusion, the
/// mask is R8G8 and its green channel is the coverage that is in front of the scene depth: the composite gives each
/// outline pixel the strength of the nearest covered mask texel.
class OutlineRenderer
{
  public:
    /// The format of a mask for `style`: R8 coverage, or R8G8 coverage and visible coverage when it tests occlusion.
    static TextureFormat MaskFormat(const OutlineStyle& style);

    /// Declares the pass that clears the mask and draws `draws` into it. False when it declared nothing (no draws, a
    /// shader package or a pipeline missing): the mask then holds nothing the composite can read.
    bool DeclareMask(RenderGraph::RGFrame& frame, const OutlineMaskTargets& targets,
                     std::vector<OutlineMaskDraw> draws, const OutlinePalette& palette, SamplerHandle alphaSampler,
                     const char* passName, int32_t phase);

    /// Declares the pass that blends the outline of `style` around the coverage of `mask` over `target`. The mask
    /// covers the whole target at any size; the thickness counts pixels of `target`.
    /// When tile classification shaders are available and `forceFullscreen` is false, classifies 8x8 active tiles
    /// on compute and renders only those tiles via `DrawIndirect`; optionally returns the indirect args buffer.
    bool DeclareComposite(RenderGraph::RGFrame& frame, RenderGraph::RGTexture target, RenderGraph::RGTexture mask,
                          const OutlineStyle& style, SamplerHandle linearClamp, const char* passName, int32_t phase,
                          RenderGraph::RGBuffer* outIndirectDrawArgs = nullptr, bool forceFullscreen = false);

    /// Asks the device for the static and skinned coverage pipelines of a mask of `format` and `samples` with no scene
    /// depth, so the first frame that outlines waits on no pipeline build.
    void RequestMaskPipelines(IDevice& device, TextureFormat format, uint32_t samples);

    /// Asks the device for the mask pipelines (static, skinned, alpha-tested, plus visible when testing occlusion)
    /// and the composite pipeline for `style`, `samples`, `depthFormat`, and `compositeTargetKey`.
    void RequestPipelines(IDevice& device, const OutlineStyle& style, uint32_t samples, TextureFormat depthFormat,
                          const PipelineFormatKey& compositeTargetKey);

  private:
    enum class MaskMesh : uint8_t
    {
        Static,
        Skinned,
        AlphaTested,
        Plant,
        Count
    };
    // Coverage alone (R8), coverage beside a visible draw (R8G8, red only), visible (R8G8, green only, depth tested).
    enum class MaskWrite : uint8_t
    {
        Coverage,
        CoverageWithVisible,
        Visible,
        Count
    };

    bool LoadPrograms(IDevice& device);
    GraphicsPipelineId MaskPipeline(IDevice& device, MaskMesh mesh, MaskWrite write);
    GraphicsPipelineId CompositePipeline(IDevice& device);
    ComputePipelineId TileClassifyPipeline(IDevice& device);
    GraphicsPipelineId TileCompositePipeline(IDevice& device);

    IDevice* m_Device = nullptr;
    bool m_ProgramsTried = false;
    bool m_ProgramsLoaded = false;
    std::array<std::vector<uint8_t>, static_cast<size_t>(MaskMesh::Count)> m_MaskVertex;
    std::vector<uint8_t> m_MaskFragment;
    std::vector<uint8_t> m_MaskAlphaFragment;
    std::vector<uint8_t> m_MaskPlantFragment;
    std::vector<uint8_t> m_CompositeVertex;
    std::vector<uint8_t> m_CompositeFragment;
    std::vector<uint8_t> m_TileClassifyCompute;
    std::vector<uint8_t> m_TileCompositeVertex;
    std::array<GraphicsPipelineId, static_cast<size_t>(MaskMesh::Count) * static_cast<size_t>(MaskWrite::Count)>
        m_MaskPipelines{};
    GraphicsPipelineId m_CompositePipeline{};
    ComputePipelineId m_TileClassifyPipeline{};
    GraphicsPipelineId m_TileCompositePipeline{};
};

} // namespace GameEngine::Rendering::Passes
