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

constexpr uint32_t kRgba8TexelBytes = 4;
constexpr uint32_t kRgba16FloatTexelBytes = 8;

bool IsHalfFloat(const PageTextureDesc& desc)
{
    return desc.Format == static_cast<uint32_t>(PageTextureFormat::Rgba16Float);
}

uint32_t TexelBytes(const PageTextureDesc& desc)
{
    return IsHalfFloat(desc) ? kRgba16FloatTexelBytes : kRgba8TexelBytes;
}

/// The reason `pixels` cannot fill a texture of `desc`, or an empty string.
std::string RejectPixels(const PageTextureDesc& desc, const uint8_t* pixels, uint32_t byteCount)
{
    const uint64_t expected = static_cast<uint64_t>(desc.Width) * desc.Height * TexelBytes(desc);
    if (!pixels)
        return "the pixels are null";
    if (byteCount != expected)
        return std::format("a {}x{} {} image is {} bytes (got {})", desc.Width, desc.Height,
                           IsHalfFloat(desc) ? "RGBA16 float" : "RGBA8", expected, byteCount);
    return {};
}

std::string RejectDesc(const PageTextureDesc& desc)
{
    if (desc.Width == 0 || desc.Height == 0)
        return std::format("the size {}x{} is empty", desc.Width, desc.Height);
    if (desc.Usage > static_cast<uint32_t>(PageTextureUsage::Normal))
        return std::format("usage {} is not 0 (color) or 1 (normal)", desc.Usage);
    if (desc.Format > static_cast<uint32_t>(PageTextureFormat::Rgba16Float))
        return std::format("format {} is not 0 (RGBA8) or 1 (RGBA16 float)", desc.Format);
    if (desc.Usage == static_cast<uint32_t>(PageTextureUsage::Normal) && desc.Srgb != 0)
        return "a normal map is not sRGB";
    if (IsHalfFloat(desc) && desc.Srgb != 0)
        return "an RGBA16 float texture holds linear values, so set Srgb to 0 and pass linear pixels";
    return {};
}

Rendering::TextureFormat GpuFormat(const PageTextureDesc& desc)
{
    if (IsHalfFloat(desc))
        return Rendering::TextureFormat::R16G16B16A16_FLOAT;
    return desc.Srgb != 0 ? Rendering::TextureFormat::RGBA8_SRGB : Rendering::TextureFormat::RGBA8_UNORM;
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
    uint32_t levels = 0;
    return UploadRgbaWithMips(renderServices.GetDevice(), pixels, desc.Width, desc.Height, GpuFormat(desc), settings,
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
    renderServices->Textures().PublishExternalTexture(PageResourceGuid(PageHandleSpace::Texture, handle), texture,
                                                      Engine::Renderer::TextureService::ExternalTextureView::Texture2D);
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
        const size_t rowBytes = static_cast<size_t>(entry->Desc.Width) * TexelBytes(entry->Desc);
        Rendering::ReuploadTexture2D(renderServices->GetDevice(), entry->Texture, pixels, entry->Desc.Width,
                                     entry->Desc.Height, rowBytes, "PageTextureUpload");
        renderServices->Textures().PublishExternalTexture(PageResourceGuid(PageHandleSpace::Texture, handle),
                                                          entry->Texture,
                                                          Engine::Renderer::TextureService::ExternalTextureView::Texture2D);
        return true;
    }
    const Rendering::TextureHandle replacement = Upload(*renderServices, entry->Desc, pixels);
    if (!replacement.IsValid())
    {
        SetLastError("{}: the renderer could not upload texture {}; the browser console has its log.", call, handle);
        return false;
    }
    renderServices->Textures().PublishExternalTexture(PageResourceGuid(PageHandleSpace::Texture, handle), replacement,
                                                      Engine::Renderer::TextureService::ExternalTextureView::Texture2D);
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
