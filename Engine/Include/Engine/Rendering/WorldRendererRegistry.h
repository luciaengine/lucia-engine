#pragma once

#include "Engine/Rendering/IWorldRenderer.h"
#include "Types/FlatMap.h"

#include <memory>
#include <mutex>
#include <string>
#include <string_view>

namespace GameEngine::Engine::Renderer
{

/// Process-wide registry mapping renderer identifiers to IWorldRenderer factories.
/// Empty or unknown lookup of kDefaultRendererId falls back to DefaultWorldRenderer.
class WorldRendererRegistry
{
  public:
    static constexpr std::string_view kDefaultRendererId = "default";
    static constexpr std::string_view kLayered2DRendererId = "layered-2d";

    static WorldRendererRegistry& Get();

    void Register(std::string_view id, WorldRendererFactory factory);
    bool Unregister(std::string_view id);
    bool Has(std::string_view id) const;
    std::unique_ptr<IWorldRenderer> Create(std::string_view id) const;

  private:
    WorldRendererRegistry() = default;

    mutable std::mutex m_Mutex;
    FlatMap<std::string, WorldRendererFactory> m_Factories;
};

} // namespace GameEngine::Engine::Renderer
