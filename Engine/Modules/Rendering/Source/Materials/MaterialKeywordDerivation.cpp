#include "Rendering/Materials/MaterialKeywordDerivation.h"

#include "Rendering/Materials/MaterialBlend/MaterialBlendComposite.h"
#include "Rendering/Materials/MaterialBuildContext.h"
#include "Rendering/Materials/MaterialDocument.h"
#include "Rendering/Materials/Shader/ShaderCapabilityDetector.h"
#include "Rendering/Materials/Shader/ShaderComposer.h"
#include "Rendering/Materials/Shader/ShaderVariantKey.h"
#include "Shader/ShaderSourceCache.h"

#include <algorithm>
#include <variant>

namespace GameEngine::Rendering
{

namespace
{
// Hex tiling as the standard surface reads it: on when the hexTiling lane is at least 0.5.
// Documents author it as a float; the registry lands a bool or an int as 1 or 0.
bool IsHexTilingOn(const MaterialDocument& doc)
{
    const auto it = doc.properties.find("hexTiling");
    if (it == doc.properties.end())
        return false;
    if (const float* value = std::get_if<float>(&it->second))
        return *value >= 0.5f;
    if (const int32_t* value = std::get_if<int32_t>(&it->second))
        return *value >= 1;
    if (const bool* value = std::get_if<bool>(&it->second))
        return *value;
    return false;
}

bool DeclaresHeightMap(const std::vector<std::pair<std::string, uint8_t>>& slots)
{
    return std::any_of(slots.begin(), slots.end(),
                       [](const auto& slot) { return slot.first == kParallaxHeightMapSlot; });
}

// True when the authored surface is a shader graph that emits ModifyVertex. Reads and parses
// through the shader source cache so repeated material registrations and variant builds avoid
// redundant disk reads and tag parsing.
bool SurfaceIsGraphVertexModifier(const std::string& surfaceShader, const std::filesystem::path& materialDir,
                                  const MaterialBuildContext& context)
{
    if (surfaceShader.empty())
        return false;
    const std::filesystem::path surfacePath =
        ShaderComposer::ResolveSurfaceShaderPath(surfaceShader, materialDir, context);
    return ShaderSourceCache::Get().IsGraphVertexModifier(surfacePath, ShaderSourceCache::NormalizedKey(surfacePath));
}
} // namespace

void ApplyVertexModifierKeyword(ShaderVariantKey& key,
                                const MaterialDocument& doc,
                                const std::filesystem::path& materialDir,
                                const MaterialBuildContext& context)
{
    key.materialKeywords =
        key.materialKeywords & ~(MaterialKeyword::HasVertexMod | MaterialKeyword::HasVertexOutputMod);

    if (doc.vertexModifier.empty())
    {
        if (SurfaceIsGraphVertexModifier(doc.surfaceShader, materialDir, context))
            key.materialKeywords |= MaterialKeyword::HasVertexMod;
        return;
    }

    const std::filesystem::path modifierPath =
        ShaderComposer::ResolveShaderReference(doc.vertexModifier, materialDir, context);
    const ShaderCapability caps =
        ShaderSourceCache::Get().Capabilities(modifierPath, ShaderSourceCache::NormalizedKey(modifierPath));

    key.materialKeywords |= HasCapability(caps, ShaderCapability::VertexOutputModifier)
                                ? MaterialKeyword::HasVertexOutputMod
                                : MaterialKeyword::HasVertexMod;
}

void ApplySurfaceLightOcclusionKeyword(ShaderVariantKey& key,
                                       const std::string& surfaceRef,
                                       const std::filesystem::path& materialDir,
                                       const MaterialBuildContext& context)
{
    key.materialKeywords = key.materialKeywords & ~MaterialKeyword::SurfaceLightOcclusion;
    if (surfaceRef.empty())
        return;
    const std::filesystem::path surfacePath = ShaderComposer::ResolveShaderReference(surfaceRef, materialDir, context);
    if (HasCapability(ShaderSourceCache::Get().Capabilities(surfacePath, ShaderSourceCache::NormalizedKey(surfacePath)),
                      ShaderCapability::PrimaryLightOcclusion))
        key.materialKeywords |= MaterialKeyword::SurfaceLightOcclusion;
}

void ApplyAlphaModeKeywords(ShaderVariantKey& key, MaterialAlphaMode alphaMode,
                            const std::optional<MaterialBlendState>& blend)
{
    if (alphaMode == MaterialAlphaMode::Mask)
        key.materialKeywords |= MaterialKeyword::AlphaTest;
    if (alphaMode != MaterialAlphaMode::Blend)
        return;
    key.materialKeywords |= MaterialKeyword::AlphaBlend;
    switch (ClassifyBlendComposite(blend))
    {
    case BlendComposite::Over:
        break;
    case BlendComposite::PremultipliedOver:
        key.materialKeywords |= MaterialKeyword::PremultipliedBlend;
        break;
    case BlendComposite::AdditiveStraight:
    case BlendComposite::AdditivePremultiplied:
    case BlendComposite::AdditiveOther:
        key.materialKeywords |= MaterialKeyword::AdditiveBlend;
        break;
    case BlendComposite::Multiply:
        key.materialKeywords |= MaterialKeyword::MultiplyBlend;
        break;
    case BlendComposite::Other:
        key.materialKeywords |= MaterialKeyword::UnfoggedBlend;
        break;
    }
}

ParallaxRefusal ApplyParallaxKeyword(ShaderVariantKey& key,
                                     const MaterialDocument& doc,
                                     const std::vector<std::pair<std::string, uint8_t>>* surfaceSlots)
{
    key.materialKeywords =
        key.materialKeywords & ~(MaterialKeyword::Parallax | MaterialKeyword::ParallaxSilhouette);

    const auto binding = doc.textures.find(kParallaxHeightMapSlot);
    if (binding == doc.textures.end() || binding->second.empty() || !surfaceSlots)
        return ParallaxRefusal::None;
    if (!DeclaresHeightMap(*surfaceSlots))
        return ParallaxRefusal::SurfaceHasNoHeightMap;
    if (IsHexTilingOn(doc))
        return ParallaxRefusal::HexTiling;

    key.materialKeywords |= MaterialKeyword::Parallax;
    if (const auto sil = doc.properties.find("reliefSilhouette"); sil != doc.properties.end())
    {
        bool enabled = false;
        if (const auto* f = std::get_if<float>(&sil->second))
            enabled = *f > 0.5f;
        else if (const auto* i = std::get_if<int32_t>(&sil->second))
            enabled = *i > 0;
        else if (const auto* b = std::get_if<bool>(&sil->second))
            enabled = *b;
        if (enabled)
            key.materialKeywords |= MaterialKeyword::ParallaxSilhouette;
    }
    return ParallaxRefusal::None;
}

std::string DescribeParallaxRefusal(ParallaxRefusal refusal, const std::string& surfaceName)
{
    switch (refusal)
    {
    case ParallaxRefusal::SurfaceHasNoHeightMap:
        return surfaceName + " does not use a Height map; bind it on a Standard PBR material";
    case ParallaxRefusal::HexTiling:
        return "Parallax cannot combine with hex tiling: turn Hex Tiling off, or remove the Height map";
    case ParallaxRefusal::None:
        break;
    }
    return {};
}

MaterialKeyword NarrowColorPassKeywords(MaterialKeyword materialKeywords, MaterialKeyword passKeywords,
                                        const ShaderCompileTarget& target)
{
    constexpr MaterialKeyword parallaxDepth = MaterialKeyword::ParallaxDepthOffset |
                                              MaterialKeyword::ParallaxDepthFromPrepass |
                                              MaterialKeyword::ParallaxPrepassDepthMultisample |
                                              MaterialKeyword::ParallaxDepthTolerance;
    // A surface shaded along the view ray writes its depth or tests at it, and never reads the prepass's.
    constexpr MaterialKeyword depthAlongRay =
        MaterialKeyword::ParallaxDepthOffset | MaterialKeyword::ParallaxDepthTolerance;
    if (!HasKeyword(materialKeywords, MaterialKeyword::Parallax))
    {
        const MaterialKeyword kept = HasKeyword(materialKeywords, MaterialKeyword::SurfaceShadesAlongRay)
                                         ? depthAlongRay
                                         : MaterialKeyword::None;
        passKeywords = passKeywords & ~(MaterialKeyword::ParallaxStepsView | (parallaxDepth & ~kept));
    }
    if (target.Compatibility)
        passKeywords = passKeywords & ~parallaxDepth;
    if (!HasKeyword(materialKeywords, MaterialKeyword::AlphaBlend) &&
        !HasKeyword(materialKeywords, MaterialKeyword::Transmission))
        passKeywords = passKeywords & ~MaterialKeyword::VolumetricFog;
    if (!HasKeyword(materialKeywords, MaterialKeyword::AlphaBlend))
        passKeywords = passKeywords & ~MaterialKeyword::VolumetricClouds;
    return passKeywords;
}

} // namespace GameEngine::Rendering
