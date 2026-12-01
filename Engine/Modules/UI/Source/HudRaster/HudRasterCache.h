#pragma once

#include "HudRasterContent.h"

#include "Mathematics/RectInt.h"
#include "Rendering/Core/Device.h"
#include "Rendering/Core/Pipeline/PipelineIdentifiers.h"
#include "Rendering/Core/RenderGraph/RGFrame.h"

#include <cstdint>
#include <memory>
#include <optional>
#include <string>
#include <vector>

namespace GameEngine
{
namespace UI
{

/// Keeps the raster of a UI overlay that blends over existing content (a game
/// HUD) in a persistent half-float texture, and composites that texture over
/// the target each frame.
///
/// A frame whose content equals the cached content draws no UI. A frame whose
/// content differs inside a few bounded rects clears those rects and redraws
/// the whole draw list under their scissors. Any other change redraws the
/// whole cache. The cache is then equal, bit for bit, to a full raster of the
/// frame's content: outside the rects every pixel sees the same primitives in
/// the same order, and inside them it sees exactly the full pass's fragments.
///
/// The composite is premultiplied source-over (One, OneMinusSrcAlpha), the
/// UI pipeline's own blend, which is associative: it equals drawing the UI on
/// the target up to rounding. Translucent pixels round once more than in a
/// direct draw, by at most one 8-bit step. Main thread, except the Record
/// calls, which run in the UI pass's execute.
class HudRasterCache
{
  public:
    /// The cache key: what moves when the content can have changed.
    struct Key
    {
        uint64_t PrimitiveVersion = 0;
        uint64_t ClipVersion = 0;
        uint64_t TransformVersion = 0;
        uint64_t DrawOrderVersion = 0;
        HudRasterContent::Params Parameters;
        bool operator==(const Key&) const = default;
    };

    struct Inputs
    {
        HudRasterContent::Sources Content;
        uint64_t PrimitiveVersion = 0;
        uint64_t ClipVersion = 0;
        uint64_t TransformVersion = 0;
        uint64_t DrawOrderVersion = 0;
    };

    /// One frame's use of the cache. An invalid Cache means the UI draws
    /// straight onto the target this frame.
    struct FramePlan
    {
        Rendering::RenderGraph::RGTexture Cache{};
        /// The UI pass draws into Cache this frame.
        bool Fill = false;
        /// Non-empty: a partial fill, scissored to these disjoint rects.
        std::vector<Mathematics::RectInt> DirtyRects;
        /// Zeros the partial fill copies into its rects.
        Rendering::RenderGraph::RGTexture ZeroSource{};
        /// Set by the UI pass's execute once every draw of the fill is recorded.
        std::shared_ptr<bool> FillRecorded;
        /// The content Cache holds when the composite runs.
        std::shared_ptr<const HudRasterContent> Shown;
        Key FillKey{};
    };

    explicit HudRasterCache(Rendering::IDevice& device);

    /// Decides this frame's use. The caller has checked everything the cache
    /// cannot see: the overlay loads the target, uses the plain SDR pipelines
    /// and samples no texture that changes behind the texture registry.
    FramePlan Plan(Rendering::RenderGraph::RGFrame& frame, Rendering::RenderGraph::RGTexture target,
                   const Inputs& inputs);

    /// Attaches the cache to the UI pass and installs the content when the
    /// submission succeeds and the fill was recorded whole.
    void DeclareFill(Rendering::RenderGraph::RGFrame& frame, Rendering::RenderGraph::RGPassBuilder& pass,
                     const FramePlan& plan);

    /// Writes zeros into the dirty rects of a partial fill. False when the
    /// clear could not record; the fill must then stop, and later fills are full.
    bool RecordDirtyClear(Rendering::RenderGraph::RGContext& ctx, const FramePlan& plan,
                          Rendering::SamplerHandle sampler, uint32_t width, uint32_t height);

    /// Blends the cache over `target`, only inside the content's cover rects
    /// when it has them.
    void DeclareComposite(Rendering::RenderGraph::RGFrame& frame, Rendering::RenderGraph::RGTexture target,
                          const FramePlan& plan, Rendering::SamplerHandle sampler);

  private:
    bool EnsurePipelines(uint64_t deviceGeneration);
    Rendering::RenderGraph::RGTexture DeclareZeroSource(Rendering::RenderGraph::RGFrame& frame) const;
    void InstallFill(const std::shared_ptr<const HudRasterContent>& content, const Key& key);

    Rendering::IDevice& m_Device;
    std::string m_PoolName;
    // The content the cache texture holds, and its key. Both are set only when
    // a fill's submission succeeded, and cleared from the moment a fill is
    // declared, so a set value always describes the texture.
    std::shared_ptr<const HudRasterContent> m_Content;
    std::optional<Key> m_Key;

    std::optional<uint64_t> m_PipelineGeneration;
    Rendering::GraphicsPipelineId m_CompositePipeline{};
    Rendering::DescriptorSetLayoutDesc m_CompositeLayout;
    Rendering::GraphicsPipelineId m_ClearPipeline{};
    Rendering::DescriptorSetLayoutDesc m_ClearLayout;
    bool m_PartialBroken = false; // a dirty clear failed to record: full fills only
};

} // namespace UI
} // namespace GameEngine
