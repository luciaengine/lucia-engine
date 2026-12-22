#include "CanvasImageGenerator.h"

#include "Panels/LucAiCanvas/CanvasWorkflow/CanvasWorkflow.h"
#include "Editor/Registries/EditorModelGeneratorRegistry.h"

namespace GameEngine::Editor::LucAi
{
namespace
{
constexpr auto kMissingProviderError =
    "Enable the Tripo Studio package and sign in under Settings > Tripo Studio to generate 3D models.";
} // namespace

std::string ModelBackendDisplayName()
{
    if (const auto provider = EditorModelGeneratorRegistry::Get().GetProvider())
        return provider->DisplayName();
    return "Tripo Studio";
}

std::string ModelBackendConfigurationError()
{
    const auto provider = EditorModelGeneratorRegistry::Get().GetProvider();
    if (!provider)
        return kMissingProviderError;
    return provider->CheckAvailability();
}

GenerationResult GenerateCanvasModel(const GenerationTask& task, const std::filesystem::path& projectRoot,
                                     const std::atomic<bool>& cancel)
{
    if (cancel.load())
        return {{}, "Stopped."};
    const auto provider = EditorModelGeneratorRegistry::Get().GetProvider();
    if (!provider)
        return {{}, kMissingProviderError};

    ModelGenerationRequest request;
    request.Prompt = task.Prompt;
    request.ProjectRoot = projectRoot;
    request.AssetRoot = projectRoot / "Assets";
    request.OutputName = task.TaskName;
    request.Topology = task.ModelTopology;
    request.Rigging = task.ModelRigging;
    request.Animation = task.ModelAnimation;
    request.Format = task.ModelFormat;
    if (!task.Reference.empty())
    {
        request.ReferenceImage = ResolveCanvasReference(projectRoot, task.Reference);
        if (request.ReferenceImage.empty())
            return {{}, "Reference image unavailable. Choose a PNG, JPEG, or WebP under Assets."};
    }

    auto outcome = provider->StartGeneration(request, cancel);
    return {std::move(outcome.RelativeFile), std::move(outcome.Error), {}, std::move(outcome.Pending)};
}

GenerationResult CheckCanvasModel(PendingModelGeneration pending, const std::filesystem::path& projectRoot,
                                  const std::atomic<bool>& cancel)
{
    if (cancel.load())
        return {{}, "Stopped locally. Tripo Studio may continue generating online."};
    const auto provider = EditorModelGeneratorRegistry::Get().GetProvider();
    if (!provider)
        return {{}, kMissingProviderError};

    auto outcome = provider->PollGeneration(std::move(pending), projectRoot, projectRoot / "Assets", cancel);
    return {std::move(outcome.RelativeFile), std::move(outcome.Error), {}, std::move(outcome.Pending)};
}

void RegisterImportedCanvasModel(const std::filesystem::path& absolutePath)
{
    if (absolutePath.empty())
        return;
    if (const auto provider = EditorModelGeneratorRegistry::Get().GetProvider())
        provider->RegisterImportedAsset(absolutePath);
}
} // namespace GameEngine::Editor::LucAi
