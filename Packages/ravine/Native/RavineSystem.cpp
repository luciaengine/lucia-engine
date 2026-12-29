#include "RavineSystem.h"

#include "RavineComponent.h"
#include "RavineRenderFeature.h"

#include "Components/Transform.h"
#include "ECS/ECSTemplates.h"
#include "ECS/World.h"
#include "ECS/WorldTemplateImplementations.inl"
#include "Logger/Logger.h"

#include <glm/gtc/quaternion.hpp>

#include <algorithm>
#include <cstring>
#include <unordered_set>
#include <vector>

namespace GameEngine::Ravine
{
namespace
{

constexpr std::uint32_t kDefaultInitWidth = 960u;
constexpr std::uint32_t kDefaultInitHeight = 540u;

void ResolveEntityTransform(const ECS::World& world,
                            ECS::EntityHandle entity,
                            Mathematics::Vector3& outPos,
                            Mathematics::Quaternion& outRot,
                            Mathematics::Vector3& outScale) noexcept
{
    outPos = Mathematics::Vector3{};
    outRot = Mathematics::Quaternion::Identity();
    outScale = Mathematics::Vector3{1.0f, 1.0f, 1.0f};

    if (const auto* worldXf = world.GetComponent<Components::WorldTransform>(entity);
        worldXf && worldXf->HoldsPose(world.HasComponent<Components::Transform>(entity)))
    {
        outPos = {
            static_cast<float>(worldXf->Position.X),
            static_cast<float>(worldXf->Position.Y),
            static_cast<float>(worldXf->Position.Z),
        };
        const glm::mat3& m = worldXf->Basis.GetGLM();
        const float sx = glm::length(m[0]);
        const float sy = glm::length(m[1]);
        const float sz = glm::length(m[2]);
        outScale = {std::max(0.01f, sx), std::max(0.01f, sy), std::max(0.01f, sz)};
        if (sx > 1e-5f && sy > 1e-5f && sz > 1e-5f)
        {
            const glm::mat3 rotMat(m[0] / sx, m[1] / sy, m[2] / sz);
            outRot = Mathematics::Quaternion(glm::normalize(glm::quat_cast(rotMat)));
        }
        else if (const auto* xf = world.GetComponent<Components::Transform>(entity))
        {
            outRot = xf->GetRotation().Normalized();
        }
        return;
    }

    if (const auto* xf = world.GetComponent<Components::Transform>(entity))
    {
        outPos = {
            static_cast<float>(xf->Position.X),
            static_cast<float>(xf->Position.Y),
            static_cast<float>(xf->Position.Z),
        };
        outRot = xf->GetRotation().Normalized();
        const Mathematics::Vector3 s = xf->GetScale();
        outScale = {std::max(0.01f, std::abs(s.x)),
                    std::max(0.01f, std::abs(s.y)),
                    std::max(0.01f, std::abs(s.z))};
    }
}

} // namespace

RavineSystem::RavineSystem(Engine::Renderer::RenderServices* renderServices)
    : m_RenderServices(renderServices)
{
}

RavineSystem::~RavineSystem()
{
    ClearAll();
}

bool RavineSystem::HasScheduledWork(ECS::World& world)
{
    if (!m_Entities.empty())
        return true;
    return world.Query<ECS::Read<Components::RavineGorge>>().Count() != 0u;
}

void RavineSystem::ClearAll()
{
    if (m_RenderServices)
    {
        if (auto* feature = m_RenderServices->GetFeature<RavineRenderFeature>())
        {
            if (m_WorldId != 0u)
                feature->ClearEntities(m_WorldId);
            else
                feature->ClearAllEntities();
        }
    }
    m_Entities.clear();
}

void RavineSystem::Update(ECS::World& world, float32 deltaTime)
{
    m_WorldId = world.GetWorldId();
    const float rawDt = std::clamp(deltaTime, 0.0f, 0.1f);

    bool hasAnyEntity = false;
    world.Query<ECS::Read<Components::RavineGorge>>()
        .Each([&](ECS::EntityHandle, const Components::RavineGorge& comp) {
            if (comp.Enabled && comp.RenderInSceneView)
                hasAnyEntity = true;
        });
    if (!hasAnyEntity)
    {
        if (!m_Entities.empty())
        {
            m_Entities.clear();
            if (m_RenderServices)
            {
                if (auto* feature = m_RenderServices->GetFeature<RavineRenderFeature>())
                    feature->ClearEntities(m_WorldId);
            }
        }
        return;
    }

    std::unordered_set<std::uint64_t> seen;
    std::vector<RavineSceneEntity> activeForRender;

    world.Query<ECS::Read<Components::RavineGorge>>()
        .Each([&](ECS::EntityHandle entity, const Components::RavineGorge& comp) {
            const std::uint64_t key = entity.Bits();
            seen.insert(key);

            if (!comp.Enabled || !comp.RenderInSceneView)
                return;

            auto& rt = m_Entities[key];
            if (!rt.Session)
            {
                rt.Session = RavineSession::AcquireShared();
                rt.SeenResetNonce = comp.ResetRequestNonce;
                if (rt.Session->State() == RavineState::Uninitialized)
                {
                    rt.Session->StartAsync(kDefaultInitWidth, kDefaultInitHeight);
                    Logger::Log::Info("[Ravine] Started async gorge generation for entity {}.", key);
                }
            }

            if (comp.ResetRequestNonce != rt.SeenResetNonce)
            {
                rt.SeenResetNonce = comp.ResetRequestNonce;
                rt.Session->ResetTemporal(0.0f);
            }

            const RavineStats stats = rt.Session->GetStats();
            const std::uint8_t stateByte = static_cast<std::uint8_t>(stats.State);
            const std::uint8_t zeroCopyByte = stats.ZeroCopyActive ? 1u : 0u;
            rt.StatusRefreshAccum += rawDt;
            const bool statusChanged =
                stateByte != rt.LastState ||
                stats.ProgressPercent != rt.LastProgress ||
                zeroCopyByte != rt.LastZeroCopy ||
                stats.Width != rt.LastWidth ||
                stats.Height != rt.LastHeight ||
                stats.Stage != rt.LastStage;
            if (statusChanged || (stats.State == RavineState::Ready && rt.StatusRefreshAccum >= 0.25f))
            {
                Components::RavineGorgeStatus status{};
                status.State = stateByte;
                status.ProgressPercent = stats.ProgressPercent;
                status.ZeroCopyActive = zeroCopyByte;
                status.LatencyMs = stats.LatencyMs;
                status.RenderWidth = stats.Width;
                status.RenderHeight = stats.Height;
                std::strncpy(status.Stage, stats.Stage.c_str(), sizeof(status.Stage) - 1u);
                world.AddComponentImmediate(entity, status);

                rt.LastState = stateByte;
                rt.LastProgress = stats.ProgressPercent;
                rt.LastZeroCopy = zeroCopyByte;
                rt.LastWidth = stats.Width;
                rt.LastHeight = stats.Height;
                rt.LastStage = stats.Stage;
                rt.StatusRefreshAccum = 0.0f;
            }

            if (stats.State != RavineState::Ready)
                return;

            RavineSceneEntity entry{};
            entry.EntityKey = key;
            entry.WorldId = m_WorldId;
            ResolveEntityTransform(world, entity, entry.Position, entry.Rotation, entry.Scale);
            entry.ResolutionScale = std::clamp(comp.ResolutionScale, 0.25f, 1.0f);
            entry.ExposureScale = std::clamp(comp.ExposureScale, 0.1f, 4.0f);
            entry.DtSeconds = comp.Paused ? 0.0f : (rawDt * std::clamp(comp.PlaybackSpeed, 0.0f, 4.0f));
            entry.IncludeSky = comp.IncludeSky;
            entry.UpstreamFilmicLook = comp.UpstreamFilmicLook;
            entry.Session = rt.Session;
            activeForRender.push_back(std::move(entry));
        });

    for (auto it = m_Entities.begin(); it != m_Entities.end();)
    {
        if (seen.find(it->first) == seen.end())
            it = m_Entities.erase(it);
        else
            ++it;
    }

    if (m_RenderServices)
    {
        auto& feature = m_RenderServices->EnsureFeature<RavineRenderFeature>(*m_RenderServices);
        feature.SetActiveEntities(m_WorldId, std::move(activeForRender));
    }
}

} // namespace GameEngine::Ravine
