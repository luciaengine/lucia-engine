#pragma once

#include "Types/Fnv1a.h"

#include <cstdint>
#include <string_view>

namespace GameEngine::Engine::Renderer
{

class RenderServices;

namespace Pipeline
{
class RenderPipelineNodeRegistry;
} // namespace Pipeline

using WorldRendererExtensionId = std::uint64_t;

/// Computes a stable extension identifier from a unique dotted name.
constexpr WorldRendererExtensionId MakeWorldRendererExtensionId(std::string_view name) noexcept
{
    return Hashing::Fnv1a64(name);
}

/// Extension that exposes the default RenderServices instance for subsystems that query it.
struct DefaultRendererExtension
{
    static constexpr WorldRendererExtensionId kExtensionId =
        MakeWorldRendererExtensionId("lucia.renderer.default_services");

    RenderServices& Services;
};

/// Capability extension implemented by renderers that host .rendergraph pipelines and nodes.
struct IRenderPipelineHostExtension
{
    static constexpr WorldRendererExtensionId kExtensionId =
        MakeWorldRendererExtensionId("lucia.renderer.pipeline_host");

    virtual ~IRenderPipelineHostExtension() = default;
    virtual Pipeline::RenderPipelineNodeRegistry* GetPipelineNodeRegistry() = 0;
};

} // namespace GameEngine::Engine::Renderer
