#pragma once

#include "Mathematics/Matrix4x4.h"
#include "Types/FlatMap.h"

#include <compare>
#include <cstddef>
#include <cstdint>
#include <limits>
#include <optional>
#include <span>
#include <vector>

namespace GameEngine::Engine::Renderer
{

inline constexpr uint32_t kVirtualShadowPageTexels = 128;
inline constexpr uint32_t kVirtualLocalShadowPagesPerAxis = 128;
inline constexpr uint32_t kVirtualShadowClipLevels = 16;
inline constexpr uint32_t kUnmappedShadowPage = std::numeric_limits<uint32_t>::max();

enum class VirtualShadowLight : uint8_t
{
    Directional,
    Spot,
    Point,
};

/// The number of VirtualShadowLight values.
inline constexpr std::size_t kVirtualShadowLightFamilies = 3;

struct VirtualShadowPage
{
    uint64_t LightId = 0;
    VirtualShadowLight Family = VirtualShadowLight::Directional;
    uint8_t Projection = 0; // Clip level for a sun, cube face for a point light.
    uint8_t Mip = 0;
    int64_t X = 0; // World-fixed signed coordinates for directional clipmaps.
    int64_t Y = 0;

    auto operator<=>(const VirtualShadowPage&) const = default;
};

// Crop an existing light projection to one page for fixed-function depth
// raster. Page coordinates start at the top left and clip Y points up.
std::optional<Mathematics::Matrix4x4> CropVirtualShadowProjection(
    const Mathematics::Matrix4x4& lightProjection, uint32_t pagesPerAxis, uint32_t x, uint32_t y);

struct VirtualShadowPageWork
{
    VirtualShadowPage Page;
    uint32_t Tile = kUnmappedShadowPage;
    uint64_t Revision = 0;
    bool NeedsRender = false;
    /// The tile holds this page at an older caster pose and draws it again, so the page stays readable.
    bool Refresh = false;
};

/// Most page depth passes that one view records in one frame.
inline constexpr uint32_t kVirtualShadowPageRenderBudget = 24;
/// Most deformed pages that one view refreshes in one frame, after the missing pages.
inline constexpr uint32_t kVirtualShadowDeformedRefreshBudget = 8;
/// Frames the first deformed page of the finest level may wait. Each coarser level doubles it.
inline constexpr uint64_t kVirtualShadowDeformedMaxAgeFrames = 4;
/// A deformed page's wait limit grows by its first value every this many pages within its own
/// level/mip so promoting coarse fallback pages never starves finer levels.
inline constexpr double kVirtualShadowDeformedRefreshRowScale = 64.0;

/// Number of physical tiles kept outside the resident slice so newly demanded pages can map
/// without waiting for in-flight lower-priority tiles to retire.
uint32_t VirtualShadowRetirementReserve(uint32_t tileCount, uint32_t framesInFlight);

/// Default starting physical pool size before demand grows it toward the configured cap.
inline constexpr uint32_t kVirtualShadowInitialPoolPages = 256;

/// Initial per-view physical pool size before demand grows it toward maxPages.
uint32_t VirtualShadowInitialPoolPages(uint32_t maxPages);

/// Next per-view physical pool size (doubling up to maxPages) so usable pages
/// (pool - retirementReserve) cover demandCount without evicting visible pages.
uint32_t VirtualShadowPoolPagesForDemand(uint32_t currentPages, uint32_t maxPages,
                                         size_t demandCount, uint32_t framesInFlight);

// CPU reference for a per-view page table backed by a bounded depth atlas.
class VirtualShadowPageCache
{
public:
    explicit VirtualShadowPageCache(uint32_t tileCount);

    // The caller supplies visible pages in priority order, including coarse
    // fallback pages it will publish. Distinct, valid requests each get a row.
    // The first tileCount - reserve rows are eligible for residency (when
    // retirementReserve > 0, reserve tiles stay unpinned so up to
    // kVirtualShadowPageRenderBudget newly mapped pages per frame never starve
    // behind in-flight lower-priority tiles). Without reserve, an in-flight
    // lower priority tile may delay a new mapping until completedFrame advances.
    // Deformed pages refresh in the render budget that missing pages leave, the pages with the
    // highest wait over limit first. The limit grows with the level and with the row, so near fine
    // pages refresh most often and no page waits forever.
    std::vector<VirtualShadowPageWork> Plan(
        std::span<const VirtualShadowPage> requests, uint64_t frame, uint64_t completedFrame,
        uint32_t retirementReserve = 0);

    // Record that the depth pass of a page submitted. A missing page publishes only after this.
    // A refreshed page stays published while it draws: the render graph orders its atlas write before the reads.
    bool MarkRendered(const VirtualShadowPageWork& work);
    /// Whether this tile still names the same page and content revision.
    bool Contains(const VirtualShadowPageWork& work) const;
    void MarkDirty(const VirtualShadowPage& page);
    void InvalidateLight(VirtualShadowLight family, uint64_t lightId);
    void InvalidateProjection(const VirtualShadowPage& origin);
    void InvalidateAll();
    /// Vertex deformation moved casters in the rendered pages. The pages stay
    /// published and refresh over the next frames, as Plan describes.
    void MarkDeformed();

    template <class Predicate>
    void InvalidatePages(Predicate&& matches)
    {
        for (auto& tile : m_Tiles)
            if (tile.Page && matches(*tile.Page))
                Invalidate(tile);
    }

    template <class Predicate>
    void MarkDeformedPages(Predicate&& matches)
    {
        for (auto& tile : m_Tiles)
            if (tile.Page && matches(*tile.Page))
                tile.Deformed = tile.Rendered;
    }

private:
    struct Tile
    {
        std::optional<VirtualShadowPage> Page;
        uint64_t LastUse = 0;
        uint64_t Revision = 0;
        uint64_t RenderFrame = 0;
        /// The Plan call whose resident rows name this tile's page.
        uint64_t PlanStamp = 0;
        bool Rendered = false;
        bool Deformed = false;
    };

    void Invalidate(Tile& tile);
    void RefreshDeformed(std::span<VirtualShadowPageWork> rows, uint64_t frame);
    void RemoveRepeatedNewPages(std::vector<VirtualShadowPageWork>& work);
    void MapNewPages(std::span<VirtualShadowPageWork> rows, uint64_t stamp, uint64_t completedFrame,
                     bool capToRenderBudget);

    std::vector<Tile> m_Tiles;
    FlatMap<VirtualShadowPage, uint32_t> m_Mappings;
    std::vector<uint32_t> m_NewRows; // Rows of the current Plan call whose page has no tile.
    uint64_t m_NextRevision = 1;
    uint64_t m_PlanStamp = 0;
};

/// True when work has at least one directional page and every demanded page at the coarsest
/// demanded directional clip level is either already resident (or refreshing in place) or mapped
/// to be rendered within kVirtualShadowPageRenderBudget in this frame. Finer levels may overflow
/// the physical pool and fade into this level via VirtualShadowResidentRadius.
bool VirtualShadowDirectionalCoarsestDemandedLevelResident(std::span<const VirtualShadowPageWork> work);

} // namespace GameEngine::Engine::Renderer
