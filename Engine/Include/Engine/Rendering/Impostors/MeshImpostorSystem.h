#pragma once

#include "AssetCore/AssetReloadInvalidator.h"
#include "AssetCore/GUID.h"
#include "Components/Rendering/ForestStand.h"
#include "ECS/ChangeFilter.h"
#include "ECS/Systems.h"
#include "Engine/Rendering/MeshGPURegistry.h"
#include "JobSystem/TaskHandle.h"
#include "Mathematics/Vector3.h"
#include "Types/FlatMap.h"
#include "Types/FlatSet.h"
#include "Types/Types.h"

#include <array>
#include <atomic>
#include <cstddef>
#include <memory>
#include <string>
#include <string_view>
#include <vector>

namespace GameEngine
{
class Asset;
class AssetFuture;
class AssetManager;
class ModelAsset;
namespace Components
{
struct MeshRenderer;
struct WorldTransform;
}
} // namespace GameEngine

namespace GameEngine::Engine::Renderer
{

class ImpostorBaker;
struct ImpostorAtlas;
struct ImpostorBakeRequest;
class Material;
class ImpostorStage;
class RenderServices;

/// Gives the impostor stage to every model whose setting `assets.model.impostor` is on
/// (docs/development/tree-impostor-stage.mdx, Step 4). It finds the parts the world draws of each
/// such model, bakes the model's atlas, registers its card material and links the parts to the
/// card once the card can draw. The scatter then selects mesh or card per instance on the GPU.
/// An evicted atlas unlinks the parts, so they draw their meshes again.
/// The tree model of a packed forest stand is a card source too: its parts come from the model asset
/// with the stand's part materials, so the stand draws its cards and near meshes without a scene
/// instance of the model. A scene instance of the model gives the parts instead.
class MeshImpostorSystem : public ECS::ISystem
{
public:
    /// `assets` gives the models; null finds no model.
    MeshImpostorSystem(RenderServices* renderServices, AssetManager* assets);
    ~MeshImpostorSystem() override;

    const char* GetName() const override { return "MeshImpostor"; }
    void Update(ECS::World& world, float32 deltaTime) override;
    // It writes GPUScene mesh rows and batch counts, which have one writer at a time.
    bool RequiresExclusiveUpdate() const override { return true; }

    /// One part of a model with the material it bakes with.
    struct Part
    {
        Rendering::MeshGPUHandle Mesh;
        GUID Material;

        bool operator==(const Part&) const = default;
    };

private:
    static constexpr uint32 kNoInstance = 0xFFFFFFFFu;

    // One placement of a model: the renderers of its parts with the same world transform.
    struct Placement
    {
        // The GPU instance of each part, indexed by submesh; kNoInstance while missing.
        std::vector<uint32> Instances;
        // Two renderers of one part share the transform: no part can own the decision.
        bool HasDuplicatePart = false;
    };

    struct ModelImpostor
    {
        // Indexed by submesh. An empty part prevents the model from linking.
        std::vector<Part> Parts;
        Mathematics::Vector3 Center;
        float Radius = 0.0f;
        float SwitchCoverage = 0.0f;
        uint64 MeshHash = 0;
        bool HasConflictingParts = false;
        // The parts come from the model asset for the forest stands that name the model. No scene
        // instance draws the model, so no placement links to a card.
        bool FromStands = false;
        // The card material index and the part mesh indices the link holds; empty while not linked.
        uint32 LinkedMaterial = 0xFFFFFFFFu;
        std::vector<uint32> LinkedMeshes;
        // Keyed by a hash of the world transform (PlacementKey).
        FlatMap<uint64, Placement> Placements;
    };

    // The models a scan has met: a null source records a model checked but not eligible.
    struct ScanState
    {
        AssetManager* Assets = nullptr;
        FlatMap<GUID, SharedPtr<Asset>> Sources;
        FlatMap<GUID, ModelImpostor> Models;
        // Opted-in models that cannot take a card, with the reason.
        FlatMap<GUID, std::string_view> Refusals;
        // A part had no GPU instance yet, so its placement waits for the next scan.
        bool MissingInstance = false;
    };

    // A stand part material while it loads and registers.
    struct PartMaterialLoad
    {
        std::unique_ptr<AssetFuture> Load;
        // Parses the material's surface before it registers (ParseMaterialSurfacesOffThread).
        JobSystem::TaskHandle SurfaceParse;
        bool SurfaceParseStarted = false;
        SharedPtr<Asset> Landed;
    };

    // A tree model that the world's forest stands name, with its parts from the model asset.
    struct StandModel
    {
        // The stand's material of each part, by mesh index; a null entry keeps the model's material.
        std::array<GUID, Components::kForestStandPartCapacity> Materials{};
        std::array<PartMaterialLoad, Components::kForestStandPartCapacity> MaterialLoads;
        // The load while the model is not resident.
        std::unique_ptr<AssetFuture> Load;
        // Parses the surfaces of the model's materials before they register (ParseModelSurfacesOffThread).
        JobSystem::TaskHandle SurfaceParse;
        bool SurfaceParseStarted = false;
        // Indexed by submesh, with the materials of the model file; empty until they are registered.
        std::vector<Part> EmbeddedParts;
        // EmbeddedParts with Materials applied; empty until every stand material is registered.
        std::vector<Part> Parts;
        // The model can never take a card. LogRefusal gave the reason.
        bool Refused = false;
    };

    // Rebuilds the parts of the opted-in models from the world's mesh renderers.
    void Scan(ECS::World& world);
    // Adds the tree models that the world's forest stands name and no scene instance draws. Removes
    // the models that no stand names now.
    void AddStandModels(uint64 worldId);
    // The model once its parts are registered, else null. It requests the load and the registration
    // and does not wait for them, so a later update finds the model.
    SharedPtr<Asset> ResolveStandModel(const GUID& model, StandModel& stand);
    // True once the model's meshes and materials are registered and EmbeddedParts holds them. It does not wait.
    bool RegisterEmbeddedParts(const GUID& model, StandModel& stand, Asset& asset);
    // True once the stand's material of the part is registered. It requests the load and does not wait.
    bool ResolvePartMaterial(const GUID& model, StandModel& stand, uint32 part);
    // Marks the stand model as one that can never take a card, and warns once.
    void RefuseStandModel(const GUID& model, StandModel& stand, std::string_view reason);
    // The impostor of an opted-in model, without parts.
    static ModelImpostor DescribeModel(const GUID& guid, const ModelAsset& model);
    // Adds one mesh renderer to the scan: the model's eligibility on first sight, then its part and
    // its place in the placement of its world transform.
    static void AddRenderer(ScanState& scan, const Components::MeshRenderer& renderer,
                            const Components::WorldTransform& transform, uint32 instanceIndex);
    // Names the owner of every part of every complete placement on the GPU scene, and clears the
    // owners that the scan no longer finds.
    void ApplyOwners();
    // Returns the card material once the parts are linked to it, else null.
    const Material* UpdateModel(const GUID& model, ModelImpostor& impostor, ImpostorBaker& baker,
                                ImpostorStage& stage, uint64 worldId);
    // Registers the packed forest card of a model's atlas and publishes it to the forest sessions that draw the model.
    void PublishForestCard(const GUID& model, const ModelImpostor& impostor, const ImpostorAtlas& atlas,
                           const ImpostorBakeRequest& request, uint64 worldId, float normalCoherenceWeight);
    void UnlinkModel(ModelImpostor& impostor);
    // Warns once that a model takes no card, and why. Its scene instances keep their meshes, or with
    // `forStands`, the forest stands that name it draw no trees.
    void LogRefusal(const GUID& model, std::string_view reason, bool forStands);
    // The project path of the model, else its GUID.
    std::string ModelName(const GUID& model) const;

    RenderServices* m_RenderServices = nullptr;
    AssetManager* m_Assets = nullptr;
    FlatMap<GUID, ModelImpostor> m_Models;
    FlatMap<GUID, StandModel> m_StandModels;
    // The owners on the GPU scene, by instance (GPUScene::SetInstanceImpostorOwner).
    FlatMap<uint32, uint32> m_Owners;
    // A part without a GPU instance retries the scan after kRescanInterval updates, not every frame.
    static constexpr uint32 kRescanInterval = 16;
    uint32 m_UpdatesUntilRescan = 0;
    bool m_RescanPending = false;
    // The models with a refusal warning; a model leaves the set when it links.
    FlatSet<GUID> m_RefusalsLogged;
    // The models whose stands set different part materials, with a warning.
    FlatSet<GUID> m_PartMaterialConflictsLogged;
    ECS::ChangeGate m_MeshRendererGate;
    // A destroy that empties its chunk stamps no column, so the structural version also starts a scan.
    std::size_t m_StructuralVersion = static_cast<std::size_t>(-1);
    uint64 m_DeviceGeneration = 0;
    std::atomic<bool> m_ModelReloaded{false};
    AssetReloadInvalidator m_ModelReloadInvalidator;
};

} // namespace GameEngine::Engine::Renderer
