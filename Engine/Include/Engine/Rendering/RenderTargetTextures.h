#pragma once

#include "AssetCore/GUID.h"
#include "Rendering/Core/Handle.h"
#include "Rendering/Core/RenderGraph/RGFrame.h"
#include "Types/Types.h"

#include <memory>
#include <span>
#include <string>
#include <vector>

namespace GameEngine::Engine::Renderer
{
class RenderServices;

struct RenderTargetTextureTag
{
};
/// One persistent texture that the frame renders into and later passes sample.
using RenderTargetTextureHandle = Rendering::StrongHandle<RenderTargetTextureTag>;

/// The size, format and name of a render-target texture.
struct RenderTargetTextureDesc
{
    uint32 Width = 1;
    uint32 Height = 1;
    /// R16G16B16A16_FLOAT, RGBA8_UNORM or RGBA8_SRGB. An _SRGB format encodes on write and decodes on sample.
    Rendering::TextureFormat Format = Rendering::TextureFormat::R16G16B16A16_FLOAT;
    /// True: the texture has a full mip chain, and AddMipChainPassesRG builds it from mip 0. Not for a cube.
    bool Mipmaps = false;
    const char* DebugName = "Render Target";
    /// True: a cube of six square layers in the order +X, -X, +Y, -Y, +Z, -Z, which a shader samples as a
    /// samplerCube. Width and Height are equal.
    bool Cube = false;
    /// The GUID that MarkWritten publishes the texture under, with its revision. Null: the texture is not published.
    GUID ExternalTextureGuid{};
};

/// @brief The persistent 2D and cube textures that frames render into and sample, made at their first Import and made
/// again after a device rebuild. A frame calls Import, declares its write, then MarkWritten: the texture stays in
/// ShaderReadOnly for later passes and frames. Main thread only.
class RenderTargetTextures final
{
  public:
    explicit RenderTargetTextures(RenderServices& renderServices);
    /// Frees every texture; frames in flight keep theirs until they complete.
    ~RenderTargetTextures();
    RenderTargetTextures(const RenderTargetTextures&) = delete;
    RenderTargetTextures& operator=(const RenderTargetTextures&) = delete;

    RenderTargetTextureHandle Create(const RenderTargetTextureDesc& desc);
    /// Frees the texture after the frames in flight; the handle is dead after the call.
    void Destroy(RenderTargetTextureHandle handle);
    bool IsAlive(RenderTargetTextureHandle handle) const;
    /// True when the target is a cube of six layers.
    bool IsCube(RenderTargetTextureHandle handle) const;
    Rendering::TextureFormat Format(RenderTargetTextureHandle handle) const;
    bool HasMipmaps(RenderTargetTextureHandle handle) const;
    /// A new size makes a new texture at the next Import, and its content starts undefined.
    void Resize(RenderTargetTextureHandle handle, uint32 width, uint32 height);

    /// The texture in `frame`, made first when it does not exist. Imports of one texture in one frame give the
    /// same resource. Invalid when the device cannot make it.
    Rendering::RenderGraph::RGTexture Import(RenderTargetTextureHandle handle, Rendering::RenderGraph::RGFrame& frame);
    /// Makes the texture now when it does not exist at its current size, so a material can bind it before a frame
    /// writes it; a texture made again replaces the old one, which is freed after the frames in flight. Invalid when
    /// the device cannot make it.
    Rendering::TextureHandle Realize(RenderTargetTextureHandle handle);
    /// Call after the passes that write `texture` (the Import of `handle` in `frame`) are declared.
    void MarkWritten(RenderTargetTextureHandle handle, Rendering::RenderGraph::RGFrame& frame,
                     Rendering::RenderGraph::RGTexture texture);

    /// Invalid until the first Import, and again after a device rebuild until the next one.
    Rendering::TextureHandle Texture(RenderTargetTextureHandle handle) const;
    /// Zero while Texture is invalid.
    uint32 Width(RenderTargetTextureHandle handle) const;
    uint32 Height(RenderTargetTextureHandle handle) const;
    /// Increments at each MarkWritten: a count a frame compares against to see the target written again.
    uint64 Revision(RenderTargetTextureHandle handle) const;
    /// One view of each mip; empty when the texture has one mip or does not exist.
    std::span<const Rendering::TextureViewHandle> MipViews(RenderTargetTextureHandle handle) const;

  private:
    struct Entry;

    Entry& Resolve(RenderTargetTextureHandle handle);
    const Entry& Resolve(RenderTargetTextureHandle handle) const;
    bool IsCurrent(const Entry& entry) const;
    bool EnsureTexture(Entry& entry);
    void DestroyTexture(Entry& entry);

    RenderServices& m_RenderServices;
    // Owns the index and the generation; an entry sits at its handle's index.
    Rendering::HandleManager m_Handles;
    std::vector<std::unique_ptr<Entry>> m_Entries;
};
} // namespace GameEngine::Engine::Renderer
