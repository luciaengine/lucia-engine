#include "Engine/Rendering/WorldRendererRegistry.h"

#include "Engine/Rendering/DefaultWorldRenderer.h"
#include "Engine/Rendering/Layered2DWorldRenderer.h"

namespace GameEngine::Engine::Renderer
{

WorldRendererRegistry& WorldRendererRegistry::Get()
{
    static WorldRendererRegistry s_Instance;
    return s_Instance;
}

void WorldRendererRegistry::Register(std::string_view id, WorldRendererFactory factory)
{
    if (id.empty() || !factory)
        return;
    std::lock_guard lock(m_Mutex);
    m_Factories.InsertOrAssign(std::string(id), std::move(factory));
}

bool WorldRendererRegistry::Unregister(std::string_view id)
{
    if (id.empty())
        return false;
    std::lock_guard lock(m_Mutex);
    return m_Factories.Erase(std::string(id));
}

bool WorldRendererRegistry::Has(std::string_view id) const
{
    const std::string_view key = id.empty() ? kDefaultRendererId : id;
    if (key == kDefaultRendererId || key == kLayered2DRendererId)
        return true;
    std::lock_guard lock(m_Mutex);
    return m_Factories.Contains(std::string(key));
}

std::unique_ptr<IWorldRenderer> WorldRendererRegistry::Create(std::string_view id) const
{
    const std::string_view key = id.empty() ? kDefaultRendererId : id;
    WorldRendererFactory factory;
    {
        std::lock_guard lock(m_Mutex);
        if (const auto* entry = m_Factories.Find(std::string(key)))
            factory = *entry;
    }
    if (factory)
        return factory();
    if (key == kDefaultRendererId)
        return std::make_unique<DefaultWorldRenderer>();
    if (key == kLayered2DRendererId)
        return std::make_unique<Layered2DWorldRenderer>();
    return nullptr;
}

} // namespace GameEngine::Engine::Renderer
