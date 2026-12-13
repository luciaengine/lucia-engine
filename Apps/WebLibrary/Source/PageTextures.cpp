#include "PageTextures.h"

#include "AbiErrors.h"
#include "PageRenderResources.h"

#include "Assets/TextureCook.h"
#include "Engine/Rendering/RenderServices.h"
#include "Engine/Rendering/TextureMipUpload.h"
#include "Engine/Rendering/TextureService.h"
#include "Rendering/Core/Device.h"
#include "Rendering/Utils/TextureUploadHelpers.h"

#include <format>
#include <string>

namespace GameEngine::WebLibrary
{

namespace
{

/// The reason `pixels` cannot fill a texture of `desc`, or an empty string.
std::string RejectPixels(const PageTextureDesc& desc, const uint8_t* pixels, uint32_t byteCount)
{
    const uint64_t expected = static_cast<uint64_t>(desc.Width) * desc.Height * 4u;
    if (!pixels)
        return "the pixels are null";
    if (byteCount != expected)
        return std::format("a {}x{} RGBA8 image is {} bytes (got {})", desc.Width, desc.Height, expected, byteCount);
    return {};
}

std::string RejectDesc(const PageTextureDesc& desc)
{
    if (desc.Width == 0 || desc.Height == 0)
        return std::format("the size {}x{} is empty", desc.Width, desc.Height);
    if (desc.Usage > static_cast<uint32_t>(PageTextureUsage::Normal))
        return std::format("usage {} is not 0 (color) or 1 (normal)", desc.Usage);
    if (desc.Usage == static_cast<uint32_t>(PageTextureUsage::Normal) && desc.Srgb != 0)
        return "a normal map is not sRGB";
    return {};
}

/// Uploads `pixels` as a new texture with the mips `desc` asks for; invalid on failure.
Rendering::TextureHandle Upload(Engine::Renderer::RenderServices& renderServices, const PageTextureDesc& desc,
                                const uint8_t* pixels)
{
    TextureCookSettings settings{};
    settings.MipsEnabled = desc.Mips != 0;
    settings.Usage = desc.Usage == static_cast<uint32_t>(PageTextureUsage::Normal) ? TextureCookUsage::Normal
                     : desc.Srgb != 0                                               ? TextureCookUsage::Color
                                                                                    : TextureCookUsage::Packed;
    const Rendering::TextureFormat format =
        desc.Srgb != 0 ? Rendering::TextureFormat::RGBA8_SRGB : Rendering::TextureFormat::RGBA8_UNORM;
    uint32_t levels = 0;
    return UploadRgba8WithMips(renderServices.GetDevice(), pixels, desc.Width, desc.Height, format, settings,
                               desc.Srgb != 0, "PageTexture", "PageTextureUpload", levels);
}

} // namespace

uint32_t PageTextures::Create(Engine::Renderer::RenderServices* renderServices, const PageTextureDesc& desc,
                              const uint8_t* pixels, uint32_t byteCount, std::string_view call)
{
    std::string reason = RejectDesc(desc);
    if (reason.empty())
        reason = RejectPixels(desc, pixels, byteCount);
    if (!reason.empty())
    {
        SetLastError("{}: {}.", call, reason);
        return 0;
    }
    if (!RequireRenderer(renderServices, call))
        return 0;
    const Rendering::TextureHandle texture = Upload(*renderServices, desc, pixels);
    if (!texture.IsValid())
    {
        SetLastError("{}: the renderer could not create a {}x{} texture; the browser console has its log.", call,
                     desc.Width, desc.Height);
        return 0;
    }
    const uint32_t handle = m_NextHandle++;
    m_Textures.InsertOrAssign(handle, Entry{texture, desc});
    renderServices->Textures().PublishExternalTexture(PageResourceGuid(PageHandleSpace::Texture, handle), texture);
    return handle;
}

bool PageTextures::Update(Engine::Renderer::RenderServices* renderServices, uint32_t handle, const uint8_t* pixels,
                          uint32_t byteCount, std::string_view call, bool& outReplaced)
{
    outReplaced = false;
    Entry* entry = m_Textures.Find(handle);
    if (!entry)
    {
        SetLastError("{}: {} is not a live texture handle.", call, handle);
        return false;
    }
    if (const std::string reason = RejectPixels(entry->Desc, pixels, byteCount); !reason.empty())
    {
        SetLastError("{}: {}; a texture keeps its size, so create a new texture for a new size.", call, reason);
        return false;
    }
    if (!RequireRenderer(renderServices, call))
        return false;
    if (entry->Desc.Mips == 0)
    {
        Rendering::ReuploadTexture2D(renderServices->GetDevice(), entry->Texture, pixels, entry->Desc.Width,
                                     entry->Desc.Height, static_cast<size_t>(entry->Desc.Width) * 4u,
                                     "PageTextureUpload");
        return true;
    }
    const Rendering::TextureHandle replacement = Upload(*renderServices, entry->Desc, pixels);
    if (!replacement.IsValid())
    {
        SetLastError("{}: the renderer could not upload texture {}; the browser console has its log.", call, handle);
        return false;
    }
    renderServices->Textures().PublishExternalTexture(PageResourceGuid(PageHandleSpace::Texture, handle),
                                                      replacement);
    renderServices->Textures().DiscardTextureDeferred(entry->Texture);
    entry->Texture = replacement;
    outReplaced = true;
    return true;
}

bool PageTextures::Destroy(Engine::Renderer::RenderServices* renderServices, uint32_t handle, std::string_view call)
{
    const Entry* entry = m_Textures.Find(handle);
    if (!entry)
    {
        SetLastError("{}: {} is not a live texture handle.", call, handle);
        return false;
    }
    if (!RequireRenderer(renderServices, call))
        return false;
    renderServices->Textures().WithdrawExternalTexture(PageResourceGuid(PageHandleSpace::Texture, handle));
    renderServices->Textures().DiscardTextureDeferred(entry->Texture);
    m_Textures.Erase(handle);
    return true;
}

Rendering::TextureHandle PageTextures::GpuTexture(uint32_t handle, std::string_view call) const
{
    if (const Entry* entry = m_Textures.Find(handle))
        return entry->Texture;
    SetLastError("{}: {} is not a live texture handle.", call, handle);
    return {};
}

void PageTextures::Clear()
{
    m_Textures.Clear();
    m_NextHandle = 1;
}

} // namespace GameEngine::WebLibrary
