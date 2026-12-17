#include "Engine/Rendering/RenderTargetTextures.h"

#include "Engine/Rendering/RenderServices.h"
#include "Logger/Logger.h"
#include "Rendering/Core/Device.h"

#include <algorithm>
#include <bit>
#include <cassert>

namespace GameEngine::Engine::Renderer
{
namespace
{
uint32 FullMipCount(uint32 width, uint32 height)
{
    return static_cast<uint32>(std::bit_width(std::max(width, height)));
}

bool IsSupportedFormat(Rendering::TextureFormat format)
{
    return format == Rendering::TextureFormat::R16G16B16A16_FLOAT || format == Rendering::TextureFormat::RGBA8_UNORM ||
           format == Rendering::TextureFormat::RGBA8_SRGB;
}

constexpr uint32 kCubeFaceCount = 6;

uint32 LayerCount(const RenderTargetTextureDesc& desc)
{
    return desc.Cube ? kCubeFaceCount : 1u;
}
} // namespace

struct RenderTargetTextures::Entry
{
    RenderTargetTextureDesc Desc{};
    std::string Name;
    Rendering::TextureHandle Texture{};
    std::vector<Rendering::TextureViewHandle> MipViews;
    uint64 DeviceGeneration = 0;
    uint32 TextureWidth = 0;
    uint32 TextureHeight = 0;
    // The texture holds a write: a frame imports it at ShaderResource, not Undefined.
    bool Written = false;
    // Increments at each MarkWritten: a write count a frame can compare against to see a target written again.
    uint64 Revision = 0;
};

RenderTargetTextures::RenderTargetTextures(RenderServices& renderServices)
    : m_RenderServices(renderServices)
{
}

RenderTargetTextures::~RenderTargetTextures()
{
    for (const std::unique_ptr<Entry>& entry : m_Entries)
        DestroyTexture(*entry);
}

RenderTargetTextureHandle RenderTargetTextures::Create(const RenderTargetTextureDesc& desc)
{
    assert(desc.Width > 0 && desc.Height > 0 && "RenderTargetTextures::Create: the size must be non-zero");
    assert(IsSupportedFormat(desc.Format) && "RenderTargetTextures::Create: RGBA16F, RGBA8 or RGBA8 sRGB only");
    assert((!desc.Cube || (desc.Width == desc.Height && !desc.Mipmaps)) &&
           "RenderTargetTextures::Create: a cube has square faces and one mip");
    const RenderTargetTextureHandle handle = m_Handles.Create();
    const uint64 index = handle.Index();
    if (index == m_Entries.size())
        m_Entries.push_back(std::make_unique<Entry>());
    Entry& entry = *m_Entries[index];
    entry = Entry{};
    entry.Desc = desc;
    entry.Name = std::string(desc.DebugName ? desc.DebugName : "Render Target") + "#" + std::to_string(index);
    entry.Desc.DebugName = nullptr;
    return handle;
}

void RenderTargetTextures::Destroy(RenderTargetTextureHandle handle)
{
    DestroyTexture(Resolve(handle));
    m_Handles.Destroy(handle);
}

bool RenderTargetTextures::IsAlive(RenderTargetTextureHandle handle) const
{
    return m_Handles.IsAlive(handle);
}

bool RenderTargetTextures::IsCube(RenderTargetTextureHandle handle) const
{
    return IsAlive(handle) && Resolve(handle).Desc.Cube;
}

Rendering::TextureFormat RenderTargetTextures::Format(RenderTargetTextureHandle handle) const
{
    return IsAlive(handle) ? Resolve(handle).Desc.Format : Rendering::TextureFormat::Unknown;
}

bool RenderTargetTextures::HasMipmaps(RenderTargetTextureHandle handle) const
{
    return IsAlive(handle) && Resolve(handle).Desc.Mipmaps;
}

void RenderTargetTextures::Resize(RenderTargetTextureHandle handle, uint32 width, uint32 height)
{
    assert(width > 0 && height > 0 && "RenderTargetTextures::Resize: the size must be non-zero");
    Entry& entry = Resolve(handle);
    assert((!entry.Desc.Cube || width == height) && "RenderTargetTextures::Resize: a cube has square faces");
    entry.Desc.Width = width;
    entry.Desc.Height = height;
}

Rendering::RenderGraph::RGTexture RenderTargetTextures::Import(RenderTargetTextureHandle handle,
                                                               Rendering::RenderGraph::RGFrame& frame)
{
    Entry& entry = Resolve(handle);
    if (!EnsureTexture(entry))
        return {};
    const uint32 mips = entry.MipViews.empty() ? 1u : static_cast<uint32>(entry.MipViews.size());
    return frame.ImportExternalTexture(
        entry.Name.c_str(), entry.Texture,
        entry.Written ? Rendering::ResourceState::ShaderResource : Rendering::ResourceState::Undefined,
        entry.Desc.Format, mips, LayerCount(entry.Desc));
}

Rendering::TextureHandle RenderTargetTextures::Realize(RenderTargetTextureHandle handle)
{
    Entry& entry = Resolve(handle);
    return EnsureTexture(entry) ? entry.Texture : Rendering::TextureHandle{};
}

void RenderTargetTextures::MarkWritten(RenderTargetTextureHandle handle, Rendering::RenderGraph::RGFrame& frame,
                                       Rendering::RenderGraph::RGTexture texture)
{
    Entry& entry = Resolve(handle);
    frame.MarkOutput(texture, Rendering::RenderGraph::RGImageLayout::ShaderReadOnly);
    entry.Written = true;
    ++entry.Revision;
    if (!entry.Desc.ExternalTextureGuid.IsNull())
    {
        const TextureService::ExternalTextureView view =
            entry.Desc.Cube ? TextureService::ExternalTextureView::Cube : TextureService::ExternalTextureView::Texture2D;
        m_RenderServices.Textures().PublishExternalTexture(entry.Desc.ExternalTextureGuid, entry.Texture, view);
    }
}

Rendering::TextureHandle RenderTargetTextures::Texture(RenderTargetTextureHandle handle) const
{
    const Entry& entry = Resolve(handle);
    return IsCurrent(entry) ? entry.Texture : Rendering::TextureHandle{};
}

uint32 RenderTargetTextures::Width(RenderTargetTextureHandle handle) const
{
    const Entry& entry = Resolve(handle);
    return IsCurrent(entry) ? entry.TextureWidth : 0u;
}

uint32 RenderTargetTextures::Height(RenderTargetTextureHandle handle) const
{
    const Entry& entry = Resolve(handle);
    return IsCurrent(entry) ? entry.TextureHeight : 0u;
}

uint64 RenderTargetTextures::Revision(RenderTargetTextureHandle handle) const
{
    return Resolve(handle).Revision;
}

std::span<const Rendering::TextureViewHandle> RenderTargetTextures::MipViews(RenderTargetTextureHandle handle) const
{
    const Entry& entry = Resolve(handle);
    return IsCurrent(entry) ? std::span<const Rendering::TextureViewHandle>(entry.MipViews)
                            : std::span<const Rendering::TextureViewHandle>{};
}

RenderTargetTextures::Entry& RenderTargetTextures::Resolve(RenderTargetTextureHandle handle)
{
    assert(IsAlive(handle) && "RenderTargetTextures: the handle was destroyed or never created");
    return *m_Entries[handle.Index()];
}

const RenderTargetTextures::Entry& RenderTargetTextures::Resolve(RenderTargetTextureHandle handle) const
{
    assert(IsAlive(handle) && "RenderTargetTextures: the handle was destroyed or never created");
    return *m_Entries[handle.Index()];
}

bool RenderTargetTextures::IsCurrent(const Entry& entry) const
{
    const Rendering::IDevice* device = m_RenderServices.GetDevice();
    return entry.Texture.IsValid() && device && device->GetDeviceRebuildGeneration() == entry.DeviceGeneration;
}

bool RenderTargetTextures::EnsureTexture(Entry& entry)
{
    if (IsCurrent(entry) && entry.TextureWidth == entry.Desc.Width && entry.TextureHeight == entry.Desc.Height)
        return true;
    Rendering::IDevice* device = m_RenderServices.GetDevice();
    if (!device)
        return false;
    DestroyTexture(entry);
    const uint32 mips = entry.Desc.Mipmaps ? FullMipCount(entry.Desc.Width, entry.Desc.Height) : 1u;
    Rendering::TextureDesc desc{};
    desc.width = entry.Desc.Width;
    desc.height = entry.Desc.Height;
    desc.depth = 1;
    desc.mipLevels = mips;
    desc.arrayLayers = LayerCount(entry.Desc);
    desc.sampleCount = 1;
    desc.format = static_cast<uint32>(entry.Desc.Format);
    desc.flags = entry.Desc.Cube ? Rendering::TextureCreateFlags::CubeCompatible : Rendering::TextureCreateFlags::None;
    // TransferSrc: a readback copies the texture to a host buffer.
    desc.usage = static_cast<uint32>(Rendering::TextureUsage::RenderTarget) |
                 static_cast<uint32>(Rendering::TextureUsage::ShaderResource) |
                 static_cast<uint32>(Rendering::TextureUsage::TransferSrc);
    desc.debugName = entry.Name.c_str();
    entry.Texture = device->CreateTexture(desc);
    if (!entry.Texture.IsValid())
    {
        Logger::Log::Error("RenderTargetTextures: the {}x{} texture '{}' could not be created", entry.Desc.Width,
                           entry.Desc.Height, entry.Name);
        return false;
    }
    if (mips > 1)
    {
        for (uint32 mip = 0; mip < mips; ++mip)
        {
            Rendering::TextureViewDesc view{};
            view.baseMip = mip;
            view.levelCount = 1;
            view.debugName = entry.Name.c_str();
            const Rendering::TextureViewHandle handle = device->CreateTextureView(entry.Texture, view);
            if (!handle.IsValid())
            {
                Logger::Log::Error("RenderTargetTextures: the device made no view of mip {} of '{}'", mip, entry.Name);
                DestroyTexture(entry);
                return false;
            }
            entry.MipViews.push_back(handle);
        }
    }
    entry.DeviceGeneration = device->GetDeviceRebuildGeneration();
    entry.TextureWidth = entry.Desc.Width;
    entry.TextureHeight = entry.Desc.Height;
    entry.Written = false;
    return true;
}

void RenderTargetTextures::DestroyTexture(Entry& entry)
{
    // A device rebuild destroyed every texture and view: the old handles name freed slots. Otherwise the device
    // defers the destroy on its timeline, so frames in flight still sample the texture.
    Rendering::IDevice* device = m_RenderServices.GetDevice();
    if (device && entry.Texture.IsValid() && IsCurrent(entry))
    {
        for (const Rendering::TextureViewHandle view : entry.MipViews)
            device->DestroyTextureView(view);
        device->DestroyTexture(entry.Texture);
    }
    entry.Texture = {};
    entry.MipViews.clear();
    entry.TextureWidth = 0;
    entry.TextureHeight = 0;
    entry.Written = false;
}
} // namespace GameEngine::Engine::Renderer
