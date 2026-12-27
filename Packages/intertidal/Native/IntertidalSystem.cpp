#include "IntertidalSystem.h"

#include "IntertidalComponent.h"
#include "IntertidalRenderFeature.h"

#include "Components/Transform.h"
#include "ECS/ECSTemplates.h"
#include "ECS/World.h"
#include "ECS/WorldTemplateImplementations.inl"
#include "Logger/Logger.h"
#include "Rendering/Core/CommandList.h"

#include <cstring>
#include <unordered_set>
#include <vector>

namespace GameEngine::Intertidal
{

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
    {
        if (auto* feature = m_RenderServices->GetFeature<IntertidalRenderFeature>())
            feature->ClearAllEntities();
    }
    m_Entities.clear();
}

void IntertidalSystem::Update(ECS::World& world, float32 deltaTime)
{
    if (!m_RenderServices)
        return;

    std::unordered_set<std::uint64_t> seen;
    std::vector<IntertidalSceneEntity> active;

    world.Query<ECS::Read<Components::Transform>, ECS::Read<Components::IntertidalWater>>()
        .Each([&](ECS::EntityHandle entity,
                  const Components::Transform& transform,
                  const Components::IntertidalWater& comp) {
            if (!comp.Enabled || !comp.RenderInSceneView)
                return;

            const std::uint64_t key = entity.Bits();
            seen.insert(key);

            auto& slot = m_Entities[key];
            if (!slot.Session)
            {
                slot.Session = std::make_shared<IntertidalSession>();
                slot.SessionMutex = std::make_shared<std::mutex>();
            }
            if (slot.InitFailed)
                return;

            {
                std::lock_guard<std::mutex> lock(*slot.SessionMutex);
                if (!slot.Session->IsReady())
                {
                    std::string err;
                    if (!slot.Session->Initialize(comp.Quality, comp.Solver, {}, &err))
                    {
                        slot.InitFailed = true;
                        Logger::Log::Warning("[Intertidal] Scene entity init failed: {}", err);
                        return;
                    }
                    slot.Session->Warmup(kWarmupSeconds);
                }

                std::string changeErr;
                if (slot.Session->Quality() != comp.Quality)
                    slot.Session->SetQuality(comp.Quality, &changeErr);
                if (slot.Session->Solver() != comp.Solver)
                    slot.Session->SetSolver(comp.Solver, &changeErr);

                slot.Session->SetViewMode(comp.ViewMode);
                slot.Session->SetSplit(comp.SplitRatio);
                slot.Session->SetPaused(comp.Paused);
                slot.Session->SetPlaybackSpeed(comp.PlaybackSpeed);
                slot.Session->SetResolutionScale(comp.ResolutionScale > 0.0f ? comp.ResolutionScale : 1.0f);
                slot.Session->SetDayCycle(comp.DayCycle);
                slot.Session->SetSettings(comp.ToSettings());

                slot.Session->StepSimulation(deltaTime);
            }

            IntertidalSceneEntity entry{};
            entry.EntityKey = key;
            entry.WorldId = world.GetWorldId();
            entry.Position = Mathematics::Vector3{
                static_cast<float>(transform.Position.X),
                static_cast<float>(transform.Position.Y),
                static_cast<float>(transform.Position.Z),
            };
            entry.Rotation = transform.GetRotation();
            entry.Scale = transform.GetScale();
            entry.ViewMode = comp.ViewMode;
            entry.ResolutionScale = comp.ResolutionScale;
            entry.Session = slot.Session;
            entry.SessionMutex = slot.SessionMutex;
            active.push_back(std::move(entry));
        });

    for (auto it = m_Entities.begin(); it != m_Entities.end();)
    {
        if (seen.find(it->first) == seen.end())
            it = m_Entities.erase(it);
        else
            ++it;
    }

    auto& feature = m_RenderServices->EnsureFeature<IntertidalRenderFeature>(*m_RenderServices);
    feature.SetActiveEntities(world.GetWorldId(), std::move(active));
}

} // namespace GameEngine::Intertidal
