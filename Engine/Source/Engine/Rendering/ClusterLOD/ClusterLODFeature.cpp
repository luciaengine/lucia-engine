#include "Engine/Rendering/ClusterLOD/ClusterLODFeature.h"
#include "Engine/Rendering/ClusterLOD/ClusterLODCut.h"
#include "Engine/Rendering/ClusterLOD/ClusterLODGpuBuilder.h"
#include "Engine/Rendering/ClusterLOD/ClusterLODRangeAllocator.h"
#include "Engine/Rendering/ClusterLOD/ClusterLODStreamingPolicy.h"
#include "Engine/Rendering/ClusterLOD/ClusterLODVisPipelineFeature.h"

#include "ClusterLODSplits.h"

#include "Assets/AssetManager.h"
#include "Assets/AssetDecodeCancellation.h"
#include "Assets/ClusterLOD/MeshClusterLODAsset.h"
#include "Assets/ModelAsset.h"
#include "Components/Animation/SkeletonRef.h"
#include "Components/Rendering/DDGIVolume.h"
#include "Components/Rendering/LocalBounds.h"
#include "Components/Rendering/MeshRenderer.h"
#include "Components/Rendering/LODGroup.h"
#include "Components/Rendering/MeshGPUData.h"
#include "Components/Rendering/MorphTargetWeights.h"
#include "Components/Rendering/SkinnedMeshRenderer.h"
#include "Components/Rendering/PlanarReflection.h"
#include "Components/Rendering/ReflectionProbe.h"
#include "Components/Transform.h"
#include "Core/DebugMetrics.h"
#include "ECS/ECSTemplates.h"
#include "ECS/Entity.h"
#include "ECSModules/Rendering/SkeletonStore.h"
#include "Engine/Rendering/MeshGPURegistry.h"
#include "Engine/Rendering/Material.h"
#include "Engine/Rendering/MeshLODThresholds.h"
#include "Engine/Rendering/ModelRenderSetup.h"
#include "Engine/Rendering/RenderServices.h"
#include "Logger/Logger.h"
#include "Mathematics/Interpolation.h"
#include "Mathematics/Matrix4x4.h"
#include "Rendering/Core/GPUScene.h"
#include "Rendering/Core/RenderGraph/RGFrame.h"
#include "Rendering/Core/RenderGraph/RGReadbackRing.h"
#include "Rendering/Passes/NextGenRenderOptions.h"
#include "Engine/Rendering/RenderOrigin.h"
#include "Types/Color.h"
#include "Types/FlatMap.h"
#include "Types/Fnv1a.h"
#include "Types/Types.h"

#include <algorithm>
#include <array>
#include <atomic>
#include <chrono>
#include <cmath>
#include <cstring>
#include <limits>
#include <mutex>
#include <utility>

namespace GameEngine::Engine::Renderer
{
namespace
{
using namespace GameEngine::Rendering;
using Mathematics::Matrix4x4;
using Mathematics::Vector3;

constexpr uint64 kMaximumPageWorkBytes = 64ull << 20;
// One record per streamed unit; pages of one model unit are shared by every instance.
constexpr uint32 kMaximumPageRecords = 16384;
constexpr uint32 kMaximumPendingReads = 8;
constexpr uint32 kMaximumAdmissionsPerFrame = 8;
constexpr uint64 kPageWorkMultiplier = 8;
constexpr uint64 kUnusedFrameGrace = 30;
constexpr uint64 kAdmissionRetryGrace = 4;
// A split registers the resident units of its first cut before it activates.
constexpr uint32 kMaximumUnitRegistrationsPerFrame = 512;
// A frame can read fine pages on every queue. Graphics is first: its token is required.
constexpr std::array<IDevice::QueueType, 3> kReaderQueues{
    IDevice::QueueType::Graphics, IDevice::QueueType::Compute, IDevice::QueueType::Transfer};

Mesh PageDescriptor(const Mesh& coarse)
{
    Mesh descriptor;
    descriptor.Name = coarse.Name;
    descriptor.MaterialIndex = coarse.MaterialIndex;
    descriptor.SourceNodeIndex = coarse.SourceNodeIndex;
    descriptor.SourceNodeParentIndex = coarse.SourceNodeParentIndex;
    std::copy_n(coarse.SourceNodeTransform, 16, descriptor.SourceNodeTransform);
    std::copy_n(coarse.SourceNodeLocalTransform, 16, descriptor.SourceNodeLocalTransform);
    std::copy_n(coarse.MinBounds, 3, descriptor.MinBounds);
    std::copy_n(coarse.MaxBounds, 3, descriptor.MaxBounds);
    return descriptor;
}

bool HasUnsupportedConsumers(ECS::World& world)
{
    return world.Query<ECS::Read<Components::DDGIVolume>, ECS::Read<Components::WorldTransform>>().Count() != 0 ||
        world.Query<ECS::Read<Components::ReflectionProbe>>().Count() != 0 ||
        world.Query<ECS::Read<Components::PlanarReflection>>().Count() != 0;
}

bool SupportsFineInstance(RenderServices& services, ECS::World& world, ECS::EntityHandle entity,
                          const Components::MeshRenderer& renderer)
{
    if (world.HasComponent<Components::SkinnedMeshRenderer>(entity) ||
        world.HasComponent<Components::MorphTargetWeights>(entity))
        return false;
    const auto* material = services.Materials().Registry().Find(renderer.materialAssetGuid.ToGuid());
    if (!material || (material->GetAlphaMode() != MaterialAlphaMode::Opaque &&
                      material->GetAlphaMode() != MaterialAlphaMode::Mask))
        return false;
    const auto& spec = material->GetCompileSpec();
    return (spec.surfaceShaderPath == "Surfaces/standard_pbr.glsl" ||
            spec.surfaceShaderPath == "Surfaces/standard_pbr_extended.glsl") &&
        spec.vertexModifierPath.empty() && !spec.customVertexShader && spec.userKeywords.empty() &&
        !spec.parallax && !HasKeyword(material->GetVariantKey().materialKeywords, MaterialKeyword::Transmission);
}

// Frobenius norm bounds the largest scale even for a sheared affine transform.
double ScaleBound(const Components::WorldTransform& transform)
{
    double squared = 0.0;
    for (uint32 column = 0; column < 3; ++column)
        for (uint32 row = 0; row < 3; ++row)
            squared += static_cast<double>(transform.Basis.Data()[column * 3 + row]) *
                       static_cast<double>(transform.Basis.Data()[column * 3 + row]);
    return std::sqrt(squared);
}

// The values of one view that every group's demand reads, collected once per preparation.
struct DemandView
{
    RenderLayerMask Layers;
    uint64 WorldId = 0;
    // Forced LOD 0, or selection off: every group refines.
    bool MustRefine = false;
    // Automatic selection with a viewport: the projected error decides.
    bool Measured = false;
    // No usable projection or budget: a group with an error refines.
    bool Unusable = false;
    double EyeX = 0.0;
    double EyeY = 0.0;
    double EyeZ = 0.0;
    Mathematics::WorldPosition LookaheadEye{};
    Vector3 Forward{0.0f, 0.0f, 1.0f};
    float HalfConeRad = 3.14159265f;
    float TurnMarginRad = 0.0f;
    float BesidePressure = 1.0f;
    float PicturePressure = 1.0f;
    double ProjectionScaleY = 0.0;
    uint32 Height = 0;
    bool Orthographic = false;
    double Budget = 0.0;
};

void CollectDemandViews(const RenderServices& services,
                        std::vector<DemandView>& views,
                        FlatMap<uint64, ClusterLODViewMotionState>& viewMotion,
                        float dtSec,
                        float besidePressure,
                        float picturePressure)
{
    views.clear();
    const bool selectionOff = services.GetMeshGPURegistry().GetLodSelectionMode() == LodSelectionMode::Off;
    for (const auto& view : services.Views().GetViews())
    {
        DemandView sample;
        sample.Layers = view.ActiveRenderLayerMask();
        sample.WorldId = view.worldId;
        sample.BesidePressure = besidePressure;
        sample.PicturePressure = picturePressure;
        const uint32 forced = services.ResolveViewForceLOD(view.id);
        sample.MustRefine = forced == 0 || (forced == ~0u && selectionOff);
        sample.Height = services.Views().GetViewWorldViewportHeight(view.id);
        sample.Measured = !sample.MustRefine && forced == ~0u && sample.Height != 0;
        if (sample.Measured)
        {
            const auto camera = services.Views().ResolveCameraData(view.id);
            const auto eye = CameraEye(camera);
            const Vector3 forward{camera.view[0][2], camera.view[1][2], camera.view[2][2]};
            auto& motion = viewMotion.GetOrInsert(static_cast<uint64>(view.id));
            sample.LookaheadEye = UpdateClusterLODViewMotion(motion, eye, forward, dtSec);
            sample.Forward = motion.PrevForward;
            sample.TurnMarginRad = motion.TurnMarginRad;
            const float projX = std::abs(camera.proj[0][0]);
            const float projY = std::abs(camera.proj[1][1]);
            if (projX > 1.0e-5f && projY > 1.0e-5f && std::abs(camera.proj[3][3]) <= 0.5f)
                sample.HalfConeRad = std::atan(std::hypot(1.0f / projX, 1.0f / projY));
            sample.EyeX = eye.X;
            sample.EyeY = eye.Y;
            sample.EyeZ = eye.Z;
            sample.ProjectionScaleY = camera.proj[1][1];
            sample.Orthographic = std::abs(camera.proj[3][3]) > 0.5f;
            sample.Budget = ResolveLodBudgetPx(services.GetLODErrorBudgetPx(),
                                               services.GetLODViewBudgetOverride(view.purpose));
            sample.Unusable = !std::isfinite(sample.Budget) || sample.Budget <= 0.0 || sample.ProjectionScaleY == 0.0;
        }
        views.push_back(sample);
    }
}

// The largest projected error of one sphere over the views, divided by the switch threshold (the
// keep band for a group that is refined). Above 1 wants refinement. Infinity: a view must draw
// the finest units (forced LOD 0, selection off or an unusable projection).
double Demand(std::span<const DemandView> views, const Components::MeshRenderer& renderer,
              const Components::WorldTransform& transform, const Vector3& center, float radius, float error,
              uint64 worldId, bool wasRefined, float lodBias)
{
    constexpr double kMustRefine = std::numeric_limits<double>::infinity();
    const double cx = static_cast<double>(center.x);
    const double cy = static_cast<double>(center.y);
    const double cz = static_cast<double>(center.z);
    const float* b = transform.Basis.Data();
    const double offsetX = static_cast<double>(b[0]) * cx + static_cast<double>(b[3]) * cy + static_cast<double>(b[6]) * cz;
    const double offsetY = static_cast<double>(b[1]) * cx + static_cast<double>(b[4]) * cy + static_cast<double>(b[7]) * cz;
    const double offsetZ = static_cast<double>(b[2]) * cx + static_cast<double>(b[5]) * cy + static_cast<double>(b[8]) * cz;
    const double scale = ScaleBound(transform);
    const double worldRadius = static_cast<double>(radius) * scale;
    if (!std::isfinite(scale) || !std::isfinite(worldRadius) ||
        !std::isfinite(offsetX) || !std::isfinite(offsetY) || !std::isfinite(offsetZ))
        return 0.0;
    const Mathematics::WorldPosition worldCenter{
        transform.Position.X + offsetX,
        transform.Position.Y + offsetY,
        transform.Position.Z + offsetZ,
    };
    double demand = 0.0;
    for (const DemandView& view : views)
    {
        if (!view.Layers.Intersects(renderer.RenderLayers) || (view.WorldId != 0 && view.WorldId != worldId))
            continue;
        if (view.MustRefine)
            return kMustRefine;
        if (!view.Measured || error <= 0.0f)
            continue;
        if (view.Unusable)
            return kMustRefine;
        const double distNow = std::hypot(worldCenter.X - view.EyeX,
                                          worldCenter.Y - view.EyeY,
                                          worldCenter.Z - view.EyeZ);
        const double distAhead = std::hypot(worldCenter.X - view.LookaheadEye.X,
                                            worldCenter.Y - view.LookaheadEye.Y,
                                            worldCenter.Z - view.LookaheadEye.Z);
        const double centerDistance = std::min(distNow, distAhead);
        const double errorPixels = ClusterGroupErrorPx(error, scale, centerDistance, worldRadius, view.ProjectionScaleY,
                                                       view.Height, lodBias, view.Orthographic);
        if (!std::isfinite(errorPixels))
            return kMustRefine;
        const float beside = view.Orthographic
            ? 0.0f
            : ComputeClusterLODViewConeBeside(Mathematics::WorldPosition{view.EyeX, view.EyeY, view.EyeZ},
                                              view.Forward, view.HalfConeRad, view.TurnMarginRad,
                                              worldCenter, static_cast<float>(worldRadius));
        const double pressureScale =
            (1.0 + static_cast<double>(beside) * (static_cast<double>(view.BesidePressure) - 1.0)) *
            static_cast<double>(view.PicturePressure);
        const double threshold =
            view.Budget * (wasRefined ? kClusterKeepFineBudgetScale : kClusterRefineBudgetScale) * pressureScale;
        demand = std::max(demand, errorPixels / threshold);
    }
    return demand;
}

// The groups whose refinement draws streamed units: the non-terminal groups one level under the
// resident cut. A conservative stand-in for all of them: the mesh bounds and their largest error.
struct StreamedEntry
{
    Vector3 Center;
    float Radius = 0.0f;
    float Error = 0.0f;
};

StreamedEntry WholeMeshEntry(const MeshClusterLODManifest& manifest, uint32 mesh, const Mesh& coarse)
{
    const auto& range = manifest.Meshes[mesh];
    StreamedEntry entry;
    const Vector3 low{coarse.MinBounds[0], coarse.MinBounds[1], coarse.MinBounds[2]};
    const Vector3 high{coarse.MaxBounds[0], coarse.MaxBounds[1], coarse.MaxBounds[2]};
    entry.Center = (low + high) * 0.5f;
    entry.Radius = (high - low).Length() * 0.5f;
    for (uint32 group = range.FirstGroup; group < range.FirstGroup + range.GroupCount; ++group)
    {
        const auto& record = manifest.Groups[group];
        if (!record.Terminal && record.Depth + 1 == range.ResidentDepth)
            entry.Error = std::max(entry.Error, record.Error);
    }
    return entry;
}

// Parts copy the owner's renderer; the owner's handle is the only field they do not share.
bool SameRendererState(const Components::MeshRenderer& owner, const Components::MeshRenderer& copied)
{
    return owner.meshId == copied.meshId && owner.MeshNameId == copied.MeshNameId &&
        owner.materialAssetGuid == copied.materialAssetGuid && owner.modelAssetGuid == copied.modelAssetGuid &&
        owner.RenderLayers == copied.RenderLayers && owner.shadowCasting == copied.shadowCasting &&
        owner.receiveShadows == copied.receiveShadows && owner.motionVectors == copied.motionVectors;
}

// The registry key of a unit's geometry: after the model's own submesh keys. A resident unit
// registers its coarse range under it; a streamed unit's page uses it as its source key.
MeshGPUKey UnitKey(const GUID& model, const ModelAsset& asset, uint32 unit)
{
    return {model, static_cast<uint32>(asset.GetMeshes().size()) + unit};
}

struct PendingSplit
{
    ECS::EntityHandle Owner;
    Components::MeshRenderer Renderer;
    GUID Model;
    uint32 Mesh;
};

// The cut of a new split: the resident cut, LOD0 of the coarse mesh.
std::vector<ClusterLODCutDecision> ResidentCut(const MeshClusterLODManifest& manifest, uint32 mesh)
{
    const auto& range = manifest.Meshes[mesh];
    std::vector<ClusterLODCutDecision> decisions(range.GroupCount);
    for (uint32 local = 0; local < range.GroupCount; ++local)
    {
        const auto& group = manifest.Groups[range.FirstGroup + local];
        decisions[local] = group.Terminal || group.Depth >= range.ResidentDepth ? ClusterLODCutDecision::Refined
                                                                                : ClusterLODCutDecision::Coarse;
    }
    return decisions;
}

// HLOD replaced the member with its cluster proxy: the member and its parts draw nothing.
bool IsHlodEvicted(const ECS::World& world, ECS::EntityHandle entity)
{
    const auto* gpu = world.GetComponent<Components::MeshGPUData>(entity);
    return gpu && gpu->hlodEvicted;
}

constexpr uint32 kInitialGpuPageReadbackSlots = 1024u;
constexpr uint32 kMaxDynamicGpuPageReadbackSlots = 65536u;
constexpr uint32 kTelemetryReadbackBytes = 112u; // 48B CullState + 32B DagState + 16B OcclusionStats + 16B pad
constexpr uint32 kTelemetryFlagCull = 1u;
constexpr uint32 kTelemetryFlagDag = 2u;
constexpr uint32 kTelemetryFlagOcclusion = 4u;

uint64 MixHash64(uint64 hash, const void* data, size_t bytes) noexcept
{
    const uint64 value = Hashing::Fnv1a64(std::string_view(static_cast<const char*>(data), bytes));
    return Hashing::HashCombine(hash, value);
}

ClusterLODVisMaterialGPU BuildVisMaterialGPU(const Material* mat,
                                             const ImportedMaterialData* imported)
{
    ClusterLODVisMaterialGPU out{};
    out.BaseColorAndAlpha = Mathematics::Vector4{0.78f, 0.78f, 0.80f, 1.0f};
    out.EmissiveAndRoughness = Mathematics::Vector4{0.0f, 0.0f, 0.0f, 0.5f};
    out.MetallicAoAndFlags = Mathematics::Vector4{0.0f, 1.0f, 0.5f, 0.0f};
    out.UvScaleOffset = Mathematics::Vector4{1.0f, 1.0f, 0.0f, 0.0f};
    uint32 matFlags = 0u;
    uint32 samplerIdx = 0u;
    if (mat)
    {
        Mathematics::Vector4 rgba = out.BaseColorAndAlpha;
        if (mat->GetVector(HashStringId("baseColor"), &rgba.x, 4))
            out.BaseColorAndAlpha = rgba;
        ColorLinear emissive(0.0f, 0.0f, 0.0f, 1.0f);
        if (mat->GetVector(HashStringId("emissiveColor"), &emissive.r, 3))
        {
            out.EmissiveAndRoughness.x = emissive.r;
            out.EmissiveAndRoughness.y = emissive.g;
            out.EmissiveAndRoughness.z = emissive.b;
        }
        else if (mat->GetVector(HashStringId("emissive"), &emissive.r, 3))
        {
            const float lumScale = std::max(0.0f, mat->GetFloat(HashStringId("emissionLuminance"), 0.0f)) / 203.0f;
            out.EmissiveAndRoughness.x = emissive.r * lumScale;
            out.EmissiveAndRoughness.y = emissive.g * lumScale;
            out.EmissiveAndRoughness.z = emissive.b * lumScale;
        }
        out.EmissiveAndRoughness.w = std::clamp(mat->GetFloat(HashStringId("roughness"), 0.5f), 0.04f, 1.0f);
        out.MetallicAoAndFlags.x = Math::Clamp01(mat->GetFloat(HashStringId("metallic"), 0.0f));
        out.MetallicAoAndFlags.y = Math::Clamp01(mat->GetFloat(HashStringId("ao"), 1.0f));
        out.MetallicAoAndFlags.z = Math::Clamp01(mat->GetFloat(HashStringId("alphaCutoff"), 0.5f));
        float sx = 1.0f, sy = 1.0f, ox = 0.0f, oy = 0.0f;
        mat->GetTextureTransform(TextureSlot::kAlbedo, sx, sy, ox, oy);
        out.UvScaleOffset = Mathematics::Vector4{sx, sy, ox, oy};
        if (mat->GetTextureForSlot(static_cast<uint32>(TextureSlot::kAlbedo)).IsValid())
            out.TextureIndices[0] = mat->GetBindlessTextureIndex(TextureSlot::kAlbedo);
        if (mat->GetTextureForSlot(static_cast<uint32>(TextureSlot::kNormal)).IsValid())
            out.TextureIndices[1] = mat->GetBindlessTextureIndex(TextureSlot::kNormal);
        if (mat->GetTextureForSlot(static_cast<uint32>(TextureSlot::kMetalRough)).IsValid())
            out.TextureIndices[2] = mat->GetBindlessTextureIndex(TextureSlot::kMetalRough);
        samplerIdx = static_cast<uint32>(mat->GetSamplerPreset()) & 0xFFu;
        if (mat->GetAlphaMode() == MaterialAlphaMode::Mask)
            matFlags |= kClusterLODMatFlagAlphaMask;
        else if (mat->GetAlphaMode() == MaterialAlphaMode::Blend)
            matFlags |= kClusterLODMatFlagTranslucent;
        if (mat->IsDoubleSided())
            matFlags |= kClusterLODMatFlagTwoSided;

        const float coatWeight = Math::Clamp01(mat->GetFloat(HashStringId("coatWeight"), 0.0f));
        const float coatRough = std::clamp(mat->GetFloat(HashStringId("coatRoughness"), 0.08f), 0.04f, 1.0f);
        const float transmissionWeight = Math::Clamp01(mat->GetFloat(HashStringId("transmissionWeight"), 0.0f));
        const float coatIor = std::clamp(mat->GetFloat(HashStringId("coatIor"), 1.5f), 1.0f, 3.0f);
        out.CoatAndTransmission = Mathematics::Vector4{coatWeight, coatRough, transmissionWeight, coatIor};

        ColorLinear sheenRgb(0.0f, 0.0f, 0.0f, 1.0f);
        mat->GetVector(HashStringId("sheenColor"), &sheenRgb.r, 3);
        const float sheenRough = std::clamp(mat->GetFloat(HashStringId("sheenRoughness"), 0.3f), 0.04f, 1.0f);
        out.SheenColorAndRoughness = Mathematics::Vector4{
            std::max(0.0f, sheenRgb.r), std::max(0.0f, sheenRgb.g), std::max(0.0f, sheenRgb.b), sheenRough};

        ColorLinear sssRgb(0.0f, 0.0f, 0.0f, 1.0f);
        mat->GetVector(HashStringId("subsurfaceColor"), &sssRgb.r, 3);
        const float thickness = std::max(0.0f, mat->GetFloat(HashStringId("thickness"), 0.0f));
        out.SubsurfaceColorAndThickness = Mathematics::Vector4{
            std::max(0.0f, sssRgb.r), std::max(0.0f, sssRgb.g), std::max(0.0f, sssRgb.b), thickness};
    }
    else if (imported)
    {
        out.BaseColorAndAlpha = Mathematics::Vector4{
            imported->DiffuseColor[0], imported->DiffuseColor[1], imported->DiffuseColor[2], 1.0f};
        out.EmissiveAndRoughness = Mathematics::Vector4{
            imported->EmissiveColor[0], imported->EmissiveColor[1], imported->EmissiveColor[2],
            std::clamp(imported->Roughness, 0.04f, 1.0f)};
        out.MetallicAoAndFlags.x = Math::Clamp01(imported->Metallic);
        out.MetallicAoAndFlags.z = Math::Clamp01(imported->AlphaCutoff);
        if (imported->AlphaMode == AlphaMode::Mask)
            matFlags |= kClusterLODMatFlagAlphaMask;
        else if (imported->AlphaMode == AlphaMode::Blend)
            matFlags |= kClusterLODMatFlagTranslucent;
    }
    out.TextureIndices[3] = (samplerIdx & 0xFFu) | (matFlags << 8u);
    return out;
}

} // namespace

struct ClusterLODFeature::State
{
    struct DecodeAccounting
    {
        std::atomic<uint64> ElementBytes{0};
    };

    struct Read
    {
        std::mutex Mutex;
        JobSystem::TaskHandle Task;
        std::weak_ptr<const void> PayloadOwner;
        std::shared_ptr<const Mesh> MeshData;
        std::shared_ptr<const ClusterLODGpuUnitPayload> PrebuiltGpu;
        bool DirectIoDone = false;
        bool Submitted = false;
        bool Failed = false;
    };

    struct DecodedMeshDeleter
    {
        std::shared_ptr<DecodeAccounting> Accounting;
        uint64 ElementBytes;

        void operator()(const Mesh* mesh) const noexcept
        {
            delete mesh;
            Accounting->ElementBytes.fetch_sub(ElementBytes, std::memory_order_relaxed);
        }
    };

    static SharedPtr<Asset> DecodePage(const std::shared_ptr<Read>& read,
                                      const MeshClusterLODManifest::Unit& directory, const Mesh& descriptor,
                                      const std::shared_ptr<std::atomic<bool>>& cancel,
                                      const std::shared_ptr<DecodeAccounting>& accounting,
                                      std::span<const uint8> bytes)
    {
        ScopedAssetDecodeCancellation cancellation(cancel);
        auto mesh = std::make_unique<Mesh>();
        String error;
        if (!DecodeMeshClusterLODFinePage(bytes, directory, descriptor, *mesh, error, /*retainMeshlets=*/false))
            return nullptr;
        auto prebuilt = std::make_shared<ClusterLODGpuUnitPayload>();
        BuildClusterLODUnitPayload(*mesh, 0.0f, 1.0f, 0u, false, *prebuilt);
        const uint64 elements = mesh->Vertices.size() * sizeof(Vertex) + mesh->Indices.size() * sizeof(uint32);
        accounting->ElementBytes.fetch_add(elements, std::memory_order_relaxed);
        std::shared_ptr<const Mesh> owned(mesh.release(), DecodedMeshDeleter{accounting, elements});
        std::lock_guard lock(read->Mutex);
        read->MeshData = std::move(owned);
        read->PrebuiltGpu = std::move(prebuilt);
        return nullptr;
    }

    struct Page
    {
        MeshGPUKey Source;
        MeshGPUKey Fine{GUID::Generate(), 0};
        uint64 Incarnation = 0;
        MeshClusterLODManifest::Unit Directory;
        Mesh Descriptor;
        std::filesystem::path Store;
        MeshGPUHandle FineHandle;
        std::shared_ptr<const Mesh> Decoded;
        std::shared_ptr<const ClusterLODGpuUnitPayload> PrebuiltGpu;
        std::shared_ptr<Read> Request;
        std::shared_ptr<std::atomic<bool>> Cancel;
        std::atomic<uint32> Reservations{0};
        std::atomic<bool> MayHaveGpuReaders{false};
        uint64 Charge = 0;
        uint64 LastWantedEpoch = 0;
        uint64 RetryEpoch = 0;
        bool Wanted = false;
        bool Pending = false;
        bool Failed = false;
        bool Retiring = false;
        // One token for each of kReaderQueues, taken when retirement first waits for readers.
        std::array<IDevice::GpuSyncToken, kReaderQueues.size()> RetirementTokens{};
    };

    struct Lease
    {
        std::weak_ptr<const void> WorldOwner;
        std::weak_ptr<const void> CutOwner;
        std::vector<std::shared_ptr<Page>> Pages;
        uint64 FrameIndex = 0;
        std::atomic<bool> Released{false};

        ~Lease() { Release(); }
        void Release() noexcept
        {
            if (Released.exchange(true, std::memory_order_acq_rel))
                return;
            for (const auto& page : Pages)
                page->Reservations.fetch_sub(1, std::memory_order_acq_rel);
            Pages.clear();
        }
        void MarkReaders() const noexcept
        {
            for (const auto& page : Pages)
                page->MayHaveGpuReaders.store(true, std::memory_order_release);
        }
    };

    struct Binding
    {
        ECS::EntityHandle Entity;
        MeshGPUKey Source;
    };


    RenderServices* Services = nullptr;
    AssetManager* Assets = nullptr;
    FastHashMap<MeshGPUKey, std::shared_ptr<Page>> Pages;
    FastHashMap<RenderGraph::RGFrame*, std::weak_ptr<Lease>> Leases;
    ClusterLODSplits Splits;
    // Scratch of UpdateSplits: the cut inputs and decisions of every active split, in order.
    std::vector<ClusterLODCutGroup> CutGroups;
    std::vector<ClusterLODCutDecision> CutDecisions;
    std::vector<ClusterLODCutInstance> CutInstances;
    // The drawable geometry of every unit of one model (UnitGeometries).
    struct ModelGeometries
    {
        const ModelAsset* Model = nullptr;
        uint64 Incarnation = 0;
        std::vector<MeshGPUHandle> Handles;
        // The units whose storage waits for its upload: checked again once per preparation.
        std::vector<uint32> Waiting;
        uint64 CheckedEpoch = 0;
    };
    // Valid while the registry content revision holds: every change of a unit's geometry, except
    // an upload that lands, changes the revision.
    FastHashMap<GUID, ModelGeometries> Geometries;
    const MeshGPURegistry* GeometriesRegistry = nullptr;
    uint64 GeometriesRevision = 0;
    uint64 GeometriesEpoch = 0;
    // The epoch of the next fine page admission after fine storage refused one.
    uint64 AdmissionRetryEpoch = 0;
    // Resident unit registrations a full pool refused, with the epoch of their next try.
    FastHashMap<MeshGPUKey, uint64> RegistrationRetry;
    // The views of this preparation, as Demand reads them.
    std::vector<DemandView> DemandViews;
    // Scratch of MeasureGroups: 1 per unit of the measured instance that can draw.
    std::vector<uint8> UnitReady;
    // The owner world's entity count at the last stray-renderer check.
    size_t StrayCheckEntities = 0;
    std::shared_ptr<DecodeAccounting> DecodedAccounting = std::make_shared<DecodeAccounting>();
    std::shared_ptr<const void> CutOwner;
    uint64 PreparedEpoch = 0;
    uint64 OwnerSelectionEpoch = 0;
    uint64 WorldId = 0;
    uint64 WorldGeneration = 0;
    uint64 DeviceGeneration = 0;
    uint64 ChargedBytes = 0;
    uint64 TriangleBudget = 0;
    // The coarse triangles of the unsplit cluster instances in this preparation.
    uint64 UnsplitCoarseTriangles = 0;
    uint32 PendingReads = 0;
    // The parts that started or stopped drawing in the last preparation: a stable cut changes none.
    uint32 PartChanges = 0;
    bool Initialized = false;
    bool FineDomainSupported = false;
    bool GpuClusterLodSupported = false;
    bool PolicyBlocked = false;
    bool RuntimeEnabled = true;
    bool GpuSoftwareRasterEnabled = false;
    // True while UpdateSplits iterates the splits: a split cannot end there.
    bool InSplitPass = false;

    struct PageRequestReadbackTag
    {
        uint64 WorldId = 0u;
        uint32 PageCount = 0u;
    };

    struct TelemetryReadbackTag
    {
        uint64 WorldId = 0u;
        uint32 ValidMask = 0u;
    };

    bool AllowGpuPageStreaming() const
    {
        return GpuSoftwareRasterEnabled ||
               Rendering::Passes::GetClusterLodMode() != Rendering::Passes::ClusterLodMode::Off;
    }

    struct MeshSlab
    {
        uint64 Incarnation = 0u;
        uint64 UnitsSignature = 0u;
        uint32 NodeOffset = 0u;
        uint32 NodeCapacity = 0u;
        uint32 NodeCount = 0u;
        uint32 ClusterOffset = 0u;
        uint32 ClusterCapacity = 0u;
        uint32 ClusterCount = 0u;
        uint32 VertexOffset = 0u;
        uint32 VertexCapacity = 0u;
        uint32 VertexCount = 0u;
        uint32 IndexOffset = 0u;
        uint32 IndexCapacity = 0u;
        uint32 MorphDeltaOffset = 0u;
        uint32 MorphDeltaCapacity = 0u;
        uint32 MorphDeltaCount = 0u;
        uint32 CompDescOffset = 0u;
        uint32 CompDescCapacity = 0u;
        uint32 CompWordsOffset = 0u;
        uint32 CompWordsCapacity = 0u;
        uint32 RootNodeIndex = 0u;
        uint32 BasePageOffset = 0u;
        uint32 PageCount = 0u;
        uint32 MaxDepth = 0u;
        uint32 MaxGroupsPerInstance = 0u;
    };

    struct MeshGPUKeyLess
    {
        bool operator()(const MeshGPUKey& a, const MeshGPUKey& b) const noexcept
        {
            if (a.assetGuid != b.assetGuid)
                return a.assetGuid < b.assetGuid;
            return a.submeshIndex < b.submeshIndex;
        }
    };

    struct CachedGpuGeometry
    {
        uint64 PoolEpoch = 0u;
        uint64 PoolRevision = 0u;
        uint64 ContentKey = 0u;
        uint32 MaxDepth = 0u;
        uint32 MaxGroupsPerInstance = 0u;
        std::vector<ClusterLODNodeGPU> Nodes;
        std::vector<ClusterLODClusterGPU> Clusters;
        std::vector<ClusterLODVertexGPU> Vertices;
        std::vector<ClusterLODVertexSkinGPU> VertexSkins;
        std::vector<ClusterLODMorphHeaderGPU> MorphHeaders;
        std::vector<ClusterLODMorphDeltaGPU> MorphDeltas;
        std::vector<uint32> Indices;
        CompressedMeshletStream Compressed;
        std::vector<ClusterLODFeature::GpuSceneSnapshot::PageBinding> PageBindings;
        FlatMap<MeshGPUKey, std::vector<ClusterLODFeature::GpuSceneSnapshot::BufferPatch>, MeshGPUKeyLess> SlabPatches;
        std::vector<ClusterLODFeature::GpuSceneSnapshot::BufferPatch> DirtyPatches;
        FlatMap<MeshGPUKey, MeshSlab, MeshGPUKeyLess> Slabs;
        std::vector<uint32> MeshRootNodes;
        ClusterLODRangeAllocator NodeAlloc;
        ClusterLODRangeAllocator ClusterAlloc;
        ClusterLODRangeAllocator VertexAlloc;
        ClusterLODRangeAllocator IndexAlloc;
        ClusterLODRangeAllocator MorphDeltaAlloc;
        ClusterLODRangeAllocator CompDescAlloc;
        ClusterLODRangeAllocator CompWordsAlloc;
    };

    mutable std::mutex SnapshotMutex;
    FlatMap<uint64, std::shared_ptr<const ClusterLODFeature::GpuSceneSnapshot>> CachedSnapshots;
    mutable FlatMap<uint64, std::shared_ptr<CachedGpuGeometry>> CachedGeometries;
    FlatMap<uint64, std::vector<uint32>> LastGpuPageRequests;
    FlatMap<uint64, ClusterLODFeature::GpuTelemetry> LastGpuTelemetry;
    FlatMap<uint64, ClusterLODViewMotionState> ViewMotionStates;
    std::chrono::steady_clock::time_point LastPrepareTime{};
    bool HasLastPrepareTime = false;
    float MemoryShortage = 1.0f;
    RenderGraph::RGReadbackRing<PageRequestReadbackTag> ReadbackRing;
    uint32 ReadbackSlotCapacity = 0u;
    RenderGraph::RGReadbackRing<TelemetryReadbackTag> TelemetryReadbackRing;
    IDevice* ReadbackDevice = nullptr;
    mutable std::atomic<uint64> GeometryUploadCount{0u};
    mutable std::atomic<uint64> PagePatchCount{0u};
    mutable std::atomic<uint64> DirectStreamedPageCount{0u};
    std::shared_ptr<std::atomic<uint64>> DirectGpuIoPageCount = std::make_shared<std::atomic<uint64>>(0u);
    struct DirectIoPoolState
    {
        struct Slab
        {
            IDevice* Device = nullptr;
            BufferHandle Buffer{};
            void* Mapped = nullptr;
            uint64 Capacity = 0u;
            bool InUse = false;
        };

        std::mutex Mutex;
        std::vector<Slab> Slabs;
        bool ShutDown = false;
        std::atomic<uint64> Hits{0u};
        std::atomic<uint64> Misses{0u};

        static void DestroySlabBuffer(IDevice* dev, BufferHandle buf, bool mapped)
        {
            if (!dev || !buf.IsValid())
                return;
            if (mapped)
                dev->UnmapBuffer(buf);
            dev->DestroyBuffer(buf);
        }

        void DestroyIdleForOtherDevicesLocked(IDevice* keepDevice)
        {
            for (auto it = Slabs.begin(); it != Slabs.end();)
            {
                if (!it->InUse && it->Device != keepDevice)
                {
                    DestroySlabBuffer(it->Device, it->Buffer, true);
                    it = Slabs.erase(it);
                }
                else
                {
                    ++it;
                }
            }
        }

        void Shutdown()
        {
            std::lock_guard lock(Mutex);
            ShutDown = true;
            DestroyIdleForOtherDevicesLocked(nullptr);
        }

        std::pair<BufferHandle, void*> Acquire(IDevice* dev, uint64 minBytes)
        {
            if (!dev || minBytes == 0u)
                return {};
            std::lock_guard lock(Mutex);
            if (ShutDown)
                return {};
            DestroyIdleForOtherDevicesLocked(dev);
            size_t bestIdx = Slabs.size();
            uint64 bestCap = std::numeric_limits<uint64>::max();
            size_t idleEvictIdx = Slabs.size();
            for (size_t idx = 0u; idx < Slabs.size(); ++idx)
            {
                const Slab& slab = Slabs[idx];
                if (slab.InUse || slab.Device != dev)
                    continue;
                if (idleEvictIdx == Slabs.size())
                    idleEvictIdx = idx;
                if (slab.Capacity >= minBytes && slab.Capacity < bestCap)
                {
                    bestIdx = idx;
                    bestCap = slab.Capacity;
                }
            }
            if (bestIdx < Slabs.size())
            {
                Slabs[bestIdx].InUse = true;
                const uint64 hits = Hits.fetch_add(1u, std::memory_order_relaxed) + 1u;
                Debug::DebugMetrics::Get().PushSample("ClusterLOD.DirectIoPoolHits", static_cast<float>(hits));
                return {Slabs[bestIdx].Buffer, Slabs[bestIdx].Mapped};
            }
            if (Slabs.size() >= kMaximumPendingReads && idleEvictIdx < Slabs.size())
            {
                Slab& evict = Slabs[idleEvictIdx];
                DestroySlabBuffer(evict.Device, evict.Buffer, true);
                Slabs.erase(Slabs.begin() + static_cast<ptrdiff_t>(idleEvictIdx));
            }
            const uint64 cap = std::max<uint64>(65536u, (minBytes + 65535ull) & ~65535ull);
            BufferDesc ioDesc{};
            ioDesc.size = cap;
            ioDesc.usage = static_cast<uint32>(BufferUsage::TransferDst);
            ioDesc.memoryUsage = BufferMemoryUsage::Readback;
            ioDesc.debugName = "CLOD.DirectIoStagingSlab";
            const BufferHandle stagingBuf = dev->CreateBuffer(ioDesc);
            void* mapped = stagingBuf.IsValid() ? dev->MapBuffer(stagingBuf) : nullptr;
            if (!stagingBuf.IsValid() || mapped == nullptr)
            {
                DestroySlabBuffer(dev, stagingBuf, false);
                return {};
            }
            Slabs.push_back(Slab{dev, stagingBuf, mapped, cap, true});
            const uint64 misses = Misses.fetch_add(1u, std::memory_order_relaxed) + 1u;
            Debug::DebugMetrics::Get().PushSample("ClusterLOD.DirectIoPoolMisses", static_cast<float>(misses));
            return {stagingBuf, mapped};
        }

        void Release(IDevice* dev, BufferHandle buf)
        {
            if (!buf.IsValid())
                return;
            std::lock_guard lock(Mutex);
            for (auto it = Slabs.begin(); it != Slabs.end(); ++it)
            {
                if (it->Device == dev && it->Buffer == buf)
                {
                    if (ShutDown)
                    {
                        DestroySlabBuffer(it->Device, it->Buffer, true);
                        Slabs.erase(it);
                    }
                    else
                    {
                        it->InUse = false;
                    }
                    return;
                }
            }
        }
    };
    std::shared_ptr<DirectIoPoolState> DirectIoPool = std::make_shared<DirectIoPoolState>();
    mutable uint64 NextPoolEpoch = 1u;

    ~State()
    {
        for (const auto& [key, page] : Pages)
        {
            (void)key;
            if (page->Cancel)
                page->Cancel->store(true, std::memory_order_release);
        }
        DirectIoPool->Shutdown();
        ReadbackRing.Destroy(ReadbackDevice);
        ReadbackSlotCapacity = 0u;
        TelemetryReadbackRing.Destroy(ReadbackDevice);
        CutOwner.reset();
    }

    void CollectLeases()
    {
        for (auto it = Leases.begin(); it != Leases.end();)
        {
            auto lease = it->second.lock();
            if (!lease)
            {
                it = Leases.erase(it);
                continue;
            }
            if (lease->WorldOwner.expired() || lease->CutOwner.expired())
                lease->Release();
            ++it;
        }
    }

    void DrainReads()
    {
        for (auto& [key, pointer] : Pages)
        {
            (void)key;
            auto& page = *pointer;
            if (!page.Pending || !page.Request)
                continue;
            bool usedDirectIo = false;
            {
                std::lock_guard lock(page.Request->Mutex);
                const bool done = page.Request->Failed || page.Request->DirectIoDone ||
                    (page.Request->Submitted && page.Request->Task.IsDone());
                if (!page.Request->PayloadOwner.expired() || !done)
                    continue;
                page.Decoded = std::move(page.Request->MeshData);
                page.PrebuiltGpu = std::move(page.Request->PrebuiltGpu);
                usedDirectIo = page.Request->DirectIoDone;
            }
            page.Pending = false;
            --PendingReads;
            page.Request.reset();
            page.Failed = !page.Decoded;
            if (!page.Failed && page.PrebuiltGpu)
            {
                DirectStreamedPageCount.fetch_add(1u, std::memory_order_relaxed);
                if (usedDirectIo)
                {
                    const uint64 count = DirectGpuIoPageCount->load(std::memory_order_relaxed);
                    Debug::DebugMetrics::Get().PushSample("ClusterLOD.DirectGpuIoPages", static_cast<float>(count));
                }
            }
            if (page.Failed)
            {
                ChargedBytes -= page.Charge;
                page.Charge = 0;
                page.RetryEpoch = Services->Spine().WorldFrameEpoch() + 120;
            }
        }
    }

    void Request(Page& page)
    {
        if (page.Failed && Services->Spine().WorldFrameEpoch() >= page.RetryEpoch)
            page.Failed = false;
        if (page.Pending || page.Decoded || page.Failed || PendingReads >= kMaximumPendingReads)
            return;
        const uint64 decodedBytes = static_cast<uint64>(page.Directory.VertexCount) * sizeof(Vertex) +
                                    static_cast<uint64>(page.Directory.IndexCount) * sizeof(uint32);
        if (decodedBytes > kMaximumPageWorkBytes / kPageWorkMultiplier)
        {
            page.Failed = true;
            return;
        }
        const uint64 charge = decodedBytes * kPageWorkMultiplier;
        if (charge > kMaximumPageWorkBytes - ChargedBytes)
            return;
        page.Charge = charge;
        ChargedBytes += charge;
        page.Pending = true;
        ++PendingReads;
        page.Cancel = std::make_shared<std::atomic<bool>>(false);
        const auto read = std::make_shared<Read>();
        page.Request = read;
        const auto directory = page.Directory;
        const auto descriptor = std::make_shared<const Mesh>(page.Descriptor);
        const auto cancel = page.Cancel;
        const auto accounting = DecodedAccounting;
        const auto payloadOwner = std::make_shared<const uint8>(0);
        read->PayloadOwner = payloadOwner;

        IDevice* dev = Services ? Services->GetDevice() : nullptr;
        std::error_code existsErr;
        if (dev && dev->GetCapabilities().supportsDirectGpuFileIo && directory.Bytes > 0u &&
            !page.Store.empty() && std::filesystem::exists(page.Store, existsErr))
        {
            const auto [stagingBuf, mapped] = DirectIoPool->Acquire(dev, directory.Bytes);
            if (stagingBuf.IsValid() && mapped != nullptr)
            {
                const std::string storePath = page.Store.string();
                IDevice::DirectFileReadToBufferRequest ioReq{};
                ioReq.FilePath = storePath.c_str();
                ioReq.FileOffset = directory.Offset;
                ioReq.ByteSize = directory.Bytes;
                ioReq.DstBuffer = stagingBuf;
                ioReq.DstOffset = 0u;
                const auto directCounter = DirectGpuIoPageCount;
                const auto directPool = DirectIoPool;
                dev->ReadFileToBufferDirectAsync(
                    ioReq,
                    [read, directory, descriptor, cancel, payloadOwner, accounting, mapped, directCounter,
                     directPool, dev, stagingBuf](
                        IDevice::DirectFileIoStatus status, std::string)
                    {
                        (void)payloadOwner;
                        if (status == IDevice::DirectFileIoStatus::Complete)
                        {
                            DecodePage(read, directory, *descriptor, cancel, accounting,
                                       std::span<const uint8>(static_cast<const uint8*>(mapped), directory.Bytes));
                            directCounter->fetch_add(1u, std::memory_order_relaxed);
                            directPool->Release(dev, stagingBuf);
                            std::lock_guard lock(read->Mutex);
                            read->DirectIoDone = true;
                        }
                        else
                        {
                            directPool->Release(dev, stagingBuf);
                            std::lock_guard lock(read->Mutex);
                            read->Failed = true;
                        }
                    });
                return;
            }
        }

        AssetIOService::ReadRequest request;
        request.AssetGuid = page.Fine.assetGuid;
        request.Metadata = AssetMetadata(page.Fine.assetGuid, AssetType::Model, page.Store);
        request.Priority = AssetLoadPriority::High;
        request.RangeOffset = directory.Offset;
        request.RangeBytes = directory.Bytes;
        request.MaximumBytes = directory.Bytes;
        request.CancelRequested = page.Cancel;
        request.ProcessData = [read, directory, descriptor, cancel, payloadOwner, accounting](ByteBuffer bytes) -> SharedPtr<Asset>
        {
            (void)payloadOwner;
            return DecodePage(read, directory, *descriptor, cancel, accounting, bytes);
        };
        request.OnSubmitted = [read](const JobSystem::TaskHandle& task)
        {
            std::lock_guard lock(read->Mutex);
            read->Task = task;
            read->Submitted = true;
        };
        request.OnFailure = [read](const String&)
        {
            std::lock_guard lock(read->Mutex);
            read->Failed = true;
        };
        Assets->SubmitRead(std::move(request));
    }

    // Unbinds a renderer from a fine page. A renderer with a model binds its own mesh again at
    // extraction; a split part draws nothing until its split ends and destroys it.
    bool RestoreBinding(ECS::World& world, const Binding& binding)
    {
        const auto page = Pages.find(binding.Source);
        auto* writable = world.GetComponentForWrite<Components::MeshRenderer>(binding.Entity);
        if (!writable || page == Pages.end() || writable->meshGpuHandleId != page->second->FineHandle.id)
            return false;
        writable->meshGpuHandleId = MeshGPUHandle{}.id;
        return true;
    }

    void RestoreBindings(ECS::World& world, const std::vector<Binding>& bindings)
    {
        bool changed = false;
        for (const auto& binding : bindings)
            changed |= RestoreBinding(world, binding);
        if (changed)
        {
            Services->NotifyRenderContentChanged(world.GetWorldId());
            Services->NotifyShadowCasterContentChanged(world.GetWorldId(), {}, ShadowCasterChangeScope::Unbounded);
        }
    }

    FastHashMap<uint64, MeshGPUKey> OwnedFineSources() const
    {
        FastHashMap<uint64, MeshGPUKey> fineSources;
        for (const auto& [source, page] : Pages)
        {
            if (page->FineHandle.IsValid())
                fineSources.emplace(page->FineHandle.id, source);
        }
        return fineSources;
    }

    bool HasClusterConsumers(ECS::World& world) const
    {
        const auto fineSources = OwnedFineSources();
        bool found = false;
        world.Query<ECS::Read<Components::MeshRenderer>>().IncludeDisabled().Each(
            [this, &fineSources, &found](const Components::MeshRenderer& renderer)
            {
                if (found)
                    return;
                const auto model = std::dynamic_pointer_cast<ModelAsset>(Assets->GetAsset(renderer.modelAssetGuid.ToGuid()));
                found = fineSources.contains(renderer.meshGpuHandleId) || (model && model->GetClusterLODManifest());
            });
        return found;
    }

    std::vector<Binding> CollectFineBindings(ECS::World& world) const
    {
        const auto fineSources = OwnedFineSources();
        std::vector<Binding> bindings;
        if (fineSources.empty())
            return bindings;
        world.Query<ECS::Read<Components::MeshRenderer>>().IncludeDisabled().Each(
            [&fineSources, &bindings](ECS::EntityHandle entity, const Components::MeshRenderer& renderer)
            {
                const auto source = fineSources.find(renderer.meshGpuHandleId);
                if (source != fineSources.end())
                    bindings.push_back({entity, source->second});
            });
        return bindings;
    }

    // Unbinds every renderer of `world` that draws a fine page.
    void RestoreWorld(ECS::World& world) { RestoreBindings(world, CollectFineBindings(world)); }

    // Unbinds the renderers of the owner world that draw a fine page but are not split parts:
    // copies of a part keep its fine handle, and only a part's split keeps the page alive. A copy
    // changes the entity count; other changes are found within one grace period.
    void UnbindStrayFineRenderers(ECS::World& world, uint64 epoch)
    {
        if (world.GetEntityCount() == StrayCheckEntities && epoch % kUnusedFrameGrace != 0)
            return;
        StrayCheckEntities = world.GetEntityCount();
        auto bindings = CollectFineBindings(world);
        if (bindings.empty())
            return;
        FastHashMap<ECS::EntityHandle, bool, ECS::EntityHandleHash> parts;
        for (const auto& instance : Splits.Instances())
            for (const ECS::EntityHandle part : instance.Parts)
                if (part.IsValid())
                    parts.emplace(part, true);
        std::erase_if(bindings, [&parts](const Binding& binding) { return parts.contains(binding.Entity); });
        RestoreBindings(world, bindings);
    }

    // Ends every split of the owner world now and restores the owners.
    void EndAllSplits()
    {
        auto* world = ECS::World::FindLiveWorld(WorldId);
        if (!world)
        {
            Splits.Clear();
            return;
        }
        std::vector<ECS::EntityHandle> owners;
        for (const auto& instance : Splits.Instances())
            owners.push_back(instance.Owner);
        for (const ECS::EntityHandle owner : owners)
            Splits.End(*world, Services->GetGPUScene(), owner);
        if (!owners.empty())
            Services->RequestResidencyExtraction();
    }

    bool HasFineInstanceReferences() const
    {
        const auto* scene = Services->GetGPUScene();
        if (!scene)
            return false;
        FastHashMap<uint32, bool> rows;
        for (const auto& [key, page] : Pages)
        {
            (void)key;
            const auto* entry = Services->GetMeshGPURegistry().Find(page->FineHandle);
            if (entry && entry->gpuMeshIndex != ~0u)
                rows.emplace(entry->gpuMeshIndex, true);
        }
        return std::any_of(scene->GetInstances().begin(), scene->GetInstances().end(),
            [&rows](const GPUInstance& instance) { return rows.contains(instance.meshIndex); });
    }

    void Block()
    {
        if (PolicyBlocked)
            return;
        PolicyBlocked = true;
        CutOwner.reset();
        // Inside the split pass, EndIdleSplits ends every split in the same preparation.
        if (!InSplitPass)
            EndAllSplits();
        for (auto& [key, page] : Pages)
        {
            (void)key;
            page->Wanted = false;
        }
        Logger::Log::Warning("Cluster LOD fine pages disabled: this prototype requires one cluster world without GI or reflection consumers");
    }

    // Takes the reader queue tokens once, then reports whether every one has completed. The
    // graphics token is required. An invalid compute or transfer token means no submit on that
    // queue yet, so no reader there.
    static bool ReadersComplete(Page& page, const IDevice& device)
    {
        auto& tokens = page.RetirementTokens;
        if (!tokens[0].IsValid())
            for (size_t queue = 0; queue < kReaderQueues.size(); ++queue)
                tokens[queue] = device.LastSubmissionToken(kReaderQueues[queue]);
        if (!tokens[0].IsValid() || device.QueryGpuSyncToken(tokens[0]) != IDevice::GpuSyncStatus::Complete)
            return false;
        return std::all_of(tokens.begin() + 1, tokens.end(), [&device](const IDevice::GpuSyncToken& token)
            { return !token.IsValid() || device.QueryGpuSyncToken(token) == IDevice::GpuSyncStatus::Complete; });
    }

    void RetireUnused(uint64 epoch)
    {
        auto& registry = Services->GetMeshGPURegistry();
        auto* device = Services->GetDevice();
        const auto* scene = Services->GetGPUScene();
        for (auto it = Pages.begin(); it != Pages.end();)
        {
            auto& page = *it->second;
            if ((!page.Retiring && (page.Wanted || epoch - page.LastWantedEpoch < kUnusedFrameGrace)) ||
                page.Pending || page.Reservations.load(std::memory_order_acquire) != 0)
            {
                ++it;
                continue;
            }
            if (const auto* entry = registry.Find(page.FineHandle))
            {
                const uint32 row = entry->gpuMeshIndex;
                if (row != ~0u && scene && std::any_of(scene->GetInstances().begin(), scene->GetInstances().end(),
                    [row](const GPUInstance& instance) { return instance.meshIndex == row; }))
                {
                    ++it;
                    continue;
                }
                if (!registry.CloseFineDraws(page.FineHandle))
                {
                    ++it;
                    continue;
                }
                page.Retiring = true;
                if (page.MayHaveGpuReaders.load(std::memory_order_acquire))
                {
                    if (DeviceGeneration != device->GetDeviceRebuildGeneration() || !ReadersComplete(page, *device))
                    {
                        ++it;
                        continue;
                    }
                }
                registry.UnregisterSubmesh(page.Fine);
            }
            ChargedBytes -= page.Charge;
            page.Decoded.reset();
            page.Descriptor = {};
            it = Pages.erase(it);
        }
    }

    // The page record of a streamed unit, made on first use. Null when the policy blocks pages
    // (unless GPU page streaming is active) or the record limit is reached.
    std::shared_ptr<Page> TrackPage(const GUID& guid, const ModelAsset& model, uint32 unit)
    {
        const auto manifest = model.GetClusterLODManifest();
        const MeshGPUKey key = UnitKey(guid, model, unit);
        auto found = Pages.find(key);
        if (found == Pages.end())
        {
            if ((PolicyBlocked && !AllowGpuPageStreaming()) || Pages.size() >= kMaximumPageRecords)
                return nullptr;
            const auto& record = manifest->Units[unit];
            auto page = std::make_shared<Page>();
            page->Source = key;
            page->Incarnation = manifest->Incarnation;
            page->Directory = record;
            page->Descriptor = PageDescriptor(model.GetMeshes()[record.Mesh]);
            page->Store = ResolveMeshClusterLODStore(model.GetPath(), Assets->GetAssetRoot(), *manifest);
            found = Pages.emplace(key, std::move(page)).first;
        }
        if (found->second->Incarnation != manifest->Incarnation)
        {
            Block();
            return nullptr;
        }
        return found->second;
    }

    // The drawable geometry of a unit, or an invalid handle. `waiting` is set when the unit has
    // storage whose upload has not landed. No side effects.
    MeshGPUHandle LookUpUnitGeometry(const GUID& guid, const ModelAsset& model, const MeshClusterLODManifest& manifest,
                                     uint32 unit, bool& waiting) const
    {
        const auto& registry = Services->GetMeshGPURegistry();
        const MeshGPUKey key = UnitKey(guid, model, unit);
        MeshGPUHandle handle;
        if (!manifest.Units[unit].IsStreamed())
            handle = registry.FindHandle(key);
        else if (const auto found = Pages.find(key); found != Pages.end() && !found->second->Retiring)
            handle = found->second->FineHandle;
        waiting = false;
        const auto* entry = registry.Find(handle);
        if (!entry)
            return {};
        if (registry.IsEntryDrawable(*entry))
            return handle;
        waiting = !entry->DrawClosed && !registry.IsFlushResident(*entry);
        return {};
    }

    MeshGPUHandle FindUnitGeometry(const GUID& guid, const ModelAsset& model, const MeshClusterLODManifest& manifest,
                                   uint32 unit) const
    {
        bool waiting = false;
        return LookUpUnitGeometry(guid, model, manifest, unit, waiting);
    }

    // Registers a resident unit or requests a streamed unit's page; returns the geometry once it
    // can draw.
    MeshGPUHandle PrepareUnitGeometry(const GUID& guid, const ModelAsset& model, uint32 unit, uint64 epoch,
                                      uint32& registrations)
    {
        const auto& record = model.GetClusterLODManifest()->Units[unit];
        if (record.IsStreamed())
        {
            if (const auto page = TrackPage(guid, model, unit))
            {
                page->Wanted = true;
                page->LastWantedEpoch = epoch;
            }
            return FindUnitGeometry(guid, model, *model.GetClusterLODManifest(), unit);
        }
        const MeshGPUHandle handle = FindUnitGeometry(guid, model, *model.GetClusterLODManifest(), unit);
        if (handle.IsValid() || registrations >= kMaximumUnitRegistrationsPerFrame)
            return handle;
        // A refused registration (a full pool) waits a grace period before it copies the unit again.
        const MeshGPUKey key = UnitKey(guid, model, unit);
        if (const auto retry = RegistrationRetry.find(key); retry != RegistrationRetry.end() && epoch < retry->second)
            return handle;
        ++registrations;
        Services->GetMeshGPURegistry().RegisterSubmesh(
            key, ExtractMeshClusterLODResidentUnit(model.GetMeshes()[record.Mesh], record));
        const MeshGPUHandle registered = FindUnitGeometry(guid, model, *model.GetClusterLODManifest(), unit);
        if (registered.IsValid())
            RegistrationRetry.erase(key);
        else
            RegistrationRetry[key] = epoch + kUnusedFrameGrace;
        return registered;
    }

    // Makes the part of one unit draw-ready: geometry first, then the part entity.
    void PrepareUnit(ECS::World& world, ClusterLODSplits::Instance& instance, const ModelAsset& model, uint32 unit,
                     uint64 epoch, uint32& registrations)
    {
        const auto& manifest = *model.GetClusterLODManifest();
        const MeshGPUHandle geometry = PrepareUnitGeometry(instance.Model, model, unit, epoch, registrations);
        UnitGeometries(instance.Model, model)[unit] = geometry;
        if (!geometry.IsValid())
            return;
        const auto& record = manifest.Units[unit];
        Splits.SetPart(world, instance, unit - manifest.Meshes[instance.Mesh].FirstUnit, geometry,
                       Mathematics::BoundingBox::FromMinMax(record.MinBounds, record.MaxBounds), epoch);
    }

    // Forgets the unit geometries when the registry changed since they were found.
    void ValidateGeometries(uint64 epoch)
    {
        const auto& registry = Services->GetMeshGPURegistry();
        const uint64 revision = registry.GetContentRevision();
        if (&registry != GeometriesRegistry || revision != GeometriesRevision)
            Geometries.clear();
        GeometriesRegistry = &registry;
        GeometriesRevision = revision;
        GeometriesEpoch = epoch;
    }

    // The drawable geometry of every unit of `model`, shared by its instances. A unit is looked up
    // again only after a registry change, or once per preparation while its upload waits.
    // PrepareUnit refreshes an entry it registers.
    std::vector<MeshGPUHandle>& UnitGeometries(const GUID& guid, const ModelAsset& model)
    {
        const auto& manifest = *model.GetClusterLODManifest();
        auto& geometries = Geometries[guid];
        if (geometries.Model != &model || geometries.Incarnation != manifest.Incarnation ||
            geometries.Handles.size() != manifest.Units.size())
        {
            geometries.Model = &model;
            geometries.Incarnation = manifest.Incarnation;
            geometries.Handles.assign(manifest.Units.size(), MeshGPUHandle{});
            geometries.Waiting.clear();
            for (uint32 unit = 0; unit < manifest.Units.size(); ++unit)
            {
                bool waiting = false;
                geometries.Handles[unit] = LookUpUnitGeometry(guid, model, manifest, unit, waiting);
                if (waiting)
                    geometries.Waiting.push_back(unit);
            }
            geometries.CheckedEpoch = GeometriesEpoch;
        }
        else if (geometries.CheckedEpoch != GeometriesEpoch)
        {
            geometries.CheckedEpoch = GeometriesEpoch;
            std::erase_if(geometries.Waiting, [this, &guid, &model, &manifest, &geometries](uint32 unit)
            {
                bool waiting = false;
                geometries.Handles[unit] = LookUpUnitGeometry(guid, model, manifest, unit, waiting);
                return !waiting;
            });
        }
        return geometries.Handles;
    }

    // `firstUnit` is the first unit of the instance's mesh: `unit` minus it is the part index.
    bool IsUnitReady(const ECS::World& world, ClusterLODSplits::Instance& instance,
                     std::span<const MeshGPUHandle> geometries, uint32 unit, uint32 firstUnit)
    {
        const MeshGPUHandle geometry = geometries[unit];
        return geometry.IsValid() && Splits.IsPartReady(world, instance, unit - firstUnit, geometry);
    }

    // The cut inputs of every group of one active split instance.
    void MeasureGroups(ECS::World& world, ClusterLODSplits::Instance& instance, const ModelAsset& model,
                       const Components::MeshRenderer& renderer, const Components::WorldTransform& transform)
    {
        const auto& manifest = *model.GetClusterLODManifest();
        const auto& range = manifest.Meshes[instance.Mesh];
        const float bias = LodBias(world, instance.Owner);
        // Every unit is a group's unit once and a producer's unit at most once: check it once.
        UnitReady.resize(range.UnitCount);
        const auto& geometries = UnitGeometries(instance.Model, model);
        for (uint32 local = 0; local < range.UnitCount; ++local)
            UnitReady[local] = IsUnitReady(world, instance, geometries, range.FirstUnit + local, range.FirstUnit) ? 1 : 0;
        for (uint32 local = 0; local < range.GroupCount; ++local)
        {
            const auto& group = manifest.Groups[range.FirstGroup + local];
            ClusterLODCutGroup state;
            state.WasRefined = IsClusterLODRefined(instance.Decisions[local]);
            if (!group.Terminal)
                state.Demand = Demand(DemandViews, renderer, transform, group.Center, group.Radius, group.Error,
                                      world.GetWorldId(), state.WasRefined, bias);
            state.UnitsReady = true;
            for (uint32 unit = group.FirstUnit; unit < group.FirstUnit + group.UnitCount && state.UnitsReady; ++unit)
                state.UnitsReady = UnitReady[unit - range.FirstUnit] != 0;
            state.ProducedReady = true;
            for (uint32 index = group.FirstProduced; index < group.FirstProduced + group.ProducedCount && state.ProducedReady;
                 ++index)
                state.ProducedReady = UnitReady[manifest.ProducedUnits[index] - range.FirstUnit] != 0;
            CutGroups.push_back(state);
        }
    }

    // Prepares the units of every group that wants to refine and is not refined, and the produced
    // units a group needs to coarsen. Then draws the units of the new cut and evicts the others.
    // The groups that want to refine are closed toward the root (the error and sphere of a group
    // cover the groups under it), so a group under an unrefined one fetches early, not in vain.
    // Returns true when a part changed.
    bool ApplyCut(ECS::World& world, GPUScene& scene, ClusterLODSplits::Instance& instance, const ModelAsset& model,
                  std::span<const ClusterLODCutGroup> groups, std::span<const ClusterLODCutDecision> decisions,
                  uint64 epoch, uint32& registrations)
    {
        const auto& manifest = *model.GetClusterLODManifest();
        const auto& range = manifest.Meshes[instance.Mesh];
        for (uint32 local = 0; local < range.GroupCount; ++local)
        {
            const auto& group = manifest.Groups[range.FirstGroup + local];
            if (decisions[local] == ClusterLODCutDecision::RefineBlocked)
                for (uint32 unit = group.FirstUnit; unit < group.FirstUnit + group.UnitCount; ++unit)
                    PrepareUnit(world, instance, model, unit, epoch, registrations);
            else if (decisions[local] == ClusterLODCutDecision::CoarsenBlocked)
                for (uint32 index = group.FirstProduced; index < group.FirstProduced + group.ProducedCount; ++index)
                    PrepareUnit(world, instance, model, manifest.ProducedUnits[index], epoch, registrations);
            // A group under the resident cut that refines, or wants to, draws streamed units.
            if (!group.Terminal && group.Depth < range.ResidentDepth &&
                (decisions[local] != ClusterLODCutDecision::Coarse || groups[local].Demand > 1.0))
                instance.LastWantedEpoch = epoch;
        }
        bool changed = false;
        for (uint32 local = 0; local < range.UnitCount; ++local)
        {
            const uint32 unit = range.FirstUnit + local;
            const bool drawn = IsClusterLODUnitDrawn(manifest, unit, decisions);
            // A unit of a refined group draws, or draws as soon as the group that made it
            // coarsens: its part and page stay, so a coarser cut is ready at once.
            const bool kept = IsClusterLODRefined(decisions[manifest.Units[unit].Group - range.FirstGroup]);
            if (kept)
                Splits.KeepPart(instance, local, epoch);
            if (kept && manifest.Units[unit].IsStreamed())
                if (const auto found = Pages.find(UnitKey(instance.Model, model, unit)); found != Pages.end())
                {
                    found->second->Wanted = true;
                    found->second->LastWantedEpoch = epoch;
                }
            const bool partChanged = Splits.ShowPart(world, scene, instance, local, drawn, epoch);
            PartChanges += partChanged ? 1u : 0u;
            changed |= partChanged;
        }
        instance.Decisions.assign(decisions.begin(), decisions.end());
        // Idle parts wait a grace period anyway: a pass every grace period is enough.
        if (epoch % kUnusedFrameGrace == 0)
            Splits.DestroyIdleParts(world, scene, instance, epoch, kUnusedFrameGrace);
        return changed;
    }

    // An inactive split prepares the parts of its first cut, the resident cut, and swaps the owner
    // for them once every one can draw. Returns true when the swap happened.
    bool ActivateSplit(ECS::World& world, GPUScene& scene, ClusterLODSplits::Instance& instance, const ModelAsset& model,
                       uint64 epoch, uint32& registrations)
    {
        const auto& manifest = *model.GetClusterLODManifest();
        const auto& range = manifest.Meshes[instance.Mesh];
        // A split stays while it prepares its first cut.
        instance.LastWantedEpoch = epoch;
        bool ready = true;
        for (uint32 unit = range.FirstUnit; unit < range.FirstUnit + range.UnitCount; ++unit)
        {
            if (!IsClusterLODUnitDrawn(manifest, unit, instance.Decisions))
                continue;
            PrepareUnit(world, instance, model, unit, epoch, registrations);
            ready = ready && IsUnitReady(world, instance, UnitGeometries(instance.Model, model), unit, range.FirstUnit);
        }
        if (!ready)
            return false;
        Splits.Activate(world, scene, instance);
        for (uint32 local = 0; local < range.UnitCount; ++local)
            Splits.ShowPart(world, scene, instance, local,
                            IsClusterLODUnitDrawn(manifest, range.FirstUnit + local, instance.Decisions), epoch);
        return true;
    }

    float LodBias(ECS::World& world, ECS::EntityHandle entity) const
    {
        const auto* lod = world.GetComponent<Components::LODGroup>(entity);
        return Services->GetViewLodPolicy().GetGlobalBias() + (lod ? lod->Bias : 0.0f);
    }

    // An unsplit instance of a cluster mesh: it splits when a view wants a group under its
    // resident cut to refine.
    void ConsiderInstance(ECS::World& world, ECS::EntityHandle entity, const Components::MeshRenderer& renderer,
                          const Components::WorldTransform& transform, std::vector<PendingSplit>& splits)
    {
        const GUID guid = renderer.modelAssetGuid.ToGuid();
        if (guid.IsNull())
            return;
        const auto model = std::dynamic_pointer_cast<ModelAsset>(Assets->GetAsset(guid));
        if (!model || !model->GetClusterLODManifest())
            return;
        if (WorldId == 0)
        {
            WorldId = world.GetWorldId();
            WorldGeneration = world.GetEntityHandleEpoch();
        }
        // The parts of a split instance count their own triangles. An evicted member draws nothing.
        if (Splits.Contains(entity) || IsHlodEvicted(world, entity))
            return;
        const auto& manifest = *model->GetClusterLODManifest();
        const uint32 mesh = ResolveSubmeshIndex(guid, *model, renderer);
        if (mesh >= model->GetMeshes().size())
            return;
        UnsplitCoarseTriangles += model->GetMeshes()[mesh].Indices.size() / 3;
        if (PolicyBlocked || !SupportsFineInstance(*Services, world, entity, renderer))
            return;
        // An ended split restores the owner, so the owner's coarse mesh must draw before a split starts.
        auto& registry = Services->GetMeshGPURegistry();
        const auto* coverage = registry.Find(MeshGPUHandle(renderer.meshGpuHandleId));
        if (!coverage || !registry.IsEntryDrawable(*coverage))
            return;
        const auto& range = manifest.Meshes[mesh];
        if (range.ResidentDepth == 0)
            return;
        const float bias = LodBias(world, entity);
        const uint64 worldId = world.GetWorldId();
        const StreamedEntry whole = WholeMeshEntry(manifest, mesh, model->GetMeshes()[mesh]);
        if (Demand(DemandViews, renderer, transform, whole.Center, whole.Radius, whole.Error, worldId, false, bias) <= 1.0)
            return;
        for (uint32 group = range.FirstGroup; group < range.FirstGroup + range.GroupCount; ++group)
        {
            const auto& record = manifest.Groups[group];
            if (record.Terminal || record.Depth + 1 != range.ResidentDepth)
                continue;
            if (Demand(DemandViews, renderer, transform, record.Center, record.Radius, record.Error, worldId, false, bias) > 1.0)
            {
                splits.push_back({entity, renderer, guid, mesh});
                return;
            }
        }
    }

    void BeginSplits(const std::vector<PendingSplit>& splits, uint64 epoch)
    {
        for (const PendingSplit& split : splits)
        {
            const auto model = std::dynamic_pointer_cast<ModelAsset>(Assets->GetAsset(split.Model));
            if (!model || !model->GetClusterLODManifest())
                continue;
            const auto& manifest = *model->GetClusterLODManifest();
            Splits.Begin(split.Owner, split.Renderer, split.Model, split.Mesh, ResidentCut(manifest, split.Mesh),
                         manifest.Meshes[split.Mesh].UnitCount, epoch);
        }
    }

    // True when the split must end: its owner, model, renderer or support changed.
    bool IsSplitStale(ECS::World& world, const ClusterLODSplits::Instance& instance, const ModelAsset* model) const
    {
        const auto* owner = world.GetComponent<Components::MeshRenderer>(instance.Owner);
        const auto* transform = world.GetComponent<Components::WorldTransform>(instance.Owner);
        return !owner || !transform || !model || !model->GetClusterLODManifest() ||
            owner->modelAssetGuid.ToGuid() != instance.Model ||
            ResolveSubmeshIndex(instance.Model, *model, *owner) != instance.Mesh ||
            !SameRendererState(*owner, instance.Renderer) || !SupportsFineInstance(*Services, world, instance.Owner, *owner) ||
            !ECS::Entity(&world, instance.Owner).IsEnabledInHierarchy() || IsHlodEvicted(world, instance.Owner);
    }

    // Selects the cut of every active split under the triangle budget, prepares what blocked
    // groups need, and swaps parts. Inactive splits prepare their first cut.
    void UpdateSplits(ECS::World& world, uint64 epoch)
    {
        InSplitPass = true;
        ValidateGeometries(epoch);
        auto* scene = Services->GetGPUScene();
        auto& instances = Splits.Instances();
        std::vector<ECS::EntityHandle> ended;
        std::vector<std::shared_ptr<ModelAsset>> models(instances.size());
        std::vector<uint32> active;
        std::vector<size_t> offsets;
        CutGroups.clear();
        for (uint32 index = 0; index < instances.size(); ++index)
        {
            auto& instance = instances[index];
            models[index] = std::dynamic_pointer_cast<ModelAsset>(Assets->GetAsset(instance.Model));
            if (!scene || IsSplitStale(world, instance, models[index].get()))
            {
                ended.push_back(instance.Owner);
                continue;
            }
            if (!instance.Active)
                continue;
            active.push_back(index);
            offsets.push_back(CutGroups.size());
            MeasureGroups(world, instance, *models[index], *world.GetComponent<Components::MeshRenderer>(instance.Owner),
                          *world.GetComponent<Components::WorldTransform>(instance.Owner));
        }
        CutDecisions.assign(CutGroups.size(), ClusterLODCutDecision::Coarse);
        CutInstances.clear();
        for (size_t slot = 0; slot < active.size(); ++slot)
        {
            const auto& instance = instances[active[slot]];
            const auto manifest = models[active[slot]]->GetClusterLODManifest();
            const size_t count = manifest->Meshes[instance.Mesh].GroupCount;
            CutInstances.push_back({manifest.get(), instance.Mesh,
                                    std::span<const ClusterLODCutGroup>(CutGroups.data() + offsets[slot], count),
                                    std::span<ClusterLODCutDecision>(CutDecisions.data() + offsets[slot], count)});
        }
        SelectClusterLODCuts(CutInstances, TriangleBudget, UnsplitCoarseTriangles);
        bool flipped = false;
        uint32 registrations = 0;
        PartChanges = 0;
        for (size_t slot = 0; slot < active.size(); ++slot)
            flipped |= ApplyCut(world, *scene, instances[active[slot]], *models[active[slot]], CutInstances[slot].Groups,
                                CutInstances[slot].Decisions, epoch, registrations);
        for (uint32 index = 0; index < instances.size(); ++index)
        {
            auto& instance = instances[index];
            if (!instance.Active && std::find(ended.begin(), ended.end(), instance.Owner) == ended.end())
                flipped |= ActivateSplit(world, *scene, instance, *models[index], epoch, registrations);
        }
        InSplitPass = false;
        for (const ECS::EntityHandle owner : ended)
            Splits.End(world, scene, owner);
        if (flipped || !ended.empty())
            Services->RequestResidencyExtraction();
    }

    // Ends the splits whose streamed units no view wanted for the grace period.
    void EndIdleSplits(ECS::World& world, uint64 epoch)
    {
        std::vector<ECS::EntityHandle> idle;
        for (const auto& instance : Splits.Instances())
            if (PolicyBlocked || epoch - instance.LastWantedEpoch >= kUnusedFrameGrace)
                idle.push_back(instance.Owner);
        for (const ECS::EntityHandle owner : idle)
            Splits.End(world, Services->GetGPUScene(), owner);
        if (!idle.empty())
            Services->RequestResidencyExtraction();
    }

    // The GPU entry holds the page now: its decoded copy and work charge are free. A lost entry
    // (a device rebuild) reads the page again.
    void ReleaseDecoded(Page& page)
    {
        page.Decoded.reset();
        ChargedBytes -= page.Charge;
        page.Charge = 0;
    }

    void AdmitPages(uint64 epoch)
    {
        auto& registry = Services->GetMeshGPURegistry();
        uint32 admissions = 0;
        for (auto& [key, page] : Pages)
        {
            (void)key;
            if (!page->Wanted || page->Retiring)
                continue;
            if (PolicyBlocked)
            {
                // In mixed DDGI/probe worlds keep fine pages decoded for the GPU pool without
                // registering them into MeshGPURegistry::ClusterFine or mutating ECS handles.
                if (AllowGpuPageStreaming())
                    Request(*page);
                continue;
            }
            if (const auto* entry = registry.Find(page->FineHandle); entry && registry.IsEntryDrawable(*entry))
            {
                ReleaseDecoded(*page);
                continue;
            }
            Request(*page);
            if (!FineDomainSupported)
                continue;
            if (!page->Decoded || admissions >= kMaximumAdmissionsPerFrame || epoch < page->RetryEpoch ||
                epoch < AdmissionRetryEpoch)
                continue;
            ++admissions;
            page->RetryEpoch = epoch + kUnusedFrameGrace;
            // No retained CPU mesh: picking resolves the stable coarse ModelAsset.
            page->FineHandle = registry.RegisterSubmesh(page->Fine, *page->Decoded, false, MeshGPUStorageDomain::ClusterFine);
            if (const auto* entry = registry.Find(page->FineHandle); entry && registry.IsEntryDrawable(*entry))
            {
                if (!AllowGpuPageStreaming())
                    ReleaseDecoded(*page);
            }
            else
            {
                // Fine storage is under pressure: bump shortage so off-frustum pages degrade first
                // and retry shortly instead of stalling every admission for 30 frames.
                MemoryShortage = std::min(32.0f, MemoryShortage * 1.15f);
                AdmissionRetryEpoch = epoch + kAdmissionRetryGrace;
            }
        }
    }

    void PublishMetrics() const
    {
        auto& metrics = Debug::DebugMetrics::Get();
        uint32 resident = 0;
        for (const auto& [key, page] : Pages)
        {
            (void)key;
            const auto* entry = Services->GetMeshGPURegistry().Find(page->FineHandle);
            resident += entry && Services->GetMeshGPURegistry().IsEntryDrawable(*entry) ? 1u : 0u;
        }
        metrics.PushSample("ClusterLOD.DecodedElementBytes",
            static_cast<float>(DecodedAccounting->ElementBytes.load(std::memory_order_relaxed)));
        metrics.PushSample("ClusterLOD.TrackedPages", static_cast<float>(Pages.size()));
        metrics.PushSample("ClusterLOD.SplitInstances", static_cast<float>(Splits.Count()));
        metrics.PushSample("ClusterLOD.PartChanges", static_cast<float>(PartChanges));
        metrics.PushSample("ClusterLOD.ResidentPages", static_cast<float>(resident));
        metrics.PushSample("ClusterLOD.PendingReads", static_cast<float>(PendingReads));
        metrics.PushSample("ClusterLOD.ChargedPageWorkBytes", static_cast<float>(ChargedBytes));
        metrics.PushSample("ClusterLOD.FineOwnedBufferBytes", static_cast<float>(Services->GetMeshGPURegistry()
            .GetStorageDomainCapacityBytes(MeshGPUStorageDomain::ClusterFine)));
    }

    std::shared_ptr<const ClusterLODFeature::GpuSceneSnapshot> BuildGpuSceneSnapshotImpl(
        ECS::World& world, uint64 epoch) const
    {
        if (!Assets)
            return nullptr;
        auto snap = std::make_shared<ClusterLODFeature::GpuSceneSnapshot>();
        snap->WorldId = world.GetWorldId();
        snap->Epoch = epoch;

        struct MeshEntry
        {
            ECS::EntityHandle Entity;
            GUID Guid;
            uint32 MeshIndex = 0u;
            std::shared_ptr<ModelAsset> Model;
            const MeshClusterLODManifest* Manifest = nullptr;
            Components::MeshRenderer Renderer;
            Components::WorldTransform Transform;
        };
        std::vector<MeshEntry> entries;
        uint64 geomKey = 14695981039346656037ull;

        world.Query<ECS::Read<Components::MeshRenderer>, ECS::Read<Components::WorldTransform>>()
            .Each([&](ECS::EntityHandle entity, const Components::MeshRenderer& renderer,
                      const Components::WorldTransform& transform)
            {
                const GUID guid = renderer.modelAssetGuid.ToGuid();
                if (guid == GUID::Null())
                    return;
                const auto model = std::dynamic_pointer_cast<ModelAsset>(Assets->GetAsset(guid));
                if (!model || !model->GetClusterLODManifest())
                    return;
                const auto& manifest = *model->GetClusterLODManifest();
                const uint32 meshIndex = ResolveSubmeshIndex(guid, *model, renderer);
                if (meshIndex >= model->GetMeshes().size() || meshIndex >= manifest.Meshes.size())
                    return;
                entries.push_back({entity, guid, meshIndex, model, &manifest, renderer, transform});
            });

        if (entries.empty())
            return snap;

        FlatMap<MeshGPUKey, uint32, MeshGPUKeyLess> uniqueMeshes;
        std::vector<size_t> entryMeshSlot(entries.size(), 0u);
        std::vector<const MeshEntry*> uniqueEntries;
        for (size_t i = 0u; i < entries.size(); ++i)
        {
            const MeshGPUKey key{entries[i].Guid, entries[i].MeshIndex};
            if (const uint32* found = uniqueMeshes.Find(key))
            {
                entryMeshSlot[i] = *found;
                continue;
            }
            const uint32 slot = static_cast<uint32>(uniqueEntries.size());
            uniqueMeshes.InsertOrAssign(key, slot);
            uniqueEntries.push_back(&entries[i]);
            entryMeshSlot[i] = slot;

            geomKey = MixHash64(geomKey, &key.assetGuid, sizeof(key.assetGuid));
            geomKey = MixHash64(geomKey, &key.submeshIndex, sizeof(key.submeshIndex));
            const auto& range = entries[i].Manifest->Meshes[entries[i].MeshIndex];
            geomKey = MixHash64(geomKey, &entries[i].Manifest->Incarnation, sizeof(entries[i].Manifest->Incarnation));
            for (uint32 local = 0u; local < range.UnitCount; ++local)
            {
                const uint32 absUnit = range.FirstUnit + local;
                if (!entries[i].Manifest->Units[absUnit].IsStreamed())
                    continue;
                const auto pageIt = Pages.find(UnitKey(entries[i].Guid, *entries[i].Model, absUnit));
                const uint8 resident = (pageIt != Pages.end() && pageIt->second && pageIt->second->Decoded) ? 1u : 0u;
                geomKey = MixHash64(geomKey, &resident, sizeof(resident));
            }
        }
        if (geomKey == 0u)
            geomKey = 1u;

        auto computeUnitsSig = [&](const MeshEntry& e)
        {
            uint64 sig = 14695981039346656037ull;
            const auto& range = e.Manifest->Meshes[e.MeshIndex];
            sig = MixHash64(sig, &e.Manifest->Incarnation, sizeof(e.Manifest->Incarnation));
            for (uint32 local = 0u; local < range.UnitCount; ++local)
            {
                const uint32 absUnit = range.FirstUnit + local;
                if (!e.Manifest->Units[absUnit].IsStreamed())
                    continue;
                const auto pageIt = Pages.find(UnitKey(e.Guid, *e.Model, absUnit));
                const uint8 resident = (pageIt != Pages.end() && pageIt->second && pageIt->second->Decoded) ? 1u : 0u;
                sig = MixHash64(sig, &resident, sizeof(resident));
            }
            return sig;
        };

        auto writeHierarchyIntoSlab = [](CachedGpuGeometry& target, const MeshSlab& slab,
                                         const ClusterLODGpuHierarchy& hier, bool emitPatches)
        {
            using Patch = GpuSceneSnapshot::BufferPatch;
            using Kind = GpuSceneSnapshot::PoolBufferKind;

            for (size_t i = 0u; i < hier.Nodes.size(); ++i)
            {
                ClusterLODNodeGPU node = hier.Nodes[i];
                if (node.childAndPage[0] != 0u || (node.childAndPage[1] != 0u &&
                    (node.childAndPage[3] & kClusterLODNodeFlagInstalled) != 0u))
                    node.childAndPage[0] += slab.NodeOffset;
                node.childAndPage[2] += slab.ClusterOffset;
                target.Nodes[slab.NodeOffset + i] = node;
            }
            for (size_t i = 0u; i < hier.Clusters.size(); ++i)
            {
                ClusterLODClusterGPU cg = hier.Clusters[i];
                cg.geomRange[0] += slab.VertexOffset;
                cg.geomRange[2] += slab.IndexOffset;
                target.Clusters[slab.ClusterOffset + i] = cg;
            }
            std::copy(hier.Vertices.begin(), hier.Vertices.end(), target.Vertices.begin() + slab.VertexOffset);
            if (!hier.VertexSkins.empty() && hier.VertexSkins.size() == hier.Vertices.size())
            {
                if (target.VertexSkins.size() < target.Vertices.size())
                    target.VertexSkins.resize(target.Vertices.size());
                std::copy(hier.VertexSkins.begin(), hier.VertexSkins.end(),
                          target.VertexSkins.begin() + slab.VertexOffset);
            }
            if (!hier.MorphHeaders.empty() && hier.MorphHeaders.size() == hier.Vertices.size() &&
                slab.MorphDeltaOffset + hier.MorphDeltas.size() <= target.MorphDeltas.size())
            {
                if (target.MorphHeaders.size() < target.Vertices.size())
                    target.MorphHeaders.resize(target.Vertices.size());
                for (size_t i = 0u; i < hier.MorphHeaders.size(); ++i)
                {
                    ClusterLODMorphHeaderGPU hdr = hier.MorphHeaders[i];
                    hdr.firstDelta += slab.MorphDeltaOffset;
                    target.MorphHeaders[slab.VertexOffset + i] = hdr;
                }
                std::copy(hier.MorphDeltas.begin(), hier.MorphDeltas.end(),
                          target.MorphDeltas.begin() + slab.MorphDeltaOffset);
            }
            std::copy(hier.Indices.begin(), hier.Indices.end(), target.Indices.begin() + slab.IndexOffset);

            const bool hasComp = hier.Compressed.Descriptors.size() == hier.Clusters.size() &&
                !hier.Compressed.WordStream.empty();
            if (hasComp && slab.CompDescOffset + hier.Compressed.Descriptors.size() <= target.Compressed.Descriptors.size() &&
                slab.CompWordsOffset + hier.Compressed.WordStream.size() <= target.Compressed.WordStream.size())
            {
                for (size_t i = 0u; i < hier.Compressed.Descriptors.size(); ++i)
                {
                    CompressedMeshletDescriptor cd = hier.Compressed.Descriptors[i];
                    cd.VertexWordOffset += slab.CompWordsOffset;
                    cd.TriangleWordOffset += slab.CompWordsOffset;
                    target.Compressed.Descriptors[slab.CompDescOffset + i] = cd;
                }
                std::copy(hier.Compressed.WordStream.begin(), hier.Compressed.WordStream.end(),
                          target.Compressed.WordStream.begin() + slab.CompWordsOffset);
            }

            if (emitPatches)
            {
                const auto pushPatch = [&](Kind kind, uint64 elemOffset, uint64 elemCount, uint64 elemSize)
                {
                    if (elemCount == 0u)
                        return;
                    const uint64 byteOff = elemOffset * elemSize;
                    target.DirtyPatches.push_back(Patch{kind, byteOff, byteOff, elemCount * elemSize});
                };
                pushPatch(Kind::Nodes, slab.NodeOffset, hier.Nodes.size(), sizeof(ClusterLODNodeGPU));
                pushPatch(Kind::Clusters, slab.ClusterOffset, hier.Clusters.size(), sizeof(ClusterLODClusterGPU));
                pushPatch(Kind::Vertices, slab.VertexOffset, hier.Vertices.size(), sizeof(ClusterLODVertexGPU));
                pushPatch(Kind::Indices, slab.IndexOffset, hier.Indices.size(), sizeof(uint32));
                if (hasComp)
                {
                    pushPatch(Kind::CompressedDesc, slab.CompDescOffset, hier.Compressed.Descriptors.size(),
                              sizeof(CompressedMeshletDescriptor));
                    pushPatch(Kind::CompressedWords, slab.CompWordsOffset, hier.Compressed.WordStream.size(),
                              sizeof(uint32));
                }
            }
        };

        std::shared_ptr<CachedGpuGeometry> prevGeom;
        std::shared_ptr<CachedGpuGeometry> geom;
        {
            std::lock_guard lock(SnapshotMutex);
            if (const auto* existing = CachedGeometries.Find(world.GetWorldId()); existing && *existing)
            {
                if ((*existing)->ContentKey == geomKey)
                    geom = *existing;
                else
                    prevGeom = *existing;
            }
        }

        if (!geom)
        {
            std::vector<const Mesh*> residentScratch;
            std::vector<const ClusterLODGpuUnitPayload*> prebuiltScratch;
            bool canPatch = prevGeom != nullptr && prevGeom->Slabs.Size() == uniqueEntries.size();
            if (canPatch)
            {
                for (size_t slot = 0u; slot < uniqueEntries.size(); ++slot)
                {
                    const MeshEntry& e = *uniqueEntries[slot];
                    const MeshGPUKey key{e.Guid, e.MeshIndex};
                    const MeshSlab* slab = prevGeom->Slabs.Find(key);
                    if (!slab || slab->Incarnation != e.Manifest->Incarnation)
                    {
                        canPatch = false;
                        break;
                    }
                }
            }

            if (canPatch)
            {
                auto patched = std::make_shared<CachedGpuGeometry>(*prevGeom);
                const uint64 nextRev = prevGeom->PoolRevision + 1u;
                const bool poolHasComp = !patched->Compressed.Descriptors.empty();
                patched->PoolRevision = nextRev;
                patched->ContentKey = geomKey;
                patched->DirtyPatches.clear();
                patched->MeshRootNodes.assign(uniqueEntries.size(), 0u);
                patched->MaxDepth = 0u;
                patched->MaxGroupsPerInstance = 0u;

                for (size_t slot = 0u; slot < uniqueEntries.size(); ++slot)
                {
                    const MeshEntry& e = *uniqueEntries[slot];
                    const MeshGPUKey key{e.Guid, e.MeshIndex};
                    MeshSlab* slab = patched->Slabs.Find(key);
                    const uint64 sig = computeUnitsSig(e);
                    if (sig != slab->UnitsSignature)
                    {
                        const auto& manifest = *e.Manifest;
                        const auto& range = manifest.Meshes[e.MeshIndex];
                        residentScratch.assign(range.UnitCount, nullptr);
                        prebuiltScratch.assign(range.UnitCount, nullptr);
                        for (uint32 local = 0u; local < range.UnitCount; ++local)
                        {
                            const uint32 absUnit = range.FirstUnit + local;
                            if (!manifest.Units[absUnit].IsStreamed())
                                continue;
                            const auto pageIt = Pages.find(UnitKey(e.Guid, *e.Model, absUnit));
                            if (pageIt != Pages.end() && pageIt->second && pageIt->second->Decoded)
                            {
                                residentScratch[local] = pageIt->second->Decoded.get();
                                prebuiltScratch[local] = pageIt->second->PrebuiltGpu.get();
                            }
                        }
                        ClusterLODGpuHierarchy hier{};
                        if (!BuildClusterLODGpuHierarchy(manifest, e.MeshIndex, e.Model->GetMeshes()[e.MeshIndex],
                                                         residentScratch, hier, slab->BasePageOffset, prebuiltScratch))
                        {
                            canPatch = false;
                            break;
                        }
                        const bool hasComp = hier.Compressed.Descriptors.size() == hier.Clusters.size() &&
                            !hier.Compressed.WordStream.empty();
                        if (hasComp != poolHasComp)
                        {
                            canPatch = false;
                            break;
                        }
                        const uint32 needN = static_cast<uint32>(hier.Nodes.size());
                        const uint32 needC = static_cast<uint32>(hier.Clusters.size());
                        const uint32 needV = static_cast<uint32>(hier.Vertices.size());
                        const uint32 needI = static_cast<uint32>(hier.Indices.size());
                        const uint32 needMd = static_cast<uint32>(hier.MorphDeltas.size());
                        const uint32 needCd = hasComp ? static_cast<uint32>(hier.Compressed.Descriptors.size()) : 0u;
                        const uint32 needCw = hasComp ? static_cast<uint32>(hier.Compressed.WordStream.size()) : 0u;

                        const bool fitsInPlace =
                            needN <= slab->NodeCapacity &&
                            needC <= slab->ClusterCapacity &&
                            needV <= slab->VertexCapacity &&
                            needI <= slab->IndexCapacity &&
                            needMd <= slab->MorphDeltaCapacity &&
                            (!hasComp || (needCd <= slab->CompDescCapacity && needCw <= slab->CompWordsCapacity));

                        if (!fitsInPlace)
                        {
                            auto relocate = [](ClusterLODRangeAllocator& alloc, uint32& oldOff, uint32& oldCap,
                                               uint32 needed, auto growVec)
                            {
                                if (needed <= oldCap)
                                    return false;
                                if (oldCap > 0u)
                                    alloc.Free(oldOff, oldCap);
                                const uint32 reqCap = std::max(needed, oldCap * 2u);
                                const bool useBack = reqCap * 4u >= alloc.Capacity();
                                auto range = useBack ? alloc.AllocateFromBack(reqCap) : alloc.Allocate(reqCap);
                                bool grewBuffer = false;
                                if (!range.Valid())
                                {
                                    const uint32 newTotal = std::max(alloc.Capacity() + reqCap,
                                                                     alloc.Capacity() * 2u);
                                    alloc.Grow(newTotal);
                                    growVec(newTotal);
                                    range = useBack ? alloc.AllocateFromBack(reqCap) : alloc.Allocate(reqCap);
                                    grewBuffer = true;
                                }
                                oldOff = range.Offset;
                                oldCap = range.Count;
                                return grewBuffer;
                            };

                            bool poolGrew = false;
                            poolGrew |= relocate(patched->NodeAlloc, slab->NodeOffset, slab->NodeCapacity, needN,
                                                 [&](uint32 cap) { patched->Nodes.resize(cap); });
                            poolGrew |= relocate(patched->ClusterAlloc, slab->ClusterOffset, slab->ClusterCapacity, needC,
                                                 [&](uint32 cap) { patched->Clusters.resize(cap); });
                            poolGrew |= relocate(patched->VertexAlloc, slab->VertexOffset, slab->VertexCapacity, needV,
                                                 [&](uint32 cap)
                                                 {
                                                     patched->Vertices.resize(cap);
                                                     if (!patched->VertexSkins.empty())
                                                         patched->VertexSkins.resize(cap);
                                                     if (!patched->MorphHeaders.empty())
                                                         patched->MorphHeaders.resize(cap);
                                                 });
                            poolGrew |= relocate(patched->IndexAlloc, slab->IndexOffset, slab->IndexCapacity, needI,
                                                 [&](uint32 cap) { patched->Indices.resize(cap); });
                            if (needMd > slab->MorphDeltaCapacity)
                            {
                                poolGrew |= relocate(patched->MorphDeltaAlloc, slab->MorphDeltaOffset,
                                                     slab->MorphDeltaCapacity, needMd,
                                                     [&](uint32 cap) { patched->MorphDeltas.resize(cap); });
                            }
                            if (hasComp)
                            {
                                poolGrew |= relocate(patched->CompDescAlloc, slab->CompDescOffset,
                                                     slab->CompDescCapacity, needCd,
                                                     [&](uint32 cap) { patched->Compressed.Descriptors.resize(cap); });
                                poolGrew |= relocate(patched->CompWordsAlloc, slab->CompWordsOffset,
                                                     slab->CompWordsCapacity, needCw,
                                                     [&](uint32 cap) { patched->Compressed.WordStream.resize(cap); });
                            }
                            if (poolGrew)
                            {
                                canPatch = false;
                                break;
                            }
                        }
                        writeHierarchyIntoSlab(*patched, *slab, hier, false);
                        using Patch = GpuSceneSnapshot::BufferPatch;
                        using Kind = GpuSceneSnapshot::PoolBufferKind;
                        std::vector<Patch> slabPatches;
                        const auto pushPatch = [&](Kind kind, uint64 elemOffset, uint64 elemCount, uint64 elemSize)
                        {
                            if (elemCount == 0u)
                                return;
                            const uint64 byteOff = elemOffset * elemSize;
                            slabPatches.push_back(Patch{kind, byteOff, byteOff, elemCount * elemSize, nextRev});
                        };
                        pushPatch(Kind::Nodes, slab->NodeOffset, hier.Nodes.size(), sizeof(ClusterLODNodeGPU));
                        pushPatch(Kind::Clusters, slab->ClusterOffset, hier.Clusters.size(), sizeof(ClusterLODClusterGPU));
                        pushPatch(Kind::Vertices, slab->VertexOffset, hier.Vertices.size(), sizeof(ClusterLODVertexGPU));
                        pushPatch(Kind::Indices, slab->IndexOffset, hier.Indices.size(), sizeof(uint32));
                        if (!hier.VertexSkins.empty() && hier.VertexSkins.size() == hier.Vertices.size())
                            pushPatch(Kind::VertexSkins, slab->VertexOffset, hier.VertexSkins.size(),
                                      sizeof(ClusterLODVertexSkinGPU));
                        if (!hier.MorphHeaders.empty() && hier.MorphHeaders.size() == hier.Vertices.size())
                            pushPatch(Kind::MorphHeaders, slab->VertexOffset, hier.MorphHeaders.size(),
                                      sizeof(ClusterLODMorphHeaderGPU));
                        if (!hier.MorphDeltas.empty())
                            pushPatch(Kind::MorphDeltas, slab->MorphDeltaOffset, hier.MorphDeltas.size(),
                                      sizeof(ClusterLODMorphDeltaGPU));
                        if (hasComp)
                        {
                            pushPatch(Kind::CompressedDesc, slab->CompDescOffset, hier.Compressed.Descriptors.size(),
                                      sizeof(CompressedMeshletDescriptor));
                            pushPatch(Kind::CompressedWords, slab->CompWordsOffset, hier.Compressed.WordStream.size(),
                                      sizeof(uint32));
                        }
                        patched->SlabPatches.InsertOrAssign(key, std::move(slabPatches));
                        slab->UnitsSignature = sig;
                        slab->NodeCount = static_cast<uint32>(hier.Nodes.size());
                        slab->ClusterCount = static_cast<uint32>(hier.Clusters.size());
                        slab->VertexCount = static_cast<uint32>(hier.Vertices.size());
                        slab->MorphDeltaCount = static_cast<uint32>(hier.MorphDeltas.size());
                        slab->RootNodeIndex = slab->NodeOffset + hier.RootNodeIndex;
                        slab->MaxDepth = hier.MaxDepth;
                        slab->MaxGroupsPerInstance = range.GroupCount;
                    }
                    patched->MeshRootNodes[slot] = slab->RootNodeIndex;
                    patched->MaxDepth = std::max(patched->MaxDepth, slab->MaxDepth);
                    patched->MaxGroupsPerInstance = std::max(patched->MaxGroupsPerInstance, slab->MaxGroupsPerInstance);
                }
                if (canPatch)
                {
                    patched->SlabPatches.ForEach([&](const MeshGPUKey&, const auto& list)
                    {
                        patched->DirtyPatches.insert(patched->DirtyPatches.end(), list.begin(), list.end());
                    });
                    geom = std::move(patched);
                }
            }

            if (!geom)
            {
                geom = std::make_shared<CachedGpuGeometry>();
                geom->ContentKey = geomKey;
                geom->MeshRootNodes.resize(uniqueEntries.size(), 0u);
                {
                    std::lock_guard lock(SnapshotMutex);
                    geom->PoolEpoch = NextPoolEpoch++;
                }

                uint32 totalNodes = 0u, totalClusters = 0u, totalVerts = 0u, totalIndices = 0u;
                uint32 totalMorphDeltas = 0u;
                uint32 totalCompDesc = 0u, totalCompWords = 0u;
                bool anyCompressed = true;
                std::vector<ClusterLODGpuHierarchy> hierarchies(uniqueEntries.size());
                std::vector<MeshSlab> builtSlabs(uniqueEntries.size());

                for (size_t slot = 0u; slot < uniqueEntries.size(); ++slot)
                {
                    const MeshEntry& e = *uniqueEntries[slot];
                    const auto& manifest = *e.Manifest;
                    const auto& range = manifest.Meshes[e.MeshIndex];
                    residentScratch.assign(range.UnitCount, nullptr);
                    prebuiltScratch.assign(range.UnitCount, nullptr);
                    uint32 streamedVerts = 0u, streamedIndices = 0u, streamedMeshlets = 0u;
                    bool hasStreamed = false;
                    for (uint32 local = 0u; local < range.UnitCount; ++local)
                    {
                        const uint32 absUnit = range.FirstUnit + local;
                        const auto& u = manifest.Units[absUnit];
                        if (!u.IsStreamed())
                            continue;
                        hasStreamed = true;
                        streamedVerts += u.VertexCount;
                        streamedIndices += u.IndexCount;
                        streamedMeshlets += std::max<uint32>(u.MeshletCount, 1u);
                        const auto pageIt = Pages.find(UnitKey(e.Guid, *e.Model, absUnit));
                        if (pageIt != Pages.end() && pageIt->second && pageIt->second->Decoded)
                        {
                            residentScratch[local] = pageIt->second->Decoded.get();
                            prebuiltScratch[local] = pageIt->second->PrebuiltGpu.get();
                        }
                    }

                    const uint32 basePageOffset = static_cast<uint32>(geom->PageBindings.size());
                    ClusterLODGpuHierarchy& hier = hierarchies[slot];
                    if (!BuildClusterLODGpuHierarchy(manifest, e.MeshIndex, e.Model->GetMeshes()[e.MeshIndex],
                                                     residentScratch, hier, basePageOffset, prebuiltScratch))
                        continue;

                    const bool hasComp = hier.Compressed.Descriptors.size() == hier.Clusters.size() &&
                        !hier.Compressed.WordStream.empty();
                    anyCompressed = anyCompressed && hasComp;

                    const uint32 n = static_cast<uint32>(hier.Nodes.size());
                    const uint32 c = static_cast<uint32>(hier.Clusters.size());
                    const uint32 v = static_cast<uint32>(hier.Vertices.size());
                    const uint32 idx = static_cast<uint32>(hier.Indices.size());
                    const uint32 md = static_cast<uint32>(hier.MorphDeltas.size());
                    const uint32 cw = hasComp ? static_cast<uint32>(hier.Compressed.WordStream.size()) : 0u;

                    MeshSlab& slab = builtSlabs[slot];
                    slab.Incarnation = manifest.Incarnation;
                    slab.UnitsSignature = computeUnitsSig(e);
                    slab.NodeOffset = totalNodes;
                    slab.NodeCapacity = hasStreamed ? std::max<uint32>(n * 4u, n + range.GroupCount * 4u + 32u) : n;
                    slab.NodeCount = n;
                    slab.ClusterOffset = totalClusters;
                    slab.ClusterCapacity = hasStreamed ? std::max<uint32>(c * 4u, c + streamedMeshlets * 2u + 32u) : c;
                    slab.ClusterCount = c;
                    slab.VertexOffset = totalVerts;
                    slab.VertexCapacity = hasStreamed ? std::max<uint32>(v * 4u, v + streamedVerts * 2u + 128u) : v;
                    slab.VertexCount = v;
                    slab.IndexOffset = totalIndices;
                    slab.IndexCapacity = hasStreamed ? std::max<uint32>(idx * 4u, idx + streamedIndices * 2u + 256u) : idx;
                    slab.MorphDeltaOffset = totalMorphDeltas;
                    const bool hasMorphs = range.MorphTargetCount > 0u;
                    slab.MorphDeltaCapacity = hasMorphs
                        ? (hasStreamed ? std::max<uint32>(md * 4u, md + streamedVerts * range.MorphTargetCount + 64u) : md)
                        : 0u;
                    slab.MorphDeltaCount = md;
                    slab.CompDescOffset = totalCompDesc;
                    slab.CompDescCapacity = hasComp ? slab.ClusterCapacity : 0u;
                    slab.CompWordsOffset = totalCompWords;
                    slab.CompWordsCapacity = (hasComp && hasStreamed)
                        ? std::max<uint32>(cw * 4u, cw + streamedVerts * 6u + streamedIndices * 2u + 256u)
                        : cw;
                    slab.RootNodeIndex = slab.NodeOffset + hier.RootNodeIndex;
                    slab.BasePageOffset = basePageOffset;
                    slab.PageCount = range.UnitCount;
                    slab.MaxDepth = hier.MaxDepth;
                    slab.MaxGroupsPerInstance = range.GroupCount;

                    totalNodes += slab.NodeCapacity;
                    totalClusters += slab.ClusterCapacity;
                    totalVerts += slab.VertexCapacity;
                    totalIndices += slab.IndexCapacity;
                    totalMorphDeltas += slab.MorphDeltaCapacity;
                    totalCompDesc += slab.CompDescCapacity;
                    totalCompWords += slab.CompWordsCapacity;

                    for (uint32 local = 0u; local < range.UnitCount; ++local)
                        geom->PageBindings.push_back({e.Guid, range.FirstUnit + local});
                }

                geom->Nodes.resize(totalNodes);
                geom->Clusters.resize(totalClusters);
                geom->Vertices.resize(totalVerts);
                geom->Indices.resize(totalIndices);
                geom->NodeAlloc.Initialize(totalNodes);
                geom->ClusterAlloc.Initialize(totalClusters);
                geom->VertexAlloc.Initialize(totalVerts);
                geom->IndexAlloc.Initialize(totalIndices);
                if (totalMorphDeltas > 0u)
                {
                    geom->MorphHeaders.resize(totalVerts);
                    geom->MorphDeltas.resize(totalMorphDeltas);
                    geom->MorphDeltaAlloc.Initialize(totalMorphDeltas);
                }
                if (anyCompressed && totalCompDesc > 0u && totalCompWords > 0u)
                {
                    geom->Compressed.Descriptors.resize(totalCompDesc);
                    geom->Compressed.WordStream.resize(totalCompWords);
                    geom->CompDescAlloc.Initialize(totalCompDesc);
                    geom->CompWordsAlloc.Initialize(totalCompWords);
                }

                for (size_t slot = 0u; slot < uniqueEntries.size(); ++slot)
                {
                    if (!hierarchies[slot].Valid())
                        continue;
                    const MeshEntry& e = *uniqueEntries[slot];
                    const MeshGPUKey key{e.Guid, e.MeshIndex};
                    const MeshSlab& slab = builtSlabs[slot];
                    (void)geom->NodeAlloc.Allocate(slab.NodeCapacity);
                    (void)geom->ClusterAlloc.Allocate(slab.ClusterCapacity);
                    (void)geom->VertexAlloc.Allocate(slab.VertexCapacity);
                    (void)geom->IndexAlloc.Allocate(slab.IndexCapacity);
                    if (slab.MorphDeltaCapacity > 0u)
                        (void)geom->MorphDeltaAlloc.Allocate(slab.MorphDeltaCapacity);
                    if (anyCompressed && slab.CompDescCapacity > 0u)
                        (void)geom->CompDescAlloc.Allocate(slab.CompDescCapacity);
                    if (anyCompressed && slab.CompWordsCapacity > 0u)
                        (void)geom->CompWordsAlloc.Allocate(slab.CompWordsCapacity);
                    writeHierarchyIntoSlab(*geom, slab, hierarchies[slot], false);
                    geom->Slabs.InsertOrAssign(key, slab);
                    geom->MeshRootNodes[slot] = slab.RootNodeIndex;
                    geom->MaxDepth = std::max(geom->MaxDepth, slab.MaxDepth);
                    geom->MaxGroupsPerInstance = std::max(geom->MaxGroupsPerInstance, slab.MaxGroupsPerInstance);
                }
            }

            std::lock_guard lock(SnapshotMutex);
            CachedGeometries.InsertOrAssign(world.GetWorldId(), geom);
        }

        snap->PoolEpoch = geom->PoolEpoch;
        snap->PoolRevision = geom->PoolRevision;
        snap->GeometryContentKey = geom->ContentKey;
        snap->MaxDepth = geom->MaxDepth;
        snap->MaxGroupsPerInstance = geom->MaxGroupsPerInstance;
        snap->Nodes = geom->Nodes;
        snap->Clusters = geom->Clusters;
        snap->Vertices = geom->Vertices;
        snap->VertexSkins = geom->VertexSkins;
        snap->MorphHeaders = geom->MorphHeaders;
        snap->MorphDeltas = geom->MorphDeltas;
        snap->Indices = geom->Indices;
        snap->Compressed = geom->Compressed;
        snap->PageBindings = geom->PageBindings;
        snap->DirtyPatches = geom->DirtyPatches;
        snap->PageCount = static_cast<uint32>(snap->PageBindings.size());
        snap->DeformedVertexCount = static_cast<uint32>(geom->Vertices.size());
        snap->DeformedClusterCount = static_cast<uint32>(geom->Clusters.size());
        snap->DeformedNodeCount = static_cast<uint32>(geom->Nodes.size());

        struct MatKey
        {
            std::array<uint8, sizeof(ClusterLODVisMaterialGPU)> Bytes{};
            bool operator==(const MatKey& other) const noexcept { return Bytes == other.Bytes; }
        };
        struct MatKeyLess
        {
            bool operator()(const MatKey& a, const MatKey& b) const noexcept { return a.Bytes < b.Bytes; }
        };
        FlatMap<MatKey, uint32, MatKeyLess> matDedup;
        uint64 matKey = 14695981039346656037ull;

        snap->Instances.reserve(entries.size());
        snap->InstanceWorldPositions.reserve(entries.size());
        snap->InstanceMaterialIndices.reserve(entries.size());

        for (size_t i = 0u; i < entries.size(); ++i)
        {
            const MeshEntry& e = entries[i];
            uint32 rootNode = geom->MeshRootNodes[entryMeshSlot[i]];
            if (geom->Nodes.empty() || rootNode >= geom->Nodes.size())
                continue;

            const Material* mat = Services ? Services->Materials().Registry().Find(e.Renderer.materialAssetGuid.ToGuid()) : nullptr;
            const ImportedMaterialData* imported = nullptr;
            if (!mat && e.MeshIndex < e.Model->GetMeshes().size())
            {
                const uint32 matIdx = e.Model->GetMeshes()[e.MeshIndex].MaterialIndex;
                if (matIdx < e.Model->GetMaterials().size())
                    imported = &e.Model->GetMaterials()[matIdx];
            }
            const ClusterLODVisMaterialGPU gpuMat = BuildVisMaterialGPU(mat, imported);
            MatKey mk{};
            std::memcpy(mk.Bytes.data(), &gpuMat, sizeof(gpuMat));
            uint32 matSlot = 0u;
            if (const uint32* existing = matDedup.Find(mk))
            {
                matSlot = *existing;
            }
            else
            {
                matSlot = static_cast<uint32>(snap->Materials.size());
                snap->Materials.push_back(gpuMat);
                matDedup.InsertOrAssign(mk, matSlot);
                matKey = MixHash64(matKey, mk.Bytes.data(), mk.Bytes.size());
            }

            const auto& meshRange = e.Manifest->Meshes[e.MeshIndex];
            const bool isSkinnedMesh =
                meshRange.Skinned &&
                geom->VertexSkins.size() == geom->Vertices.size() &&
                !geom->VertexSkins.empty();
            const bool isMorphedMesh =
                meshRange.MorphTargetCount > 0u &&
                geom->MorphHeaders.size() == geom->Vertices.size() &&
                !geom->MorphHeaders.empty();
            uint32 instFlags = ((gpuMat.TextureIndices[3] >> 8u) & kClusterLODMatFlagTwoSided) != 0u
                ? kClusterLODInstFlagTwoSided : 0u;
            if (((gpuMat.TextureIndices[3] >> 8u) & kClusterLODMatFlagTranslucent) != 0u)
                instFlags |= kClusterLODInstFlagTranslucent;
            if (const auto* lb = world.GetComponent<Components::LocalBounds>(e.Entity); lb && !lb->CastShadows)
                instFlags |= kClusterLODInstFlagNoShadowCast;

            if (isSkinnedMesh || isMorphedMesh)
            {
                const MeshGPUKey key{e.Guid, e.MeshIndex};
                if (const MeshSlab* slab = geom->Slabs.Find(key);
                    slab && slab->VertexCount > 0u && slab->ClusterCount > 0u && slab->NodeCount > 0u)
                {
                    uint32 atlasBoneOffset = 0u;
                    if (isSkinnedMesh)
                    {
                        if (const auto* skel = world.GetComponent<Components::SkeletonRef>(e.Entity);
                            skel && skel->runtimeId != 0u)
                        {
                            if (const auto* rt = SkeletonStore::Instance().GetRuntime(skel->runtimeId))
                                atlasBoneOffset = rt->AtlasPaletteOffsetBones;
                        }
                    }
                    uint32 morphWeightOffset = static_cast<uint32>(snap->MorphWeights.size());
                    uint32 morphTargetCount = 0u;
                    if (isMorphedMesh)
                    {
                        morphTargetCount = meshRange.MorphTargetCount;
                        const size_t baseW = snap->MorphWeights.size();
                        snap->MorphWeights.resize(baseW + morphTargetCount, 0.0f);
                        const auto& srcMesh = e.Model->GetMeshes()[e.MeshIndex];
                        if (const auto* mw = world.GetComponent<Components::MorphTargetWeights>(e.Entity))
                        {
                            const uint32 copyN = std::min<uint32>(
                                {morphTargetCount, mw->weightCount, Components::MorphTargetWeights::kMaxWeights});
                            for (uint32 wi = 0u; wi < copyN; ++wi)
                                snap->MorphWeights[baseW + wi] = mw->weights[wi];
                        }
                        else if (!srcMesh.MorphTargetDefaultWeights.empty())
                        {
                            const uint32 copyN = std::min<uint32>(
                                morphTargetCount, static_cast<uint32>(srcMesh.MorphTargetDefaultWeights.size()));
                            for (uint32 wi = 0u; wi < copyN; ++wi)
                                snap->MorphWeights[baseW + wi] = srcMesh.MorphTargetDefaultWeights[wi];
                        }
                    }
                    const uint32 dstVertexOffset = snap->DeformedVertexCount;
                    const uint32 dstClusterOffset = snap->DeformedClusterCount;
                    const uint32 dstNodeOffset = snap->DeformedNodeCount;
                    snap->DeformedVertexCount += slab->VertexCount;
                    snap->DeformedClusterCount += slab->ClusterCount;
                    snap->DeformedNodeCount += slab->NodeCount;

                    uint32 deformFlags = 0u;
                    if (isSkinnedMesh) deformFlags |= kClusterLODDeformFlagSkinned;
                    if (isSkinnedMesh && meshRange.HasSkinning1) deformFlags |= kClusterLODDeformFlag8Bone;
                    if (isMorphedMesh) deformFlags |= kClusterLODDeformFlagMorphed;

                    rootNode = dstNodeOffset + (slab->RootNodeIndex - slab->NodeOffset);
                    instFlags |= kClusterLODInstFlagSkinned;
                    ClusterLODSkinDispatchGPU dispatch{};
                    dispatch.srcVertexOffset = slab->VertexOffset;
                    dispatch.dstVertexOffset = dstVertexOffset;
                    dispatch.vertexCount = slab->VertexCount;
                    dispatch.atlasBoneOffset = atlasBoneOffset;
                    dispatch.srcClusterOffset = slab->ClusterOffset;
                    dispatch.dstClusterOffset = dstClusterOffset;
                    dispatch.clusterCount = slab->ClusterCount;
                    dispatch.srcNodeOffset = slab->NodeOffset;
                    dispatch.dstNodeOffset = dstNodeOffset;
                    dispatch.nodeCount = slab->NodeCount;
                    dispatch.morphWeightOffset = morphWeightOffset;
                    dispatch.morphTargetCount = morphTargetCount;
                    dispatch.flags = deformFlags;
                    snap->SkinnedDispatches.push_back(dispatch);
                }
            }

            ClusterLODInstanceGPU inst{};
            const float* b = e.Transform.Basis.Data();
            inst.modelMatrix[0] = b[0];
            inst.modelMatrix[1] = b[1];
            inst.modelMatrix[2] = b[2];
            inst.modelMatrix[3] = 0.0f;
            inst.modelMatrix[4] = b[3];
            inst.modelMatrix[5] = b[4];
            inst.modelMatrix[6] = b[5];
            inst.modelMatrix[7] = 0.0f;
            inst.modelMatrix[8] = b[6];
            inst.modelMatrix[9] = b[7];
            inst.modelMatrix[10] = b[8];
            inst.modelMatrix[11] = 0.0f;
            inst.modelMatrix[12] = static_cast<float>(e.Transform.Position.X);
            inst.modelMatrix[13] = static_cast<float>(e.Transform.Position.Y);
            inst.modelMatrix[14] = static_cast<float>(e.Transform.Position.Z);
            inst.modelMatrix[15] = 1.0f;

            const float scale = static_cast<float>(std::max(ScaleBound(e.Transform), 1.0e-5));
            inst.boundsScaleFlags[0] = scale;
            inst.boundsScaleFlags[1] = static_cast<float>(instFlags);
            std::memcpy(&inst.boundsScaleFlags[2], &rootNode, sizeof(uint32));
            inst.boundsScaleFlags[3] = scale;

            snap->Instances.push_back(inst);
            snap->InstanceWorldPositions.push_back(e.Transform.Position);
            snap->InstanceMaterialIndices.push_back(matSlot);
        }
        snap->MaterialContentKey = (matKey == 0u) ? 1u : matKey;
        return snap;
    }

    void RefreshGpuSnapshot(ECS::World& world, uint64 epoch)
    {
        const bool needed = GpuSoftwareRasterEnabled ||
            Rendering::Passes::GetClusterLodMode() != Rendering::Passes::ClusterLodMode::Off;
        if (!needed || !RuntimeEnabled)
        {
            std::lock_guard lock(SnapshotMutex);
            CachedSnapshots.Erase(world.GetWorldId());
            CachedGeometries.Erase(world.GetWorldId());
            return;
        }
        auto snap = BuildGpuSceneSnapshotImpl(world, epoch);
        std::lock_guard lock(SnapshotMutex);
        CachedSnapshots.InsertOrAssign(world.GetWorldId(), std::move(snap));
    }
};

ClusterLODFeature::ClusterLODFeature() : m_State(std::make_unique<State>()) {}
ClusterLODFeature::~ClusterLODFeature() = default;

bool ClusterLODFeature::Initialize(RenderServices& services, AssetManager& assets)
{
    auto& state = *m_State;
    if (state.Initialized)
        return state.Services == &services && state.Assets == &assets;
    auto* device = services.GetDevice();
    // Scene acceleration structures now include ClusterFine entries (retiring BLASes when pages unload).
    // CPU fine-domain registration needs Vulkan/Metal with buffer device addresses; WebGPU and non-BDA
    // devices still run GPU ClusterLOD with async off-thread unit pre-building and persistent pool patching.
    const GraphicsAPI api = device ? device->GetAPI() : GraphicsAPI::Auto;
    const bool fineSupported = device && (api == GraphicsAPI::Vulkan || api == GraphicsAPI::Metal) &&
        device->GetCapabilities().supportsBufferDeviceAddress;
    const bool gpuSupported = device &&
        (api == GraphicsAPI::Vulkan || api == GraphicsAPI::Metal || api == GraphicsAPI::WebGPU);
    if (!gpuSupported || !services.Spine().TryRequireCurrentWorldEpoch())
    {
        Logger::Log::Warning("Cluster LOD is off: it needs Vulkan, Metal, or WebGPU, "
                             "and it starts only with the first world.");
        return false;
    }
    state.Services = &services;
    state.Assets = &assets;
    state.DeviceGeneration = device->GetDeviceRebuildGeneration();
    state.FineDomainSupported = fineSupported;
    state.GpuClusterLodSupported = gpuSupported;
    state.Initialized = true;
    if (!fineSupported)
    {
        Logger::Log::Info("Cluster LOD running in GPU-pool mode (CPU fine-domain splits off on this device).");
    }
    auto& metrics = Debug::DebugMetrics::Get();
    metrics.RegisterMonitor("ClusterLOD.DecodedElementBytes", Debug::MonitorType::Memory, "bytes");
    metrics.RegisterMonitor("ClusterLOD.TrackedPages", Debug::MonitorType::Quantity, "pages");
    metrics.RegisterMonitor("ClusterLOD.SplitInstances", Debug::MonitorType::Quantity, "instances");
    metrics.RegisterMonitor("ClusterLOD.PartChanges", Debug::MonitorType::Quantity, "parts");
    metrics.RegisterMonitor("ClusterLOD.ResidentPages", Debug::MonitorType::Quantity, "pages");
    metrics.RegisterMonitor("ClusterLOD.PendingReads", Debug::MonitorType::Quantity, "reads");
    metrics.RegisterMonitor("ClusterLOD.ChargedPageWorkBytes", Debug::MonitorType::Memory, "bytes");
    metrics.RegisterMonitor("ClusterLOD.FineOwnedBufferBytes", Debug::MonitorType::Memory, "bytes");
    metrics.RegisterMonitor("ClusterLOD.GpuGeometryUploads", Debug::MonitorType::Quantity, "uploads");
    metrics.RegisterMonitor("ClusterLOD.GpuPagePatches", Debug::MonitorType::Quantity, "patches");
    metrics.RegisterMonitor("ClusterLOD.DirectStreamedPages", Debug::MonitorType::Quantity, "pages");
    metrics.RegisterMonitor("ClusterLOD.DirectGpuIoPages", Debug::MonitorType::Quantity, "pages");
    metrics.RegisterMonitor("ClusterLOD.GpuSwClusters", Debug::MonitorType::Quantity, "clusters");
    metrics.RegisterMonitor("ClusterLOD.GpuHwClusters", Debug::MonitorType::Quantity, "clusters");
    metrics.RegisterMonitor("ClusterLOD.GpuRetryClusters", Debug::MonitorType::Quantity, "clusters");
    metrics.RegisterMonitor("ClusterLOD.GpuDroppedClusters", Debug::MonitorType::Quantity, "clusters");
    metrics.RegisterMonitor("ClusterLOD.GpuSelectedTriangles", Debug::MonitorType::Quantity, "triangles");
    metrics.RegisterMonitor("ClusterLOD.GpuDagDropped", Debug::MonitorType::Quantity, "items");
    metrics.RegisterMonitor("ClusterLOD.GpuHzbCulled", Debug::MonitorType::Quantity, "clusters");
    metrics.RegisterMonitor("ClusterLOD.GpuHzbRecovered", Debug::MonitorType::Quantity, "clusters");
    metrics.RegisterMonitor("ClusterLOD.GpuClipped", Debug::MonitorType::Quantity, "flag");
    return true;
}

void ClusterLODFeature::Prepare(ECS::World& world)
{
    auto& state = *m_State;
    if (!state.Initialized)
        return;
    auto& services = *state.Services;
    const uint64 epoch = services.Spine().WorldFrameEpoch();
    if (state.WorldId != 0)
    {
        auto* ownerWorld = ECS::World::FindLiveWorld(state.WorldId);
        if (!ownerWorld || ownerWorld->GetEntityHandleEpoch() != state.WorldGeneration)
        {
            state.Splits.Clear();
            state.CutOwner.reset();
            state.Block();
            state.WorldGeneration = ownerWorld ? ownerWorld->GetEntityHandleEpoch() : 0;
            if (ownerWorld)
                state.RestoreWorld(*ownerWorld);
            else
                state.WorldId = 0;
        }
    }
    if (!state.RuntimeEnabled)
    {
        state.PreparedEpoch = epoch;
        state.CutOwner.reset();
        if (state.Splits.Count() != 0)
            state.EndAllSplits();
        state.RefreshGpuSnapshot(world, epoch);
        if (state.Pages.empty())
            return;
        state.RestoreWorld(world);
        if (state.WorldId != 0 && state.WorldId != world.GetWorldId())
            if (auto* owner = ECS::World::FindLiveWorld(state.WorldId))
                state.RestoreWorld(*owner);
        state.CollectLeases();
        state.DrainReads();
        for (auto& [key, page] : state.Pages)
        {
            (void)key;
            page->Wanted = false;
        }
        state.RetireUnused(epoch);
        state.PublishMetrics();
        return;
    }
    if (HasUnsupportedConsumers(world))
        state.Block();
    if (state.WorldId != 0 && state.WorldId != world.GetWorldId())
    {
        if (state.HasClusterConsumers(world))
            state.Block();
        if (state.PolicyBlocked)
            state.RestoreWorld(world);
        if (state.PreparedEpoch == epoch)
            return;
        state.CutOwner.reset();
        state.CollectLeases();
        state.DrainReads();
        state.RetireUnused(epoch);
        state.PreparedEpoch = epoch;
        if (!state.PolicyBlocked || !state.HasFineInstanceReferences())
            state.CutOwner = std::make_shared<const uint8>(0);
        state.RefreshGpuSnapshot(world, epoch);
        state.PublishMetrics();
        return;
    }
    if (state.OwnerSelectionEpoch == epoch && state.WorldId != 0)
    {
        if (state.PolicyBlocked)
            state.RestoreWorld(world);
        state.RefreshGpuSnapshot(world, epoch);
        return;
    }
    state.CutOwner.reset();
    state.CollectLeases();
    state.DrainReads();
    for (auto& [key, page] : state.Pages)
    {
        (void)key;
        page->Wanted = false;
    }

    std::vector<PendingSplit> splits;
    state.UnsplitCoarseTriangles = 0;
    const auto nowTime = std::chrono::steady_clock::now();
    float dtSec = 0.0f;
    if (state.HasLastPrepareTime)
        dtSec = std::chrono::duration<float>(nowTime - state.LastPrepareTime).count();
    state.LastPrepareTime = nowTime;
    state.HasLastPrepareTime = true;
    const uint64 fineOwnedBytes =
        services.GetMeshGPURegistry().GetStorageDomainCapacityBytes(MeshGPUStorageDomain::ClusterFine);
    const float fineFill = static_cast<float>(fineOwnedBytes) /
                           static_cast<float>(MeshGPURegistry::kMaximumClusterFineCapacityBytes);
    const float workFill = static_cast<float>(state.ChargedBytes) / static_cast<float>(kMaximumPageWorkBytes);
    state.MemoryShortage = UpdateClusterLODMemoryPressure(state.MemoryShortage, std::max(fineFill, workFill));
    const ClusterLODMemoryPressureSplit pressure = SplitClusterLODMemoryPressure(state.MemoryShortage);
    CollectDemandViews(services, state.DemandViews, state.ViewMotionStates, dtSec,
                       pressure.BesideScale, pressure.PictureScale);
    if (state.FineDomainSupported)
    {
        world.Query<ECS::Read<Components::MeshRenderer>, ECS::Read<Components::WorldTransform>>()
            .Each([&state, &world, &splits](ECS::EntityHandle entity, const Components::MeshRenderer& renderer,
                                            const Components::WorldTransform& transform)
            {
                state.ConsiderInstance(world, entity, renderer, transform, splits);
            });
        // A new split prepares its first cut in the frame it starts.
        state.BeginSplits(splits, epoch);
        state.UpdateSplits(world, epoch);
    }
    // Apply GPU page request priorities read back from the previous frame.
    {
        std::vector<GpuSceneSnapshot::PageBinding> bindings;
        std::vector<uint32> priorities;
        {
            std::lock_guard lock(state.SnapshotMutex);
            if (const auto* req = state.LastGpuPageRequests.Find(world.GetWorldId()))
                priorities = *req;
            if (const auto* snap = state.CachedSnapshots.Find(world.GetWorldId()); snap && *snap)
                bindings = (*snap)->PageBindings;
        }
        const size_t n = std::min(bindings.size(), priorities.size());
        for (size_t i = 0u; i < n; ++i)
        {
            if (priorities[i] == 0u)
                continue;
            const auto model = std::dynamic_pointer_cast<ModelAsset>(state.Assets->GetAsset(bindings[i].Model));
            if (!model || !model->GetClusterLODManifest())
                continue;
            const auto& manifest = *model->GetClusterLODManifest();
            if (bindings[i].Unit >= manifest.Units.size() || !manifest.Units[bindings[i].Unit].IsStreamed())
                continue;
            if (auto page = state.TrackPage(bindings[i].Model, *model, bindings[i].Unit); page && !page->Retiring)
            {
                page->Wanted = true;
                page->LastWantedEpoch = epoch;
            }
        }
    }
    state.AdmitPages(epoch);
    state.EndIdleSplits(world, epoch);
    state.UnbindStrayFineRenderers(world, epoch);
    if (state.PolicyBlocked)
        state.RestoreWorld(world);
    state.RetireUnused(epoch);
    state.PreparedEpoch = epoch;
    state.OwnerSelectionEpoch = epoch;
    if (!state.PolicyBlocked || !state.HasFineInstanceReferences())
        state.CutOwner = std::make_shared<const uint8>(0);
    state.RefreshGpuSnapshot(world, epoch);
    state.PublishMetrics();
}

bool ClusterLODFeature::BindWorldGeometry(RenderGraph::RGFrame& frame, RenderServices& services,
                                         std::weak_ptr<const void> owner)
{
    auto& state = *m_State;
    if (!state.Initialized)
        return true;
    if (state.Services != &services || state.PreparedEpoch != services.Spine().WorldFrameEpoch())
        return false;
    if (!state.RuntimeEnabled)
        return state.Pages.empty() || !state.HasFineInstanceReferences();
    if (state.PolicyBlocked)
    {
        if (state.HasFineInstanceReferences())
        {
            state.CutOwner.reset();
            return false;
        }
        if (!state.CutOwner)
            state.CutOwner = std::make_shared<const uint8>(0);
    }
    if (!state.CutOwner)
        return false;
    if (!frame.RequireExecutionLifetime(state.CutOwner))
        return false;
    const auto existing = state.Leases.find(&frame);
    if (existing != state.Leases.end())
    {
        if (auto lease = existing->second.lock(); lease && !lease->Released.load(std::memory_order_acquire) &&
            lease->FrameIndex == frame.FrameIndex() && !lease->WorldOwner.owner_before(owner) &&
            !owner.owner_before(lease->WorldOwner))
            return true;
    }
    auto lease = std::make_shared<State::Lease>();
    lease->WorldOwner = owner;
    lease->CutOwner = state.CutOwner;
    lease->FrameIndex = frame.FrameIndex();
    lease->Pages.reserve(state.Pages.size());
    for (const auto& [key, page] : state.Pages)
    {
        (void)key;
        if (!page->FineHandle.IsValid() || page->Retiring)
            continue;
        page->Reservations.fetch_add(1, std::memory_order_acq_rel);
        lease->Pages.push_back(page);
    }
    state.Leases[&frame] = lease;
    frame.OnSubmissionAttempt([lease]() noexcept { lease->MarkReaders(); });
    return true;
}

ClusterLODFeature::Activity ClusterLODFeature::ReadActivity(uint64 world) const
{
    const State& state = *m_State;
    if (!state.Initialized || state.PolicyBlocked)
        return {};
    return {true, state.RuntimeEnabled,
            state.RuntimeEnabled && state.WorldId == world ? static_cast<uint64>(state.Splits.Count()) : 0};
}

void ClusterLODFeature::SetRuntimeEnabled(bool enabled)
{
    m_State->RuntimeEnabled = enabled;
}

void ClusterLODFeature::SetGpuSoftwareRasterEnabled(bool enabled)
{
    m_State->GpuSoftwareRasterEnabled = enabled;
}

bool ClusterLODFeature::IsGpuSoftwareRasterEnabled() const
{
    return m_State->GpuSoftwareRasterEnabled;
}

std::shared_ptr<const ClusterLODFeature::GpuSceneSnapshot> ClusterLODFeature::BuildGpuSceneSnapshot(
    ECS::World& world) const
{
    const uint64 epoch = m_State->Services ? m_State->Services->Spine().WorldFrameEpoch() : 0u;
    return m_State->BuildGpuSceneSnapshotImpl(world, epoch);
}

std::shared_ptr<const ClusterLODFeature::GpuSceneSnapshot> ClusterLODFeature::GetCachedGpuSceneSnapshot(
    uint64 worldId) const
{
    std::lock_guard lock(m_State->SnapshotMutex);
    const auto* found = m_State->CachedSnapshots.Find(worldId);
    return found ? *found : nullptr;
}

void ClusterLODFeature::ApplyGpuPageRequests(uint64 worldId, std::span<const uint32> pagePriorities)
{
    std::lock_guard lock(m_State->SnapshotMutex);
    m_State->LastGpuPageRequests.GetOrInsert(worldId).assign(pagePriorities.begin(), pagePriorities.end());
}

std::vector<uint32> ClusterLODFeature::GetRecordedGpuPageRequests(uint64 worldId) const
{
    std::lock_guard lock(m_State->SnapshotMutex);
    const auto* found = m_State->LastGpuPageRequests.Find(worldId);
    return found ? *found : std::vector<uint32>{};
}

void ClusterLODFeature::DeclareGpuPageRequestReadback(IDevice& device,
                                                      RenderGraph::RGFrame& frame,
                                                      uint64 worldId,
                                                      RenderGraph::RGBuffer pageReqBuf,
                                                      uint32 pageCount)
{
    if (!pageReqBuf.IsValid() || pageCount == 0u)
        return;
    auto& state = *m_State;
    if (state.ReadbackDevice != &device)
    {
        state.ReadbackRing.Destroy(state.ReadbackDevice);
        state.ReadbackSlotCapacity = 0u;
        state.TelemetryReadbackRing.Destroy(state.ReadbackDevice);
        state.ReadbackDevice = &device;
    }
    const uint32 clampedCount = std::min(pageCount, kMaxDynamicGpuPageReadbackSlots);
    if (!state.ReadbackRing.IsInitialized() || clampedCount > state.ReadbackSlotCapacity)
    {
        uint32 targetCap = std::max(kInitialGpuPageReadbackSlots, state.ReadbackSlotCapacity);
        while (targetCap < clampedCount && targetCap < kMaxDynamicGpuPageReadbackSlots)
            targetCap = std::min(targetCap * 2u, kMaxDynamicGpuPageReadbackSlots);
        state.ReadbackRing.Destroy(&device);
        state.ReadbackSlotCapacity = 0u;
        BufferDesc rd{};
        rd.size = static_cast<uint64>(targetCap) * sizeof(uint32);
        rd.usage = static_cast<uint32>(BufferUsage::TransferDst);
        rd.memoryUsage = BufferMemoryUsage::Readback;
        rd.flags = BufferCreateFlags::PersistentlyMapped;
        rd.debugName = "ClusterLOD.PageReqReadback";
        if (!state.ReadbackRing.Init(&device, rd,
                                     std::max(1u, device.GetFramesInFlight()) +
                                         RenderGraph::RGReadbackRing<State::PageRequestReadbackTag>::kSlotsPastFramesInFlight))
            return;
        state.ReadbackSlotCapacity = targetCap;
    }
    const BufferHandle slot = state.ReadbackRing.BeginWrite(frame, State::PageRequestReadbackTag{worldId, clampedCount});
    if (!slot.IsValid())
        return;
    const uint64 copyBytes = static_cast<uint64>(clampedCount) * sizeof(uint32);
    frame.AddPass(
        "CLOD.PageReqReadback", PassPhase::kDefault,
        [pageReqBuf](RenderGraph::RGPassBuilder& p)
        {
            p.Read(pageReqBuf, RenderGraph::RGBufferRead::CopySrc);
            p.PreventCulling();
        },
        [pageReqBuf, slot, copyBytes](RenderGraph::RGContext& ctx)
        {
            if (!ctx.Cmd)
                return;
            ctx.Cmd->CopyBuffer(ctx.GetBuffer(pageReqBuf), slot, copyBytes, 0u, 0u);
        });
}

void ClusterLODFeature::PollGpuPageRequestReadbacks()
{
    auto& state = *m_State;
    if (!state.ReadbackDevice || !state.ReadbackRing.IsInitialized())
        return;
    State::PageRequestReadbackTag tag{};
    const void* mapped = state.ReadbackRing.MapNewestReady(state.ReadbackDevice, &tag);
    if (!mapped)
        return;
    const auto* words = static_cast<const uint32*>(mapped);
    if (tag.PageCount > 0u)
    {
        std::lock_guard lock(state.SnapshotMutex);
        state.LastGpuPageRequests.GetOrInsert(tag.WorldId).assign(words, words + tag.PageCount);
    }
    state.ReadbackRing.Unmap(state.ReadbackDevice);
}

void ClusterLODFeature::DeclareGpuTelemetryReadback(IDevice& device,
                                                    RenderGraph::RGFrame& frame,
                                                    uint64 worldId,
                                                    RenderGraph::RGBuffer cullStateBuf,
                                                    RenderGraph::RGBuffer dagStateBuf,
                                                    RenderGraph::RGBuffer occlusionStatsBuf)
{
    const uint32 validMask =
        (cullStateBuf.IsValid() ? kTelemetryFlagCull : 0u) |
        (dagStateBuf.IsValid() ? kTelemetryFlagDag : 0u) |
        (occlusionStatsBuf.IsValid() ? kTelemetryFlagOcclusion : 0u);
    if (validMask == 0u)
        return;
    auto& state = *m_State;
    if (state.ReadbackDevice != &device)
    {
        state.ReadbackRing.Destroy(state.ReadbackDevice);
        state.ReadbackSlotCapacity = 0u;
        state.TelemetryReadbackRing.Destroy(state.ReadbackDevice);
        state.ReadbackDevice = &device;
    }
    if (!state.TelemetryReadbackRing.IsInitialized())
    {
        BufferDesc rd{};
        rd.size = kTelemetryReadbackBytes;
        rd.usage = static_cast<uint32>(BufferUsage::TransferDst);
        rd.memoryUsage = BufferMemoryUsage::Readback;
        rd.flags = BufferCreateFlags::PersistentlyMapped;
        rd.debugName = "ClusterLOD.TelemetryReadback";
        if (!state.TelemetryReadbackRing.Init(
                &device, rd,
                std::max(1u, device.GetFramesInFlight()) +
                    RenderGraph::RGReadbackRing<State::TelemetryReadbackTag>::kSlotsPastFramesInFlight))
            return;
    }
    const BufferHandle slot =
        state.TelemetryReadbackRing.BeginWrite(frame, State::TelemetryReadbackTag{worldId, validMask});
    if (!slot.IsValid())
        return;
    frame.AddPass(
        "CLOD.TelemetryReadback", PassPhase::kDefault,
        [cullStateBuf, dagStateBuf, occlusionStatsBuf](RenderGraph::RGPassBuilder& p)
        {
            if (cullStateBuf.IsValid())
                p.Read(cullStateBuf, RenderGraph::RGBufferRead::CopySrc);
            if (dagStateBuf.IsValid())
                p.Read(dagStateBuf, RenderGraph::RGBufferRead::CopySrc);
            if (occlusionStatsBuf.IsValid())
                p.Read(occlusionStatsBuf, RenderGraph::RGBufferRead::CopySrc);
            p.PreventCulling();
        },
        [cullStateBuf, dagStateBuf, occlusionStatsBuf, slot](RenderGraph::RGContext& ctx)
        {
            if (!ctx.Cmd)
                return;
            constexpr uint64 kCullOff = 0u;
            constexpr uint64 kDagOff = sizeof(ClusterLODCullStateGPU);
            constexpr uint64 kOccOff = sizeof(ClusterLODCullStateGPU) + sizeof(ClusterLODDagStateGPU);
            if (cullStateBuf.IsValid())
                ctx.Cmd->CopyBuffer(ctx.GetBuffer(cullStateBuf), slot, sizeof(ClusterLODCullStateGPU), 0u, kCullOff);
            if (dagStateBuf.IsValid())
                ctx.Cmd->CopyBuffer(ctx.GetBuffer(dagStateBuf), slot, sizeof(ClusterLODDagStateGPU), 0u, kDagOff);
            if (occlusionStatsBuf.IsValid())
                ctx.Cmd->CopyBuffer(ctx.GetBuffer(occlusionStatsBuf), slot, sizeof(ClusterLODOcclusionStatsGPU), 0u,
                                    kOccOff);
        });
}

void ClusterLODFeature::PollGpuTelemetryReadbacks()
{
    auto& state = *m_State;
    if (!state.ReadbackDevice || !state.TelemetryReadbackRing.IsInitialized())
        return;
    State::TelemetryReadbackTag tag{};
    const void* mapped = state.TelemetryReadbackRing.MapNewestReady(state.ReadbackDevice, &tag);
    if (!mapped)
        return;
    const auto* bytes = static_cast<const uint8*>(mapped);
    GpuTelemetry telemetry{};
    if ((tag.ValidMask & kTelemetryFlagCull) != 0u)
    {
        ClusterLODCullStateGPU cull{};
        std::memcpy(&cull, bytes, sizeof(cull));
        telemetry.SwClusters = cull.swCount;
        telemetry.HwClusters = cull.hwCount;
        telemetry.RetryClusters = cull.retryCount;
        telemetry.DroppedClusters = cull.droppedCount;
        telemetry.SelectedTriangles = cull.selectedTriangles;
        telemetry.GpuCandidates = cull.gpuCandidateCount;
        telemetry.VisibleCapacity = cull.visibleCapacity;
    }
    if ((tag.ValidMask & kTelemetryFlagDag) != 0u)
    {
        ClusterLODDagStateGPU dag{};
        std::memcpy(&dag, bytes + sizeof(ClusterLODCullStateGPU), sizeof(dag));
        telemetry.DagDropped = dag.droppedCount;
    }
    if ((tag.ValidMask & kTelemetryFlagOcclusion) != 0u)
    {
        ClusterLODOcclusionStatsGPU occ{};
        std::memcpy(&occ, bytes + sizeof(ClusterLODCullStateGPU) + sizeof(ClusterLODDagStateGPU), sizeof(occ));
        telemetry.HzbTested = occ.Tested;
        telemetry.HzbCulled = occ.Culled;
        telemetry.HzbRecovered = occ.Recovered;
    }
    telemetry.Clipped = telemetry.DroppedClusters > 0u || telemetry.DagDropped > 0u;
    state.TelemetryReadbackRing.Unmap(state.ReadbackDevice);

    {
        std::lock_guard lock(state.SnapshotMutex);
        state.LastGpuTelemetry.InsertOrAssign(tag.WorldId, telemetry);
    }

    auto& metrics = Debug::DebugMetrics::Get();
    metrics.PushSample("ClusterLOD.GpuSwClusters", static_cast<float>(telemetry.SwClusters));
    metrics.PushSample("ClusterLOD.GpuHwClusters", static_cast<float>(telemetry.HwClusters));
    metrics.PushSample("ClusterLOD.GpuRetryClusters", static_cast<float>(telemetry.RetryClusters));
    metrics.PushSample("ClusterLOD.GpuDroppedClusters", static_cast<float>(telemetry.DroppedClusters));
    metrics.PushSample("ClusterLOD.GpuSelectedTriangles", static_cast<float>(telemetry.SelectedTriangles));
    metrics.PushSample("ClusterLOD.GpuDagDropped", static_cast<float>(telemetry.DagDropped));
    metrics.PushSample("ClusterLOD.GpuHzbCulled", static_cast<float>(telemetry.HzbCulled));
    metrics.PushSample("ClusterLOD.GpuHzbRecovered", static_cast<float>(telemetry.HzbRecovered));
    metrics.PushSample("ClusterLOD.GpuClipped", telemetry.Clipped ? 1.0f : 0.0f);
}

ClusterLODFeature::GpuTelemetry ClusterLODFeature::GetLastGpuTelemetry(uint64 worldId) const
{
    std::lock_guard lock(m_State->SnapshotMutex);
    if (const auto* found = m_State->LastGpuTelemetry.Find(worldId))
        return *found;
    return GpuTelemetry{};
}

void ClusterLODFeature::RecordGpuGeometryUpload() const
{
    const uint64 count = m_State->GeometryUploadCount.fetch_add(1u, std::memory_order_relaxed) + 1u;
    Debug::DebugMetrics::Get().PushSample("ClusterLOD.GpuGeometryUploads", static_cast<float>(count));
}

uint64 ClusterLODFeature::GetGpuGeometryUploadCount() const
{
    return m_State->GeometryUploadCount.load(std::memory_order_relaxed);
}

void ClusterLODFeature::RecordGpuPagePatch() const
{
    const uint64 count = m_State->PagePatchCount.fetch_add(1u, std::memory_order_relaxed) + 1u;
    Debug::DebugMetrics::Get().PushSample("ClusterLOD.GpuPagePatches", static_cast<float>(count));
}

uint64 ClusterLODFeature::GetGpuPagePatchCount() const
{
    return m_State->PagePatchCount.load(std::memory_order_relaxed);
}

uint64 ClusterLODFeature::GetDirectStreamedPageCount() const
{
    return m_State->DirectStreamedPageCount.load(std::memory_order_relaxed);
}

uint64 ClusterLODFeature::GetDirectGpuIoPageCount() const
{
    return m_State->DirectGpuIoPageCount->load(std::memory_order_relaxed);
}

bool ClusterLODFeature::IsFineDomainSupported() const
{
    return m_State->FineDomainSupported;
}

bool ClusterLODFeature::IsGpuClusterLodSupported() const
{
    return m_State->GpuClusterLodSupported;
}

void ClusterLODFeature::OnFrameSubmittedRG(RenderGraph::RGFrame& frame,
                                           const IDevice::GpuSyncToken& token)
{
    m_State->ReadbackRing.OnFrameSubmitted(frame, token);
    m_State->TelemetryReadbackRing.OnFrameSubmitted(frame, token);
}

void ClusterLODFeature::OnFrameStreamRetiredRG(RenderGraph::RGFrame& frame)
{
    m_State->ReadbackRing.OnFrameStreamRetired(frame);
    m_State->TelemetryReadbackRing.OnFrameStreamRetired(frame);
}

void ClusterLODFeature::SetTriangleBudget(uint64 triangles)
{
    m_State->TriangleBudget = triangles;
}

void ClusterLODFeature::OnDeviceRebuilt(Rendering::IDevice* device)
{
    auto& state = *m_State;
    state.ReadbackRing.Destroy(state.ReadbackDevice);
    state.ReadbackSlotCapacity = 0u;
    state.TelemetryReadbackRing.Destroy(state.ReadbackDevice);
    state.ReadbackDevice = device;
    state.CutOwner.reset();
    state.PreparedEpoch = 0;
    state.OwnerSelectionEpoch = 0;
    state.CollectLeases();
    if (!state.Initialized || !device)
        return;
    // The callback follows teardown and registry reprovision. Old GPU bindings are gone.
    state.DeviceGeneration = device->GetDeviceRebuildGeneration();
    for (auto& [key, page] : state.Pages)
    {
        (void)key;
        page->MayHaveGpuReaders.store(false, std::memory_order_release);
        page->RetryEpoch = 0;
        page->RetirementTokens = {};
    }
}
} // namespace GameEngine::Engine::Renderer
