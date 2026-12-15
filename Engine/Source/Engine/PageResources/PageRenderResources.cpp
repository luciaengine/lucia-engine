#include "Engine/PageResources/PageRenderResources.h"

#include "Engine/PageResources/PageErrors.h"

#include "Assets/ModelAsset.h"
#include "Components/Rendering/LightPhotometry.h"
#include "Components/Rendering/MorphTargetWeights.h"
#include "Engine/Rendering/Material.h"
#include "Engine/Rendering/MaterialRegistry.h"
#include "Engine/Rendering/MeshGPURegistry.h"
#include "Engine/Rendering/ModelMaterialBridge.h"
#include "Engine/Rendering/RenderServices.h"
#include "Engine/Rendering/TextureService.h"
#include "Mathematics/Vector3.h"
#include "Rendering/Core/Device.h"
#include "Rendering/Materials/MaterialBlend/MaterialBlend.h"
#include "Rendering/Materials/MaterialDocument.h"
#include "Types/StringId.h"

#include <algorithm>
#include <cmath>
#include <format>
#include <limits>
#include <optional>
#include <span>

namespace GameEngine::PageResources
{

namespace
{

constexpr uint32_t kAlphaModeCount = 3;
constexpr StringId kBaseColorName = HashStringId("baseColor");
constexpr StringId kAlphaCutoffName = HashStringId("alphaCutoff");
constexpr StringId kMetallicName = HashStringId("metallic");
constexpr StringId kRoughnessName = HashStringId("roughness");
constexpr StringId kEmissiveName = HashStringId("emissive");
constexpr StringId kEmissionLuminanceName = HashStringId("emissionLuminance");
constexpr StringId kSpecularIorName = HashStringId("specularIor");
constexpr StringId kSpecularWeightName = HashStringId("specularWeight");
constexpr StringId kSpecularColorName = HashStringId("specularColor");
constexpr StringId kClearCoatName = HashStringId("clearCoat");
constexpr StringId kClearCoatRoughnessName = HashStringId("clearCoatRoughness");
constexpr StringId kSheenColorName = HashStringId("sheenColor");
constexpr StringId kSheenRoughnessName = HashStringId("sheenRoughness");
constexpr StringId kThinFilmWeightName = HashStringId("thinFilmWeight");
constexpr StringId kThinFilmIorName = HashStringId("thinFilmIor");
constexpr StringId kThinFilmThicknessName = HashStringId("thinFilmThickness");
constexpr StringId kAnisotropyName = HashStringId("anisotropy");
constexpr StringId kAnisotropyRotationName = HashStringId("anisotropyRotation");
constexpr StringId kTransmissionWeightName = HashStringId("transmissionWeight");
constexpr StringId kTransmissionColorName = HashStringId("transmissionColor");
constexpr StringId kRefractionDistanceName = HashStringId("refractionDistance");
constexpr StringId kAttenuationColorName = HashStringId("attenuationColor");
constexpr StringId kAttenuationDistanceName = HashStringId("attenuationDistance");
constexpr uint32_t kShadingCount = 4;
constexpr uint8_t kBlendFactorCount = 15;
constexpr uint8_t kBlendOpCount = 5;
/// The material texture name of each PageTextureSlot.
constexpr std::array<StringId, kPageTextureSlotCount> kSlotNames = {
    HashStringId("albedoMap"), HashStringId("normalMap"), HashStringId("metallicRoughnessMap"),
    HashStringId("emissiveMap"), HashStringId("aoMap")};
constexpr std::array<float, 8> kIdentityTransform = {1.0f, 0.0f, 0.0f, 0.0f, 0.0f, 1.0f, 0.0f, 0.0f};
constexpr uint32_t kWrapCount = 3;
constexpr uint32_t kFilterCount = 3;

bool AllFinite(const float* values, size_t count)
{
    return std::all_of(values, values + count, [](float v) { return std::isfinite(v); });
}

bool IsZeroDelta(const float* delta)
{
    return delta[0] == 0.0f && delta[1] == 0.0f && delta[2] == 0.0f;
}

/// Morph target `target` of `data`: the vertices whose position or normal delta is not zero.
MorphTarget BuildMorphTarget(const PageMeshData& data, uint32_t target)
{
    MorphTarget morph;
    const size_t first = static_cast<size_t>(target) * data.VertexCount * 3u;
    const float* positions = data.MorphPositions + first;
    const float* normals = data.MorphNormals ? data.MorphNormals + first : nullptr;
    for (uint32_t vertex = 0; vertex < data.VertexCount; ++vertex)
    {
        const float* position = positions + vertex * 3u;
        const float* normal = normals ? normals + vertex * 3u : nullptr;
        if (IsZeroDelta(position) && (!normal || IsZeroDelta(normal)))
            continue;
        morph.VertexIndices.push_back(vertex);
        morph.PositionDeltas.insert(morph.PositionDeltas.end(), position, position + 3);
        if (normal)
            morph.NormalDeltas.insert(morph.NormalDeltas.end(), normal, normal + 3);
    }
    return morph;
}

Mesh BuildMesh(const PageMeshData& data)
{
    Mesh mesh;
    mesh.Name = "PageMesh";
    mesh.PrimitiveTopology = data.Topology;
    mesh.Vertices.resize(data.VertexCount);
    for (uint32_t i = 0; i < data.VertexCount; ++i)
    {
        Vertex& vertex = mesh.Vertices[i];
        std::copy_n(data.Positions + i * 3u, 3, vertex.Position);
        std::copy_n(data.Normals + i * 3u, 3, vertex.Normal);
        if (data.TexCoords)
            std::copy_n(data.TexCoords + i * 2u, 2, vertex.TexCoords);
        if (data.Tangents)
            std::copy_n(data.Tangents + i * 4u, 4, vertex.Tangent);
        else
            std::fill_n(vertex.Tangent, 3, 0.0f);
    }
    if (data.Indices)
        mesh.Indices.assign(data.Indices, data.Indices + data.IndexCount);
    else
    {
        mesh.Indices.resize(data.VertexCount);
        for (uint32_t i = 0; i < data.VertexCount; ++i)
            mesh.Indices[i] = i;
    }
    const size_t fourPerVertex = static_cast<size_t>(data.VertexCount) * 4u;
    if (data.Colors)
        mesh.Color0.assign(data.Colors, data.Colors + fourPerVertex);
    if (data.Joints)
    {
        mesh.Skinned = true;
        mesh.Joints0.assign(data.Joints, data.Joints + fourPerVertex);
        mesh.Weights0.assign(data.Weights, data.Weights + fourPerVertex);
    }
    for (uint32_t target = 0; target < data.MorphCount; ++target)
        mesh.MorphTargets.push_back(BuildMorphTarget(data, target));
    // A normal map reads the tangent frame, so a textured mesh without tangents gets generated ones.
    if (data.TexCoords && !data.Tangents && data.Topology == MeshPrimitiveTopology::Triangles)
        GenerateMeshTangents(mesh);

    std::fill_n(mesh.MinBounds, 3, std::numeric_limits<float>::max());
    std::fill_n(mesh.MaxBounds, 3, std::numeric_limits<float>::lowest());
    for (const Vertex& vertex : mesh.Vertices)
        for (int axis = 0; axis < 3; ++axis)
        {
            mesh.MinBounds[axis] = std::min(mesh.MinBounds[axis], vertex.Position[axis]);
            mesh.MaxBounds[axis] = std::max(mesh.MaxBounds[axis], vertex.Position[axis]);
        }
    return mesh;
}

/// The reason `data` cannot become a mesh, or an empty string.
std::string RejectMeshData(const PageMeshData& data)
{
    if (!data.Positions || !data.Normals)
        return "positions and normals are required";
    if (data.VertexCount == 0)
        return "the mesh has no vertices";
    const uint32_t corners = data.Indices ? data.IndexCount : data.VertexCount;
    switch (data.Topology)
    {
    case MeshPrimitiveTopology::Triangles:
        if (corners == 0 || corners % 3 != 0)
            return std::format("a triangle list needs a multiple of 3 corners (got {})", corners);
        break;
    case MeshPrimitiveTopology::Lines:
        if (corners == 0 || corners % 2 != 0)
            return std::format("a line list needs a multiple of 2 corners (got {})", corners);
        break;
    case MeshPrimitiveTopology::Points:
        if (corners == 0)
            return "a point list needs a point";
        break;
    default:
        return std::format("topology {} is not 0 (triangles), 1 (lines) or 2 (points)",
                           static_cast<uint32_t>(data.Topology));
    }
    const size_t vertexCount = data.VertexCount;
    if (!AllFinite(data.Positions, vertexCount * 3u))
        return "a position is not finite";
    if ((data.Joints == nullptr) != (data.Weights == nullptr))
        return "joints and weights come together: pass both or neither";
    if (data.Weights && !AllFinite(data.Weights, vertexCount * 4u))
        return "a skin weight is not finite";
    if (data.MorphCount > Components::MorphTargetWeights::kMaxWeights)
        return std::format("{} morph targets is more than the {} a mesh can have", data.MorphCount,
                           Components::MorphTargetWeights::kMaxWeights);
    if (data.MorphCount > 0 && !data.MorphPositions)
        return "morph targets need their position deltas";
    if (data.MorphCount == 0 && (data.MorphPositions || data.MorphNormals))
        return "morph deltas need a morph target count";
    const size_t morphValues = vertexCount * 3u * data.MorphCount;
    if ((data.MorphPositions && !AllFinite(data.MorphPositions, morphValues)) ||
        (data.MorphNormals && !AllFinite(data.MorphNormals, morphValues)))
        return "a morph delta is not finite";
    if (data.Indices)
    {
        const uint32_t* end = data.Indices + data.IndexCount;
        const uint32_t* bad = std::find_if(data.Indices, end, [vertexCount = data.VertexCount](uint32_t index) { return index >= vertexCount; });
        if (bad != end)
            return std::format("index {} names vertex {} of {}", bad - data.Indices, *bad, data.VertexCount);
    }
    return {};
}

/// The engine blend state of a page blend block the reject check accepted.
MaterialBlendState BlendStateOf(const PageBlend& blend)
{
    MaterialBlendState state;
    state.SrcColorFactor = static_cast<MaterialBlendFactor>(blend.SrcColor);
    state.DstColorFactor = static_cast<MaterialBlendFactor>(blend.DstColor);
    state.ColorOp = static_cast<MaterialBlendOp>(blend.ColorOp);
    state.SrcAlphaFactor = static_cast<MaterialBlendFactor>(blend.SrcAlpha);
    state.DstAlphaFactor = static_cast<MaterialBlendFactor>(blend.DstAlpha);
    state.AlphaOp = static_cast<MaterialBlendOp>(blend.AlphaOp);
    return state;
}

/// The physical lobes a page shading compiles in.
Engine::Renderer::PhysicalLobes LobesOf(PageShading shading)
{
    switch (shading)
    {
    case PageShading::Layered: return Engine::Renderer::PhysicalLobes::Layered;
    case PageShading::Transmissive: return Engine::Renderer::PhysicalLobes::Transmissive;
    default: return Engine::Renderer::PhysicalLobes::None;
    }
}

/// The lit material document for `params`: the imported-model PBR document with the shading's
/// lobes, the shapes the web build's material cook covers (MeshVariantTable.h).
MaterialDocument BuildLitDocument(const GUID& guid, const PageMaterialParams& params)
{
    ImportedMaterialData material{};
    material.Name = "PageMaterial";
    std::copy_n(params.BaseColor, 4, material.DiffuseColor);
    std::fill_n(material.SpecularColor, 3, 0.0f);
    std::copy_n(params.Emissive, 3, material.EmissiveColor);
    material.Shininess = 0.0f;
    material.Metallic = params.Metallic;
    material.Roughness = params.Roughness;
    material.DoubleSided = params.DoubleSided != 0;
    material.AlphaMode = static_cast<AlphaMode>(params.AlphaMode);
    material.AlphaCutoff = params.AlphaCutoff;
    material.IgnoresVertexColor = params.VertexColors == 0;
    MaterialDocument doc = Engine::Renderer::ModelMaterialBridge::Convert(guid, 0, material).document;
    Engine::Renderer::ModelMaterialBridge::EnablePhysicalLobes(doc, LobesOf(static_cast<PageShading>(params.Shading)));
    // The page binds the base color texture after registration. A declared base color slot stops
    // registration from making a Mask material Opaque; CreateMaterial resets the slot at once.
    if (static_cast<MaterialAlphaMode>(params.AlphaMode) == MaterialAlphaMode::Mask)
        doc.textures["albedoMap"] = GUID{}.ToString();
    return doc;
}

/// The material document for `params`, with its depth and blend state.
MaterialDocument BuildMaterialDocument(const GUID& guid, const PageMaterialParams& params)
{
    MaterialDocument doc;
    if (static_cast<PageShading>(params.Shading) == PageShading::Unlit)
    {
        doc = MaterialDocument::CreateUnlitTextured("PageUnlitMaterial");
        doc.doubleSided = params.DoubleSided != 0;
        doc.alphaMode = static_cast<MaterialAlphaMode>(params.AlphaMode);
        doc.ignoreVertexColor = params.VertexColors == 0;
        doc.properties["baseColor"] = std::vector<float>(params.BaseColor, params.BaseColor + 4);
        doc.properties["alphaCutoff"] = params.AlphaCutoff;
    }
    else
    {
        doc = BuildLitDocument(guid, params);
    }
    doc.zWrite = params.DepthWrite != 0;
    doc.zTest = params.DepthTest != 0;
    if (doc.alphaMode == MaterialAlphaMode::Blend)
        doc.blend = BlendStateOf(params.Blend);
    return doc;
}

/// The fields that choose a page material's pipeline, packed: two materials with the same key share one.
uint64_t ShaderKey(const PageMaterialParams& params)
{
    uint64_t key = params.Shading | (params.AlphaMode << 4) | ((params.DoubleSided != 0 ? 1u : 0u) << 8) |
                   ((params.VertexColors != 0 ? 1u : 0u) << 9) | ((params.DepthWrite != 0 ? 1u : 0u) << 10) |
                   ((params.DepthTest != 0 ? 1u : 0u) << 11);
    if (static_cast<MaterialAlphaMode>(params.AlphaMode) != MaterialAlphaMode::Blend)
        return key;
    const PageBlend& blend = params.Blend;
    for (const uint8_t field : {blend.SrcColor, blend.DstColor, blend.ColorOp, blend.SrcAlpha, blend.DstAlpha,
                                blend.AlphaOp})
        key = (key << 4) | field;
    return key;
}

/// Writes the layered and transmissive values of `params` to `material`.
void ApplyPhysicalValues(Engine::Renderer::Material& material, const PageMaterialParams& params)
{
    material.SetFloat(kClearCoatName, params.ClearCoat);
    material.SetFloat(kClearCoatRoughnessName, params.ClearCoatRoughness);
    material.SetVector(kSheenColorName, params.SheenColor, 3);
    material.SetFloat(kSheenRoughnessName, params.SheenRoughness);
    material.SetFloat(kThinFilmWeightName, params.Iridescence);
    material.SetFloat(kThinFilmIorName, params.IridescenceIor);
    material.SetFloat(kThinFilmThicknessName, params.IridescenceThickness);
    material.SetFloat(kAnisotropyName, params.Anisotropy);
    material.SetFloat(kAnisotropyRotationName, params.AnisotropyRotation);
    if (static_cast<PageShading>(params.Shading) != PageShading::Transmissive)
        return;
    // Light through the volume takes the base color, as three.js tints it.
    material.SetFloat(kTransmissionWeightName, params.Transmission);
    material.SetVector(kTransmissionColorName, params.BaseColor, 3);
    material.SetFloat(kRefractionDistanceName, params.Thickness);
    material.SetVector(kAttenuationColorName, params.AttenuationColor, 3);
    material.SetFloat(kAttenuationDistanceName, params.AttenuationDistance);
}

/// Writes the values of `params` to `material`.
void ApplyMaterialValues(Engine::Renderer::Material& material, const PageMaterialParams& params)
{
    material.SetColor(kBaseColorName, params.BaseColor);
    material.SetFloat(kAlphaCutoffName, params.AlphaCutoff);
    const PageShading shading = static_cast<PageShading>(params.Shading);
    if (shading == PageShading::Unlit)
        return;
    material.SetFloat(kMetallicName, params.Metallic);
    material.SetFloat(kRoughnessName, params.Roughness);
    const float peak = std::max({params.Emissive[0], params.Emissive[1], params.Emissive[2], 0.0f});
    const Mathematics::Vector3 emission(params.Emissive[0], params.Emissive[1], params.Emissive[2]);
    const Mathematics::Vector3 emissive = peak > 0.0f ? emission / peak : Mathematics::Vector3(0.0f, 0.0f, 0.0f);
    material.SetVector(kEmissiveName, emissive.v, 3);
    material.SetFloat(kEmissionLuminanceName, Components::kReferenceWhiteNits * peak);
    material.SetFloat(kSpecularIorName, params.Ior);
    material.SetFloat(kSpecularWeightName, params.SpecularIntensity);
    material.SetVector(kSpecularColorName, params.SpecularColor, 3);
    if (shading == PageShading::Layered || shading == PageShading::Transmissive)
        ApplyPhysicalValues(material, params);
}

/// The sampler preset for a wrap and filter pair the reject check accepted.
Rendering::SamplerPreset SamplerPresetFor(const PageTextureSampling& sampling)
{
    using Rendering::SamplerPreset;
    // Rows: filter (nearest, linear, linear between mips). Columns: wrap (repeat, clamp, mirrored repeat).
    constexpr SamplerPreset kPresets[kFilterCount][kWrapCount] = {
        {SamplerPreset::PointRepeat, SamplerPreset::PointClamp, SamplerPreset::PointMirroredRepeat},
        {SamplerPreset::BilinearRepeat, SamplerPreset::BilinearClamp, SamplerPreset::BilinearMirroredRepeat},
        {SamplerPreset::LinearRepeat, SamplerPreset::LinearClampAnisotropic, SamplerPreset::LinearMirroredRepeat},
    };
    return kPresets[sampling.Filter][sampling.Wrap];
}

std::string RejectSampling(const PageTextureSampling& sampling)
{
    if (sampling.Wrap >= kWrapCount)
        return std::format("wrap {} is not 0 (repeat), 1 (clamp) or 2 (mirrored repeat)", sampling.Wrap);
    if (sampling.Filter >= kFilterCount)
        return std::format("filter {} is not 0 (nearest), 1 (linear) or 2 (linear between mips)", sampling.Filter);
    if (!AllFinite(sampling.Transform, 8))
        return "a UV transform value is not finite";
    return {};
}

std::string RejectMaterialParams(const PageMaterialParams& params)
{
    if (params.Shading >= kShadingCount)
        return std::format("shading {} is not 0 (standard), 1 (unlit), 2 (layered) or 3 (transmissive)",
                           params.Shading);
    if (params.AlphaMode >= kAlphaModeCount)
        return std::format("alpha mode {} is not 0 (opaque), 1 (mask) or 2 (blend)", params.AlphaMode);
    const PageBlend& blend = params.Blend;
    for (const uint8_t factor : {blend.SrcColor, blend.DstColor, blend.SrcAlpha, blend.DstAlpha})
        if (factor >= kBlendFactorCount)
            return std::format("blend factor {} is not a MaterialBlendFactor (0 to {})", factor, kBlendFactorCount - 1);
    for (const uint8_t operation : {blend.ColorOp, blend.AlphaOp})
        if (operation >= kBlendOpCount)
            return std::format("blend operation {} is not a MaterialBlendOp (0 to {})", operation, kBlendOpCount - 1);
    const std::span<const float> values[] = {
        params.BaseColor, params.Emissive, {&params.Metallic, 1}, {&params.Roughness, 1}, {&params.AlphaCutoff, 1},
        {&params.Ior, 1}, {&params.SpecularIntensity, 1}, params.SpecularColor, {&params.ClearCoat, 1},
        {&params.ClearCoatRoughness, 1}, params.SheenColor, {&params.SheenRoughness, 1}, {&params.Iridescence, 1},
        {&params.IridescenceIor, 1}, {&params.IridescenceThickness, 1}, {&params.Anisotropy, 1},
        {&params.AnisotropyRotation, 1}, {&params.Transmission, 1}, {&params.Thickness, 1}, params.AttenuationColor,
        {&params.AttenuationDistance, 1}};
    for (const std::span<const float> value : values)
        if (!AllFinite(value.data(), value.size()))
            return "a value is not finite";
    return {};
}

} // namespace

GUID PageResourceGuid(PageHandleSpace space, uint32_t handle, uint32_t namespaceId)
{
    const std::string_view name = space == PageHandleSpace::Texture ? "page-texture" : "page-resource";
    if (namespaceId == 0)
        return GUID::Derive(GUID::Null(), String(std::format("web/{}/{}", name, handle).c_str()));
    return GUID::Derive(GUID::Null(), String(std::format("page-{}/{}/{}", namespaceId, name, handle).c_str()));
}

uint32_t PageRenderResources::CreateMesh(Engine::Renderer::RenderServices* renderServices, const PageMeshData& data,
                                         std::string_view call)
{
    if (const std::string reason = RejectMeshData(data); !reason.empty())
    {
        SetLastError("{}: {}.", call, reason);
        return 0;
    }
    if (!RequireRenderer(renderServices, call))
        return 0;
    const uint32_t handle = m_NextHandle++;
    const GUID guid = PageResourceGuid(PageHandleSpace::RenderResource, handle, m_NamespaceId);
    const Rendering::MeshGPUHandle gpu = renderServices->GetMeshGPURegistry().RegisterSubmesh(
        Rendering::MeshGPUKey{guid, 0}, BuildMesh(data), /*retainCpuMesh=*/true);
    if (!gpu.IsValid())
    {
        SetLastError("{}: the renderer could not register the mesh; the host log has the details.", call);
        return 0;
    }
    m_Meshes.InsertOrAssign(handle, guid);
    return handle;
}

bool PageRenderResources::DestroyMesh(Engine::Renderer::RenderServices* renderServices, uint32_t handle,
                                      std::string_view call)
{
    const GUID guid = MeshGuid(handle, call);
    if (guid.IsNull() || !RequireRenderer(renderServices, call))
        return false;
    renderServices->GetMeshGPURegistry().UnregisterSubmesh(Rendering::MeshGPUKey{guid, 0});
    m_Meshes.Erase(handle);
    return true;
}

GUID PageRenderResources::MeshGuid(uint32_t handle, std::string_view call) const
{
    if (const GUID* guid = m_Meshes.Find(handle))
        return *guid;
    SetLastError("{}: {} is not a live mesh handle.", call, handle);
    return GUID::Null();
}

uint32_t PageRenderResources::CreateMaterial(Engine::Renderer::RenderServices* renderServices,
                                             const PageMaterialParams& params, std::string_view call)
{
    if (const std::string reason = RejectMaterialParams(params); !reason.empty())
    {
        SetLastError("{}: {}.", call, reason);
        return 0;
    }
    if (!RequireRenderer(renderServices, call))
        return 0;
    const uint32_t handle = m_NextHandle++;
    std::vector<GUID>* spares = m_FreeMaterials.Find(ShaderKey(params));
    if (spares && !spares->empty())
    {
        const GUID guid = spares->back();
        if (Engine::Renderer::Material* material = renderServices->Materials().Registry().Find(guid))
        {
            spares->pop_back();
            ApplyMaterialValues(*material, params);
            m_Materials.InsertOrAssign(handle, MaterialEntry{guid, params});
            return handle;
        }
    }
    const GUID guid = PageResourceGuid(PageHandleSpace::RenderResource, handle, m_NamespaceId);
    Engine::Renderer::Material* material =
        renderServices->RegisterAndPrewarmMaterial(guid, BuildMaterialDocument(guid, params));
    if (!material)
    {
        SetLastError("{}: the renderer could not register the material; the host log has the details.", call);
        return 0;
    }
    // The declared base color slot of a Mask material waits for a texture that has no asset.
    renderServices->Textures().RestoreMaterialTextureBinding(material, guid, kSlotNames[0]);
    ApplyMaterialValues(*material, params);
    m_Materials.InsertOrAssign(handle, MaterialEntry{guid, params});
    return handle;
}

bool PageRenderResources::UpdateMaterial(Engine::Renderer::RenderServices* renderServices, uint32_t handle,
                                         const PageMaterialParams& params, std::string_view call)
{
    MaterialEntry* entry = m_Materials.Find(handle);
    if (!entry)
    {
        SetLastError("{}: {} is not a live material handle.", call, handle);
        return false;
    }
    if (const std::string reason = RejectMaterialParams(params); !reason.empty())
    {
        SetLastError("{}: {}.", call, reason);
        return false;
    }
    if (ShaderKey(entry->Params) != ShaderKey(params))
    {
        SetLastError("{}: shading, alpha mode, sides, vertex colors, depth write, depth test and blending are "
                     "fixed when a material is made; create a new material to change them.",
                     call);
        return false;
    }
    if (!RequireRenderer(renderServices, call))
        return false;
    Engine::Renderer::Material* material = renderServices->Materials().Registry().Find(entry->Guid);
    if (!material)
    {
        SetLastError("{}: the renderer no longer holds material {}.", call, handle);
        return false;
    }
    ApplyMaterialValues(*material, params);
    entry->Params = params;
    return true;
}

bool PageRenderResources::DestroyMaterial(Engine::Renderer::RenderServices* renderServices, uint32_t handle,
                                          std::string_view call)
{
    MaterialEntry* entry = m_Materials.Find(handle);
    if (!entry)
    {
        SetLastError("{}: {} is not a live material handle.", call, handle);
        return false;
    }
    if (!RequireRenderer(renderServices, call))
        return false;
    for (uint32_t slot = 0; slot < kPageTextureSlotCount; ++slot)
        ClearSlot(*renderServices, *entry, slot);
    m_FreeMaterials.GetOrInsert(ShaderKey(entry->Params)).push_back(entry->Guid);
    m_Materials.Erase(handle);
    return true;
}

GUID PageRenderResources::MaterialGuid(uint32_t handle, std::string_view call) const
{
    if (const MaterialEntry* entry = m_Materials.Find(handle))
        return entry->Guid;
    SetLastError("{}: {} is not a live material handle.", call, handle);
    return GUID::Null();
}

bool PageRenderResources::SetMaterialTexture(Engine::Renderer::RenderServices* renderServices, uint32_t material,
                                             uint32_t slot, uint32_t texture, Rendering::TextureHandle gpuTexture,
                                             const PageTextureSampling& sampling, std::string_view call)
{
    MaterialEntry* entry = m_Materials.Find(material);
    if (!entry)
    {
        SetLastError("{}: {} is not a live material handle.", call, material);
        return false;
    }
    const bool unlit = static_cast<PageShading>(entry->Params.Shading) == PageShading::Unlit;
    if (slot >= kPageTextureSlotCount || (unlit && slot != static_cast<uint32_t>(PageTextureSlot::BaseColor)))
    {
        SetLastError("{}: slot {} is not a slot of {} material {} (base color 0{}).", call, slot,
                     unlit ? "unlit" : "standard", material,
                     unlit ? "" : ", normal 1, metallic-roughness 2, emissive 3, occlusion 4");
        return false;
    }
    if (const std::string reason = RejectSampling(sampling); !reason.empty())
    {
        SetLastError("{}: {}.", call, reason);
        return false;
    }
    if (!RequireRenderer(renderServices, call))
        return false;
    Engine::Renderer::Material* engineMaterial = renderServices->Materials().Registry().Find(entry->Guid);
    if (!engineMaterial)
    {
        SetLastError("{}: the renderer no longer holds material {}.", call, material);
        return false;
    }
    if (texture == 0)
    {
        ClearSlot(*renderServices, *entry, slot);
        return true;
    }
    std::array<float, 8> transform{};
    std::copy_n(sampling.Transform, 8, transform.begin());
    engineMaterial->SetTextureTransform(kSlotNames[slot], transform);
    engineMaterial->SetSlotSamplerOverride(kSlotNames[slot], SamplerPresetFor(sampling));
    renderServices->Textures().BindMaterialTexture(engineMaterial, kSlotNames[slot], gpuTexture);
    entry->Textures[slot] = texture;
    return true;
}

void PageRenderResources::RebindTexture(Engine::Renderer::RenderServices& renderServices, uint32_t texture,
                                        Rendering::TextureHandle gpuTexture)
{
    for (auto& [handle, entry] : m_Materials)
    {
        Engine::Renderer::Material* engineMaterial = renderServices.Materials().Registry().Find(entry.Guid);
        for (uint32_t slot = 0; slot < kPageTextureSlotCount; ++slot)
        {
            if (engineMaterial && entry.Textures[slot] == texture)
                renderServices.Textures().BindMaterialTexture(engineMaterial, kSlotNames[slot], gpuTexture);
        }
    }
}

void PageRenderResources::UnbindTexture(Engine::Renderer::RenderServices& renderServices, uint32_t texture)
{
    for (auto& [handle, entry] : m_Materials)
    {
        for (uint32_t slot = 0; slot < kPageTextureSlotCount; ++slot)
        {
            if (entry.Textures[slot] == texture)
                ClearSlot(renderServices, entry, slot);
        }
    }
}

void PageRenderResources::ClearSlot(Engine::Renderer::RenderServices& renderServices, MaterialEntry& entry, uint32_t slot)
{
    if (entry.Textures[slot] == 0)
        return;
    entry.Textures[slot] = 0;
    Engine::Renderer::Material* engineMaterial = renderServices.Materials().Registry().Find(entry.Guid);
    if (!engineMaterial)
        return;
    renderServices.Textures().RestoreMaterialTextureBinding(engineMaterial, entry.Guid, kSlotNames[slot]);
    engineMaterial->SetTextureTransform(kSlotNames[slot], kIdentityTransform);
    engineMaterial->SetSlotSamplerOverride(kSlotNames[slot], std::nullopt);
}

void PageRenderResources::DestroyAll(Engine::Renderer::RenderServices* renderServices)
{
    if (renderServices)
    {
        auto& gpuRegistry = renderServices->GetMeshGPURegistry();
        for (const auto& [handle, guid] : m_Meshes)
            gpuRegistry.UnregisterSubmesh(Rendering::MeshGPUKey{guid, 0});
        for (auto& [handle, entry] : m_Materials)
        {
            for (uint32_t slot = 0; slot < kPageTextureSlotCount; ++slot)
                ClearSlot(*renderServices, entry, slot);
            m_FreeMaterials.GetOrInsert(ShaderKey(entry.Params)).push_back(entry.Guid);
        }
    }
    m_Meshes.Clear();
    m_Materials.Clear();
}

void PageRenderResources::Clear()
{
    m_Meshes.Clear();
    m_Materials.Clear();
    m_FreeMaterials.Clear();
    m_NextHandle = 1;
}

} // namespace GameEngine::PageResources
