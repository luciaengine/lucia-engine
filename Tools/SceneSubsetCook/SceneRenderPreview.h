#pragma once

#include <filesystem>
#include <nlohmann/json_fwd.hpp>
#include <string>

namespace GameEngine::Tools
{

struct SceneRenderPreview
{
    std::string Report;
    std::string Ppm;
    std::string Png;
};

/// Render actual scene triangles and report geometry that the CPU preview could not draw.
SceneRenderPreview MakeSceneRenderPreview(const std::filesystem::path& cameraPath,
    const std::filesystem::path& scenePath, const std::filesystem::path& assetRoot,
    const nlohmann::json& entities);

} // namespace GameEngine::Tools
