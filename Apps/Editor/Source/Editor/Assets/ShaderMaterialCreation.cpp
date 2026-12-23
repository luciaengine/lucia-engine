#include "Editor/Assets/ShaderMaterialCreation.h"

#include "Assets/AssetCreation.h"
#include "Assets/AssetManager.h"
#include "Assets/AssetRegistry.h"
#include "Assets/MaterialAsset.h"
#include "Rendering/Materials/MaterialDocument.h"
#include "Types/PathUtils.h"
#include "Types/StringUtils.h"

#include <nlohmann/json.hpp>
#include <system_error>

namespace GameEngine::Editor
{

bool IsShaderAssetPath(const std::filesystem::path& path)
{
    if (path.empty())
        return false;

    const std::string ext = ToLowerAscii(path.extension().string());
    return ext == ".glsl" || ext == ".hlsl" || ext == ".shader" || ext == ".shadergraph";
}

CreateMaterialFromShaderResult CreateMaterialFromShaderFile(
    const std::filesystem::path& shaderPath,
    UndoRedoService* undo,
    AssetManager* assets)
{
    CreateMaterialFromShaderResult out{};
    if (shaderPath.empty())
    {
        out.error = "Shader path is empty.";
        return out;
    }

    if (!IsShaderAssetPath(shaderPath))
    {
        out.error = "Selected file is not a supported shader asset.";
        return out;
    }

    std::error_code ec;
    if (!std::filesystem::exists(shaderPath, ec) || std::filesystem::is_directory(shaderPath, ec))
    {
        out.error = "Shader file does not exist on disk.";
        return out;
    }

    const std::filesystem::path dir = shaderPath.parent_path();
    const std::string stem = PathToUtf8(shaderPath.stem());
    const std::string baseName = stem.empty() ? std::string("NewMaterial") : stem;

    MaterialDocument doc = MaterialDocument::CreateDefaultPBR(baseName);
    doc.surfaceShader = PathToUtf8(shaderPath.filename());

    if (assets)
    {
        GUID shaderGuid = assets->ResolveAssetGuid(shaderPath);
        if (shaderGuid.IsNull())
            shaderGuid = assets->GetRegistry().GetAssetGUID(shaderPath);
        if (!shaderGuid.IsNull())
            doc.surfaceShaderGuid = shaderGuid.ToString();
    }

    const AssetFileResult created = CreateAssetFile(
        dir,
        baseName,
        ".material",
        [&doc](const std::string& resolvedStem) {
            MaterialDocument copy = doc;
            copy.materialName = resolvedStem;
            return SerializeMaterialDocument(copy).dump(2) + "\n";
        },
        "Create Material from Shader",
        undo,
        assets);

    if (created.path.empty())
    {
        out.error = "Failed to create material file in shader directory.";
        return out;
    }

    out.materialPath = created.path;
    return out;
}

} // namespace GameEngine::Editor
