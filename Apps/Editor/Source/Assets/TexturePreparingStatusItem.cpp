#include "Assets/TexturePreparingStatusItem.h"

#include "Assets/AssetManager.h"
#include "Assets/TextureCookActivity.h"
#include "Core/Engine.h"
#include "Engine/Rendering/MaterialSystem.h"
#include "Engine/Rendering/RenderServices.h"
#include "Engine/Rendering/TextureService.h"

#include <algorithm>
#include <utility>

namespace GameEngine::Editor
{
namespace
{
std::string TextureCountText(size_t count)
{
    return count == 1 ? std::string("1 texture") : std::to_string(count) + " textures";
}

std::string ShaderCountText(size_t count)
{
    return count == 1 ? std::string("1 shader") : std::to_string(count) + " shaders";
}
} // namespace

TexturePreparingCounts ReadTexturePreparingCounts()
{
    TexturePreparingCounts counts;
    EngineCore& engine = EngineCore::GetInstance();
    if (AssetManager* assets = engine.TryGetAssetManager())
        counts.Cooking = assets->GetTextureCookActivity().CookingCount();
    if (Engine::Renderer::RenderServices* renderServices = engine.GetRenderServices())
    {
        counts.AwaitedByMaterials = renderServices->Textures().PendingMaterialTextureCount();
        const auto prewarm = renderServices->Materials().GetPrewarmProgress();
        counts.ShadersCompiling =
            prewarm.submitted > prewarm.completed ? static_cast<size_t>(prewarm.submitted - prewarm.completed) : 0u;
    }
    return counts;
}

StatusBarItemDisplay TexturePreparingStatusDisplay(const TexturePreparingCounts& counts)
{
    const size_t preparing = std::max(counts.Cooking, counts.AwaitedByMaterials);
    const size_t shaders = counts.ShadersCompiling;
    if (preparing == 0 && shaders == 0)
        return {};
    if (preparing > 0 && shaders == 0)
    {
        const std::string textures = TextureCountText(preparing);
        return {"Preparing " + textures, textures + " still preparing; clears when done"};
    }
    if (preparing == 0 && shaders > 0)
    {
        const std::string shaderText = ShaderCountText(shaders);
        return {"Compiling " + shaderText, shaderText + " still compiling; clears when done"};
    }
    const std::string textures = TextureCountText(preparing);
    const std::string shaderText = ShaderCountText(shaders);
    return {"Preparing " + textures + ", " + shaderText,
            textures + " preparing and " + shaderText + " compiling; clears when done"};
}

StatusBarItem MakeTexturePreparingStatusItem(std::function<TexturePreparingCounts()> counts)
{
    return StatusBarItem{"TexturesPreparing",
                         [counts = std::move(counts)]() { return TexturePreparingStatusDisplay(counts()); }};
}

void RegisterTexturePreparingStatusItem(StatusBarItemRegistry& registry)
{
    registry.Register(MakeTexturePreparingStatusItem(&ReadTexturePreparingCounts));
}

} // namespace GameEngine::Editor
