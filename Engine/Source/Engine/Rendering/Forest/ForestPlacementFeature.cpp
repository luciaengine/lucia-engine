#include "ForestPlacementFeature.h"

#include "Assets/AssetManager.h"
#include "ForestImpostorDraw.h"

#include "Engine/Rendering/Impostors/ImpostorAtlasCache.h"
#include "ForestNearMeshCandidates.h"
#include "ForestPlacementGpuData.h"
#include "ForestPlacementSession.h"
#include "Engine/Rendering/DepthDrawRecorder.h"
#include "Core/Time.h"
#include "Engine/Rendering/Forest/ForestSplatCells.h"
#include "Engine/Rendering/FrameOrchestrator.h"
#include "Engine/Rendering/Impostors/ImpostorBaker.h"
#include "Engine/Rendering/Impostors/ImpostorStage.h"
#include "Engine/Rendering/MaterialVertexAnimation.h"
#include "Engine/Rendering/MeshLODThresholds.h"
#include "Engine/Rendering/RenderOrigin.h"
#include "Engine/Rendering/RenderServices.h"
#include "Engine/Rendering/TextureService.h"
#include "Engine/Rendering/ViewReadbackUtils.h"
#include "Logger/Logger.h"
#include "Platform/Environment.h"
#include "Rendering/Core/GPUInstanceDepthClass.h"
#include "Rendering/Core/GPUScene.h"
#include "Rendering/Core/HashUtils.h"

#include <algorithm>
#include <cmath>
#include <cstring>
#include <limits>
#include <numbers>

namespace GameEngine::Engine::Renderer
{
using namespace Rendering;
using namespace Rendering::RenderGraph;

namespace
{
// The largest radius scale of a splat disk (forest_splat_disk.glsl: kForestSplatOverheadGrowth).
constexpr float kSplatDiskGrowth = 1.15f;
// The disk radius in cells at full coverage (forest_splats.glsl: kForestSplatDiskRadius).
constexpr float kSplatDiskRadius = 0.79788456f;
// The smallest sway in meters of a splat crown; a calm card still lets the splats move.
constexpr float kSplatMinimumSway = 0.35f;
constexpr float kSplatJitterRadius = 0.519616f; // sqrt(3) times 0.3 cells per axis.

float SplatReach(const ForestSplatCells& splats)
{
    float reach = 0.0f;
    for (const ForestSplatCell& cell : splats.Cells)
    {
        const uint32 word = cell.PositionCoverage;
        const Mathematics::Vector3 grid{static_cast<float>(word & 0xffu), static_cast<float>((word >> 8u) & 0xffu),
                                        static_cast<float>((word >> 16u) & 0xffu)};
        reach = std::max(reach, (splats.Origin + grid * splats.CellSize).Length());
    }
    return reach + splats.CellSize * kSplatDiskRadius * kSplatDiskGrowth;
}

bool FitsPageOcclusionBounds(const ForestPlacementSession& session)
{
    if (!session.Card)
        return false;
    const auto& card = *session.Card;
    const float reach = session.Splats
        ? session.SplatReach + session.Splats->CellSize * kSplatJitterRadius +
              std::max(kSplatMinimumSway, card.Sway.MaxDisplacement)
        : ForestCardReach(card);
    return reach <= session.Placements->Store().BoundRadius();
}
} // namespace

std::shared_ptr<ForestPlacementSession> ForestPlacementFeature::Attach(
    std::shared_ptr<ForestPlacementRuntime> placements, AssetManager& assets, uint64 world, const GUID& model,
    float detailDistance, uint32 nearBudget, std::shared_ptr<const ForestSplatCells> splats)
{
    if (!placements || placements->SlotCount() == 0 || !std::isfinite(detailDistance) || detailDistance <= 0 || model.IsNull())
        return {};
    std::erase_if(m_Sessions, [](const auto& session) { return session.expired(); });
    auto session = std::make_shared<ForestPlacementSession>();
    session->Placements = std::move(placements);
    session->Assets = &assets;
    session->DetailDistance = detailDistance;
    session->NearBudget = nearBudget;
    session->World = world;
    session->Model = model;
    session->SplatReach = splats ? SplatReach(*splats) : 0.0f;
    if (splats)
        if (auto coarse = CoarsenForestSplatCells(*splats))
        {
            session->CoarseSplatReach = SplatReach(*coarse) + coarse->CellSize * kSplatJitterRadius;
            session->CoarseSplats = std::make_shared<const ForestSplatCells>(std::move(*coarse));
        }
    session->Splats = std::move(splats);
    session->Scope = "Forest.Detail." + std::to_string(++m_NextSession);
    for (uint32 cascade = 0; cascade < kMaxDepthEmitCascades; ++cascade)
        session->ShadowScopes[cascade] = session->Scope + ".Shadow" + std::to_string(cascade);
    m_Sessions.push_back(session);
    return session;
}

const ForestStageControls& ForestPlacementFeature::StageControls(ViewPurpose purpose) const
{
    static constexpr ForestStageControls kAuthored;
    return purpose == ViewPurpose::EditorScene ? m_StageControls : kAuthored;
}

void ForestPlacementFeature::SetStageControls(const ForestStageControls& controls)
{
    m_StageControls = controls;
}

std::optional<Mathematics::AABB> ForestPlacementFeature::ShadowBounds(uint64 world,
    const Mathematics::WorldPosition& origin) const
{
    std::optional<Mathematics::AABB> bounds;
    for (const auto& entry : m_Sessions)
    {
        const auto session = entry.lock();
        if (!session || session->World != world || !session->CastsShadows || session->Refused || session->Splats)
            continue;
        if (const auto stand = session->Placements->BoundsRelativeTo(origin))
        {
            if (bounds)
                bounds->Expand(*stand);
            else
                bounds = stand;
        }
    }
    return bounds;
}

bool ForestPlacementFeature::WantsPageOcclusion(uint64 world, ViewPurpose purpose) const
{
    const auto& controls = StageControls(purpose);
    if (!controls.Hzb)
        return false;
    return std::ranges::any_of(m_Sessions, [world, &controls](const auto& weak) {
        const auto session = weak.lock();
        return session && session->World == world && session->DrawsColor && !session->Refused &&
               (controls.Impostors || session->Splats) && FitsPageOcclusionBounds(*session);
    });
}

std::vector<ForestTreeSource> ForestPlacementFeature::TreeModels(uint64 world) const
{
    std::vector<ForestTreeSource> trees;
    for (const auto& entry : m_Sessions)
        if (const auto session = entry.lock(); session && session->World == world && !session->Refused)
            trees.push_back({session->Model, session->PartMaterials});
    std::stable_sort(trees.begin(), trees.end(),
                     [](const ForestTreeSource& a, const ForestTreeSource& b) { return a.Model < b.Model; });
    std::vector<ForestTreeSource> models;
    for (const ForestTreeSource& tree : trees)
    {
        if (models.empty() || models.back().Model != tree.Model)
            models.push_back(tree);
        else if (models.back().PartMaterials != tree.PartMaterials)
            models.back().ConflictingPartMaterials = true;
    }
    return models;
}

bool ForestPlacementFeature::WantsCard(uint64 world, const GUID& model) const
{
    for (const auto& entry : m_Sessions)
        if (const auto session = entry.lock(); session && session->World == world &&
            session->Model == model && session->WantsCard)
            return true;
    return false;
}

void ForestPlacementFeature::ClearCards(uint64 world)
{
    for (const auto& entry : m_Sessions)
        if (const auto session = entry.lock(); session && session->World == world)
            session->Card.reset();
}

float ForestCardReach(const ForestImpostorCard& card)
{
    const Mathematics::Vector3 center{card.Bounds.x, card.Bounds.y, card.Bounds.z};
    return center.Length() + card.Bounds.w * std::numbers::sqrt2_v<float> + card.Sway.MaxDisplacement;
}

namespace
{
void RefuseCard(ForestPlacementSession& session, float reach)
{
    session.Reset(false);
    session.Refused = true;
    const auto& store = session.Placements->Store();
    LOG_WARNING("Forest: {} was cooked with a bound radius of {:.2f} m, but the tree reaches {:.2f} m from its root. "
                "The forest draws its overview mesh only. Cook the archive again with a radius of at least {}.",
                store.File().string(), store.BoundRadius(), reach, std::ceil(reach));
}
} // namespace

void ForestPlacementFeature::PublishCard(uint64 world, const GUID& model, const ForestImpostorCard& card,
                                        std::span<const ImpostorBakePart> sources)
{
    const float reach = ForestCardReach(card);
    for (const auto& entry : m_Sessions)
    {
        const auto session = entry.lock();
        if (!session || session->World != world || session->Model != model || session->Refused)
            continue;
        if (reach > session->Placements->Store().BoundRadius())
        {
            RefuseCard(*session, reach);
            continue;
        }
        if (!session->WantsCard)
            continue;
        session->Card = card;
        if (session->NearBudget == 0 && session->ShadowMeshBudget == 0)
            continue;

        session->SourceParts.assign(sources.begin(), sources.end());
    }
}

namespace
{
constexpr auto kForestMeshKeywords = MaterialKeyword::Instanced | MaterialKeyword::ForestMeshInstances;

struct ForestMeshDrawConstants
{
    uint32 FirstTransform;
    uint32 MaterialIndex;
};
static_assert(sizeof(ForestMeshDrawConstants) == 8);

struct ForestNearDraw
{
    DrawBindings::BufferEntry Buffer;
    RGBuffer Upload;
    std::vector<DrawCommand> Commands;
    std::vector<ForestMeshOwnedPlacement> Owners;
    std::array<uint64, kMaxMeshLODs> LodParts{};
    uint64 ClusterParts = 0;
    uint64 ClusterMaskedParts = 0;
    uint64 MeshTriangles = 0;
    double FarthestMeshMeters = 0;
    uint64_t UploadContentHash = 0;
    bool PrepassReady = false;
};

void RecordNearMeshCounts(ForestStageCounts& stages, const ForestNearDraw* near)
{
    if (!near)
        return;
    stages.LodParts = near->LodParts;
    stages.PackedClusterParts = near->ClusterParts;
    stages.PackedClusterMaskedParts = near->ClusterMaskedParts;
    stages.PackedMeshTriangles = near->MeshTriangles;
    stages.FadingTrees = std::ranges::count_if(near->Owners,
        [](const ForestMeshOwnedPlacement& tree) { return tree.MeshWeight < 1.0f; });
    stages.FarthestMeshMeters = near->FarthestMeshMeters;
}

void ObservePlacementCounts(ForestPlacementSession& session, const ForwardEmitContext& context,
                            const ForestPlacementCull::DrawBuffers& buffers, const ForestNearDraw* near,
                            bool visualize, std::span<const ForestDetailDraw> draws, bool archiveCards,
                            bool showOverview)
{
    static const bool logStats = Platform::EnvironmentSwitchEnabled("GE_FOREST_STATS", false);
    if (!logStats && !visualize && !session.CountSample.Ticket)
        return;

    auto& sample = session.CountSample;
    if (sample.Ticket)
    {
        const auto readCount = [](const auto& ticket, std::optional<uint32>& count)
        {
            if (!ticket || count)
                return;
            BufferReadbackResult result{};
            uint32 value = 0;
            if (ticket->TryGet(result) && result.bytes.size() == sizeof(value))
            {
                std::memcpy(&value, result.bytes.data(), sizeof(value));
                count = value;
            }
        };
        readCount(sample.Ticket, sample.FineCount);
        readCount(sample.CoarseTicket, sample.CoarseCount);
        if (sample.FineCount && sample.CoarseCount)
        {
            if (visualize && sample.Stages && sample.View == context.ViewId)
            {
                auto& stages = *sample.Stages;
                const uint64 emitted = uint64{*sample.FineCount} + *sample.CoarseCount;
                (session.Splats ? stages.Splats : stages.Impostors) = emitted;
                const uint64 ownedOrEmitted = emitted + sample.Meshes;
                stages.GpuCulledTrees = sample.DetailPlacements - std::min<uint64>(sample.DetailPlacements,
                                                                                ownedOrEmitted);
                session.LastStages = stages;
                session.LastStagesView = sample.View;
            }
            if (logStats)
                LOG_INFO("Forest.PlacedCount view={} frame={} standPages={} detailPages={} detailPlacements={} "
                     "cards={} meshes={} meshBatches={} coarseSplats={}", sample.View, sample.Frame, sample.StandPages,
                     sample.DetailPages, sample.DetailPlacements, *sample.FineCount + *sample.CoarseCount,
                     sample.Meshes, sample.MeshBatches, *sample.CoarseCount);
        }
        if (sample.Ticket->IsConsumed() && (!sample.CoarseTicket || sample.CoarseTicket->IsConsumed()))
            sample = {};
    }

    auto& frame = *context.Frame;
    constexpr uint64 kStageSamplePeriod = 12;
    if (sample.Ticket || (!(logStats && frame.ProfilingEnabled()) &&
                         !(visualize && frame.FrameIndex() % kStageSamplePeriod == 0)))
        return;

    auto ticket = RequestBufferReadbackRG(context.Device, frame, buffers.Args,
        offsetof(ForestPlacementIndirectDraw, InstanceCount), sizeof(ForestPlacementIndirectDraw::InstanceCount),
        "Forest.PlacedCount");
    if (!ticket)
        return;
    auto coarseTicket = buffers.CoarseArgs.IsValid() ? RequestBufferReadbackRG(context.Device, frame, buffers.CoarseArgs,
        offsetof(ForestPlacementIndirectDraw, InstanceCount), sizeof(ForestPlacementIndirectDraw::InstanceCount),
        "Forest.CoarsePlacedCount") : nullptr;
    if (buffers.CoarseArgs.IsValid() && !coarseTicket)
        return;

    uint32 placements = 0;
    for (const auto& page : draws)
        placements += page.PlacementCount;
    const auto pages = static_cast<uint32>(draws.size());
    const bool hasCoarse = coarseTicket != nullptr;
    sample = {std::move(ticket), frame.FrameIndex(), context.ViewId, session.Plan.VisiblePages - pages, pages,
              placements, near ? static_cast<uint32>(near->Owners.size()) : 0u,
              near ? static_cast<uint32>(near->Commands.size()) : 0u, std::move(coarseTicket), std::nullopt,
              hasCoarse ? std::nullopt : std::optional<uint32>(0u), std::nullopt};
    if (visualize)
    {
        ForestStageCounts stages{};
        RecordNearMeshCounts(stages, near);
        stages.OverviewPages = archiveCards || !showOverview ? 0 : sample.StandPages + session.Plan.StandFades.size();
        stages.ArchiveCardPages = archiveCards ? pages : 0;
        stages.FrustumCulledPages = session.Placements->Store().Pages().size() - session.Plan.VisiblePages;
        stages.UsedForestHzb = buffers.UsedOcclusion;
        sample.Stages = stages;
    }
}

struct ForestSourcePart
{
    const MeshGPUEntry* Mesh;
    const GPUMesh* Lod;
    const Material* Surface;
    MeshGPUHandle Handle;
    VertexAttributeFlags Attributes;
    const ForestClusterPart* Clusters;
};

// The drawable source parts of the tree, with the card entry coverage and the deformation margin
// of their materials. Call inside the registry's table scope.
struct ForestNearParts
{
    std::vector<ForestSourcePart> Parts;
    float Cutoff = 0.0f;
    float DeformationMargin = 0.0f;
};

std::optional<ForestNearParts> ResolveNearParts(const ForestPlacementSession& session, RenderServices& services,
    const MeshGPURegistry& registry, const ViewSseScales& scales, ViewId viewId)
{
    const auto& card = *session.Card;
    const auto& meshRows = services.GetGPUScene()->GetMeshes();
    const auto deformationMargins = services.Materials().MaterialDeformationMarginSpan();
    ForestNearParts near;
    near.Cutoff = card.SwitchCoverage > 0.0f ? card.SwitchCoverage : ImpostorStage::DefaultSwitchCoverage(services, viewId);
    near.Parts.reserve(session.SourceParts.size());
    for (const auto& source : session.SourceParts)
    {
        const auto* mesh = registry.Find(source.Mesh);
        const auto* surface = services.Materials().Registry().Find(source.Material);
        MeshGPUEntryBindings bindings{};
        if (!mesh || !surface || mesh->gpuMeshIndex >= meshRows.size() || mesh->indexCount == 0 ||
            surface->GetGpuSceneMaterialIndex() == 0xFFFFFFFFu || IsSkinned(mesh->vertexFlags) ||
            !registry.TryGetDrawableBindings(*mesh, bindings))
            return std::nullopt;
        const auto& lod = meshRows[mesh->gpuMeshIndex];
        near.Cutoff = std::min(near.Cutoff, ForestPartCardEntryCoverage(lod, scales.Default, scales.Tight));
        const uint32 materialIndex = surface->GetGpuSceneMaterialIndex();
        if (materialIndex < deformationMargins.size())
            near.DeformationMargin = std::max(near.DeformationMargin, deformationMargins[materialIndex]);
        const ForestClusterPart* clusters = nullptr;
        const size_t index = near.Parts.size();
        if (session.ClusterBake && index < session.ClusterBake->Draws.Parts.size())
        {
            const auto& part = session.ClusterBake->Draws.Parts[index];
            if (part.Source == source.Mesh)
                clusters = &part;
        }
        near.Parts.push_back({mesh, &lod, surface, source.Mesh,
                              BoundStreamVertexFlags(*mesh, bindings, surface->IgnoresVertexColor()), clusters});
    }
    return near;
}

// True when every part's color variant for the near-mesh pass is ready to record.
bool WarmNearParts(RenderServices& services, const ForwardEmitContext& context,
                   std::span<const ForestSourcePart> parts, MaterialKeyword pass,
                   const PipelineFormatKey& format, MaterialKeyword meshKeywords)
{
    const bool warmEqual = context.Purpose == ForwardEmitPurpose::World && context.Frame != nullptr &&
                           !Rendering::IsCompatShaderProfile() &&
                           services.HasDepthPrepassForView(*context.Frame, context.ViewId);
    bool warm = true;
    for (const auto& part : parts)
    {
        warm = services.Materials().Variants().WarmColorVariant(*part.Surface, part.Attributes,
            part.Mesh->topology, pass | meshKeywords, services.GetFrontFace(), format,
            PipelineVariantCache::VariantRequestKind::Draw) && warm;
        if (warmEqual && !SurfaceWritesImpostorDepth(part.Surface->GetCompileSpec().surfaceShaderPath))
            services.Materials().Variants().WarmColorVariant(*part.Surface, part.Attributes,
                part.Mesh->topology, pass | meshKeywords, services.GetFrontFace(),
                ColorDepthTest::EqualToPrepass, format);
    }
    return warm;
}

// Writes one draw per occupied ordinary LOD or resident cluster cut.
bool WriteNearCommands(RGFrame& frame, ForestNearDraw& draw, std::span<const ForestSourcePart> parts,
                       std::span<const ForestMeshTransform> treeTransforms, std::span<const float> coverages,
                       const ViewSseScales& scales, const MeshGPURegistry& registry, float modelRadius,
                       uint32 force, DrawProducerId producer, std::byte* transforms, std::span<const double> distances,
                       float lodStart, float lodEnd, MaterialKeyword meshKeywords)
{
    std::vector<uint32> treeLods(treeTransforms.size());
    uint32 firstTransform = 0;
    for (const auto& part : parts)
    {
        constexpr size_t kBins = kMaxMeshLODs * kMaxForestClusterCuts;
        std::array<const MeshGPUEntry*, kMaxMeshLODs> clusterMeshes{};
        std::array<uint32, kBins> lodCounts{};
        if (part.Clusters && force == 0xFFFFFFFFu)
            for (uint32 lod = 0; lod < kMaxMeshLODs; ++lod)
            {
                MeshGPUEntryBindings bindings{};
                const auto* mesh = registry.Find(part.Clusters->Levels[lod].Geometry);
                if (mesh && registry.TryGetDrawableBindings(*mesh, bindings))
                    clusterMeshes[lod] = mesh;
            }
        const float clusterSse = part.Clusters && part.Clusters->Masked ? scales.Tight : scales.Default;
        for (size_t tree = 0; tree < treeTransforms.size(); ++tree)
        {
            const uint32 lod = force == 0xFFFFFFFFu && lodEnd > 0.0f
                ? SelectForestDistanceLod(part.Lod->lodCount, distances[tree], lodStart, lodEnd)
                : SelectForestMeshLod(*part.Lod, coverages[tree], scales.Default, scales.Tight, force);
            const uint32 cut = clusterMeshes[lod]
                ? SelectForestClusterCut(part.Clusters->Levels[lod].Cuts, coverages[tree], modelRadius, clusterSse) : 0;
            const uint32 bin = lod * kMaxForestClusterCuts + cut;
            treeLods[tree] = bin;
            ++lodCounts[bin];
        }

        std::array<uint32, kBins> writeOffsets{};
        for (uint32 bin = 0; bin < kBins; ++bin)
        {
            const uint32 count = lodCounts[bin];
            if (count == 0)
                continue;
            const uint32 lod = bin / kMaxForestClusterCuts;
            const auto* clusterMesh = clusterMeshes[lod];
            auto range = part.Mesh->DrawForLod(lod);
            if (clusterMesh)
            {
                const auto& cut = part.Clusters->Levels[lod].Cuts[bin % kMaxForestClusterCuts];
                range = {cut.IndexCount, clusterMesh->firstIndex + cut.FirstIndex, clusterMesh->vertexOffset};
                draw.ClusterParts += count;
                if (part.Clusters->Masked)
                    draw.ClusterMaskedParts += count;
            }
            else
                draw.LodParts[lod] += count;
            draw.MeshTriangles += uint64{range.IndexCount / 3} * count;
            if (range.IndexCount == 0 || range.VertexOffset > static_cast<uint32>(std::numeric_limits<int32>::max()))
                return false;
            auto* constants = frame.AllocatePassData<ForestMeshDrawConstants>();
            *constants = {firstTransform, part.Surface->GetGpuSceneMaterialIndex()};
            writeOffsets[bin] = firstTransform;
            firstTransform += count;

            DrawCommand command{};
            command.Material = part.Surface;
            command.Geometry.Mesh = clusterMesh ? part.Clusters->Levels[lod].Geometry : part.Handle;
            command.PassKeywords = meshKeywords;
            command.IndexCount = range.IndexCount;
            command.FirstIndex = range.FirstIndex;
            command.VertexOffset = static_cast<int32>(range.VertexOffset);
            command.InstanceCount = count;
            command.Bindings.PushConstants = std::as_bytes(std::span(constants, 1u));
            command.Bindings.Buffers = std::span(&draw.Buffer, 1u);
            command.Producer = producer;
            draw.Commands.push_back(command);
        }
        // Write each LOD range directly to the upload ring in candidate order.
        for (size_t tree = 0; tree < treeTransforms.size(); ++tree)
        {
            const uint32 offset = writeOffsets[treeLods[tree]]++;
            std::memcpy(transforms + size_t{offset} * sizeof(ForestMeshTransform),
                        &treeTransforms[tree], sizeof(ForestMeshTransform));
        }
    }
    return true;
}

ForestNearDraw* BuildNearDraw(RGFrame& frame, std::span<const ForestSourcePart> parts,
    std::span<const ForestNearMeshCandidate> demand, const ViewSseScales& scales,
    const MeshGPURegistry& registry, float modelRadius, uint32 force, DrawProducerId producer,
    MaterialKeyword meshKeywords, bool shadow, float lodStart = 0.0f, float lodEnd = 0.0f)
{
    auto* draw = frame.AllocatePassData<ForestNearDraw>();
    std::vector<ForestMeshTransform> treeTransforms;
    std::vector<float> coverages;
    std::vector<double> distances;
    if (lodEnd > 0.0f)
        distances.reserve(demand.size());
    treeTransforms.reserve(demand.size());
    coverages.reserve(demand.size());
    draw->Owners.reserve(demand.size());
    for (const auto& tree : demand)
    {
        if (const auto transform = PackForestMeshTransform(tree))
        {
            treeTransforms.push_back(*transform);
            draw->FarthestMeshMeters = std::max(draw->FarthestMeshMeters, std::sqrt(tree.DistanceSquared));
            coverages.push_back(tree.Coverage);
            if (lodEnd > 0.0f)
                distances.push_back(std::sqrt(tree.DistanceSquared));
            draw->Owners.push_back({tree.Ticket, tree.LocalPlacement, tree.MeshWeight});
        }
    }
    if (draw->Owners.empty())
        return nullptr;

    const auto bytes = treeTransforms.size() * parts.size() * sizeof(ForestMeshTransform);
    const auto upload = frame.AllocUpload(bytes);
    if (!upload.Valid())
        return nullptr;
    draw->Upload = frame.ImportExternalBuffer("Forest.NearMeshTransforms", upload.Buffer);
    if (!draw->Upload.IsValid())
        return nullptr;
    draw->Buffer = {HashStringId("ForestMeshTransforms"), upload.Buffer, upload.Offset, bytes};
    // Upload memory can be write-combined. Only shadow draws need a content key, and reading
    // the ring back byte by byte can stall the CPU. Hash the exact packed order in cached memory.
    std::vector<std::byte> shadowTransforms;
    if (shadow)
        shadowTransforms.resize(bytes);
    auto* transforms = shadow ? shadowTransforms.data() : static_cast<std::byte*>(upload.Ptr);
    if (!WriteNearCommands(frame, *draw, parts, treeTransforms, coverages, scales, registry, modelRadius, force, producer,
                           transforms, distances, lodStart, lodEnd, meshKeywords))
        return nullptr;
    if (shadow)
    {
        draw->UploadContentHash = Hashing::Fnv1a64(transforms, bytes);
        std::memcpy(upload.Ptr, transforms, bytes);
    }
    return draw;
}

ForestNearDraw* PrepareNearDraw(ForestPlacementSession& session, const ForwardEmitContext& context,
    const CameraData& camera, const ForestPlacementView& view, MaterialKeyword pass, const PipelineFormatKey& format,
    const ForestStageControls& controls)
{
    RenderServices& services = *context.Services;
    const bool orthographic = camera.cameraPos.w == 1.0f;
    if (session.NearBudget == 0 || session.SourceParts.empty() || !services.GetGPUScene() || orthographic)
        return nullptr;

    const uint32 force = services.ResolveViewForceLOD(context.ViewId);
    auto scales = services.ComputeViewSseScales(context.ViewId);
    const auto& registry = services.GetMeshGPURegistry();
    const MeshGPURegistry::TableScope scope(registry);
    auto near = ResolveNearParts(session, services, registry, scales, context.ViewId);
    if (!near)
        return nullptr;
    if (force != 0xFFFFFFFFu || registry.GetLodSelectionMode() == LodSelectionMode::Off)
        near->Cutoff = 0.0f;

    const float meshPreferenceDistance = force == 0xFFFFFFFFu
        ? session.DetailDistance * (controls.ImpostorStartPercent / 100.0f) : 0.0f;
    const bool crossfade = controls.Impostors && !session.Splats && force == 0xFFFFFFFFu &&
        registry.GetLodSelectionMode() != LodSelectionMode::Off;
    const auto meshKeywords = kForestMeshKeywords | (crossfade ? MaterialKeyword::LodCrossfade : MaterialKeyword::None);
    const ForestNearMeshView nearView{view, std::abs(camera.proj[1][1]), services.GetViewLodPolicy().GetGlobalBias(),
                                    near->Cutoff, near->DeformationMargin, false, meshPreferenceDistance, crossfade};
    const std::span<const ForestMeshOwnedPlacement> previous = session.NearOwnerView == context.ViewId
        ? std::span<const ForestMeshOwnedPlacement>(session.NearOwners) : std::span<const ForestMeshOwnedPlacement>{};
    CollectForestNearMeshCandidates(*session.Placements, session.Plan.DetailedDraws, nearView, session.Card->Bounds,
                                    session.NearBudget, session.NearDemand, previous);
    if (session.NearDemand.empty() || !WarmNearParts(services, context, near->Parts, pass, format, meshKeywords))
        return nullptr;

    const float budgetScale = controls.LodBudgetPercent / 100.0f;
    scales.Default *= budgetScale;
    scales.Tight *= budgetScale;
    const bool useDistance = controls.ImpostorStartPercent > 0.0f || controls.MeshLodStartPercent > 0.0f ||
        controls.MeshLodEndPercent < kForestRangeEnd;
    const float lodEnd = useDistance
        ? std::max(0.001f, session.DetailDistance * controls.MeshLodEndPercent / 100.0f) : 0.0f;
    const float lodStart = session.DetailDistance * controls.MeshLodStartPercent / 100.0f;
    static const auto producer = DrawProducerRegistry::Register("ForestNearMeshes");
    auto* nearDraw = BuildNearDraw(*context.Frame, near->Parts, session.NearDemand, scales, registry,
                                   session.Card->Bounds.w, controls.MeshLods ? force : 0u, producer, meshKeywords,
                                   /*shadow=*/false, lodStart, lodEnd);
    if (nearDraw)
    {
        bool prepassReady = !nearDraw->Commands.empty();
        for (const auto& part : near->Parts)
            prepassReady = IsForestContributorPrepassReady(
                services, context, *part.Surface, meshKeywords,
                StrippedDepthVertexFlags(part.Mesh->vertexFlags), part.Attributes, part.Mesh->topology) && prepassReady;
        nearDraw->PrepassReady = prepassReady;
    }
    return nearDraw;
}

// Emits the near meshes and records the placements they own for the frame.
void EmitNearMeshes(ForestPlacementSession& session, const ForwardEmitContext& context, const ForestNearDraw& near)
{
    auto& services = *context.Services;
    session.PendingNearOwners.assign(near.Owners.begin(), near.Owners.end());
    std::ranges::sort(session.PendingNearOwners);
    const auto readers = near.PrepassReady ? ForwardBufferReaders::WorldPassAndLatePrepass
                                         : ForwardBufferReaders::WorldPass;
    services.EmitForwardSampledBufferRead(*context.Frame, context.ViewId, near.Upload, RGBufferRead::Storage, readers);
    for (const auto& command : near.Commands)
    {
        if (near.PrepassReady)
            services.EmitForwardCommand(context.ViewId, command, ForwardDrawDepth::PrepassNonOccluding, &command);
        else
            services.EmitForwardCommand(context.ViewId, command, ForwardDrawDepth::ColourPass);
    }
    if (!session.EmittedNearMeshes)
    {
        session.EmittedNearMeshes = true;
        LOG_INFO("Forest: registered {} near mesh placements in {} batches", near.Owners.size(), near.Commands.size());
    }
}

// True when a Game view or a Scene View may draw the session's details in app frame `appFrame`. The
// Game view comes first while the world simulates, else the Scene View. The other view may draw when
// the first view did not ask in this app frame or the one before. The app frame counts across windows.
bool TakesDetailView(ForestPlacementSession& session, ViewPurpose purpose, uint64 appFrame, bool simulating)
{
    if (purpose != ViewPurpose::Game && purpose != ViewPurpose::EditorScene)
        return false;
    const bool game = purpose == ViewPurpose::Game;
    (game ? session.GameViewFrame : session.SceneViewFrame) = appFrame;
    const std::optional<uint64>& other = game ? session.SceneViewFrame : session.GameViewFrame;
    return game == simulating || !other || *other + 1 < appFrame;
}

// True when the session may declare into `frame`. A session streams into one graph. It moves to the
// graph of another window only when the frame it declared into has finished. The move frees its stream
// and buffers and keeps its card.
bool BindGraph(ForestPlacementSession& session, const RGFrame& frame)
{
    if (!session.Graph || session.Graph == &frame)
        return true;
    if (session.Declared.Frame)
        return false;
    auto card = std::move(session.Card);
    session.Reset(false);
    session.Card = std::move(card);
    return true;
}

// Streams the pages that the view and the cascades plan. False when the session draws no details this frame.
bool PlanDetails(ForestPlacementSession& session, RGFrame& frame, IDevice& device, ViewId viewId,
                 const ForestPlacementView& view, std::span<const ForestShadowPage> shadowPages, bool fullRange)
{
    if (session.NearBudget != 0)
    {
        session.PendingNearFrame.Stamp(frame);
        session.PendingNearView = viewId;
        session.PendingNearOwners.clear();
    }

    // The cascades need the card too when the camera wants no trees.
    const bool shadowDemand = !shadowPages.empty() || fullRange;
    if (!session.Stream)
    {
        // The MeshImpostor system publishes or refuses the card first: a session without one streams nothing.
        session.WantsCard = session.Placements->CanPrefetchDetails(view) || shadowDemand;
        if (!session.WantsCard || !session.Card)
            return false;
    }
    if (!session.EnsureGpu(device))
        return false;
    if (!session.Stream->Prepare(*session.Assets, device, frame, view, session.Plan, shadowPages))
        return false;
    session.Graph = &frame;
    session.Declared.Stamp(frame);
    session.WantsCard = session.Plan.WantsDetails || shadowDemand;
    return true;
}

// Plans the session's frame once, for the first view that takes the details. A later call for the
// same view and frame returns the stored result; a call for another view returns false.
bool PlanFrame(ForestPlacementSession& session, RenderServices& services, RGFrame& frame, IDevice& device,
               ViewId viewId, ForestPlacementView& view, std::span<const ForestShadowPage> shadowPages,
               const ForestPlacementFeature& feature)
{
    const auto* desc = services.Views().FindViewDesc(viewId);
    if (!desc || desc->worldPaused || !ImpostorStage::IsEnabled() ||
        !TakesDetailView(session, desc->purpose, services.Spine().WorldFrameEpoch(),
                         services.Views().IsWorldSimulating(session.World)))
        return false;
    const auto& controls = feature.StageControls(desc->purpose);
    view.DetailDistance = session.DetailDistance * (controls.DetailDistancePercent / 100.0f);
    view.CullDistance = controls.CullDistance;
    view.HandoffWidth = session.Splats && controls.CanopyOverview
        ? std::min(ForestPlacementFeature::kSplatHandoffWidth, view.DetailDistance) : 0.0f;
    if (session.Planned.IsFor(frame))
        return session.PlannedView == viewId && session.PlanReady;
    if (!BindGraph(session, frame))
        return false;
    session.Planned.Stamp(frame);
    session.PlannedView = viewId;
    session.ColorDeclared = false;
    session.ShadowsDeclared = false;
    session.DetailPlanEpoch.reset();
    const bool needsArchive = controls.Impostors && !session.Splats &&
        (controls.DistantShadows || controls.DetailDistancePercent >= kForestRangeEnd);
    session.PlanReady = PlanDetails(session, frame, device, viewId, view, shadowPages, needsArchive);
    if (session.PlanReady && session.DrawsColor)
    {
        session.DetailPlanEpoch = services.Spine().WorldFrameEpoch();
        session.DetailPlanView = desc->purpose;
    }
    return session.PlanReady;
}

// The splat material, shared by every stand. It registers on first use and compiles off the main thread.
const Material* EnsureSplatMaterial(RenderServices& services)
{
    static const GUID kSplatMaterial = GUID::Derive(GUID{}, "forest-splats");
    if (const Material* material = services.Materials().Registry().Find(kSplatMaterial))
        return material;
    MaterialDocument doc{};
    doc.schemaVersion = 3;
    doc.materialName = "Forest splats";
    doc.lightingModel = "StandardPBR";
    doc.surfaceShader = "Surfaces/forest_splat.glsl";
    doc.vertexModifier = "VertexModifiers/forest_splats.glsl";
    doc.customVertexShader = true;
    doc.doubleSided = true;
    doc.alphaMode = MaterialAlphaMode::Mask;
    doc.properties["alphaCutoff"] = 0.5f;
    return services.Materials().RegisterMaterialFromDocument(kSplatMaterial, doc, MaterialKeyword::None,
                                                             MaterialSystem::BaseCompileMode::Async);
}

// The farthest point of a drawn tree from its root at unit scale, wind included: the cull radius.
float DrawReach(const ForestPlacementSession& session, const ForestImpostorCard& card)
{
    if (!session.Splats)
        return ForestCardReach(card);
    return session.SplatReach + session.Splats->CellSize * kSplatJitterRadius +
           std::max(kSplatMinimumSway, card.Sway.MaxDisplacement);
}

// True when the view draws every archive placement as a card: the detail distance control is at its range end.
bool DrawsFullRangeCards(ForestPlacementSession& session, const ForestStageControls& controls, IDevice& device)
{
    return controls.Impostors && !session.Splats && controls.DetailDistancePercent >= kForestRangeEnd &&
           session.EnsureArchiveCards(device);
}

// How full-range cards grow with their distance from the camera eye (forestCard.distanceGrowth): x = start in
// meters, y = maximum fraction. The grown card stays within the archive bound radius of page culling and HZB.
Mathematics::Vector2 FullRangeCardGrowth(const ForestPlacementSession& session, const ForestStageControls& controls,
                                         float reach)
{
    const float archiveRadius = session.Placements->Store().BoundRadius();
    const float requestedGrowth = std::clamp(controls.ImpostorSizePercent, 75.0f, 125.0f) / 100.0f - 1.0f;
    return {session.DetailDistance * (controls.DetailDistancePercent / 100.0f),
            std::min(requestedGrowth, std::max(0.0f, archiveRadius / reach - 1.0f))};
}

// The cull radius of a card of this reach that grows by the fraction.
float GrownCardReach(const ForestPlacementSession& session, float reach, float growth)
{
    return std::min(reach * (1.0f + std::max(0.0f, growth)), session.Placements->Store().BoundRadius());
}

// The wind that the splat cull resolves for each visible tree.
void ResolveSplatWind(RenderServices& services, ViewId viewId, uint64 worldId, const CameraData& camera,
                      const ForestImpostorCard& card, ForestSplatWindGpu& wind)
{
    ForwardLightUBO light{};
    services.PackViewMaterialGlobals(viewId, worldId, light);
    std::copy_n(camera.renderOriginSector, wind.Sector.size(), wind.Sector.begin());
    wind.TimeSeconds = services.TemporalHistory().ResolveDeformationClock(Time::GetCumulativeSeconds()).TimeSeconds;
    wind.MaxDisplacement = std::max(kSplatMinimumSway, card.Sway.MaxDisplacement);
    wind.Weather = light.WeatherWind;
}

const ForestNearDraw* PrepareNearShadowMeshes(
    ForestPlacementSession& session, const DepthEmitContext& context, uint32 cascade, ForestPlacementView view,
    const ForestStageControls& controls)
{
    auto& services = *context.Services;
    const auto& cascades = *context.Cascades;
    const float halfExtent = cascades.Cascades[cascade].OrthoHalfExtent;
    if (session.ShadowMeshBudget == 0 || session.SourceParts.empty() || !services.GetGPUScene() ||
        halfExtent <= 0.0f || cascades.Resolution == 0)
        return {};

    const auto& registry = services.GetMeshGPURegistry();
    const MeshGPURegistry::TableScope scope(registry);
    auto scales = services.ComputeViewSseScales(context.ViewId);
    auto near = ResolveNearParts(session, services, registry, scales, context.ViewId);
    if (!near)
        return {};

    // A sphere of radius r spans r / halfExtent of this orthographic map.
    // Keep the card where the atlas frame holds as many pixels as that footprint.
    const float frameCoverage = float(ImpostorAtlasKey{}.FrameSize) / float(cascades.Resolution);
    const uint32 force = services.ResolveViewForceLOD(context.ViewId);
    const bool crossfade = controls.Impostors && !session.Splats && force == 0xFFFFFFFFu &&
        registry.GetLodSelectionMode() != LodSelectionMode::Off;
    const auto meshKeywords = kForestMeshKeywords | (crossfade ? MaterialKeyword::LodCrossfade : MaterialKeyword::None);
    const float meshPreferenceDistance = crossfade
        ? session.DetailDistance * (controls.ImpostorStartPercent / 100.0f) : 0.0f;
    const ForestNearMeshView shadowView{view, 1.0f / halfExtent, 0.0f, frameCoverage, near->DeformationMargin,
                                      true, meshPreferenceDistance, crossfade};
    CollectForestNearMeshCandidates(*session.Placements, session.CascadeDraws, shadowView, session.Card->Bounds,
                                    session.ShadowMeshBudget, session.NearDemand);
    if (session.NearDemand.empty())
        return {};

    bool ready = true;
    for (const auto& part : near->Parts)
    {
        const auto keywords = part.Surface->GetVariantKey().materialKeywords;
        if (FilterDepthPassMaterial(DepthPassType::ShadowCascade, part.Surface->GetAlphaMode(),
                                    HasKeyword(keywords, MaterialKeyword::Transmission)) != DepthPassMaterialFilter::Draws)
            return {};
        const auto head = ChooseContributorDepthHead(*part.Surface, DepthPassType::ShadowCascade, meshKeywords,
                                                     StrippedDepthVertexFlags(part.Mesh->vertexFlags), part.Attributes);
        ready = services.Materials().Variants().WarmCascadeVariant(*part.Surface, head.VertexFlags,
            part.Mesh->topology, head.Head.Keywords, services.GetFrontFace()) && ready;
        if (head.ReadsTextures && !services.Textures().IsMaterialTextureBindingComplete(part.Surface->GetGuid()))
            ready = false;
    }
    if (!ready)
        return {};

    auto& frame = *context.Frame;
    const float budgetScale = controls.LodBudgetPercent / 100.0f;
    scales.Default *= budgetScale;
    scales.Tight *= budgetScale;
    static const auto producer = DrawProducerRegistry::Register("ForestNearShadowMeshes");
    return BuildNearDraw(frame, near->Parts, session.NearDemand, scales, registry,
                         session.Card->Bounds.w, controls.MeshLods ? force : 0u, producer, meshKeywords, /*shadow=*/true);
}
} // namespace

// Culls the cascade's resident placements to its caster planes and emits their light-facing cards.
ForestPlacementFeature::CascadeCoverage ForestPlacementFeature::EmitCascadeCasters(ForestPlacementSession& session,
    const DepthEmitContext& context, uint32 cascade, const Material& material, ForestPlacementView view,
    const ForestPlacementView& casterView, bool archive, float shadowBlendDistance)
{
    const auto bit = static_cast<uint8>(1u << cascade);
    session.CascadeDraws.clear();
    for (const auto& draw : session.Plan.ShadowDraws)
        if ((draw.CascadeMask & bit) != 0)
            session.CascadeDraws.push_back(draw.Draw);
    // Residency reports slot order. Placement claims and the archive merge use page order.
    std::ranges::sort(session.CascadeDraws, {}, [](const ForestDetailDraw& draw) { return draw.Ticket.Page; });
    if (!archive && shadowBlendDistance > 0.0f)
        session.Placements->FadeShadowPages(view.Eye, shadowBlendDistance, session.CascadeDraws);
    if (!archive && session.CascadeDraws.empty())
        return CascadeCoverage::None;

    const auto& cascades = *context.Cascades;
    const auto origin = Mathematics::WorldPosition::FromSector(cascades.RenderOriginSector, {});
    const auto eyeOffset = view.Eye - origin;
    view.EyeRelativePlanes = cascades.Cascades[cascade].CasterPlanes;
    for (auto& plane : view.EyeRelativePlanes)
        plane.w += plane.x * eyeOffset.x + plane.y * eyeOffset.y + plane.z * eyeOffset.z;
    const auto* desc = context.Services->Views().FindViewDesc(context.ViewId);
    const auto& controls = StageControls(desc ? desc->purpose : ViewPurpose::Game);
    const auto* nearDraw = PrepareNearShadowMeshes(session, context, cascade, view, controls);
    const std::span<const ForestMeshOwnedPlacement> owners = nearDraw ? nearDraw->Owners : std::span<const ForestMeshOwnedPlacement>{};

    const bool drawCards = controls.Impostors || session.Splats;
    if (drawCards)
    {
        const auto& card = *session.Card;
        // Full-range cards cast the shadow of the grown card that the camera sees.
        float reach = ForestCardReach(card);
        Mathematics::Vector2 distanceGrowth{};
        if (DrawsFullRangeCards(session, controls, *context.Device))
        {
            distanceGrowth = FullRangeCardGrowth(session, controls, reach);
            reach = GrownCardReach(session, reach, distanceGrowth.y);
        }
        std::span<const ForestDetailDraw> draws = session.CascadeDraws;
        if (archive)
        {
            session.Placements->GatherShadowArchive(cascade, casterView, session.CascadeDraws, session.ArchiveShadowDraws);
            draws = session.ArchiveShadowDraws;
        }
        if (draws.empty())
            return archive ? CascadeCoverage::Archive : CascadeCoverage::None;
        const uint32 slotCount = archive ? static_cast<uint32>(session.Placements->Store().Pages().size())
                                         : session.Placements->SlotCount();
        ForestPlacementGpuView gpuView{};
        const bool crossfade = controls.Impostors && !session.Splats;
        auto* fades = crossfade ? &session.CardFades : nullptr;
        if (!BuildForestPlacementGpuInputs(*session.Placements, draws,
                MakeForestShadowGpuViewSource(*context.Cascades, cascade), slotCount, reach,
                card.Bounds, gpuView, session.Pages, owners, archive, fades))
            return CascadeCoverage::None;
        const auto buffers = session.ShadowCulls[cascade].Declare(*context.Frame, session.ShadowScopes[cascade],
            archive ? session.ArchiveCards : session.Slots, slotCount, gpuView, session.Pages,
            archive ? 6u : kImpostorStripIndexCount, nullptr, {}, {}, 0, archive ? session.ArchivePlacementCount : 0u,
            fades ? std::span<const uint32>(*fades) : std::span<const uint32>{});
        uint64_t placementContentKey = Hashing::Fnv1a64(&gpuView, sizeof(gpuView));
        if (!session.Pages.empty())
            placementContentKey = Hashing::Fnv1a64(
                session.Pages.data(), session.Pages.size() * sizeof(ForestPlacementGpuPage), placementContentKey);
        if (fades && !fades->empty())
            placementContentKey = Hashing::Fnv1a64(
                fades->data(), fades->size() * sizeof(uint32), placementContentKey);
        placementContentKey = HashUtils::HashCombine(placementContentKey, archive ? 1ull : 0ull);
        placementContentKey = HashUtils::HashCombine(placementContentKey, slotCount);
        placementContentKey = HashUtils::HashCombine(
            placementContentKey, archive ? uint64_t{session.ArchivePlacementCount} : 0ull);
        const BufferHandle placementBuffer = archive ? session.ArchiveCards : session.Slots;
        placementContentKey = HashUtils::HashCombine(placementContentKey, static_cast<uint64_t>(placementBuffer));
        if (!buffers || !EmitForestImpostorShadowDraw(context, cascade, *buffers, session.Indices, card.Sway,
                                                      DrawCommand{.Material = &material, .PassKeywords = crossfade
                                                          ? MaterialKeyword::LodCrossfade : MaterialKeyword::None},
                                                      archive, distanceGrowth, placementContentKey))
            return CascadeCoverage::None;
    }
    if (nearDraw)
    {
        context.Services->EmitCascadeDepthBufferRead(*context.Frame, context.ViewId, cascade, nearDraw->Upload, RGBufferRead::Storage);
        for (const auto& draw : nearDraw->Commands)
        {
            uint64_t contentKey = nearDraw->UploadContentHash;
            if (draw.Material)
            {
                contentKey = HashUtils::HashCombine(contentKey, std::hash<GUID>{}(draw.Material->GetGuid()));
                contentKey = HashUtils::HashCombine(contentKey, draw.Material->GetContentRevision());
                contentKey = HashUtils::HashCombine(contentKey, draw.Material->GetGpuSceneMaterialIndex());
            }
            contentKey = HashUtils::HashCombine(contentKey, static_cast<uint64_t>(draw.PassKeywords));
            contentKey = HashUtils::HashCombine(contentKey, static_cast<uint64_t>(draw.VertexFlags));
            contentKey = HashUtils::HashCombine(contentKey, draw.FirstIndex);
            contentKey = HashUtils::HashCombine(contentKey, draw.IndexCount);
            contentKey = HashUtils::HashCombine(contentKey, static_cast<uint64_t>(static_cast<uint32_t>(draw.VertexOffset)));
            contentKey = HashUtils::HashCombine(contentKey, draw.InstanceCount);
            contentKey = HashUtils::HashCombine(contentKey, draw.FirstInstance);
            contentKey = HashUtils::HashCombine(contentKey, static_cast<uint64_t>(draw.Geometry.Mesh));
            contentKey = HashUtils::HashCombine(contentKey, static_cast<uint64_t>(draw.Geometry.AltGeom.VB));
            contentKey = HashUtils::HashCombine(contentKey, static_cast<uint64_t>(draw.Geometry.AltGeom.IB));
            contentKey = HashUtils::HashCombine(contentKey, static_cast<uint64_t>(draw.Geometry.AltGeom.IndexType));
            if (!draw.Bindings.PushConstants.empty())
                contentKey = HashUtils::HashCombine(
                    contentKey, Hashing::Fnv1a64(draw.Bindings.PushConstants.data(), draw.Bindings.PushConstants.size()));
            const bool deforms = draw.Material != nullptr && MaterialAnimatesVertices(*draw.Material);
            context.Services->EmitTrackedCascadeDepthCommand(context.ViewId, cascade, draw, contentKey, deforms);
        }
        if (!session.EmittedShadowFade && !session.CardFades.empty())
        {
            session.EmittedShadowFade = true;
            LOG_INFO("Forest: blended near mesh and impostor casters in cascade {}", cascade);
        }
        if (!session.EmittedNearShadows)
        {
            session.EmittedNearShadows = true;
            LOG_INFO("Forest: registered {} near mesh shadow casters in cascade {}", nearDraw->Owners.size(), cascade);
        }
    }
    return archive ? CascadeCoverage::Archive : drawCards ? CascadeCoverage::Resident : CascadeCoverage::None;
}

bool ForestPlacementFeature::PlanShadowFrame(ForestPlacementSession& session, const DepthEmitContext& context,
    ForestPlacementView view, std::span<const ForestShadowPage> shadowPages)
{
    if (session.Refused || !context.Frame || !context.Device || !context.Services)
        return false;
    if (!PlanFrame(session, *context.Services, *context.Frame, *context.Device, context.ViewId, view, shadowPages, *this) ||
        session.ShadowsDeclared)
        return false;
    session.ShadowsDeclared = true;
    return true;
}

bool ForestPlacementFeature::EmitDetails(ForestPlacementSession& session, const ForwardEmitContext& context,
    const CameraData& camera, ForestPlacementView view, std::vector<DrawSubCommand>& standRanges,
    std::vector<ForestStandFade>& standFades)
{
    if (session.Refused)
        return false;
    auto& frame = *context.Frame;
    auto& services = *context.Services;
    if (!context.Device || !PlanFrame(session, services, frame, *context.Device, context.ViewId, view, {}, *this) ||
        session.ColorDeclared)
        return false;
    session.ColorDeclared = true;
    const bool visualize = m_StageVisualization && session.DetailPlanView == ViewPurpose::EditorScene;
    const auto& controls = StageControls(session.DetailPlanView);
    const bool drawCards = controls.Impostors || session.Splats;
    const bool fullRange = DrawsFullRangeCards(session, controls, *context.Device);
    if (fullRange)
        session.Placements->GatherArchiveDraws(session.Plan.DetailedDraws, session.ArchiveDraws);
    const std::span<const ForestDetailDraw> draws = fullRange ? session.ArchiveDraws : session.Plan.DetailedDraws;
    if (!drawCards)
    {
        const auto pass = services.Views().GetViewDeclaredWorldPassKeywords(context.ViewId);
        const auto format = services.Views().GetViewWorldColorFormatKey(context.ViewId);
        const auto* near = pass && format.ColorCount != 0 ? PrepareNearDraw(
            session, context, camera, view, *pass, format, controls) : nullptr;
        if (near)
            EmitNearMeshes(session, context, *near);
        if (controls.CanopyOverview)
            session.Placements->GatherStand(view, standRanges);
        session.CountSample = {};
        if (visualize)
        {
            RecordOverviewStages(session, context, standRanges);
            RecordNearMeshCounts(*session.LastStages, near);
        }
        return true;
    }
    if (draws.empty())
    {
        if (visualize)
        {
            ForestStageCounts stages{};
            stages.OverviewPages = controls.CanopyOverview ? session.Plan.VisiblePages : 0;
            stages.FrustumCulledPages = session.Placements->Store().Pages().size() - session.Plan.VisiblePages;
            session.LastStages = stages;
            session.LastStagesView = context.ViewId;
        }
        standRanges.swap(session.Plan.StandDraws);
        standFades.swap(session.Plan.StandFades);
        return true;
    }
    const auto& card = session.Card;
    if (!card)
        return false;

    // The keywords and formats are the view's previous frame: on the frame they change, the material
    // warms the old variant, the record skips it, and the near forest comes back a frame later.
    const auto pass = services.Views().GetViewDeclaredWorldPassKeywords(context.ViewId);
    const auto format = services.Views().GetViewWorldColorFormatKey(context.ViewId);
    const Material* material = session.Splats ? EnsureSplatMaterial(services) :
        services.Materials().Registry().Find(card->Material);
    if (!material || !pass || format.ColorCount == 0)
        return false;
    constexpr auto fadeKeyword = MaterialKeyword::LodCrossfade;
    if (!services.Materials().Variants().WarmColorVariant(*material, VertexAttributeFlags::None,
            PrimitiveTopology::TriangleList, (*pass & ~MaterialKeyword::Instanced) | fadeKeyword,
            services.GetFrontFace(), format, PipelineVariantCache::VariantRequestKind::Draw))
        return false;
    if (session.Splats && !Rendering::IsCompatShaderProfile() && services.HasDepthPrepassForView(frame, context.ViewId))
    {
        services.Materials().Variants().WarmColorVariant(*material, VertexAttributeFlags::None,
            PrimitiveTopology::TriangleList, (*pass & ~MaterialKeyword::Instanced) | fadeKeyword,
            services.GetFrontFace(), ColorDepthTest::EqualToPrepass, format);
    }

    const ForestNearDraw* near = PrepareNearDraw(session, context, camera, view, *pass, format, controls);
    const std::span<const ForestMeshOwnedPlacement> owners = near ? std::span(near->Owners) :
        std::span<const ForestMeshOwnedPlacement>{};
    const auto source = MakeForestPlacementGpuViewSource(camera);
    ForestSplatWindGpu wind{};
    uint32 coarseIndexCount = 0;
    float radius = DrawReach(session, *card);
    Mathematics::Vector2 distanceGrowth{};
    if (fullRange)
    {
        distanceGrowth = FullRangeCardGrowth(session, controls, radius);
        radius = GrownCardReach(session, radius, distanceGrowth.y);
    }
    if (session.Splats)
    {
        ResolveSplatWind(services, context.ViewId, session.World, camera, *card, wind);
        const float coarseRadius = session.CoarseSplatReach + wind.MaxDisplacement;
        const uint32 height = services.Views().GetViewWorldViewportHeight(context.ViewId);
        if (session.CoarseSplats && session.CoarseSplatCells.IsValid() && session.CoarseSplatIndices.IsValid() &&
            height != 0 && coarseRadius <= session.Placements->Store().BoundRadius() &&
            services.ResolveViewForceLOD(context.ViewId) == 0xFFFFFFFFu &&
            services.GetMeshGPURegistry().GetLodSelectionMode() != LodSelectionMode::Off)
        {
            constexpr float kBudgetPixels = 1.0f;
            const float pixelsPerUnit = 0.5f * static_cast<float>(height) * std::abs(camera.proj[1][1]) *
                std::exp2(services.GetViewLodPolicy().GetGlobalBias());
            if (std::isfinite(pixelsPerUnit) && pixelsPerUnit > 0.0f)
            {
                wind.Lod = {session.Splats->CellSize, pixelsPerUnit, kBudgetPixels, camera.cameraPos.w};
                coarseIndexCount = static_cast<uint32>(session.CoarseSplats->Cells.size()) * 6u;
                radius = std::max(radius, coarseRadius);
            }
        }
    }
    ForestPlacementGpuView gpuView{};
    const uint32 slotCount = fullRange ? static_cast<uint32>(session.Placements->Store().Pages().size())
                                      : session.Placements->SlotCount();
    if (!source || !BuildForestPlacementGpuInputs(*session.Placements, draws, *source,
            slotCount, radius, card->Bounds, gpuView, session.Pages, owners, fullRange,
            session.Splats ? nullptr : &session.CardFades))
        return false;
    const auto occlusion = controls.Hzb && FitsPageOcclusionBounds(session) ? context.ForestOcclusionHZB : RGTexture{};
    auto& cull = fullRange ? session.ArchiveCull : session.Cull;
    const auto slots = fullRange ? session.ArchiveCards : session.Slots;
    const auto scope = fullRange ? session.Scope + ".Archive" : session.Scope;
    const auto buffers = cull.Declare(frame, scope, slots, slotCount, gpuView, session.Pages, (controls.SilhouetteStrips || session.Splats) ? session.TreeIndexCount() : 6u,
                                       session.Splats ? &wind : nullptr, occlusion,
                                       services.Textures().GetSampler(SamplerPreset::PointClamp),
                                       coarseIndexCount, fullRange ? session.ArchivePlacementCount : 0u,
                                       session.Splats ? std::span<const uint32>{} : std::span<const uint32>(session.CardFades));
    if (!buffers)
        return false;
    const bool drawn = session.Splats
        ? EmitForestSplatDraw(context, *buffers, {session.Splats.get(), session.SplatCells, session.SplatIndices},
                              DrawCommand{.Material = material, .PassKeywords = fadeKeyword},
                              {session.CoarseSplats.get(), session.CoarseSplatCells, session.CoarseSplatIndices})
        : EmitForestImpostorDraw(context, *buffers, session.Indices, card->Sway,
                                 DrawCommand{.Material = material, .PassKeywords = fadeKeyword},
                                 !controls.SilhouetteStrips, distanceGrowth);
    if (!drawn)
        return false;
    if (near)
        EmitNearMeshes(session, context, *near);
    ObservePlacementCounts(session, context, *buffers, near, visualize, draws, fullRange, controls.CanopyOverview);
    if (!session.EmittedDetails)
    {
        session.EmittedDetails = true;
        LOG_INFO("Forest: registered packed {} draw with {} detail pages", session.Splats ? "splat" : "impostor",
                 draws.size());
    }
    if (!fullRange)
    {
        standRanges.swap(session.Plan.StandDraws);
        standFades.swap(session.Plan.StandFades);
    }
    return true;
}

void ForestPlacementFeature::Finish(RGFrame& frame, bool submitted)
{
    for (const auto& entry : m_Sessions)
        if (const auto session = entry.lock())
        {
            if (session->Stream)
                session->Stream->Finish(frame, submitted);
            if (session->Declared.IsFor(frame))
                session->Declared = {};
            if (!session->PendingNearFrame.IsFor(frame))
                continue;
            if (submitted)
            {
                session->NearOwners.swap(session->PendingNearOwners);
                session->NearOwnerView = session->PendingNearView;
            }
            session->PendingNearOwners.clear();
            session->PendingNearFrame = {};
        }
}

void ForestPlacementFeature::OnFrameSubmittedRG(RGFrame& frame, const IDevice::GpuSyncToken&)
{
    Finish(frame, true);
}

void ForestPlacementFeature::OnFrameAbortedRG(RGFrame& frame)
{
    Finish(frame, false);
}

void ForestPlacementFeature::OnFrameStreamRetiredRG(RGFrame& frame)
{
    for (const auto& entry : m_Sessions)
        if (const auto session = entry.lock(); session && session->Graph == &frame)
            session->Reset(false);
}

ForestPlacementFeature::~ForestPlacementFeature()
{
    // The feature dies in RenderServices::Shutdown while the device lives. A session that a stand
    // still holds frees its GPU objects now and forgets the device.
    for (const auto& entry : m_Sessions)
        if (const auto session = entry.lock())
        {
            session->Reset(false);
            session->Device = nullptr;
        }
}

void ForestPlacementFeature::RecordOverviewStages(ForestPlacementSession& session, const ForwardEmitContext& context,
                                                  std::span<const DrawSubCommand> draws)
{
    if (!m_StageVisualization)
        return;
    const auto* view = context.Services->Views().FindViewDesc(context.ViewId);
    if (!view || view->purpose != ViewPurpose::EditorScene)
        return;

    uint64 drawnIndices = 0;
    for (const auto& draw : draws)
        drawnIndices += draw.IndexCount;
    const uint64 pageCount = session.Placements->Store().Pages().size();
    const uint64 allIndices = session.Placements->StandIndexEnd();
    ForestStageCounts stages{};
    const uint64 visiblePages = allIndices != 0 ? std::min(drawnIndices, allIndices) * pageCount / allIndices : 0;
    stages.OverviewPages = StageControls(view->purpose).CanopyOverview ? visiblePages : 0;
    stages.FrustumCulledPages = pageCount - visiblePages;
    session.LastStages = stages;
    session.LastStagesView = context.ViewId;
}

void ForestPlacementFeature::EnableStageVisualization(bool enabled)
{
    if (m_StageVisualization == enabled)
        return;
    m_StageVisualization = enabled;
    if (!enabled)
        for (const auto& entry : m_Sessions)
            if (const auto session = entry.lock())
            {
                session->LastStages.reset();
                session->CountSample.Stages.reset();
            }
}

std::optional<ForestStageCounts> ForestPlacementFeature::ReadStageCounts(ViewId view, uint64 world) const
{
    if (!m_StageVisualization)
        return std::nullopt;

    ForestStageCounts total{};
    bool found = false;
    for (const auto& entry : m_Sessions)
    {
        const auto session = entry.lock();
        if (!session || session->World != world || session->LastStagesView != view || !session->LastStages ||
            !session->DrawsColor || session->Refused)
            continue;
        const auto& sample = *session->LastStages;
        found = true;
        for (size_t lod = 0; lod < total.LodParts.size(); ++lod)
            total.LodParts[lod] += sample.LodParts[lod];
        total.PackedClusterParts += sample.PackedClusterParts;
        total.PackedClusterMaskedParts += sample.PackedClusterMaskedParts;
        total.PackedMeshTriangles += sample.PackedMeshTriangles;
        total.FadingTrees += sample.FadingTrees;
        total.FarthestMeshMeters = std::max(total.FarthestMeshMeters, sample.FarthestMeshMeters);
        total.Impostors += sample.Impostors;
        total.ArchiveCardPages += sample.ArchiveCardPages;
        total.Splats += sample.Splats;
        total.OverviewPages += sample.OverviewPages;
        total.FrustumCulledPages += sample.FrustumCulledPages;
        total.GpuCulledTrees += sample.GpuCulledTrees;
        total.UsedForestHzb |= sample.UsedForestHzb;
    }
    return found ? std::optional(total) : std::nullopt;
}

void SetForestStageControls(RenderServices& services, const ForestStageControls& controls)
{
    if (auto* forests = services.GetFeature<ForestPlacementFeature>())
        forests->SetStageControls(controls);
}

void EnableForestStageVisualization(RenderServices& services, bool enabled)
{
    if (auto* forests = services.GetFeature<ForestPlacementFeature>())
        forests->EnableStageVisualization(enabled);
}

std::optional<ForestStageCounts> ReadForestStageCounts(RenderServices& services, ViewId view, uint64 world)
{
    const auto* forests = services.GetFeature<ForestPlacementFeature>();
    return forests ? forests->ReadStageCounts(view, world) : std::nullopt;
}

void ForestPlacementFeature::CollectPathTracingNearInstances(
    uint64 worldId, const RenderServices& services,
    std::vector<Rendering::GPUInstance>& outInstances, uint32 maxTrees) const
{
    if (maxTrees == 0u || m_Sessions.empty())
        return;

    const auto& registry = services.GetMeshGPURegistry();
    const MeshGPURegistry::TableScope scope(registry);
    uint32 addedTrees = 0u;
    for (const auto& entry : m_Sessions)
    {
        if (addedTrees >= maxTrees)
            break;
        const auto session = entry.lock();
        if (!session || session->World != worldId || session->NearDemand.empty() || session->SourceParts.empty())
            continue;

        struct ResolvedPart
        {
            uint32 gpuMeshIndex = 0xFFFFFFFFu;
            uint32 gpuMaterialIndex = 0xFFFFFFFFu;
            Mathematics::Vector3 boundsCenter{};
            float boundsRadius = 1.0f;
        };
        std::vector<ResolvedPart> parts;
        parts.reserve(session->SourceParts.size());
        const Mathematics::Vector3 partBoundsCenter =
            session->Card ? Mathematics::Vector3(session->Card->Bounds.x, session->Card->Bounds.y,
                                                 session->Card->Bounds.z)
                          : Mathematics::Vector3(0.0f, 5.0f, 0.0f);
        const float partBoundsRadius =
            session->Card ? std::max(0.1f, session->Card->Bounds.w) : 10.0f;
        for (const auto& src : session->SourceParts)
        {
            const auto* mesh = registry.Find(src.Mesh);
            const auto* surface = services.Materials().Registry().Find(src.Material);
            if (!mesh || !surface || mesh->gpuMeshIndex == 0xFFFFFFFFu || mesh->indexCount == 0u ||
                surface->GetGpuSceneMaterialIndex() == Material::kInvalidSSBOIndex || IsSkinned(mesh->vertexFlags))
                continue;
            parts.push_back({mesh->gpuMeshIndex, surface->GetGpuSceneMaterialIndex(),
                             partBoundsCenter, partBoundsRadius});
        }
        if (parts.empty())
            continue;

        for (const ForestNearMeshCandidate& tree : session->NearDemand)
        {
            if (addedTrees >= maxTrees)
                break;
            const auto row = PackForestMeshTransform(tree);
            if (!row)
                continue;
            const float s = std::max(1e-4f, row->LocalAndScale.w);
            const float c = row->YawCos * s;
            const float sn = row->YawSin * s;
            const float invS = 1.0f / s;
            const float ic = row->YawCos * invS;
            const float isn = row->YawSin * invS;

            Mathematics::Matrix4x4 xf = Mathematics::Matrix4x4::Identity();
            xf[0][0] = c;   xf[0][2] = -sn;
            xf[1][1] = s;
            xf[2][0] = sn;  xf[2][2] = c;
            xf[3][0] = row->LocalAndScale.x;
            xf[3][1] = row->LocalAndScale.y;
            xf[3][2] = row->LocalAndScale.z;

            for (const auto& p : parts)
            {
                Rendering::GPUInstance inst{};
                inst.transform = xf;
                inst.prevTransform = xf;
                inst.normalMatrixCol0 = Mathematics::Vector3(ic, 0.0f, isn);
                inst.normalMatrixCol1 = Mathematics::Vector4(0.0f, invS, 0.0f, 0.0f);
                inst.normalMatrixCol2 = Mathematics::Vector4(-isn, 0.0f, ic, 0.0f);
                inst.meshIndex = p.gpuMeshIndex;
                inst.materialIndex = p.gpuMaterialIndex;
                inst.flags = Rendering::kInstanceFlagCastsShadows;
                inst.lodBias = 0.0f;
                inst.boundingCenter = p.boundsCenter;
                inst.boundingRadius = p.boundsRadius * s;
                inst.skinPaletteOffset = 0u;
                inst.sectorPacked[0] = row->SectorPacked[0];
                inst.sectorPacked[1] = row->SectorPacked[1];
                outInstances.push_back(inst);
            }
            ++addedTrees;
        }
    }
}

void ForestPlacementFeature::OnDeviceRebuilt(IDevice*)
{
    for (const auto& entry : m_Sessions)
        if (const auto session = entry.lock())
            session->Reset(true);
}

} // namespace GameEngine::Engine::Renderer
