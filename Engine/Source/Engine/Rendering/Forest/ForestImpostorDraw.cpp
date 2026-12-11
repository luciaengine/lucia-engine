#include "ForestImpostorDraw.h"

#include "ForestPlacementGpuData.h"
#include "Engine/Rendering/DepthDrawRecorder.h"
#include "Engine/Rendering/Forest/ForestSplatCells.h"
#include "Engine/Rendering/Impostors/ImpostorStage.h"
#include "Engine/Rendering/Material.h"
#include "Engine/Rendering/RenderOrigin.h"
#include "Engine/Rendering/RenderServices.h"
#include "Engine/Rendering/TextureService.h"
#include "Rendering/Core/HashUtils.h"

#include <array>
#include <cstring>
#include <optional>
#include <span>
#include <string_view>

namespace GameEngine::Engine::Renderer
{
namespace
{

struct alignas(16) ForestCardParameters
{
    Mathematics::Vector4 Atlas;
    Mathematics::Vector4 Wind;
    std::array<uint32, 4> Material;
    Mathematics::Vector4 Viewer;
    Mathematics::Vector4 DistanceGrowth; // x = start in meters from GrowthEye; y = maximum fractional enlargement
    Mathematics::Vector4 GrowthEye;      // The camera eye relative to the render origin, in every pass.
};
static_assert(sizeof(ForestCardParameters) == 96);

// The buffers that a card draw binds and the graph buffers that its pass reads.
struct ForestCardBindings
{
    std::span<const DrawBindings::BufferEntry> Buffers;
    Rendering::RenderGraph::RGBuffer Parameters;
    Rendering::BufferHandle Args;
    uint64_t ParamsHash = 0;
};

void BindForestCard(DrawCommand& command, Rendering::BufferHandle indices, Rendering::BufferHandle args,
                    std::span<const DrawBindings::BufferEntry> buffers)
{
    command.VertexFlags = Rendering::VertexAttributeFlags::None;
    command.Geometry = {};
    command.Geometry.AltGeom = {{}, indices, Rendering::IndexType::Uint16};
    command.UseIndirect = true;
    command.FixedIndirectCount = true;
    command.IndirectCommandBuffer = args;
    command.IndirectMaxDrawCount = 1;
    command.IndirectStride = sizeof(ForestPlacementIndirectDraw);
    command.Bindings.Buffers = buffers;
    static const auto producer = Rendering::DrawProducerRegistry::Register("ForestImpostor");
    command.Producer = producer;
}

// True when the material is a packed forest material of this vertex modifier with a GPU scene slot.
bool IsForestDrawMaterial(const Material* material, std::string_view vertexModifier)
{
    return material && material->GetCompileSpec().customVertexShader &&
           material->GetCompileSpec().vertexModifierPath == vertexModifier &&
           material->GetGpuSceneMaterialIndex() != 0xFFFFFFFFu;
}

// Uploads the forestCard block of the draw's vertex modifier and binds it with the placement buffers.
std::optional<ForestCardBindings> PrepareForestBindings(Rendering::RenderGraph::RGFrame& frame,
    const ForestPlacementCull::DrawBuffers& buffers, std::span<const std::byte> params,
    const DrawBindings::BufferEntry* extra = nullptr)
{
    const auto paramUpload = frame.AllocUpload(params.size());
    if (!paramUpload.Valid())
        return std::nullopt;
    std::memcpy(paramUpload.Ptr, params.data(), params.size());
    const auto parameterBuffer = frame.ImportExternalBuffer("Forest.CardParameters", paramUpload.Buffer);
    auto& bindings = *frame.AllocatePassData<std::array<DrawBindings::BufferEntry, 6>>();
    bindings = {{
        {HashStringId("ForestPlacementSlots"), frame.PhysicalBuffer(buffers.Slots), 0, buffers.SlotBytes},
        {HashStringId("ForestPlacementPages"), frame.PhysicalBuffer(buffers.Pages), buffers.PagesOffset, buffers.PagesBytes},
        {HashStringId("ForestVisiblePlacements"), frame.PhysicalBuffer(buffers.Visible), 0, buffers.VisibleBytes},
        {HashStringId("forestView"), frame.PhysicalBuffer(buffers.View), buffers.ViewOffset, sizeof(ForestPlacementGpuView)},
        {HashStringId("forestCard"), paramUpload.Buffer, paramUpload.Offset, params.size()},
    }};
    if (extra)
        bindings[5] = *extra;
    return ForestCardBindings{std::span(bindings).first(extra ? 6u : 5u), parameterBuffer, frame.PhysicalBuffer(buffers.Args),
                              Hashing::Fnv1a64(params.data(), params.size())};
}

// The camera of the view, when it has an eye in an active render origin.
const Rendering::CameraData* FindCardCamera(RenderServices& services, Rendering::ViewId viewId)
{
    const auto* view = services.Views().FindViewDesc(viewId);
    const auto* camera = view ? services.Views().FindCameraData(view->cameraId) : nullptr;
    return camera && camera->renderOriginSector[3] != 0 ? camera : nullptr;
}

std::optional<ForestCardBindings> PrepareForestCard(Rendering::RenderGraph::RGFrame& frame,
    const ForestPlacementCull::DrawBuffers& buffers, const Material& material, const ImpostorFoliageSway& sway,
    const Mathematics::Vector4& viewer, bool singleQuad, const Rendering::CameraData& camera,
    const Mathematics::Vector2& distanceGrowth)
{
    ForestCardParameters params{};
    if (!material.GetVector(HashStringId("impostorAtlas"), params.Atlas.v, 4u) || params.Atlas.x < 1.0f)
        return std::nullopt;
    params.Wind = {sway.BaseY, sway.Height, sway.MaxDisplacement, 0};
    params.Material[0] = material.GetGpuSceneMaterialIndex();
    params.Material[1] = material.GetBindlessTextureIndices()[static_cast<uint32>(TextureSlot::kEmissive)];
    params.Material[2] = static_cast<uint32>(material.GetFloat(HashStringId("impostorSilhouetteFrameSize")));
    params.Viewer = viewer;
    params.DistanceGrowth = {distanceGrowth.x, distanceGrowth.y, 0, 0};
    params.GrowthEye = distanceGrowth.y != 0.0f ? ForestCardEyeViewer(camera) : Mathematics::Vector4{};
    params.Material[3] = singleQuad ? 1u : 0u;

    const DrawBindings::BufferEntry fadeBinding{
        HashStringId("ForestCardFades"), frame.PhysicalBuffer(buffers.CardFades),
        buffers.CardFadesOffset, buffers.CardFadesBytes};
    return PrepareForestBindings(frame, buffers, std::as_bytes(std::span(&params, 1)), &fadeBinding);
}

bool EmitForestPlacementDraw(const ForwardEmitContext& context, const ForestPlacementCull::DrawBuffers& buffers,
    Rendering::BufferHandle indices, const ForestCardBindings& card, const DrawBindings::BufferEntry* extra,
    DrawCommand color)
{
    using namespace Rendering::RenderGraph;
    auto& frame = *context.Frame;
    auto& services = *context.Services;
    const bool usePrepass = color.Material != nullptr &&
        IsForestContributorPrepassReady(services, context, *color.Material, color.PassKeywords,
                                        Rendering::VertexAttributeFlags::None,
                                        Rendering::VertexAttributeFlags::None,
                                        Rendering::PrimitiveTopology::TriangleList);
    const auto readers = usePrepass ? ForwardBufferReaders::WorldPassAndLatePrepass
                                    : ForwardBufferReaders::WorldPass;
    services.EmitForwardSampledBufferRead(frame, context.ViewId, buffers.Slots, RGBufferRead::Storage, readers);
    services.EmitForwardSampledBufferRead(frame, context.ViewId, buffers.Pages, RGBufferRead::Storage, readers);
    services.EmitForwardSampledBufferRead(frame, context.ViewId, buffers.Visible, RGBufferRead::Storage, readers);
    services.EmitForwardSampledBufferRead(frame, context.ViewId, buffers.View, RGBufferRead::Uniform, readers);
    services.EmitForwardSampledBufferRead(frame, context.ViewId, card.Parameters, RGBufferRead::Uniform, readers);
    services.EmitForwardSampledBufferRead(frame, context.ViewId, buffers.Args, RGBufferRead::Indirect, readers);
    if (buffers.CardFades.IsValid())
        services.EmitForwardSampledBufferRead(frame, context.ViewId, buffers.CardFades, RGBufferRead::Storage, readers);
    if (extra)
    {
        const auto imported = frame.ImportExternalBuffer("Forest.SplatCells", extra->Buffer, extra->Range);
        services.EmitForwardSampledBufferRead(frame, context.ViewId, imported, RGBufferRead::Storage, readers);
    }
    BindForestCard(color, indices, card.Args, card.Buffers);
    if (usePrepass)
        services.EmitForwardCommand(context.ViewId, color, ForwardDrawDepth::PrepassNonOccluding, &color);
    else
        services.EmitForwardCommand(context.ViewId, color, ForwardDrawDepth::ColourPass);
    return true;
}

} // namespace

bool IsForestContributorPrepassReady(
    RenderServices& services, const ForwardEmitContext& context, const Material& material,
    Rendering::MaterialKeyword passKeywords, Rendering::VertexAttributeFlags depthVertexFlags,
    Rendering::VertexAttributeFlags colorPassVertexFlags, Rendering::PrimitiveTopology topology)
{
    if (context.Purpose != ForwardEmitPurpose::World || !context.Frame ||
        !services.HasDepthPrepassForView(*context.Frame, context.ViewId))
        return false;
    const auto prepassFormat = services.Views().GetViewPrepassFormatKey(context.ViewId);
    if (prepassFormat.DepthFormat == Rendering::TextureFormat{})
        return false;
    const auto materialKeywords = material.GetVariantKey().materialKeywords;
    if (FilterDepthPassMaterial(DepthPassType::Prepass, material.GetAlphaMode(),
                                Rendering::HasKeyword(materialKeywords, Rendering::MaterialKeyword::Transmission)) !=
        DepthPassMaterialFilter::Draws)
        return false;
    const ContributorDepthHead head = ChooseContributorDepthHead(
        material, DepthPassType::Prepass, passKeywords, depthVertexFlags, colorPassVertexFlags);
    const auto* variant = services.Materials().Variants().FindOrRequestPrepassVariant(
        material, head.VertexFlags, topology, head.Head.Keywords, services.GetFrontFace());
    if (!variant || !services.Materials().Variants().EnsureConcreteWarm(material, variant->PipelineId, prepassFormat))
        return false;
    return !head.ReadsTextures || services.Textures().IsMaterialTextureBindingComplete(material.GetGuid());
}

Mathematics::Vector4 ForestCardEyeViewer(const Rendering::CameraData& camera)
{
    return {CameraEyeRelativeToOrigin(camera), 1.0f};
}

bool EmitForestImpostorDraw(const ForwardEmitContext& context, const ForestPlacementCull::DrawBuffers& buffers,
    Rendering::BufferHandle cardIndices, const ImpostorFoliageSway& sway, DrawCommand color, bool singleQuad,
    const Mathematics::Vector2& distanceGrowth)
{
    using namespace Rendering::RenderGraph;
    if (!context.Frame || !context.Services || context.Purpose != ForwardEmitPurpose::World ||
        !cardIndices.IsValid() || !IsForestDrawMaterial(color.Material, "VertexModifiers/forest_impostor.glsl"))
        return false;
    const auto* camera = FindCardCamera(*context.Services, context.ViewId);
    if (!camera)
        return false;

    auto& frame = *context.Frame;
    const auto card = PrepareForestCard(frame, buffers, *color.Material, sway, ForestCardEyeViewer(*camera),
                                        singleQuad, *camera, distanceGrowth);
    if (!card)
        return false;
    return EmitForestPlacementDraw(context, buffers, cardIndices, *card, nullptr, color);
}

bool EmitForestImpostorShadowDraw(const DepthEmitContext& context, uint32 cascade,
    const ForestPlacementCull::DrawBuffers& buffers, Rendering::BufferHandle cardIndices,
    const ImpostorFoliageSway& sway, DrawCommand card, bool singleQuad, const Mathematics::Vector2& distanceGrowth,
    uint64_t placementContentKey)
{
    using namespace Rendering::RenderGraph;
    if (!context.Frame || !context.Services || !context.Cascades || cascade >= context.Cascades->Count ||
        !cardIndices.IsValid() || !IsForestDrawMaterial(card.Material, "VertexModifiers/forest_impostor.glsl"))
        return false;

    auto& services = *context.Services;
    const auto* camera = FindCardCamera(services, context.ViewId);
    if (!camera)
        return false;
    const auto& material = *card.Material;
    constexpr auto pass = DepthPassType::ShadowCascade;
    const auto materialKeywords = material.GetVariantKey().materialKeywords;
    if (FilterDepthPassMaterial(pass, material.GetAlphaMode(),
                                HasKeyword(materialKeywords, MaterialKeyword::Transmission)) != DepthPassMaterialFilter::Draws)
        return false;
    constexpr auto vertexFlags = Rendering::VertexAttributeFlags::None;
    const auto head = ChooseContributorDepthHead(material, pass, card.PassKeywords, vertexFlags, vertexFlags);
    // Keep the overview until the card has a concrete pipeline and alpha texture bindings.
    if (!services.Materials().Variants().WarmCascadeVariant(material, head.VertexFlags,
            Rendering::PrimitiveTopology::TriangleList, head.Head.Keywords, services.GetFrontFace()) ||
        (head.ReadsTextures && !services.Textures().IsMaterialTextureBindingComplete(material.GetGuid())))
        return false;

    // A cascade is orthographic: every card faces the light along one direction (w = 0). It grows with
    // its distance from the camera eye, as the color card does.
    auto& frame = *context.Frame;
    const auto prepared = PrepareForestCard(frame, buffers, *card.Material, sway,
                                            {context.Cascades->TowardLight, 0.0f}, singleQuad, *camera, distanceGrowth);
    if (!prepared)
        return false;
    services.EmitCascadeDepthBufferRead(frame, context.ViewId, cascade, buffers.Slots, RGBufferRead::Storage);
    services.EmitCascadeDepthBufferRead(frame, context.ViewId, cascade, buffers.Pages, RGBufferRead::Storage);
    services.EmitCascadeDepthBufferRead(frame, context.ViewId, cascade, buffers.Visible, RGBufferRead::Storage);
    services.EmitCascadeDepthBufferRead(frame, context.ViewId, cascade, buffers.CardFades, RGBufferRead::Storage);
    services.EmitCascadeDepthBufferRead(frame, context.ViewId, cascade, buffers.View, RGBufferRead::Uniform);
    services.EmitCascadeDepthBufferRead(frame, context.ViewId, cascade, prepared->Parameters, RGBufferRead::Uniform);
    services.EmitCascadeDepthBufferRead(frame, context.ViewId, cascade, buffers.Args, RGBufferRead::Indirect);
    BindForestCard(card, cardIndices, prepared->Args, prepared->Buffers);
    static const auto producer = Rendering::DrawProducerRegistry::Register("ForestImpostorShadow");
    card.Producer = producer;
    uint64_t contentKey = prepared->ParamsHash;
    contentKey = Rendering::HashUtils::HashCombine(contentKey, std::hash<GUID>{}(material.GetGuid()));
    contentKey = Rendering::HashUtils::HashCombine(contentKey, material.GetContentRevision());
    contentKey = Rendering::HashUtils::HashCombine(contentKey, static_cast<uint64_t>(card.PassKeywords));
    contentKey = Rendering::HashUtils::HashCombine(contentKey, static_cast<uint64_t>(cardIndices));
    contentKey = Rendering::HashUtils::HashCombine(contentKey, static_cast<uint64_t>(frame.PhysicalBuffer(buffers.Slots)));
    contentKey = Rendering::HashUtils::HashCombine(contentKey, placementContentKey);
    const auto* viewDesc = services.Views().FindViewDesc(context.ViewId);
    const uint64 worldId = viewDesc ? viewDesc->worldId : 0u;
    const bool deforms = sway.MaxDisplacement > 0.0f && services.HasActiveWeatherWind(worldId);
    services.EmitTrackedCascadeDepthCommand(context.ViewId, cascade, card, contentKey, deforms);
    return true;
}

bool EmitForestSplatDraw(const ForwardEmitContext& context, const ForestPlacementCull::DrawBuffers& buffers,
    const ForestSplatGeometry& splats, DrawCommand color, const ForestSplatGeometry& coarse)
{
    if (!context.Frame || !context.Services || context.Purpose != ForwardEmitPurpose::World || !splats.Cells ||
        !splats.CellBuffer.IsValid() || !splats.Indices.IsValid() ||
        !IsForestDrawMaterial(color.Material, "VertexModifiers/forest_splats.glsl"))
        return false;

    const auto prepare = [&context, &color](const ForestSplatGeometry& geometry,
        const ForestPlacementCull::DrawBuffers& drawBuffers, DrawBindings::BufferEntry& cellBinding) {
        const auto& cells = *geometry.Cells;
        ForestSplatParameters params{};
        params.Grid = {cells.Origin.x, cells.Origin.y, cells.Origin.z, cells.CellSize};
        params.Material[0] = color.Material->GetGpuSceneMaterialIndex();
        cellBinding = {HashStringId("ForestSplatCells"), geometry.CellBuffer, 0,
                       cells.Cells.size() * sizeof(ForestSplatCell)};
        return PrepareForestBindings(*context.Frame, drawBuffers, std::as_bytes(std::span(&params, 1)), &cellBinding);
    };
    DrawBindings::BufferEntry fineCellBinding{};
    const auto fineBindings = prepare(splats, buffers, fineCellBinding);
    if (!fineBindings)
        return false;
    if (buffers.CoarseArgs.IsValid())
    {
        if (!coarse.Cells || !coarse.CellBuffer.IsValid() || !coarse.Indices.IsValid())
            return false;
        auto coarseBuffers = buffers;
        coarseBuffers.Visible = buffers.CoarseVisible;
        coarseBuffers.Args = buffers.CoarseArgs;
        DrawBindings::BufferEntry coarseCellBinding{};
        const auto coarseBindings = prepare(coarse, coarseBuffers, coarseCellBinding);
        if (!coarseBindings)
            return false;
        EmitForestPlacementDraw(context, coarseBuffers, coarse.Indices, *coarseBindings, &coarseCellBinding, color);
    }
    return EmitForestPlacementDraw(context, buffers, splats.Indices, *fineBindings, &fineCellBinding, color);
}

} // namespace GameEngine::Engine::Renderer
