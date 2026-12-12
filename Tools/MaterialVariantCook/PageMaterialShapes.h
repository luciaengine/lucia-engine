#pragma once

// The material shapes a web page registers for its three.js materials
// (Apps/WebLibrary PageRenderResources). A page builds its documents at run time and the web
// runtime compiles no shader, so the cook makes one target for each shape. The variant key of a
// shape comes from its surface, its lobes, its alpha mode and its blend composite, not from its
// values or textures. The opaque and mask standard shapes are the imported mesh targets
// (kImportedMeshMaterialTargets). The opaque unlit shape composes as the unlit placeholder target,
// but cooks here too, because a page's unlit lines and points carry vertex colours: every page shape
// cooks the vertex-colour rows, and the placeholder cooks none.

#include "MeshVariantTable.h"

#include "Engine/Rendering/ModelMaterialBridge.h"
#include "Rendering/Materials/MaterialBlend/MaterialBlend.h"

#include <cstdint>
#include <optional>
#include <span>

namespace GameEngine::Tools::MaterialCook
{

enum class PageSurface : uint8_t
{
    StandardPbr,
    Unlit,
};

// The variants a material on a page mesh is asked for: the base variant, the colour pass
// with and without IBL, the IBL colour pass under a scene's fog, and depth, each with and
// without tangents and skinning.
inline const VariantRequest kPageMeshVariants[] = {
    {"base", MaterialKeyword::None, VertexAttributeFlags::StandardMesh},
    {"forward-color", kForwardColor, VertexAttributeFlags::StandardMesh},
    {"forward-color+tangent", kForwardColor, VertexAttributeFlags::StandardMeshWithTangent},
    {"forward-color-ibl", kForwardColorIbl, VertexAttributeFlags::StandardMesh},
    {"forward-color-ibl+tangent", kForwardColorIbl, VertexAttributeFlags::StandardMeshWithTangent},
    {"forward-color-ibl-fog", kForwardColorIblFog, VertexAttributeFlags::StandardMesh},
    {"forward-color-ibl-fog+tangent", kForwardColorIblFog, VertexAttributeFlags::StandardMeshWithTangent},
    {"depth", kDepth, VertexAttributeFlags::StandardMesh},
    {"depth+tangent", kDepth, VertexAttributeFlags::StandardMeshWithTangent},
    {"forward-color+skin", kForwardColor, VertexAttributeFlags::SkinnedMesh},
    {"forward-color+skin+tangent", kForwardColor, VertexAttributeFlags::SkinnedMeshWithTangent},
    {"forward-color-ibl+skin", kForwardColorIbl, VertexAttributeFlags::SkinnedMesh},
    {"forward-color-ibl+skin+tangent", kForwardColorIbl, VertexAttributeFlags::SkinnedMeshWithTangent},
    {"forward-color-ibl-fog+skin", kForwardColorIblFog, VertexAttributeFlags::SkinnedMesh},
    {"forward-color-ibl-fog+skin+tangent", kForwardColorIblFog, VertexAttributeFlags::SkinnedMeshWithTangent},
    {"depth+skin", kDepth, VertexAttributeFlags::SkinnedMesh},
    {"depth+skin+tangent", kDepth, VertexAttributeFlags::SkinnedMeshWithTangent},
};

// A transmissive material also casts its tinted shadow: the transmittance cascade draws it with
// DepthOnlyTransmissionColor (ChooseDepthHeadPipeline).
constexpr MaterialKeyword kDepthTint = kDepth | MaterialKeyword::DepthOnlyTransmissionColor;
inline const VariantRequest kPageTransmissiveMeshVariants[] = {
    {"base", MaterialKeyword::None, VertexAttributeFlags::StandardMesh},
    {"forward-color", kForwardColor, VertexAttributeFlags::StandardMesh},
    {"forward-color+tangent", kForwardColor, VertexAttributeFlags::StandardMeshWithTangent},
    {"forward-color-ibl", kForwardColorIbl, VertexAttributeFlags::StandardMesh},
    {"forward-color-ibl+tangent", kForwardColorIbl, VertexAttributeFlags::StandardMeshWithTangent},
    {"forward-color-ibl-fog", kForwardColorIblFog, VertexAttributeFlags::StandardMesh},
    {"forward-color-ibl-fog+tangent", kForwardColorIblFog, VertexAttributeFlags::StandardMeshWithTangent},
    {"depth", kDepth, VertexAttributeFlags::StandardMesh},
    {"depth+tangent", kDepth, VertexAttributeFlags::StandardMeshWithTangent},
    {"depth-tint", kDepthTint, VertexAttributeFlags::StandardMesh},
    {"depth-tint+tangent", kDepthTint, VertexAttributeFlags::StandardMeshWithTangent},
    {"forward-color+skin", kForwardColor, VertexAttributeFlags::SkinnedMesh},
    {"forward-color+skin+tangent", kForwardColor, VertexAttributeFlags::SkinnedMeshWithTangent},
    {"forward-color-ibl+skin", kForwardColorIbl, VertexAttributeFlags::SkinnedMesh},
    {"forward-color-ibl+skin+tangent", kForwardColorIbl, VertexAttributeFlags::SkinnedMeshWithTangent},
    {"forward-color-ibl-fog+skin", kForwardColorIblFog, VertexAttributeFlags::SkinnedMesh},
    {"forward-color-ibl-fog+skin+tangent", kForwardColorIblFog, VertexAttributeFlags::SkinnedMeshWithTangent},
    {"depth+skin", kDepth, VertexAttributeFlags::SkinnedMesh},
    {"depth+skin+tangent", kDepth, VertexAttributeFlags::SkinnedMeshWithTangent},
    {"depth-tint+skin", kDepthTint, VertexAttributeFlags::SkinnedMesh},
    {"depth-tint+skin+tangent", kDepthTint, VertexAttributeFlags::SkinnedMeshWithTangent},
};

struct PageMaterialShape
{
    const char* Name;
    PageSurface Surface;
    Engine::Renderer::PhysicalLobes Lobes;
    MaterialAlphaMode AlphaMode;
    std::span<const VariantRequest> Rows;
};

// A blended shape cooks once per BlendComposite, because each composite adds its own keyword
// (ApplyAlphaModeKeywords). The blend state of each entry is one that classifies as the composite.
struct PageBlendComposite
{
    const char* Suffix;
    std::optional<MaterialBlendState> Blend;
};

inline const PageBlendComposite kPageBlendComposites[] = {
    {"", std::nullopt},
    {"-premultiplied", MaterialBlendState{MaterialBlendFactor::One, MaterialBlendFactor::OneMinusSrcAlpha}},
    {"-additive", MaterialBlendState{MaterialBlendFactor::SrcAlpha, MaterialBlendFactor::One}},
    {"-multiply", MaterialBlendState{MaterialBlendFactor::Zero, MaterialBlendFactor::SrcColor}},
    {"-other", MaterialBlendState{MaterialBlendFactor::Zero, MaterialBlendFactor::OneMinusSrcColor}},
};

// A transmissive material that blends draws opaque (DeriveRenderedAlphaMode), so it has no blend shape.
inline const PageMaterialShape kPageMaterialShapes[] = {
    {"page-pbr-blend", PageSurface::StandardPbr, Engine::Renderer::PhysicalLobes::None, MaterialAlphaMode::Blend,
     kPageMeshVariants},
    {"page-unlit", PageSurface::Unlit, Engine::Renderer::PhysicalLobes::None, MaterialAlphaMode::Opaque,
     kPageMeshVariants},
    {"page-unlit-mask", PageSurface::Unlit, Engine::Renderer::PhysicalLobes::None, MaterialAlphaMode::Mask,
     kPageMeshVariants},
    {"page-unlit-blend", PageSurface::Unlit, Engine::Renderer::PhysicalLobes::None, MaterialAlphaMode::Blend,
     kPageMeshVariants},
    {"page-layered", PageSurface::StandardPbr, Engine::Renderer::PhysicalLobes::Layered, MaterialAlphaMode::Opaque,
     kPageMeshVariants},
    {"page-layered-mask", PageSurface::StandardPbr, Engine::Renderer::PhysicalLobes::Layered, MaterialAlphaMode::Mask,
     kPageMeshVariants},
    {"page-layered-blend", PageSurface::StandardPbr, Engine::Renderer::PhysicalLobes::Layered,
     MaterialAlphaMode::Blend, kPageMeshVariants},
    {"page-transmissive", PageSurface::StandardPbr, Engine::Renderer::PhysicalLobes::Transmissive,
     MaterialAlphaMode::Opaque, kPageTransmissiveMeshVariants},
    {"page-transmissive-mask", PageSurface::StandardPbr, Engine::Renderer::PhysicalLobes::Transmissive,
     MaterialAlphaMode::Mask, kPageTransmissiveMeshVariants},
};

} // namespace GameEngine::Tools::MaterialCook
