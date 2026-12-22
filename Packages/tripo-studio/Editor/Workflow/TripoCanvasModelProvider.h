#pragma once

#include "Editor/Registries/EditorModelGeneratorRegistry.h"

#include <functional>

namespace GameEngine::TripoStudio
{
class TripoConnection;

/// AI Board 3D model generator backed by Lucia Engine's Tripo Studio MCP connection.
class TripoCanvasModelProvider final : public Editor::IModelGeneratorProvider
{
public:
    using RegisterAssetFn = std::function<void(const std::filesystem::path& absolutePath)>;

    explicit TripoCanvasModelProvider(TripoConnection& connection, RegisterAssetFn registerAsset = {});

    std::string DisplayName() const override;
    std::string CheckAvailability() const override;
    Editor::ModelGenerationResult StartGeneration(const Editor::ModelGenerationRequest& request,
                                                  const std::atomic<bool>& cancel) override;
    Editor::ModelGenerationResult PollGeneration(Editor::PendingModelGeneration pending,
                                                 const std::filesystem::path& projectRoot,
                                                 const std::filesystem::path& assetRoot,
                                                 const std::atomic<bool>& cancel) override;
    void RegisterImportedAsset(const std::filesystem::path& absolutePath) override;

private:
    TripoConnection& m_Connection;
    RegisterAssetFn m_RegisterAsset;
};
} // namespace GameEngine::TripoStudio
