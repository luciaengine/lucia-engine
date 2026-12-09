#pragma once

namespace GameEngine::Engine::Renderer
{
class RenderServices;
}

namespace GameEngine::WebLibrary
{

/// The renderer ge_create brings up; null before it and in a headless module.
Engine::Renderer::RenderServices* RunningRenderServices();

/// Forgets every mesh and material handle a page made (at shutdown).
void DropPageRenderResources();

} // namespace GameEngine::WebLibrary
