#pragma once

// The textures a page makes from its own pixels (ge_texture_create) and the render targets it draws
// views into (ge_render_target_create): one GPU texture per handle, owned by the page, not an asset.
// A material slot binds it directly (PageRenderResources). Each handle also names a GUID derived
// from the handle (PageResourceGuid), which the TextureService resolves to the current GPU texture,
// so a Skybox can name it.

#include "Core/EngineAPI.h"
#include "Engine/Rendering/RenderTargetTextures.h"
#include "Rendering/Core/Handle.h"
#include "Types/FlatMap.h"

#include <cstdint>
#include <string_view>

namespace GameEngine::Engine::Renderer
{
class RenderServices;
}

namespace GameEngine::PageResources
{

/// What a page texture's pixels hold. The values are the ABI's.
enum class PageTextureUsage : uint32_t
{
    Color = 0,  ///< Color or packed data, filtered per channel.
    Normal = 1, ///< A tangent-space normal map: its mips stay unit length.
};

/// How a page texture's pixels are stored. The values are the ABI's.
enum class PageTextureFormat : uint32_t
{
    Rgba8 = 0,       ///< 8 bits per channel, 4 bytes per texel.
    Rgba16Float = 1, ///< IEEE half floats, 8 bytes per texel, linear.
};

/// A page texture as the ABI describes it, 32 bytes. The pixels are RGBA in `Format`,
/// `Width * Height` texels, row 0 first. A render target takes the same block with Usage Color: its
/// views write row 0 as the bottom of the image, as GL does.
struct PageTextureDesc
{
    uint32_t Width = 0;
    uint32_t Height = 0;
    uint32_t Srgb = 0;   ///< 1: the color channels are sRGB encoded. Rgba8 only.
    uint32_t Usage = 0;  ///< PageTextureUsage.
    uint32_t Mips = 0;   ///< 1: build the full mip chain on every upload, or for a render target on every write.
    uint32_t Format = 0; ///< PageTextureFormat.
    uint32_t Reserved[2] = {};
};
static_assert(sizeof(PageTextureDesc) == 32, "PageTextureDesc is the ABI's 32-byte block");

/// Every call checks its arguments and handles first, then that `renderServices` is not null (the
/// renderer ge_create brings up), and fails with the last error naming `call`.
class PageTextures
{
public:
    explicit PageTextures(uint32_t namespaceId = 0) : m_NamespaceId(namespaceId) {}

    /// Uploads `pixels` as a new texture; 0, with the last error naming `call`, on failure.
    GE_API uint32_t Create(Engine::Renderer::RenderServices* renderServices, const PageTextureDesc& desc,
                           const uint8_t* pixels, uint32_t byteCount, std::string_view call);
    /// Writes new pixels of the same size. A texture without mips is written in place; one with mips
    /// is uploaded again as a new GPU texture, and `outReplaced` is set so the caller binds it again.
    GE_API bool Update(Engine::Renderer::RenderServices* renderServices, uint32_t handle, const uint8_t* pixels,
                       uint32_t byteCount, std::string_view call, bool& outReplaced);
    /// Makes a render target in `targets` with its texture, unwritten; 0, with the last error naming `call`, on failure.
    GE_API uint32_t CreateRenderTarget(Engine::Renderer::RenderServices* renderServices,
                                       Engine::Renderer::RenderTargetTextures* targets, const PageTextureDesc& desc,
                                       std::string_view call);
    /// Gives a render target a new texture at the new size; the caller binds it again.
    GE_API bool ResizeRenderTarget(Engine::Renderer::RenderServices* renderServices,
                                   Engine::Renderer::RenderTargetTextures* targets, uint32_t handle, uint32_t width,
                                   uint32_t height, std::string_view call);
    /// Withdraws the texture's GUID, then releases the GPU texture once no frame in flight samples it.
    /// Unbind its material slots first. `targets` owns the render targets.
    GE_API bool Destroy(Engine::Renderer::RenderServices* renderServices,
                        Engine::Renderer::RenderTargetTextures* targets, uint32_t handle, std::string_view call);
    /// The GPU texture of a live handle; an invalid handle, with the last error naming `call`, otherwise.
    GE_API Rendering::TextureHandle GpuTexture(uint32_t handle, std::string_view call) const;
    /// The render target of a live render-target handle; an invalid handle, with the last error naming `call`,
    /// otherwise.
    GE_API Engine::Renderer::RenderTargetTextureHandle RenderTarget(uint32_t handle, std::string_view call) const;
    size_t TextureCount() const { return m_Textures.Size(); }

    /// Releases every live texture and render target while the renderer is still alive.
    GE_API void DestroyAll(Engine::Renderer::RenderServices* renderServices,
                           Engine::Renderer::RenderTargetTextures* targets);

    /// Forgets every handle. The renderer that owned the textures is already gone.
    GE_API void Clear();

private:
    struct Entry
    {
        Rendering::TextureHandle Texture;
        PageTextureDesc Desc;
        /// Valid for a render target, whose texture `Target` owns.
        Engine::Renderer::RenderTargetTextureHandle Target;
    };

    uint32_t Publish(Engine::Renderer::RenderServices& renderServices, uint32_t handle, const Entry& entry);

    uint32_t m_NamespaceId = 0;
    FlatMap<uint32_t, Entry> m_Textures;
    uint32_t m_NextHandle = 1;
};

} // namespace GameEngine::PageResources
