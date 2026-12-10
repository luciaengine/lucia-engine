#include "CBTTerrainECS/Terrain/TerrainCapture.h"

#include "FileSystem/SharedFileRead.h"
#include "Assets/AssetManager.h"
#include "CBTTerrain/CBTUpdateNode.h"
#include "CBTTerrainECS/CBTRenderFeature.h"
#include "Core/Engine.h"
#include "Engine/Rendering/DrawCommand.h"
#include "Engine/Rendering/RenderOrigin.h"
#include "Engine/Rendering/RenderServices.h"
#include "Mathematics/MatrixOps.h"
#include "TerrainECS/TerrainPageFeature.h"
#include "TerrainECS/TerrainRenderFeature.h"
#include "Types/Fnv1a.h"

#include <cmath>
#include <nlohmann/json.hpp>

namespace GameEngine::CBTTerrainECS
{
using namespace Rendering;
using namespace Engine::Renderer;
namespace RG = Rendering::RenderGraph;

namespace
{
CameraData BuildCaptureCamera(const CameraData& viewer, const TerrainECS::TerrainInstanceInfo& terrain,
                              double x, double z, float half)
{
    const float top = terrain.WorldMaxY + 1.0f;
    const Mathematics::WorldPosition captureEye{x, top, z};
    // +X runs right. +Z runs up the image, toward its first row.
    CameraData camera{};
    const Mathematics::Vector3 captureCenter{static_cast<float>(x), 0.0f, static_cast<float>(z)};
    camera.view = Mathematics::MakeLookAtLH({captureCenter.x, top, captureCenter.z},
                                            {captureCenter.x, top - 1.0f, captureCenter.z}, {0, 0, 1});
    camera.proj = Mathematics::MakeOrthographicLH_ZO_ReverseZ(-half, half, -half, half, 0.01f,
                                                               std::max(2.0f, top - terrain.WorldMinY + 1.0f));
    camera.viewProj = camera.proj * camera.view;
    SetCameraEye(camera, captureEye);
    // Terrain material UV phases belong to the drawing view’s sector.
    const auto sector = CameraRenderOriginSector(viewer);
    camera.viewProjRel = ComputeRebasedLightVP(camera.view, camera.proj, camera.viewProj, captureEye, sector);
    camera.viewRel = ComputeRebasedLightVP(camera.view, Mathematics::Matrix4x4::Identity(), camera.view, captureEye, sector);
    std::copy_n(viewer.renderOriginSector, 4, camera.renderOriginSector);
    return camera;
}
} // namespace

bool TerrainCapture::Initialize(const std::string& nodeJson, std::string* error)
{
    try
    {
        const auto node = nlohmann::json::parse(nodeJson);
        if (!node.contains("terrainCapture"))
            return true;
        const auto path = node.at("terrainCapture").get<std::string>();
        auto* assets = EngineCore::GetInstance().TryGetAssetManager();
        String source;
        if (!assets || !ReadFileTextShared(assets->ResolveAssetPath(path), source))
            throw std::runtime_error("Cannot read terrain capture asset " + path);
        const auto asset = nlohmann::json::parse(source);
        if (!asset.at("resolution").is_number_integer())
            throw std::runtime_error("Terrain capture resolution must be an integer");
        const auto resolution = asset.at("resolution").get<int64_t>();
        const auto placement = asset.at("placement").get<std::string>();
        m_Size = asset.at("sizeMeters").get<float>();
        if (resolution < 2 || resolution > 2048 || !(m_Size > 0) || !std::isfinite(m_Size))
            throw std::runtime_error("Terrain capture needs a resolution of 2 to 2048 and a positive finite sizeMeters");
        m_FollowCamera = placement == "camera";
        if (!m_FollowCamera)
        {
            if (placement != "fixed")
                throw std::runtime_error("Terrain capture placement must be fixed or camera");
            const auto& center = asset.at("centerXZ");
            if (!center.is_array() || center.size() != 2)
                throw std::runtime_error("Terrain capture centerXZ must be a two-coordinate array");
            m_Center = {center.at(0).get<float>(), center.at(1).get<float>()};
            if (!std::isfinite(m_Center.x) || !std::isfinite(m_Center.y))
                throw std::runtime_error("Terrain capture centerXZ must contain two finite coordinates");
        }
        m_Resolution = static_cast<uint32_t>(resolution);
        return true;
    }
    catch (const std::exception& exception)
    {
        if (error)
            *error = exception.what();
        return false;
    }
}

void TerrainCapture::Declare(Pipeline::ViewDeclare& d, CBTRenderFeature& feature)
{
    if (!m_Resolution || feature.GetDomainConfig().DomainMode != CBTTerrain::kDomainPlanar)
        return;
    auto& rs = d.Services;
    auto* terrains = rs.GetFeature<TerrainECS::TerrainRenderFeature>();
    const auto terrain = terrains ? terrains->GetDrawnTerrain() : std::nullopt;
    DrawCommand command;
    constexpr auto kCapturePass = MaterialKeyword::ImpostorBake;
    if (!terrain || !feature.BuildDrawCommand(rs, d.View.id, kCapturePass, command))
        return;

    const auto outputs = CBTTerrain::CBTUpdateNode::ImportOutputs(d.Frame, feature.GetInstance());
    if (!outputs.IndicesAll.IsValid() || !outputs.IndirectDraw.IsValid())
        return;
    const auto viewer = rs.Views().ResolveCameraData(d.View.id);
    const auto eye = CameraEye(viewer);
    const double texel = static_cast<double>(m_Size) / m_Resolution;
    const double x = m_FollowCamera ? std::floor(eye.X / texel) * texel : m_Center.x;
    const double z = m_FollowCamera ? std::floor(eye.Z / texel) * texel : m_Center.y;
    const float half = m_Size * 0.5f;
    const auto sector = CameraRenderOriginSector(viewer);

    TextureDesc desc{};
    desc.width = desc.height = m_Resolution;
    desc.format = static_cast<uint32_t>(TextureFormat::R16G16B16A16_FLOAT);
    desc.usage = static_cast<uint32_t>(TextureUsage::RenderTarget | TextureUsage::ShaderResource | TextureUsage::TransferSrc);
    bool freshColor = false;
    const auto color = d.Frame.ImportPersistentTexture(d.PassName("CaptureColor").c_str(), desc, &freshColor);
    desc.format = static_cast<uint32_t>(TextureFormat::RGBA8_UNORM);
    bool freshNormal = false;
    const auto normal = d.Frame.ImportPersistentTexture(d.PassName("CaptureNormal").c_str(), desc, &freshNormal);
    desc.format = static_cast<uint32_t>(TextureFormat::D32_FLOAT);
    desc.usage = static_cast<uint32_t>(TextureUsage::DepthStencil | TextureUsage::ShaderResource);
    const auto depth = d.Frame.ImportPersistentTexture(d.PassName("CaptureDepth").c_str(), desc);
    auto bounds = d.Frame.AllocUpload<Mathematics::Vector4>();
    if (!bounds.Valid() || !color.IsValid() || !normal.IsValid() || !depth.IsValid())
        return;
    *bounds.Ptr = {static_cast<float>(x - half), static_cast<float>(z - half), m_Size, m_Size};

    terrains->CopyLastTerrainParamsAndMaterialBytes(m_Params, m_Materials);
    uint64_t digest = Hashing::Fnv1a64Values(d.View.worldId, m_Params);
    digest = Hashing::Fnv1a64Values(digest, m_Materials);
    digest = Hashing::Fnv1a64Value(digest, *bounds.Ptr);
    digest = Hashing::Fnv1a64Value(digest, sector);
    digest = Hashing::Fnv1a64Value(digest, feature.GetUpdateRecordCount());
    digest = Hashing::Fnv1a64Value(digest, terrains->GetDeviceResourceEpoch());
    digest = Hashing::Fnv1a64Value(digest, terrains->GetGrassPlacementContentEpoch());
    digest = Hashing::Fnv1a64Value(digest, terrain->AtlasTableVersion);
    // A material mip replacement rebinds its texture through Material::SetTexture, advancing this epoch.
    digest = Hashing::Fnv1a64Value(digest, Material::GetGlobalContentEpoch());
    digest = Hashing::Fnv1a64Value(digest, d.Frame.PhysicalTexture(color).id);
    digest = Hashing::Fnv1a64Value(digest, d.Frame.PhysicalTexture(normal).id);
    if (auto* pages = rs.GetFeature<TerrainECS::TerrainPageFeature>())
    {
        const Mathematics::Rect area{
            static_cast<float>((x - half - terrain->Corner.ExactX()) / terrain->SizeX),
            static_cast<float>((z - half - terrain->Corner.ExactZ()) / terrain->SizeZ),
            m_Size / terrain->SizeX, m_Size / terrain->SizeZ};
        digest = Hashing::Fnv1a64Value(digest, pages->ChangeSerialOver(terrain->Handle.Index, area));
    }
    const auto& views = rs.Views().GetViews();
    m_Views.EraseIf([&views](ViewId id, const auto&)
    {
        return std::ranges::none_of(views, [id](const ViewDesc& view) { return view.id == id; });
    });
    auto& cached = m_Views.GetOrInsert(d.View.id);
    if (freshColor || freshNormal || !cached || !cached->Submitted || cached->Digest != digest)
    {
        const CameraData camera = BuildCaptureCamera(viewer, *terrain, x, z, half);
        auto bindings = std::vector<DrawBindings::BufferEntry>(command.Bindings.Buffers.begin(), command.Bindings.Buffers.end());
        for (auto& binding : bindings)
            if (binding.Name == HashStringId("gIdxVis"))
                binding.Buffer = feature.GetInstance().GetResources().GetBuffer(CBTTerrain::CBTBinding::IndicesAll);
        command.Bindings.Buffers = bindings;
        command.IndirectCommandOffset = CBTTerrain::kDrawStreamAllByteOffset;
        cached = std::make_shared<CachedView>();
        cached->Digest = digest;
        // A replaced entry remains writable until the draw's submission callback finishes.
        d.Frame.AllocatePassData<std::shared_ptr<CachedView>>(cached);
        RG::RGAttachmentOps clear;
        clear.Load = RG::RGLoadOp::Clear;
        d.Frame.AddPass(d.PassName("ClearCapture").c_str(), PassPhase::kEarlySetup,
                        [color, depth, clear](RG::RGPassBuilder& p)
                        {
                            p.AttachColor(0, color, clear);
                            p.AttachDepth(depth, clear, RG::RGDepthAccess::ReadWrite);
                        }, [](RG::RGContext&) {});
        RenderServices::WorldPassTargetsRG targets{};
        targets.Color = color;
        targets.Depth = depth;
        targets.AddExtraColor(1, normal, clear);
        const RenderServices::ForwardBufferReadRG reads[] = {
            {outputs.IndicesAll}, {outputs.CurrentVertex}, {outputs.HeightChain}, {outputs.IndirectDraw, RG::RGBufferRead::Indirect}};
        std::vector<RG::RGTexture> textures{outputs.NormalChain};
        for (const auto plane : feature.GetDrawSurfacePlanes())
            if (plane.IsValid())
                textures.push_back(d.Frame.ImportExternalTexture("Terrain.SurfacePageCache", plane, ResourceState::ShaderResource));
        if (feature.GetDrawPageCache().IsValid() && !rs.GetProfile().IsCompat())
            textures.push_back(d.Frame.ImportExternalTexture("CBT.HeightSource", feature.GetDrawPageCache(), ResourceState::ShaderResource));
        rs.AddForwardCommandPassForView(d.Frame, d.View.id, targets, kCapturePass, std::span(&command, 1), textures,
                                        "Terrain.Capture", reads, RG::RGDepthAccess::ReadWrite, &cached->Submitted, &camera);
        d.Frame.MarkPersistentTextureInitialized(color);
        d.Frame.MarkPersistentTextureInitialized(normal);
    }
    d.PublishBuffer("ge_terrainCaptureBounds", {bounds.Buffer, bounds.Offset, sizeof(*bounds.Ptr)});
    d.PublishTexture("ge_terrainCaptureColor", color);
    d.PublishTexture("ge_terrainCaptureNormal", normal);
    rs.EmitForwardSampledRead(d.Frame, d.View.id, color);
    rs.EmitForwardSampledRead(d.Frame, d.View.id, normal);
}
}
