#pragma once

// Reads a .rendergraph the repository ships and compiles it, for tests that pin a shipped pipeline.

#include "Engine/Rendering/Pipeline/RenderPipeline.h"

#include <filesystem>
#include <fstream>
#include <optional>
#include <sstream>
#include <string>

namespace GameEngine::Testing
{

/// Reads `relativePath` under GE_RENDERER_REPO_ROOT and compiles it with `nodes`. nullopt when the file does not
/// open, the asset does not load, or the blueprint has errors.
inline std::optional<Engine::Renderer::Pipeline::RenderPipelineBlueprint> CompileRepoRenderGraph(
    const std::filesystem::path& relativePath, Engine::Renderer::Pipeline::RenderPipelineNodeRegistry& nodes)
{
    const std::filesystem::path fullPath = std::filesystem::path(GE_RENDERER_REPO_ROOT) / relativePath;
    std::ifstream stream(fullPath, std::ios::binary);
    if (!stream.is_open())
        return std::nullopt;
    std::ostringstream buffer;
    buffer << stream.rdbuf();
    const std::string json = buffer.str();
    RenderPipelineAsset asset(GUID::Null(), fullPath);
    if (!asset.LoadFromData(Vector<uint8>(json.begin(), json.end())))
        return std::nullopt;
    const Engine::Renderer::Pipeline::RenderPipelineBlueprint blueprint =
        Engine::Renderer::Pipeline::RenderPipelineCompiler{}.Compile(asset, nodes);
    if (blueprint.HasErrors())
        return std::nullopt;
    return blueprint;
}

} // namespace GameEngine::Testing