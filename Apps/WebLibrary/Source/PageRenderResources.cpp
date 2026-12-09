#include "PageRenderResources.h"

#include "AbiErrors.h"

#include "Assets/ModelAsset.h"
#include "Components/Rendering/LightPhotometry.h"
#include "Engine/Rendering/Material.h"
#include "Engine/Rendering/MaterialRegistry.h"
#include "Engine/Rendering/MeshGPURegistry.h"
#include "Engine/Rendering/ModelMaterialBridge.h"
#include "Engine/Rendering/RenderServices.h"
#include "Engine/Rendering/TextureService.h"
#include "Mathematics/Vector3.h"
#include "Rendering/Core/Device.h"
#include "Rendering/Materials/MaterialDocument.h"
#include "Types/StringId.h"

#include <algorithm>
#include <cmath>
#include <format>
#include <limits>
#include <optional>

namespace GameEngine::WebLibrary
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
/// The material texture name of each PageTextureSlot.
constexpr std::array<StringId, kPageTextureSlotCount> kSlotNames = {
    HashStringId("albedoMap"), HashStringId("normalMap"), HashStringId("metallicRoughnessMap"),
    HashStringId("emissiveMap"), HashStringId("aoMap")};
constexpr std::array<float, 8> kIdentityTransform = {1.0f, 0.0f, 0.0f, 0.0f, 0.0f, 1.0f, 0.0f, 0.0f};
constexpr uint32_t kWrapCount = 3;
constexpr uint32_t kFilterCount = 3;

GUID PageResourceGuid(uint32_t handle)
{
    return GUID::Derive(GUID::Null(), String(std::format("web/page-resource/{}", handle).c_str()));
}

bool AllFinite(const float* values, size_t count)
{
    return std::all_of(values, values + count, [](float v) { return std::isfinite(v); });
}

Mesh BuildMesh(const PageMeshData& data)
{
    Mesh mesh;
    mesh.Name = "PageMesh";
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
    if (data.Colors)
        mesh.Color0.assign(data.Colors, data.Colors + static_cast<size_t>(data.VertexCount) * 4u);
    // A normal map reads the tangent frame, so a textured mesh without tangents gets generated ones.
    if (data.TexCoords && !data.Tangents)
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
    const uint32_t triangleCorners = data.Indices ? data.IndexCount : data.VertexCount;
    if (triangleCorners == 0 || triangleCorners % 3 != 0)
        return std::format("a triangle list needs a multiple of 3 corners (got {})", triangleCorners);
    if (!AllFinite(data.Positions, static_cast<size_t>(data.VertexCount) * 3u))
        return "a position is not finite";
    if (data.Indices)
    {
        const uint32_t* end = data.Indices + data.IndexCount;
        const uint32_t* bad = std::find_if(data.Indices, end, [vertexCount = data.VertexCount](uint32_t index) { return index >= vertexCount; });
        if (bad != end)
            return std::format("index {} names vertex {} of {}", bad - data.Indices, *bad, data.VertexCount);
    }
    return {};
}

/// The material document for `params`: the imported-model PBR document or the unlit document,
/// the two shapes the web build's material cook covers.
MaterialDocument BuildMaterialDocument(const GUID& guid, const PageMaterialParams& params)
{
    if (static_cast<PageShading>(params.Shading) == PageShading::Unlit)
    {
        MaterialDocument doc = MaterialDocument::CreateUnlitTextured("PageUnlitMaterial");
        doc.doubleSided = params.DoubleSided != 0;
        doc.alphaMode = static_cast<MaterialAlphaMode>(params.AlphaMode);
        doc.ignoreVertexColor = params.VertexColors == 0;
        doc.properties["baseColor"] = std::vector<float>(params.BaseColor, params.BaseColor + 4);
        doc.properties["alphaCutoff"] = params.AlphaCutoff;
        return doc;
    }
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
    // The page binds the base color texture after registration. A declared base color slot stops
    // registration from making a Mask material Opaque; CreateMaterial resets the slot at once.
    if (static_cast<MaterialAlphaMode>(params.AlphaMode) == MaterialAlphaMode::Mask)
        doc.textures["albedoMap"] = GUID{}.ToString();
    return doc;
}

/// The fields that choose a page material's shader, packed: two materials with the same key share one.
uint32_t ShaderKey(const PageMaterialParams& params)
{
    return params.Shading | (params.AlphaMode << 4) | ((params.DoubleSided != 0 ? 1u : 0u) << 8) |
           ((params.VertexColors != 0 ? 1u : 0u) << 9);
}

/// Writes the values of `params` to `material`, as BuildMaterialDocument writes them to a document.
void ApplyMaterialValues(Engine::Renderer::Material& material, const PageMaterialParams& params)
{
    material.SetColor(kBaseColorName, params.BaseColor);
    material.SetFloat(kAlphaCutoffName, params.AlphaCutoff);
    if (static_cast<PageShading>(params.Shading) == PageShading::Unlit)
        return;
    material.SetFloat(kMetallicName, params.Metallic);
    material.SetFloat(kRoughnessName, params.Roughness);
    const float peak = std::max({params.Emissive[0], params.Emissive[1], params.Emissive[2], 0.0f});
    const Mathematics::Vector3 emission(params.Emissive[0], params.Emissive[1], params.Emissive[2]);
    const Mathematics::Vector3 emissive = peak > 0.0f ? emission / peak : Mathematics::Vector3(0.0f, 0.0f, 0.0f);
    material.SetVector(kEmissiveName, emissive.v, 3);
    material.SetFloat(kEmissionLuminanceName, Components::kReferenceWhiteNits * peak);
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
    if (params.Shading > static_cast<uint32_t>(PageShading::Unlit))
        return std::format("shading {} is not 0 (standard) or 1 (unlit)", params.Shading);
    if (params.AlphaMode >= kAlphaModeCount)
        return std::format("alpha mode {} is not 0 (opaque), 1 (mask) or 2 (blend)", params.AlphaMode);
    if (!AllFinite(params.BaseColor, 4) || !AllFinite(params.Emissive, 3) || !std::isfinite(params.Metallic) ||
        !std::isfinite(params.Roughness) || !std::isfinite(params.AlphaCutoff))
        return "a value is not finite";
    return {};
}

} // namespace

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
    const GUID guid = PageResourceGuid(handle);
    const Rendering::MeshGPUHandle gpu = renderServices->GetMeshGPURegistry().RegisterSubmesh(
        Rendering::MeshGPUKey{guid, 0}, BuildMesh(data), /*retainCpuMesh=*/true);
    if (!gpu.IsValid())
    {
        SetLastError("{}: the renderer could not register the mesh; the browser console has its log.", call);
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
    const GUID guid = PageResourceGuid(handle);
    Engine::Renderer::Material* material =
        renderServices->RegisterAndPrewarmMaterial(guid, BuildMaterialDocument(guid, params));
    if (!material)
    {
        SetLastError("{}: the renderer could not register the material; the browser console has its log.", call);
        return 0;
    }
    // The declared base color slot of a Mask material waits for a texture that has no asset.
    renderServices->Textures().RestoreMaterialTextureBinding(material, guid, kSlotNames[0]);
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
        SetLastError("{}: shading, alpha mode, double-sided and vertex colors are fixed when a material is "
                     "made; create a new material to change them.",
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

void PageRenderResources::Clear()
{
    m_Meshes.Clear();
    m_Materials.Clear();
    m_FreeMaterials.Clear();
    m_NextHandle = 1;
}

} // namespace GameEngine::WebLibrary
