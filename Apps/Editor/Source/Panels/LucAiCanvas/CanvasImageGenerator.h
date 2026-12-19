#pragma once

#include <atomic>
#include <filesystem>
#include <string>
#include <string_view>

namespace GameEngine::Editor::LucAi
{
struct ImageTask;

struct ImageResult
{
    std::filesystem::path File;
    std::string Error;
};

/// Resolve a project-relative asset path, including any symlinks.
std::filesystem::path ResolveCanvasAsset(const std::filesystem::path& projectRoot,
                                        const std::filesystem::path& relative);

/// Execute on a blocking job channel. The result file is relative to the project.
ImageResult GenerateCanvasImage(const ImageTask& task, const std::filesystem::path& projectRoot,
                               const std::atomic<bool>& cancel);
} // namespace GameEngine::Editor::LucAi
