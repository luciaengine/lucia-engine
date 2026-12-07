#pragma once

// The meshes and materials a page makes from its own data (ge_mesh_create, ge_material_create):
// one GPU mesh or one registered material per handle, released by its destroy call or by
// ge_shutdown. Each handle names a GUID derived from the handle, so the renderer keys it like an
// asset.

#include "AssetCore/GUID.h"
#include "Types/FlatMap.h"

#include <cstdint>
#include <string_view>
#include <vector>

namespace GameEngine::Engine::Renderer
{
class RenderServices;
}

namespace GameEngine::WebLibrary
{

/// The engine-space vertex data of one page mesh. Every array holds `VertexCount` entries of its
/// width: Positions and Normals 3, TexCoords 2, Tangents 4 (handedness in w), Colors 4 (linear
/// RGBA). TexCoords, Tangents and Colors are optional (null). Indices is optional: null draws
/// the vertices as a triangle list in order. The winding is the engine's (clockwise seen from
/// the front, after the page's conversion from a right-handed source).
struct PageMeshData
{
    const float* Positions = nullptr;
    const float* Normals = nullptr;
    const float* TexCoords = nullptr;
    const float* Tangents = nullptr;
    const float* Colors = nullptr;
    const uint32_t* Indices = nullptr;
    uint32_t VertexCount = 0;
    uint32_t IndexCount = 0;
};

/// How a page material shades. The values are the ABI's.
enum class PageShading : uint32_t
{
    Standard = 0, ///< Metallic-roughness PBR.
    Unlit = 1,    ///< The base color, unlit.
};

/// A page material as the ABI passes it, 64 bytes. Colors are linear. Shading, AlphaMode,
/// DoubleSided and VertexColors choose the material's shader; the other fields are values a
/// ge_material_update can change.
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
    uint32_t Reserved[2] = {};
};
static_assert(sizeof(PageMaterialParams) == 64, "PageMaterialParams is the ABI's 64-byte block");

/// Every call checks its arguments and handles first, then that `renderServices` is not null (the
/// renderer ge_create brings up), and fails with the last error naming `call`.
class PageRenderResources
{
public:
    /// Registers a GPU mesh from `data`; 0, with the last error naming `call`, on bad data.
    uint32_t CreateMesh(Engine::Renderer::RenderServices* renderServices, const PageMeshData& data,
                        std::string_view call);
    bool DestroyMesh(Engine::Renderer::RenderServices* renderServices, uint32_t handle, std::string_view call);
    /// The GUID of a live mesh handle; the null GUID, with the last error naming `call`, otherwise.
    GUID MeshGuid(uint32_t handle, std::string_view call) const;

    /// Registers a material from `params`; 0, with the last error naming `call`, on failure.
    uint32_t CreateMaterial(Engine::Renderer::RenderServices* renderServices, const PageMaterialParams& params,
                            std::string_view call);
    /// Writes the values of `params` to a live material. Fails when `params` asks for another
    /// shader (Shading, AlphaMode, DoubleSided or VertexColors differ): make a new material then.
    bool UpdateMaterial(Engine::Renderer::RenderServices* renderServices, uint32_t handle,
                        const PageMaterialParams& params, std::string_view call);
    /// Ends the handle. The engine material stays registered and serves the next material created with
    /// the same shader: a registered material is never freed while a frame may still draw it.
    bool DestroyMaterial(Engine::Renderer::RenderServices* renderServices, uint32_t handle, std::string_view call);
    /// The GUID of a live material handle; the null GUID, with the last error naming `call`, otherwise.
    GUID MaterialGuid(uint32_t handle, std::string_view call) const;

    /// Forgets every handle. The renderer that owned the resources is already gone.
    void Clear();

private:
    struct MaterialEntry
    {
        GUID Guid;
        PageMaterialParams Params;
    };

    FlatMap<uint32_t, GUID> m_Meshes;
    FlatMap<uint32_t, MaterialEntry> m_Materials;
    /// Registered materials no handle names, by shader key (PageMaterialShaderKey), for reuse.
    FlatMap<uint32_t, std::vector<GUID>> m_FreeMaterials;
    uint32_t m_NextHandle = 1;
};

} // namespace GameEngine::WebLibrary
