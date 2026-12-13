#pragma once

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
    /// True: the texture has a full mip chain, and AddMipChainPassesRG builds it from mip 0.
    bool Mipmaps = false;
    const char* DebugName = "Render Target";
};

/**
 * @brief The persistent 2D textures that frames render into and sample: their GPU textures, the state the
 * graph imports each one in, and their rebuild after a device rebuild. The owner of the targets holds one
 * (a staging view pool, the host's views). Main thread only.
 *
 * A texture is made at its first Import, so a target that no frame writes holds no memory. Each frame
 * imports it with Import, declares its write, and calls MarkWritten: the frame then leaves it in
 * ShaderReadOnly for the passes and frames that sample it.
 */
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
    /// A new size makes a new texture at the next Import, and its content starts undefined.
    void Resize(RenderTargetTextureHandle handle, uint32 width, uint32 height);

    /// The texture in `frame`, made first when it does not exist. Imports of one texture in one frame give the
    /// same resource. Invalid when the device cannot make it.
    Rendering::RenderGraph::RGTexture Import(RenderTargetTextureHandle handle, Rendering::RenderGraph::RGFrame& frame);
    /// Call after the passes that write `texture` (the Import of `handle` in `frame`) are declared.
    void MarkWritten(RenderTargetTextureHandle handle, Rendering::RenderGraph::RGFrame& frame,
                     Rendering::RenderGraph::RGTexture texture);

    /// Invalid until the first Import, and again after a device rebuild until the next one.
    Rendering::TextureHandle Texture(RenderTargetTextureHandle handle) const;
    /// Zero while Texture is invalid.
    uint32 Width(RenderTargetTextureHandle handle) const;
    uint32 Height(RenderTargetTextureHandle handle) const;
    /// Increments at each MarkWritten.
    uint64 Revision(RenderTargetTextureHandle handle) const;
    /// The name the frame imports the texture under.
    const std::string& Name(RenderTargetTextureHandle handle) const;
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
