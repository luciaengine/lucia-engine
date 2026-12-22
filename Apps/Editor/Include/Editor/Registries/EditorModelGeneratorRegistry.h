#pragma once

#include <atomic>
#include <chrono>
#include <filesystem>
#include <memory>
#include <mutex>
#include <string>
#include <vector>

namespace GameEngine::Editor
{
/// Request passed to a registered 3D model generation provider (for example Tripo Studio).
struct ModelGenerationRequest
{
    std::string Prompt;
    /// Resolved absolute path to a reference image, or empty for prompt-only generation.
    std::filesystem::path ReferenceImage;
    std::filesystem::path ProjectRoot;
    std::filesystem::path AssetRoot;
    /// Optional preferred file stem for the imported model.
    std::string OutputName;
    /// "Standard" or "Low-Poly".
    std::string Topology;
    /// "None" or "Auto-Rig".
    std::string Rigging;
    /// "None", "Idle", "Walk", "Run", or "Jump".
    std::string Animation;
    /// "GLB" or "FBX".
    std::string Format;
};

/// State of an in-flight asynchronous 3D model generation task.
struct PendingModelGeneration
{
    std::string TaskId;
    /// "Generate", "LowPoly", "Rig", "Animate", or "Export".
    std::string Stage;
    std::string ModelId;
    std::string ExportId;
    std::vector<std::string> AnimationTaskIds;
    std::string OutputName;
    std::string Topology;
    std::string Rigging;
    std::string Animation;
    std::string Format;
    /// Human-readable status text shown in the AI Board while polling.
    std::string StatusDetail;
    std::chrono::steady_clock::time_point Deadline{};
    std::chrono::steady_clock::time_point NextQuery{};
};

/// Outcome of starting or polling a 3D model generation task.
struct ModelGenerationResult
{
    /// Project-relative path to the imported model (for example Assets/Tripo/Hero.glb).
    std::filesystem::path RelativeFile;
    std::string Error;
    PendingModelGeneration Pending{};
};

/// Optional package provider that generates 3D models asynchronously without coupling Apps/Editor
/// to any specific package.
class IModelGeneratorProvider
{
public:
    virtual ~IModelGeneratorProvider() = default;

    virtual std::string DisplayName() const = 0;
    /// Empty when ready to generate; otherwise an actionable message naming the fix.
    virtual std::string CheckAvailability() const = 0;
    /// Submits a 3D generation request. Runs on a blocking job channel.
    virtual ModelGenerationResult StartGeneration(const ModelGenerationRequest& request,
                                                  const std::atomic<bool>& cancel) = 0;
    /// Polls an in-flight task and imports the model when done. Runs on a blocking job channel.
    virtual ModelGenerationResult PollGeneration(PendingModelGeneration pending,
                                                 const std::filesystem::path& projectRoot,
                                                 const std::filesystem::path& assetRoot,
                                                 const std::atomic<bool>& cancel) = 0;
    /// Registers an imported model with the editor asset registry on the main thread.
    virtual void RegisterImportedAsset(const std::filesystem::path& /*absolutePath*/) {}
};

/// Process-wide registry for the active 3D model generator provider. Thread-safe.
class EditorModelGeneratorRegistry
{
public:
    static EditorModelGeneratorRegistry& Get();

    void RegisterProvider(std::shared_ptr<IModelGeneratorProvider> provider);
    void UnregisterProvider(const IModelGeneratorProvider* provider);
    std::shared_ptr<IModelGeneratorProvider> GetProvider() const;

private:
    EditorModelGeneratorRegistry() = default;

    mutable std::mutex m_Mutex;
    std::shared_ptr<IModelGeneratorProvider> m_Provider;
};
} // namespace GameEngine::Editor
