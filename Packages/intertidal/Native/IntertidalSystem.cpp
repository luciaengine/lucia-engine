#include "IntertidalSystem.h"

#include "IntertidalComponent.h"

#include "Components/Transform.h"
#include "ECS/ECSTemplates.h"
#include "ECS/World.h"
#include "ECS/WorldTemplateImplementations.inl"
#include "Logger/Logger.h"
#include "Rendering/Core/CommandList.h"

#include <algorithm>
#include <cstring>
#include <unordered_set>

namespace GameEngine::Intertidal
{
namespace
{

constexpr std::uint64_t kIntertidalOwnerToken = 0x494E544552544944ULL; // "INTERTID"
constexpr std::uint32_t kSceneQuadWidth = 512u;
constexpr std::uint32_t kSceneQuadHeight = 288u;

} // namespace

bool UploadRgba8ToRGTexture(Rendering::RenderGraph::RGFrame& frame,
                            const char* passName,
                            Rendering::RenderGraph::RGTexture dstTexture,
                            const std::uint8_t* pixels,
                            std::uint32_t width,
                            std::uint32_t height)
{
    if (!dstTexture.IsValid() || !pixels || width == 0u || height == 0u)
        return false;

    const std::uint32_t srcPitch = width * 4u;
    const std::uint32_t rowPitch = (srcPitch + 255u) & ~255u;
    const std::size_t totalBytes = static_cast<std::size_t>(rowPitch) * height;
    const auto upload = frame.AllocUpload(totalBytes, 256u);
    if (!upload.Valid())
        return false;

    auto* dst = static_cast<std::uint8_t*>(upload.Ptr);
    if (rowPitch == srcPitch)
    {
        std::memcpy(dst, pixels, totalBytes);
    }
    else
    {
        for (std::uint32_t y = 0; y < height; ++y)
        {
            std::memcpy(dst + static_cast<std::size_t>(y) * rowPitch,
                        pixels + static_cast<std::size_t>(y) * srcPitch,
                        srcPitch);
        }
    }

    frame.AddPass(
        passName,
        Rendering::PassPhase::kOverlay,
        [dstTexture](Rendering::RenderGraph::RGPassBuilder& p) {
            p.Write(dstTexture, Rendering::RenderGraph::RGTextureWrite::CopyDst);
        },
        [dstTexture, upload, width, height, rowPitch](Rendering::RenderGraph::RGContext& ctx) {
            ctx.Cmd->CopyBufferToTextureSubresource(
                upload.Buffer, ctx.GetTexture(dstTexture), 0u, 0u, width, height, upload.Offset, rowPitch);
        });
    return true;
}

IntertidalSystem::IntertidalSystem(Engine::Renderer::RenderServices* renderServices)
    : m_RenderServices(renderServices)
{
}

IntertidalSystem::~IntertidalSystem()
{
    ClearAll();
}

void IntertidalSystem::ClearAll()
{
    if (m_RenderServices)
        m_RenderServices->SetWorldSpaceUIQuads(0u, kIntertidalOwnerToken, {});
    m_Entities.clear();
}

void IntertidalSystem::Update(ECS::World& world, float32 deltaTime)
{
    if (!m_RenderServices)
        return;

    std::unordered_set<std::uint64_t> seen;
    std::vector<Engine::Renderer::WorldSpaceUIQuadSubmission> quads;

    world.Query<ECS::Read<Components::Transform>, ECS::Read<Components::IntertidalWater>>()
        .Each([&](ECS::EntityHandle entity,
                  const Components::Transform& transform,
                  const Components::IntertidalWater& comp) {
            if (!comp.Enabled || !comp.RenderInSceneView)
                return;

            const std::uint64_t key = entity.Bits();
            seen.insert(key);

            auto& slot = m_Entities[key];
            if (!slot)
            {
                slot = std::make_shared<EntityRuntime>();
                slot->Session = std::make_unique<IntertidalSession>();
            }
            if (slot->InitFailed)
                return;

            if (!slot->Session->IsReady())
            {
                std::string err;
                if (!slot->Session->Initialize(comp.Quality, comp.Solver, {}, &err))
                {
                    slot->InitFailed = true;
                    Logger::Log::Warning("[Intertidal] Scene entity init failed: {}", err);
                    return;
                }
                slot->Session->Warmup(kWarmupSeconds);
            }

            std::string changeErr;
            if (slot->Session->Quality() != comp.Quality)
                slot->Session->SetQuality(comp.Quality, &changeErr);
            if (slot->Session->Solver() != comp.Solver)
                slot->Session->SetSolver(comp.Solver, &changeErr);

            slot->Session->SetViewMode(comp.ViewMode);
            slot->Session->SetSplit(comp.SplitRatio);
            slot->Session->SetPaused(comp.Paused);
            slot->Session->SetPlaybackSpeed(comp.PlaybackSpeed);
            slot->Session->SetResolutionScale(comp.ResolutionScale > 0.0f ? comp.ResolutionScale : 1.0f);
            slot->Session->SetDayCycle(comp.DayCycle);
            slot->Session->SetSettings(comp.ToSettings());

            slot->Session->Tick(deltaTime, kSceneQuadWidth, kSceneQuadHeight);
            slot->Session->EnqueueFrameReadback();

            std::vector<std::uint8_t> newPixels;
            std::uint32_t newW = 0u;
            std::uint32_t newH = 0u;
            if (slot->Session->TryConsumeFrameReadback(newPixels, newW, newH) && newW > 0u && newH > 0u)
            {
                std::lock_guard<std::mutex> lock(slot->PixelMutex);
                slot->Pixels = std::move(newPixels);
                slot->PixelWidth = newW;
                slot->PixelHeight = newH;
                ++slot->LatestRevision;
            }

            std::uint32_t w = 0u;
            std::uint32_t h = 0u;
            bool dirty = false;
            {
                std::lock_guard<std::mutex> lock(slot->PixelMutex);
                w = slot->PixelWidth;
                h = slot->PixelHeight;
                dirty = (w > 0u && h > 0u && slot->LatestRevision != slot->UploadedRevision);
            }
            if (w == 0u || h == 0u)
                return;

            const Mathematics::Vector3 scale = transform.GetScale();
            const Mathematics::Quaternion rot = transform.GetRotation();

            Engine::Renderer::WorldSpaceUIQuadSubmission quad{};
            quad.EntityBits = key;
            quad.OwnerToken = kIntertidalOwnerToken;
            quad.CenterWS = transform.Position;
            quad.RightDirWS = rot.Rotate(Mathematics::Vector3{1.0f, 0.0f, 0.0f});
            quad.UpDirWS = rot.Rotate(Mathematics::Vector3{0.0f, 1.0f, 0.0f});
            quad.WidthMeters = kDomainSizeMeters[0] * std::max(0.01f, scale.x);
            quad.HeightMeters = kDomainSizeMeters[1] * std::max(0.01f, scale.y);
            quad.PixelWidth = w;
            quad.PixelHeight = h;
            quad.DoubleSided = true;
            quad.Lit = false;
            quad.PanelDirty = dirty;
            quad.RenderPanelFn = [slot](Rendering::RenderGraph::RGFrame& frame,
                                        Rendering::RenderGraph::RGTexture panelRG) -> bool {
                std::lock_guard<std::mutex> lock(slot->PixelMutex);
                if (slot->Pixels.empty() || slot->PixelWidth == 0u || slot->PixelHeight == 0u)
                    return false;
                const bool ok = UploadRgba8ToRGTexture(
                    frame, "Intertidal.WorldQuadUpload", panelRG,
                    slot->Pixels.data(), slot->PixelWidth, slot->PixelHeight);
                if (ok)
                    slot->UploadedRevision = slot->LatestRevision;
                return ok;
            };
            quads.push_back(std::move(quad));
        });

    for (auto it = m_Entities.begin(); it != m_Entities.end();)
    {
        if (seen.find(it->first) == seen.end())
            it = m_Entities.erase(it);
        else
            ++it;
    }

    m_RenderServices->SetWorldSpaceUIQuads(world.GetWorldId(), kIntertidalOwnerToken, std::move(quads));
}

} // namespace GameEngine::Intertidal
