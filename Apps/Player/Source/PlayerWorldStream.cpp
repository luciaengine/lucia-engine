#include "PlayerWorldStream.h"

#include "Core/Engine.h"
#include "ECS/World.h"
#include "ECSModules/Rendering/RenderingLoop.h"
#include "Engine/Rendering/Camera.h"
#include "Engine/Rendering/SceneResolveService.h"
#include "Logger/Logger.h"
#include "Types/PathUtils.h"

namespace GameEngine
{
std::unique_ptr<PlayerWorldStream> PlayerWorldStream::Open(std::string_view catalog)
{
    auto& engine = EngineCore::GetInstance();
    auto* world = engine.GetPrimaryWorld();
    if (!world || !IsContainedRelativePath(catalog))
    {
        Logger::Log::Error("Player: expected a startup world and an asset-relative world catalog");
        return {};
    }
    const auto root = engine.GetResolvedAssetRoot();
    auto session = std::make_unique<PlayerWorldStream>();
    session->m_Resolver = std::make_unique<Scene::AssetManagerSceneResolver>(
        engine.GetAssetManager(), root, Scene::AssetManagerSceneResolver::UnknownFile::AssignGuid);
    session->m_Generation = world->GetLifecycleResetGeneration();
    session->m_Stream = Scene::WorldStreamer::Open(*world, engine.GetJobSystem(), root / PathFromUtf8(catalog),
        {}, session->m_LastError, {.assetResolver = session->m_Resolver.get(), .assetRootOverride = root});
    if (!session->m_Stream)
    {
        Logger::Log::Error("Player: cannot open world catalog '{}': {}", catalog, session->m_LastError);
        return {};
    }
    return session;
}

bool PlayerWorldStream::Update(double deltaTime)
{
    auto& engine = EngineCore::GetInstance();
    auto* world = engine.GetPrimaryWorld();
    if (!world || world->GetLifecycleResetGeneration() != m_Generation)
        return false;
    const auto camera = Engine::Renderer::FindActiveCamera(*world);
    if (!camera)
    {
        m_Previous.reset();
        return true;
    }
    const auto eye = camera->Eye();
    Mathematics::Vector3F64 velocity;
    if (m_Previous && deltaTime > 0.0 && deltaTime < 1.0)
    {
        const auto displacement = eye.ExactOffsetFrom(*m_Previous);
        if (displacement.Length() <= 64.0)
            velocity = displacement / deltaTime;
    }
    m_Previous = eye;
    const auto progress = m_Stream->Update(eye, velocity, 128, std::chrono::microseconds(1500));
    if (m_LastError != progress.Error)
    {
        m_LastError = progress.Error;
        if (!m_LastError.empty())
            Logger::Log::Error("Player: world streaming failed: {}", m_LastError);
    }
    if (progress.Published)
    {
        auto* loop = engine.GetRenderingLoop();
        if (auto* services = engine.GetRenderServices(); loop && services)
            (void)loop->GetSceneResolveService().EnqueueWorld(*world, *services);
        Logger::Log::Debug("Player: published {} world cells, {} resident", progress.Published, progress.Resident);
    }
    return true;
}
}
