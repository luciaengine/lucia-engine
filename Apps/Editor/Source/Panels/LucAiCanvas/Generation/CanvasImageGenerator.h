#pragma once

#include "Editor/OhMyGame/OhMyGameClient.h"
#include "Editor/Registries/EditorModelGeneratorRegistry.h"

#include <atomic>
#include <chrono>
#include <filesystem>
#include <string>
#include <string_view>
#include <vector>

namespace GameEngine::Editor::LucAi
{
inline constexpr char kCanvasVideoFolder[] = "Assets/AIBoard/Videos";

struct GenerationTask;

// Only the submission job can create a remote task. Subsequent jobs carry
// its id and the original deadline, never the billable request body.
struct PendingVideo
{
    std::string Id;
    std::chrono::steady_clock::time_point Deadline{};
    std::chrono::steady_clock::time_point NextQuery{};
};

struct GenerationResult
{
    std::filesystem::path File;
    std::string Error;
    PendingVideo Pending{};
    Editor::PendingModelGeneration PendingModel{};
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

struct LocalImageLoraOption
{
    std::string Label;
    std::string Path;
};

/// Discover optional local .safetensors LoRA adapters for Qwen Image without including base weights or video LoRAs.
std::vector<LocalImageLoraOption> DiscoverLocalImageLoras(const std::filesystem::path& projectRoot,
                                                          const std::filesystem::path& configuredDir = {},
                                                          const std::filesystem::path& homeDir = {});

/// Empty when the local Qwen Image backend is available on this platform and MLX_SERVE_URL is valid.
std::string LocalImageConfigurationError();
struct LocalImageServerResult
{
    bool Started = false;
    std::string Message;
};
/// Starts local MLX Serve with the downloaded Qwen Image model when the configured loopback port is idle.
LocalImageServerResult StartLocalImageServer();
std::string FindLocalImageModel(std::string_view modelsJson, std::string_view configuredModel = {});
GenerationResult SaveLocalImageResponse(std::string_view responseBody, const std::filesystem::path& projectRoot);
GenerationResult GenerateLocalCanvasImage(const GenerationTask& task, const std::filesystem::path& projectRoot,
                                          const std::atomic<bool>& cancel);

/// Execute on a blocking job channel. The result file is relative to the project.
GenerationResult GenerateCanvasTake(const GenerationTask& task, const std::filesystem::path& root,
                                    const std::atomic<bool>& cancel);
GenerationResult GenerateCanvasImage(const GenerationTask& task, const std::filesystem::path& projectRoot,
                               const std::atomic<bool>& cancel);
GenerationResult GenerateCanvasVideo(const GenerationTask& task, const std::filesystem::path& projectRoot,
                                     const std::atomic<bool>& cancel);
GenerationResult CheckCanvasVideo(PendingVideo video, const std::filesystem::path& projectRoot,
                                  const std::atomic<bool>& cancel);
/// Empty when the local backend has an executable and a weights directory.
std::string LocalVideoConfigurationError();
GenerationResult UpscaleCanvasMedia(const GenerationTask& task, const std::filesystem::path& projectRoot,
                                    const std::atomic<bool>& cancel);
GenerationResult GenerateLocalCanvasVideo(const GenerationTask& task, const std::filesystem::path& projectRoot,
                                          const std::atomic<bool>& cancel);
GenerationResult SaveCanvasVideo(std::string_view bytes, const std::filesystem::path& projectRoot);

std::string ModelBackendDisplayName();
/// Empty when a 3D model generator provider is registered and available.
std::string ModelBackendConfigurationError();
GenerationResult GenerateCanvasModel(const GenerationTask& task, const std::filesystem::path& projectRoot,
                                     const std::atomic<bool>& cancel);
GenerationResult CheckCanvasModel(Editor::PendingModelGeneration pending, const std::filesystem::path& projectRoot,
                                  const std::atomic<bool>& cancel);
void RegisterImportedCanvasModel(const std::filesystem::path& absolutePath);
/// Generates an image, video, or 3D model through the local OhMyGame daemon
/// (`gen_image`, `gen_video`, `gen_3d`) and copies the output into `Assets/AIBoard/OhMyGame/`.
GenerationResult GenerateOhMyGameCanvasMedia(const GenerationTask& task,
                                             const std::filesystem::path& projectRoot,
                                             const std::atomic<bool>& cancel,
                                             const Editor::OhMyGame::Endpoint* endpointOverride = nullptr);
} // namespace GameEngine::Editor::LucAi
