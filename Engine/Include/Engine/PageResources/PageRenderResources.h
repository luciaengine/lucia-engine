#pragma once

// The meshes and materials a page makes from its own data (ge_mesh_create, ge_material_create):
// one GPU mesh or one registered material per handle, released by its destroy call or by
// ge_shutdown. Each handle names a GUID derived from the handle, so the renderer keys it like an
// asset.

#include "AssetCore/GUID.h"
#include "Core/EngineAPI.h"
#include "Rendering/Core/Handle.h"
#include "Types/FlatMap.h"

#include <array>
#include <cstdint>
#include <string_view>
#include <vector>

namespace GameEngine
{
enum class MeshPrimitiveTopology : uint32_t;
}

namespace GameEngine::Engine::Renderer
{
class RenderServices;
}

namespace GameEngine::PageResources
{

/// The engine-space vertex data of one page mesh, as ge_mesh_create reads it from module memory.
/// Every array holds `VertexCount` entries of its width: Positions and Normals 3, TexCoords 2,
/// Tangents 4 (handedness in w), Colors 4 (linear RGBA), Joints 4 and Weights 4. TexCoords,
/// Tangents, Colors, Joints and Weights are optional (null); Joints and Weights come together.
/// MorphPositions holds `MorphCount` targets of `VertexCount` position deltas (3 each), target by
/// target; MorphNormals, optional, holds their normal deltas in the same layout. Indices is
/// optional: null draws the vertices in order. Topology is the engine's MeshPrimitiveTopology:
/// triangles take 3 corners each, lines 2, points 1. The triangle winding is the engine's
/// (clockwise seen from the front, after the page's conversion from a right-handed source).
struct PageMeshData
{
    const float* Positions = nullptr;
    const float* Normals = nullptr;
    const float* TexCoords = nullptr;
    const float* Tangents = nullptr;
    const float* Colors = nullptr;
    const uint16_t* Joints = nullptr;
    const float* Weights = nullptr;
    const float* MorphPositions = nullptr;
    const float* MorphNormals = nullptr;
    const uint32_t* Indices = nullptr;
    uint32_t VertexCount = 0;
    uint32_t IndexCount = 0;
    uint32_t MorphCount = 0;
    MeshPrimitiveTopology Topology{};
};
static_assert(sizeof(void*) != 4 || sizeof(PageMeshData) == 56, "PageMeshData is the ABI's 56-byte block");

/// How a page material shades. The values are the ABI's.
enum class PageShading : uint32_t
{
    Standard = 0,     ///< Metallic-roughness PBR.
    Unlit = 1,        ///< The base color, unlit.
    Layered = 2,      ///< Standard, with clear coat, sheen, iridescence and anisotropy.
    Transmissive = 3, ///< Layered, with transmission through a volume of the given thickness.
};

/// The blend equation of a Blend material. The factor and operation values are MaterialBlendFactor
/// and MaterialBlendOp.
struct PageBlend
{
    uint8_t SrcColor = 6; ///< SrcAlpha.
    uint8_t DstColor = 7; ///< OneMinusSrcAlpha.
    uint8_t ColorOp = 0;  ///< Add.
    uint8_t SrcAlpha = 1; ///< One.
    uint8_t DstAlpha = 7; ///< OneMinusSrcAlpha.
    uint8_t AlphaOp = 0;  ///< Add.
    uint8_t Reserved[2] = {};
};

/// A page material as the ABI passes it, 160 bytes. Colors are linear. Shading, AlphaMode,
/// DoubleSided, VertexColors, DepthWrite, DepthTest and Blend (for a Blend material) choose the
/// material's pipeline; the other fields are values a ge_material_update can change. The layered
/// values apply to Layered and Transmissive materials; Ior and the specular values to every lit one.
struct PageMaterialParams
{
    float BaseColor[4] = {1.0f, 1.0f, 1.0f, 1.0f}; ///< RGB and opacity.
    float Emissive[3] = {0.0f, 0.0f, 0.0f};         ///< Linear emission, 1 is reference white.
    float Metallic = 0.0f;
    float Roughness = 1.0f;
    float AlphaCutoff = 0.5f; ///< Used when AlphaMode is Mask.
    uint32_t Shading = 0;     ///< PageShading.
    uint32_t AlphaMode = 0;   ///< 0 Opaque, 1 Mask, 2 Blend.
    uint32_t DoubleSided = 0;
    uint32_t VertexColors = 0; ///< 1 multiplies the base color by the mesh's vertex colors.
    uint32_t DepthWrite = 1;
    uint32_t DepthTest = 1;
    PageBlend Blend;
    float Ior = 1.5f;
    float SpecularIntensity = 1.0f;
    float SpecularColor[3] = {1.0f, 1.0f, 1.0f};
    float ClearCoat = 0.0f;
    float ClearCoatRoughness = 0.0f;
    float SheenColor[3] = {0.0f, 0.0f, 0.0f}; ///< Linear, times the sheen weight.
    float SheenRoughness = 1.0f;
    float Iridescence = 0.0f;
    float IridescenceIor = 1.3f;
    float IridescenceThickness = 400.0f; ///< Nanometers.
    float Anisotropy = 0.0f;             ///< -1 to 1 along the tangent.
    float AnisotropyRotation = 0.0f;     ///< Radians, in the tangent plane.
    float Transmission = 0.0f;
    float Thickness = 0.0f;              ///< World units through the volume.
    float AttenuationColor[3] = {1.0f, 1.0f, 1.0f};
    float AttenuationDistance = 0.0f;    ///< World units; 0 absorbs nothing.
};
static_assert(sizeof(PageMaterialParams) == 160, "PageMaterialParams is the ABI's 160-byte block");

/// A material slot that a page texture binds to. The values are the ABI's. An unlit material has
/// only BaseColor.
enum class PageTextureSlot : uint32_t
{
    BaseColor = 0,         ///< RGB times the base color, A times the opacity. sRGB.
    Normal = 1,            ///< Tangent-space normal, XYZ in RGB.
    MetallicRoughness = 2, ///< Roughness in G, metalness in B, as glTF packs them.
    Emissive = 3,          ///< RGB times the emissive color. sRGB.
    Occlusion = 4,         ///< Ambient occlusion in R.
};
inline constexpr uint32_t kPageTextureSlotCount = 5;

/// How a material slot samples its texture, as the ABI passes it, 48 bytes.
struct PageTextureSampling
{
    /// The UV transform as two rows of a 2x3 matrix: {m00, m01, offsetU, 0, m10, m11, offsetV, 0}.
    float Transform[8] = {1.0f, 0.0f, 0.0f, 0.0f, 0.0f, 1.0f, 0.0f, 0.0f};
    uint32_t Wrap = 0;   ///< 0 repeat, 1 clamp to edge, 2 mirrored repeat.
    uint32_t Filter = 2; ///< 0 nearest, 1 linear, 2 linear between mips.
    uint32_t Reserved[2] = {};
};
static_assert(sizeof(PageTextureSampling) == 48, "PageTextureSampling is the ABI's 48-byte block");

/// The handle sequences of a page's run-time resources. Each sequence counts from 1.
enum class PageHandleSpace : uint8_t
{
    RenderResource, ///< Meshes and materials (PageRenderResources).
    Texture,        ///< Textures (PageTextures).
};

/// The GUID that names `handle` of `space`. The renderer keys it like an asset GUID.
GE_API GUID PageResourceGuid(PageHandleSpace space, uint32_t handle, uint32_t namespaceId = 0);

/// Every call checks its arguments and handles first, then that `renderServices` is not null (the
/// renderer ge_create brings up), and fails with the last error naming `call`.
class PageRenderResources
{
public:
    explicit PageRenderResources(uint32_t namespaceId = 0) : m_NamespaceId(namespaceId) {}

    /// Registers a GPU mesh from `data`; 0, with the last error naming `call`, on bad data.
    GE_API uint32_t CreateMesh(Engine::Renderer::RenderServices* renderServices, const PageMeshData& data,
                               std::string_view call);
    GE_API bool DestroyMesh(Engine::Renderer::RenderServices* renderServices, uint32_t handle, std::string_view call);
    /// The GUID of a live mesh handle; the null GUID, with the last error naming `call`, otherwise.
    GE_API GUID MeshGuid(uint32_t handle, std::string_view call) const;
    size_t MeshCount() const { return m_Meshes.Size(); }

    /// Registers a material from `params`; 0, with the last error naming `call`, on failure.
    GE_API uint32_t CreateMaterial(Engine::Renderer::RenderServices* renderServices, const PageMaterialParams& params,
                                   std::string_view call);
    /// Writes the values of `params` to a live material. Fails when `params` asks for another
    /// shader (Shading, AlphaMode, DoubleSided or VertexColors differ): make a new material then.
    GE_API bool UpdateMaterial(Engine::Renderer::RenderServices* renderServices, uint32_t handle,
                               const PageMaterialParams& params, std::string_view call);
    /// Ends the handle. The engine material stays registered and serves the next material created with
    /// the same shader: a registered material is never freed while a frame may still draw it.
    GE_API bool DestroyMaterial(Engine::Renderer::RenderServices* renderServices, uint32_t handle,
                                std::string_view call);
    /// The GUID of a live material handle; the null GUID, with the last error naming `call`, otherwise.
    GE_API GUID MaterialGuid(uint32_t handle, std::string_view call) const;
    size_t MaterialCount() const { return m_Materials.Size(); }

    /// Binds page texture `texture` (its GPU texture `gpuTexture`) to `slot` of a live material, sampled
    /// as `sampling` says. Texture 0 clears the slot to its default.
    GE_API bool SetMaterialTexture(Engine::Renderer::RenderServices* renderServices, uint32_t material, uint32_t slot,
                                   uint32_t texture, Rendering::TextureHandle gpuTexture,
                                   const PageTextureSampling& sampling, std::string_view call);
    /// Binds the new GPU texture of page texture `texture` to every slot that binds it.
    GE_API void RebindTexture(Engine::Renderer::RenderServices& renderServices, uint32_t texture,
                              Rendering::TextureHandle gpuTexture);
    /// Clears every slot that binds page texture `texture`.
    GE_API void UnbindTexture(Engine::Renderer::RenderServices& renderServices, uint32_t texture);

    /// Unregisters every live mesh and recycles every live material into the free pool while the
    /// renderer is still alive (e.g., on script reload / stop in Editor).
    GE_API void DestroyAll(Engine::Renderer::RenderServices* renderServices);

    /// Forgets every handle. The renderer that owned the resources is already gone.
    GE_API void Clear();

private:
    struct MaterialEntry
    {
        GUID Guid;
        PageMaterialParams Params;
        /// The page texture each slot binds, by PageTextureSlot; 0 for none.
        std::array<uint32_t, kPageTextureSlotCount> Textures{};
    };

    void ClearSlot(Engine::Renderer::RenderServices& renderServices, MaterialEntry& entry, uint32_t slot);

    uint32_t m_NamespaceId = 0;
    FlatMap<uint32_t, GUID> m_Meshes;
    FlatMap<uint32_t, MaterialEntry> m_Materials;
    /// Registered materials no handle names, by shader key, for reuse.
    FlatMap<uint64_t, std::vector<GUID>> m_FreeMaterials;
    uint32_t m_NextHandle = 1;
};

} // namespace GameEngine::PageResources
