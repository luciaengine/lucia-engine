#pragma once

#include <atomic>
#include <semaphore>
#include <filesystem>
#include <string>
#include <string_view>

namespace GameEngine::Editor::LucAi
{
struct GenerationTask;

struct GenerationResult
{
    std::filesystem::path File;
    std::string Error;
};

/// Resolve a project-relative asset path, including any symlinks.
std::filesystem::path ResolveCanvasAsset(const std::filesystem::path& projectRoot,
                                        const std::filesystem::path& relative);

std::string_view ImageMime(const std::filesystem::path& file);

/// Project-relative cache path for a shared reference image under Assets.
std::filesystem::path SharedReferencePath(const std::filesystem::path& relative);
/// Project-relative cache path for an immutable reference version.
std::filesystem::path SharedReferenceVersionPath(const std::filesystem::path& relative, std::string_view version);

/// Resolve a reference image, preferring the latest cached room copy when available.
std::filesystem::path ResolveCanvasReference(const std::filesystem::path& projectRoot,
                                           const std::filesystem::path& relative);

/// Resolve an output, preferring the original over a locally cached room preview.
std::filesystem::path ResolveCanvasOutput(const std::filesystem::path& projectRoot,
                                        const std::filesystem::path& relative);
/// Project-relative cache path for a video received from collaboration.
std::filesystem::path SharedVideoPreviewPath(const std::filesystem::path& relative);

// A single blocking generation job can be inside an HTTP call or waiting for the
// next status query. Stop both without polling or submitting a second generation.
struct GenerationCancellation
{
    std::atomic<bool> Requested{false};
    std::binary_semaphore Wake{0};

    void Stop()
    {
        if (!Requested.exchange(true))
            Wake.release();
    }
};

/// Execute on a blocking job channel. The result file is relative to the project.
GenerationResult GenerateCanvasImage(const GenerationTask& task, const std::filesystem::path& projectRoot,
                               const std::atomic<bool>& cancel);
GenerationResult GenerateCanvasVideo(const GenerationTask& task, const std::filesystem::path& projectRoot,
                                     GenerationCancellation& cancellation);
/// Empty when the local backend has an executable and a weights directory.
std::string LocalVideoConfigurationError();
GenerationResult GenerateLocalCanvasVideo(const GenerationTask& task, const std::filesystem::path& projectRoot,
                                          const std::atomic<bool>& cancel);
GenerationResult SaveCanvasVideo(std::string_view bytes, const std::filesystem::path& projectRoot);
} // namespace GameEngine::Editor::LucAi
