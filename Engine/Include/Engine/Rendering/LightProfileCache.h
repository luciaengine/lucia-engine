#pragma once

#include "Components/Rendering/IesProfile.h"

#include <memory>

namespace GameEngine::Engine::Renderer
{

class LightProfileCache
{
  public:
    /// Retain the snapshot while reading its profiles. Reloads publish a new library.
    static std::shared_ptr<const Components::LightProfileLibrary> Snapshot();
};

} // namespace GameEngine::Engine::Renderer
