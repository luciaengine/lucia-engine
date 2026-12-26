#pragma once

#include <atomic>
#include <cstdint>
#include <filesystem>
#include <functional>
#include <mutex>
#include <string>
#include <string_view>
#include <thread>

namespace GameEngine::RasterStudio
{

struct PinnedAiAsset
{
    const char* Key;
    const char* DisplayName;
    const char* Url;
    const char* RelativePath; // relative to runtime WebApp root
    std::uint64_t ExpectedSize;
    const char* ExpectedSha256;
    const char* OutputName;   // null for runtime wasm
    int InputSize;            // 0 for runtime wasm
};

enum class AiInstallState
{
    Idle,
    Downloading,
    Installed,
    Error,
};

struct AiModelStatus
{
    bool RuntimeInstalled = false;
    bool BackgroundInstalled = false;
    bool InpaintInstalled = false;
    std::string BackgroundSource; // "IS-Net (Hugging Face)" or "Custom Hugging Face model" or ""
    AiInstallState InstallState = AiInstallState::Idle;
    std::string StatusMessage;
};

constexpr const char* kOnnxRuntimeWasmRelativePath = "dist/ae86c793c46ed060a6f3.wasm";
constexpr const char* kBackgroundModelRelativePath = "models/background.onnx";
constexpr const char* kInpaintModelRelativePath = "models/inpaint.onnx";
constexpr const char* kAiModelsManifestRelativePath = "models/ai-models.json";

const PinnedAiAsset& GetOnnxRuntimeAsset();
const PinnedAiAsset& GetBackgroundRemovalAsset();
const PinnedAiAsset& GetInpaintAsset();

std::filesystem::path GetDefaultRuntimeWebAppDirectory();

/// Validates a user-provided custom model URL (must be https://huggingface.co/... or https://hf.co/...).
bool ValidateHuggingFaceModelUrl(std::string_view url, std::string& outError);

/// Returns lowercase hexadecimal SHA-256 of the given byte buffer.
std::string ComputeSha256Hex(std::string_view bytes);

/// Mirrors sourceWebAppDir into runtimeWebAppDir while preserving downloaded models/ and ONNX runtime WASM.
/// Returns true on success; on failure outError describes the reason.
bool SyncRuntimeWebApp(const std::filesystem::path& sourceWebAppDir,
                       const std::filesystem::path& runtimeWebAppDir,
                       std::string& outError);

/// Rebuilds <runtimeWebAppDir>/models/ai-models.json from verified files currently on disk.
/// Uses "host": null so the embedded editor loads installed models strictly offline.
bool WriteAiModelsManifest(const std::filesystem::path& runtimeWebAppDir,
                           std::string_view backgroundLabel = "IS-Net (Hugging Face)");

/// Deletes downloaded models/ and the ONNX runtime WASM, then writes an empty manifest.
bool RemoveDownloadedModels(const std::filesystem::path& runtimeWebAppDir, std::string& outError);

/// Queries which AI assets are currently present under runtimeWebAppDir.
AiModelStatus InspectInstalledModels(const std::filesystem::path& runtimeWebAppDir);

/// Manages async background downloads of ONNX runtime + Hugging Face models into the user cache.
class RasterStudioAiManager
{
  public:
    static RasterStudioAiManager& Get();

    RasterStudioAiManager() = default;
    ~RasterStudioAiManager();

    RasterStudioAiManager(const RasterStudioAiManager&) = delete;
    RasterStudioAiManager& operator=(const RasterStudioAiManager&) = delete;

    void SetRuntimeDirectory(std::filesystem::path runtimeWebAppDir);
    std::filesystem::path GetRuntimeDirectory() const;

    AiModelStatus GetStatus() const;

    bool StartInstallBackgroundRemoval(std::function<void()> onUpdated = {});
    bool StartInstallInpaint(std::function<void()> onUpdated = {});
    bool StartInstallCustomBackgroundModel(std::string url, std::function<void()> onUpdated = {});
    bool RemoveModels(std::string& outError);
    void CancelAndJoin();

  private:
    bool StartJob(std::function<void(const std::atomic<bool>&)> work, std::function<void()> onUpdated);
    void SetJobState(AiInstallState state, std::string message, const std::function<void()>& onUpdated);

    mutable std::mutex m_Mutex;
    std::filesystem::path m_RuntimeDir;
    AiInstallState m_State = AiInstallState::Idle;
    std::string m_StatusMessage;
    std::atomic<bool> m_Cancel{false};
    std::thread m_Worker;
};

} // namespace GameEngine::RasterStudio
