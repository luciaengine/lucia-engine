#pragma once

#include "Engine/Rendering/IRenderFeature.h"
#include "Engine/Rendering/ShadowCasterChanges.h"
#include "Engine/Rendering/VirtualShadows/VirtualShadowOptions.h"
#include "Rendering/Core/RenderGraph/RGFrame.h"
#include "Types/FlatMap.h"

#include <cstdint>
#include <memory>
#include <optional>
#include <span>
#include <vector>

namespace GameEngine::Engine::Renderer
{
struct DepthProducerState;
struct FeatureDeclareContext;
class RenderServices;
struct VirtualShadowFeedbackLayout;
struct VirtualShadowPageWork;
class VirtualShadowSoftwareRasterizer;
class ClusterLODSoftwareRasterizer;
class VirtualShadowSunMask;
struct VirtualShadowSunMaskRequest;
struct VsmSwRenderGraphInputs;

/// Owns per-view virtual depth residency and submission certificates.
/// Declaration, preparation, submission and view release are serialized by the renderer.
/// The renderer drains graph streams before destroying the feature.
class VirtualShadowRenderFeature final : public IRenderFeature
{
  public:
    struct RasterPlan
    {
        // Work belongs to this graph incarnation, not the next declaration's view state.
        std::span<const VirtualShadowPageWork> Work;
        /// Active resident row limit of this plan; rows of Work from this index on are outside the resident slice and have no tile.
        uint32_t ResidentPages = 0;
        Rendering::RenderGraph::RGTexture Atlas;
        Rendering::RenderGraph::RGTexture MinMaxAtlas;
        Rendering::TextureHandle PhysicalAtlas;
        Rendering::TextureHandle PhysicalMinMaxAtlas;
        uint64_t ViewGeneration = 0;
        uint64_t AtlasGeneration = 0;
        Rendering::RenderGraph::RGFrameStamp For;
    };

    VirtualShadowRenderFeature();
    ~VirtualShadowRenderFeature() override;

    void Initialize(Rendering::IDevice* device);
    void RequestPipelinesAhead();
    bool Configure(const VirtualShadowOptions& options);
    bool IsEnabled() const;
    const VirtualShadowOptions& GetOptions() const { return m_Options; }
    /// True when GPU feedback has populated every demanded directional page for this view,
    /// matching `worldId` and `renderLayerMask`, so fallback cascades can skip deformation redraws.
    bool DirectionalPagesResident(Rendering::ViewId view, uint64_t worldId, uint32_t renderLayerMask) const;
    void OnScheduleCulling(const FeatureCullingContext& context) override;

    RasterPlan DeclareFeedback(Rendering::RenderGraph::RGFrame& frame, Rendering::ViewId view,
        Rendering::RenderGraph::RGBuffer requests, const bool* marked,
        const VirtualShadowFeedbackLayout& layout, const ShadowCasterChangeSet& casters,
        uint64_t geometryRevision, const char* passName,
        const std::optional<ShadowCasterChangeSphere>& deformationBounds = std::nullopt);

    /// Return the device-local table after current producer proofs and page raster declarations.
    /// Lighting must declare a storage read of this table and a sampled read of the atlas.
    Rendering::RenderGraph::RGBuffer DeclarePages(Rendering::RenderGraph::RGFrame& frame,
        RenderServices& services, const FeatureDeclareContext& context, const RasterPlan& plan,
        const VirtualShadowFeedbackLayout& layout, std::span<const Rendering::CameraData> cameras);

    /// Declare the pass that resolves the sun's page lookup once per prepass receiver.
    /// Returns an invalid texture when the pass cannot run this frame.
    Rendering::RenderGraph::RGTexture DeclareSunMask(Rendering::RenderGraph::RGFrame& frame,
                                                     const VirtualShadowSunMaskRequest& request);
    Rendering::RenderGraph::RGTexture GetViewSunMask(const Rendering::RenderGraph::RGFrame& frame,
                                                     Rendering::ViewId view) const;

    /// Returns the compute software rasterizer (initializes lazily if device is set).
    VirtualShadowSoftwareRasterizer* EnsureSoftwareRasterizer();
    /// Returns the ClusterLOD compute skinning/refit helper for deformed VSM casters.
    ClusterLODSoftwareRasterizer* EnsureClusterLodSoftwareRasterizer();

    /// Declare compute software rasterization and per-tile Reverse-Z depth merge into `plan.Atlas`.
    bool DeclareSoftwareRasterPages(Rendering::RenderGraph::RGFrame& frame, Rendering::ViewId view,
                                    const RasterPlan& plan, const VsmSwRenderGraphInputs& inputs);

    /// Called by the table's single preparation task before publishing a resident mapping.
    bool ValidatePage(Rendering::ViewId view, const RasterPlan& plan,
                      const VirtualShadowPageWork& work, const DepthProducerState& producer);

    /// Called only after this page's complete prepared draw packet records and submits.
    bool CertifyPage(Rendering::ViewId view, const RasterPlan& plan,
                     const VirtualShadowPageWork& work, const DepthProducerState& producer,
                     bool recorded);

    void OnViewReleased(Rendering::ViewId view) override;
    void OnFrameSubmittedRG(Rendering::RenderGraph::RGFrame& frame,
                            const Rendering::IDevice::GpuSyncToken& token) override;
    void OnFrameAbortedRG(Rendering::RenderGraph::RGFrame& frame) override;
    void OnFrameStreamRetiredRG(Rendering::RenderGraph::RGFrame& frame) override;
    void OnDeviceRebuilt(Rendering::IDevice* device) override;

  private:
    struct MinMaxState;
    struct ViewState;
    struct PreparedPage;

    bool EnsureMinMaxPipeline();
    void ResetMinMax(bool destroyDeviceResources);

    ViewState* FindView(Rendering::ViewId view, const RasterPlan& plan);
    // The pool size of a new view: the configured pages, at most the device's array layer limit.
    uint32_t PhysicalPages();
    bool IsCurrentPage(Rendering::ViewId view, const RasterPlan& plan, const VirtualShadowPageWork& work);
    bool MatchesLayout(Rendering::ViewId view, const RasterPlan& plan,
                        const VirtualShadowFeedbackLayout& layout);
    bool PreparePageTable(Rendering::RenderGraph::RGPrepareContext& context, const RasterPlan& plan,
        Rendering::ViewId view, std::span<PreparedPage> pages, std::span<uint32_t> words, RenderServices& services);
    void CollectRetiredViews();

    Rendering::IDevice* m_Device = nullptr;
    VirtualShadowOptions m_Options;
    uint64_t m_NextViewGeneration = 1;
    uint32_t m_LoggedPoolLimit = 0;
    FlatMap<Rendering::ViewId, std::unique_ptr<ViewState>> m_Views;
    std::vector<std::unique_ptr<ViewState>> m_RetiredViews;
    std::shared_ptr<MinMaxState> m_MinMax;
    std::unique_ptr<VirtualShadowSoftwareRasterizer> m_SoftwareRaster;
    std::unique_ptr<ClusterLODSoftwareRasterizer> m_ClusterLodRaster;
    std::unique_ptr<VirtualShadowSunMask> m_SunMask;
};
} // namespace GameEngine::Engine::Renderer
