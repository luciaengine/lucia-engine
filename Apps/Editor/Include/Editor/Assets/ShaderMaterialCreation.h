#pragma once

#include <filesystem>
#include <string>

namespace GameEngine
{
class AssetManager;

namespace Editor
{
class UndoRedoService;

/// Outcome of creating a material asset bound to an existing shader file.
struct CreateMaterialFromShaderResult
{
    std::filesystem::path materialPath;
    std::string error;

    bool ok() const { return !materialPath.empty() && error.empty(); }
};

/// True when \p path has a shader extension that a material can reference as its surface shader.
bool IsShaderAssetPath(const std::filesystem::path& path);

/// Creates a sibling `.material` file in \p shaderPath's directory wired to \p shaderPath
/// (both sibling file name and resolved asset GUID when available).
/// When \p undo is provided, the creation is recorded as an undoable editor command.
CreateMaterialFromShaderResult CreateMaterialFromShaderFile(
    const std::filesystem::path& shaderPath,
    UndoRedoService* undo = nullptr,
    AssetManager* assets = nullptr);

} // namespace Editor
} // namespace GameEngine
