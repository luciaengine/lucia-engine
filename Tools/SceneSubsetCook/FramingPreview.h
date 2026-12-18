#pragma once

#include <filesystem>
#include <nlohmann/json_fwd.hpp>
#include <string>

namespace GameEngine::Tools
{

struct FramingPreview
{
    std::string Report;
    std::string Image;
};

/// Create a report and CPU proxy image from the prepared scene property catalog.
FramingPreview MakeFramingPreview(const std::filesystem::path& cameraPath, const nlohmann::json& entities);

} // namespace GameEngine::Tools
