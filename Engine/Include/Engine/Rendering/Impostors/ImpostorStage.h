#pragma once

#include "AssetCore/GUID.h"
#include "Engine/Rendering/IRenderFeature.h"
#include "Engine/Rendering/MeshGPURegistry.h"
#include "Mathematics/Octahedral.h"
#include "Mathematics/Vector3.h"
#include "Rendering/Core/GPUDrawStreamBuilder.h"

#include <atomic>
#include <span>
#include <string_view>
#include <vector>

namespace GameEngine::Engine::Renderer
{

class Material;
class RenderServices;
struct ImpostorAtlas;

/// Whole-tree sway of a card: the foliage_wind.glsl height range and sway amplitude of its source parts.
struct ImpostorFoliageSway
{
    float BaseY = 0.0f;
    float Height = 1.0f;
    float MaxDisplacement = 0.0f; // Meters at the top of the height range.

    bool operator==(const ImpostorFoliageSway&) const = default;
};

/// What places a card: a scene instance's transform, or a packed forest placement.
enum class ImpostorCardSource : uint8
{
    SceneInstance,
    PackedForest,
    Plant,
};

/// The impostor last stage on the GPU (docs/development/tree-impostor-stage.mdx, Step 4). A mesh
/// part linked to a card draws that card past the switch coverage: the scatter
/// (draw_command_scatter.comp) selects per instance and moves the primary part's record to the
/// card's batch row. This feature owns the card quad, the switch constants and the links.
class ImpostorStage final : public IRenderFeature
{
public:
    /// The card stays until the coverage is the switch coverage * (1 + kSwitchHysteresis).
    static constexpr float kSwitchHysteresis = 0.15f;

    /// False when GE_IMPOSTORS=0 keeps every model on its meshes.
    static bool IsEnabled();

    /// The automatic switch coverage of a view: one atlas frame's pixels over the view height.
    static float DefaultSwitchCoverage(const RenderServices& services, Rendering::ViewId viewId);

    /// Registers the card quad, a [0,1] UV square that impostor_card.glsl places, and publishes its
    /// GPU-scene index to the slices. Call each frame before linking; a dedup hit costs a lookup.
    void EnsureCardMesh(RenderServices& services);
    Rendering::MeshGPUHandle CardMesh() const { return m_CardMesh; }

    /// Sets the impostor fields of a slice's LOD parameters. GE_IMPOSTORS=0 leaves every linked
    /// mesh on its mesh, as a reference for comparisons.
    void ApplyToSlice(Rendering::GPUDrawStreamBuilder::ViewLODParams& lod, const RenderServices& services,
                      Rendering::ViewId viewId) const;

    /// Prewarms the card material pipeline asynchronously before an atlas finishes baking so the
    /// first switch frame does not stall compiling Surfaces/impostor.glsl.
    void PrewarmCardMaterial(RenderServices& services, ImpostorCardSource source, bool enableSubsurface = false);

    /// Registers (or points at a new atlas) the card material `material` of an atlas: the engine's
    /// Surfaces/impostor.glsl, fitted to the sphere (`center`, `radius`) in object space. A scene card
    /// uses VertexModifiers/impostor_card.glsl; a packed forest card uses VertexModifiers/forest_impostor.glsl,
    /// which reads its placement and its sway from the forest draw. Returns the material once its
    /// pipeline is built.
    static const Material* RegisterCardMaterial(RenderServices& services, const GUID& material, std::string_view name,
                                                const ImpostorAtlas& atlas, const Mathematics::Vector3& center,
                                                float radius, uint32 framesPerSide, Mathematics::OctahedralLayout layout,
                                                ImpostorCardSource source, float normalCoherenceWeight = 1.0f,
                                                bool enableSubsurface = false, const Material* windSource = nullptr);

    /// The GPU-scene mesh indices of `parts`, in order; empty when a part is not resident yet.
    static std::vector<uint32> PartMeshIndices(const RenderServices& services,
                                               std::span<const Rendering::MeshGPUHandle> parts);

    /// Links the parts of one object (their GPU-scene mesh indices, PartMeshIndices) to `card`.
    /// parts[0] is the primary part, which draws the card; the others draw nothing past the switch.
    /// Every part must have the same instance sphere, so all parts switch in the same frame. Links
    /// all parts or none: returns false when the card cannot draw.
    bool Link(RenderServices& services, std::span<const uint32> partMeshes, const Material& card,
              float switchCoverage = 0.0f) const;

    /// Removes the links of the parts; they draw their meshes at every distance.
    static void Unlink(RenderServices& services, std::span<const uint32> partMeshes);

    /// Names each card to the views of `worldId`, so the world passes draw the card rows that the
    /// scatter fills. Call once per frame with every card the caller has linked.
    void SubmitCards(RenderServices& services, uint64 worldId, std::span<const Material* const> cards) const;

    void OnDeviceRebuilt(Rendering::IDevice* device) override;

private:
    static constexpr uint32 kNoCardMesh = 0xFFFFFFFFu;
    // Read by the slice registration, written by the system that ensures the quad.
    std::atomic<uint32> m_CardMeshIndex{kNoCardMesh};
    std::atomic<uint8> m_PrewarmedCardMask{0u};
    Rendering::MeshGPUHandle m_CardMesh;
};

} // namespace GameEngine::Engine::Renderer
