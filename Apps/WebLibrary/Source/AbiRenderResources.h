#pragma once

#include "Engine/Rendering/RenderTargetTextures.h"

#include <cstdint>
#include <string_view>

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

/// The render target of page texture `texture`; an invalid handle, with the last error naming `call`, when
/// `texture` is not a live render target.
Engine::Renderer::RenderTargetTextureHandle PageRenderTarget(uint32_t texture, std::string_view call);

} // namespace GameEngine::WebLibrary
