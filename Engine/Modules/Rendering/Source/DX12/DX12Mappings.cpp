#include "DX12Mappings.h"

#include <algorithm>
#include <limits>

namespace GameEngine::Rendering::DX12
{

namespace
{
// Keep a single mapping table source of truth for block/texel byte sizes and depth aspects.
FormatInfo MakeUncompressed(DxgiFormatId fmt, uint32_t bytesPerTexel) noexcept
{
    FormatInfo info{};
    info.Format = fmt;
    info.TypelessFormat = fmt;
    info.SrvFormat = fmt;
    info.BytesPerTexelOrBlock = bytesPerTexel;
    info.BlockWidth = 1u;
    info.BlockHeight = 1u;
    return info;
}

FormatInfo MakeCompressed(DxgiFormatId fmt, uint32_t bytesPerBlock) noexcept
{
    FormatInfo info{};
    info.Format = fmt;
    info.TypelessFormat = fmt;
    info.SrvFormat = fmt;
    info.BytesPerTexelOrBlock = bytesPerBlock;
    info.BlockWidth = 4u;
    info.BlockHeight = 4u;
    info.IsCompressed = true;
    return info;
}

FormatInfo MakeDepth(DxgiFormatId dsvFmt, DxgiFormatId typelessFmt, DxgiFormatId srvFmt,
                     uint32_t bytesPerTexel, bool hasStencil) noexcept
{
    FormatInfo info{};
    info.Format = dsvFmt;
    info.TypelessFormat = typelessFmt;
    info.SrvFormat = srvFmt;
    info.BytesPerTexelOrBlock = bytesPerTexel;
    info.BlockWidth = 1u;
    info.BlockHeight = 1u;
    info.IsDepthStencil = true;
    info.HasStencil = hasStencil;
    return info;
}

void AppendRange(RootParameterPlan& param, DescriptorRangeTypeId type, uint32_t baseReg,
                 uint32_t space, uint32_t count, uint32_t engineBinding)
{
    RootDescriptorRangePlan range{};
    range.RangeType = type;
    range.BaseRegister = baseReg;
    range.RegisterSpace = space;
    range.DescriptorCount = count;
    range.OffsetInTable = param.TotalDescriptors;
    range.EngineBinding = engineBinding;
    range.IsUnbounded = (count == kUnboundedDescriptorCount);
    if (range.IsUnbounded)
    {
        param.HasUnboundedRange = true;
    }
    else
    {
        param.TotalDescriptors += count;
    }
    param.Ranges.push_back(range);
}

ShaderVisibilityId CombineVisibility(ShaderVisibilityId current, ShaderVisibilityId next) noexcept
{
    if (current == next)
    {
        return current;
    }
    return ShaderVisibilityId::All;
}

bool HasFlag(uint32_t mask, uint32_t bit) noexcept
{
    return (mask & bit) != 0u;
}
} // namespace

FormatInfo GetFormatInfo(TextureFormat format) noexcept
{
    switch (format)
    {
    case TextureFormat::RGBA8_UNORM:        return MakeUncompressed(DxgiFormatId::R8G8B8A8Unorm, 4u);
    case TextureFormat::RGBA8_SRGB:         return MakeUncompressed(DxgiFormatId::R8G8B8A8UnormSrgb, 4u);
    case TextureFormat::BGRA8_UNORM:        return MakeUncompressed(DxgiFormatId::B8G8R8A8Unorm, 4u);
    case TextureFormat::BGRA8_SRGB:         return MakeUncompressed(DxgiFormatId::B8G8R8A8UnormSrgb, 4u);
    case TextureFormat::R8_UINT:            return MakeUncompressed(DxgiFormatId::R8Uint, 1u);
    case TextureFormat::R8_SINT:            return MakeUncompressed(DxgiFormatId::R8Sint, 1u);
    case TextureFormat::R8G8_UINT:          return MakeUncompressed(DxgiFormatId::R8G8Uint, 2u);
    case TextureFormat::R8G8_SINT:          return MakeUncompressed(DxgiFormatId::R8G8Sint, 2u);
    case TextureFormat::RGBA8_UINT:         return MakeUncompressed(DxgiFormatId::R8G8B8A8Uint, 4u);
    case TextureFormat::RGBA8_SINT:         return MakeUncompressed(DxgiFormatId::R8G8B8A8Sint, 4u);
    case TextureFormat::R16_UINT:           return MakeUncompressed(DxgiFormatId::R16Uint, 2u);
    case TextureFormat::R16_SINT:           return MakeUncompressed(DxgiFormatId::R16Sint, 2u);
    case TextureFormat::R16G16_UINT:        return MakeUncompressed(DxgiFormatId::R16G16Uint, 4u);
    case TextureFormat::R16G16_SINT:        return MakeUncompressed(DxgiFormatId::R16G16Sint, 4u);
    case TextureFormat::RGBA16_UINT:        return MakeUncompressed(DxgiFormatId::R16G16B16A16Uint, 8u);
    case TextureFormat::RGBA16_SINT:        return MakeUncompressed(DxgiFormatId::R16G16B16A16Sint, 8u);
    case TextureFormat::R32_UINT:           return MakeUncompressed(DxgiFormatId::R32Uint, 4u);
    case TextureFormat::R32_SINT:           return MakeUncompressed(DxgiFormatId::R32Sint, 4u);
    case TextureFormat::R32G32_UINT:        return MakeUncompressed(DxgiFormatId::R32G32Uint, 8u);
    case TextureFormat::R32G32_SINT:        return MakeUncompressed(DxgiFormatId::R32G32Sint, 8u);
    case TextureFormat::R32G32B32_UINT:     return MakeUncompressed(DxgiFormatId::R32G32B32Uint, 12u);
    case TextureFormat::R32G32B32_SINT:     return MakeUncompressed(DxgiFormatId::R32G32B32Sint, 12u);
    case TextureFormat::RGBA32_UINT:        return MakeUncompressed(DxgiFormatId::R32G32B32A32Uint, 16u);
    case TextureFormat::RGBA32_SINT:        return MakeUncompressed(DxgiFormatId::R32G32B32A32Sint, 16u);
    case TextureFormat::R32G32B32A32_FLOAT: return MakeUncompressed(DxgiFormatId::R32G32B32A32Float, 16u);
    case TextureFormat::R16G16B16A16_FLOAT: return MakeUncompressed(DxgiFormatId::R16G16B16A16Float, 8u);
    case TextureFormat::R16G16B16A16_UNORM: return MakeUncompressed(DxgiFormatId::R16G16B16A16Unorm, 8u);
    case TextureFormat::R11G11B10_FLOAT:    return MakeUncompressed(DxgiFormatId::R11G11B10Float, 4u);
    case TextureFormat::RGB10A2_UNORM:      return MakeUncompressed(DxgiFormatId::R10G10B10A2Unorm, 4u);
    case TextureFormat::R16_FLOAT:          return MakeUncompressed(DxgiFormatId::R16Float, 2u);
    case TextureFormat::R16_UNORM:          return MakeUncompressed(DxgiFormatId::R16Unorm, 2u);
    case TextureFormat::R16G16_FLOAT:       return MakeUncompressed(DxgiFormatId::R16G16Float, 4u);
    case TextureFormat::R32_FLOAT:          return MakeUncompressed(DxgiFormatId::R32Float, 4u);
    case TextureFormat::R32G32_FLOAT:       return MakeUncompressed(DxgiFormatId::R32G32Float, 8u);
    case TextureFormat::R8_UNORM:           return MakeUncompressed(DxgiFormatId::R8Unorm, 1u);
    case TextureFormat::R8G8_UNORM:         return MakeUncompressed(DxgiFormatId::R8G8Unorm, 2u);
    case TextureFormat::D32_FLOAT:
        return MakeDepth(DxgiFormatId::D32Float, DxgiFormatId::R32Typeless, DxgiFormatId::R32Float, 4u, false);
    case TextureFormat::D24_UNORM_S8_UINT:
        return MakeDepth(DxgiFormatId::D24UnormS8Uint, DxgiFormatId::R24G8Typeless, DxgiFormatId::R24UnormX8Typeless, 4u, true);
    case TextureFormat::X8_D24_UNORM_PACK32:
        return MakeDepth(DxgiFormatId::D24UnormS8Uint, DxgiFormatId::R24G8Typeless, DxgiFormatId::R24UnormX8Typeless, 4u, false);
    case TextureFormat::D32_SFLOAT_S8_UINT:
        return MakeDepth(DxgiFormatId::D32FloatS8X24Uint, DxgiFormatId::R32G8X24Typeless, DxgiFormatId::R32FloatX8X24Typeless, 8u, true);
    case TextureFormat::D16_UNORM:
        return MakeDepth(DxgiFormatId::D16Unorm, DxgiFormatId::R16Typeless, DxgiFormatId::R16Unorm, 2u, false);
    case TextureFormat::BC1_UNORM:          return MakeCompressed(DxgiFormatId::BC1Unorm, 8u);
    case TextureFormat::BC1_SRGB:           return MakeCompressed(DxgiFormatId::BC1UnormSrgb, 8u);
    case TextureFormat::BC3_UNORM:          return MakeCompressed(DxgiFormatId::BC3Unorm, 16u);
    case TextureFormat::BC3_SRGB:           return MakeCompressed(DxgiFormatId::BC3UnormSrgb, 16u);
    case TextureFormat::BC4_UNORM:          return MakeCompressed(DxgiFormatId::BC4Unorm, 8u);
    case TextureFormat::BC5_UNORM:          return MakeCompressed(DxgiFormatId::BC5Unorm, 16u);
    case TextureFormat::BC6H_UF16:          return MakeCompressed(DxgiFormatId::BC6HUF16, 16u);
    case TextureFormat::BC7_UNORM:          return MakeCompressed(DxgiFormatId::BC7Unorm, 16u);
    case TextureFormat::BC7_SRGB:           return MakeCompressed(DxgiFormatId::BC7UnormSrgb, 16u);
    // Formats with no native DXGI representation return Unknown cleanly.
    case TextureFormat::Unknown:
    case TextureFormat::S8_UINT:
    case TextureFormat::ASTC_4x4_UNORM:
    case TextureFormat::ASTC_4x4_SRGB:
    case TextureFormat::ASTC_5x5_UNORM:
    case TextureFormat::ASTC_5x5_SRGB:
    case TextureFormat::ASTC_6x6_UNORM:
    case TextureFormat::ASTC_6x6_SRGB:
    case TextureFormat::ASTC_8x8_UNORM:
    case TextureFormat::ASTC_8x8_SRGB:
    case TextureFormat::ETC2_RGBA8_UNORM:
    case TextureFormat::ETC2_RGBA8_SRGB:
        return {};
    }
    return {};
}

DxgiFormatId ToDxgiFormat(TextureFormat format) noexcept
{
    return GetFormatInfo(format).Format;
}

TextureFormat FromDxgiFormat(DxgiFormatId format) noexcept
{
    switch (format)
    {
    case DxgiFormatId::R8G8B8A8Unorm:          return TextureFormat::RGBA8_UNORM;
    case DxgiFormatId::R8G8B8A8UnormSrgb:      return TextureFormat::RGBA8_SRGB;
    case DxgiFormatId::B8G8R8A8Unorm:          return TextureFormat::BGRA8_UNORM;
    case DxgiFormatId::B8G8R8A8UnormSrgb:      return TextureFormat::BGRA8_SRGB;
    case DxgiFormatId::R8Uint:                 return TextureFormat::R8_UINT;
    case DxgiFormatId::R8Sint:                 return TextureFormat::R8_SINT;
    case DxgiFormatId::R8G8Uint:               return TextureFormat::R8G8_UINT;
    case DxgiFormatId::R8G8Sint:               return TextureFormat::R8G8_SINT;
    case DxgiFormatId::R8G8B8A8Uint:           return TextureFormat::RGBA8_UINT;
    case DxgiFormatId::R8G8B8A8Sint:           return TextureFormat::RGBA8_SINT;
    case DxgiFormatId::R16Uint:                return TextureFormat::R16_UINT;
    case DxgiFormatId::R16Sint:                return TextureFormat::R16_SINT;
    case DxgiFormatId::R16G16Uint:             return TextureFormat::R16G16_UINT;
    case DxgiFormatId::R16G16Sint:             return TextureFormat::R16G16_SINT;
    case DxgiFormatId::R16G16B16A16Uint:       return TextureFormat::RGBA16_UINT;
    case DxgiFormatId::R16G16B16A16Sint:       return TextureFormat::RGBA16_SINT;
    case DxgiFormatId::R32Uint:                return TextureFormat::R32_UINT;
    case DxgiFormatId::R32Sint:                return TextureFormat::R32_SINT;
    case DxgiFormatId::R32G32Uint:             return TextureFormat::R32G32_UINT;
    case DxgiFormatId::R32G32Sint:             return TextureFormat::R32G32_SINT;
    case DxgiFormatId::R32G32B32Uint:          return TextureFormat::R32G32B32_UINT;
    case DxgiFormatId::R32G32B32Sint:          return TextureFormat::R32G32B32_SINT;
    case DxgiFormatId::R32G32B32A32Uint:       return TextureFormat::RGBA32_UINT;
    case DxgiFormatId::R32G32B32A32Sint:       return TextureFormat::RGBA32_SINT;
    case DxgiFormatId::R32G32B32A32Float:      return TextureFormat::R32G32B32A32_FLOAT;
    case DxgiFormatId::R16G16B16A16Float:      return TextureFormat::R16G16B16A16_FLOAT;
    case DxgiFormatId::R16G16B16A16Unorm:      return TextureFormat::R16G16B16A16_UNORM;
    case DxgiFormatId::R11G11B10Float:         return TextureFormat::R11G11B10_FLOAT;
    case DxgiFormatId::R10G10B10A2Unorm:       return TextureFormat::RGB10A2_UNORM;
    case DxgiFormatId::R16Float:               return TextureFormat::R16_FLOAT;
    case DxgiFormatId::R16Unorm:               return TextureFormat::R16_UNORM;
    case DxgiFormatId::R16G16Float:            return TextureFormat::R16G16_FLOAT;
    case DxgiFormatId::R32Float:               return TextureFormat::R32_FLOAT;
    case DxgiFormatId::R32G32Float:            return TextureFormat::R32G32_FLOAT;
    case DxgiFormatId::R8Unorm:                return TextureFormat::R8_UNORM;
    case DxgiFormatId::R8G8Unorm:              return TextureFormat::R8G8_UNORM;
    case DxgiFormatId::D32Float:               return TextureFormat::D32_FLOAT;
    case DxgiFormatId::R32Typeless:            return TextureFormat::D32_FLOAT;
    case DxgiFormatId::D24UnormS8Uint:         return TextureFormat::D24_UNORM_S8_UINT;
    case DxgiFormatId::R24G8Typeless:          return TextureFormat::D24_UNORM_S8_UINT;
    case DxgiFormatId::R24UnormX8Typeless:     return TextureFormat::D24_UNORM_S8_UINT;
    case DxgiFormatId::D32FloatS8X24Uint:      return TextureFormat::D32_SFLOAT_S8_UINT;
    case DxgiFormatId::R32G8X24Typeless:       return TextureFormat::D32_SFLOAT_S8_UINT;
    case DxgiFormatId::R32FloatX8X24Typeless:  return TextureFormat::D32_SFLOAT_S8_UINT;
    case DxgiFormatId::D16Unorm:               return TextureFormat::D16_UNORM;
    case DxgiFormatId::R16Typeless:            return TextureFormat::D16_UNORM;
    case DxgiFormatId::BC1Unorm:               return TextureFormat::BC1_UNORM;
    case DxgiFormatId::BC1UnormSrgb:           return TextureFormat::BC1_SRGB;
    case DxgiFormatId::BC3Unorm:               return TextureFormat::BC3_UNORM;
    case DxgiFormatId::BC3UnormSrgb:           return TextureFormat::BC3_SRGB;
    case DxgiFormatId::BC4Unorm:               return TextureFormat::BC4_UNORM;
    case DxgiFormatId::BC5Unorm:               return TextureFormat::BC5_UNORM;
    case DxgiFormatId::BC6HUF16:               return TextureFormat::BC6H_UF16;
    case DxgiFormatId::BC7Unorm:               return TextureFormat::BC7_UNORM;
    case DxgiFormatId::BC7UnormSrgb:           return TextureFormat::BC7_SRGB;
    case DxgiFormatId::R32G32B32A32Typeless:
    case DxgiFormatId::R32G32B32Float:
    case DxgiFormatId::Unknown:
        return TextureFormat::Unknown;
    }
    return TextureFormat::Unknown;
}

DxgiFormatId ToDxgiVertexFormat(Format format) noexcept
{
    switch (format)
    {
    case Format::R8G8B8A8_UNORM:
    case Format::R8G8B8A8_SRGB:      return DxgiFormatId::R8G8B8A8Unorm;
    case Format::B8G8R8A8_UNORM:
    case Format::B8G8R8A8_SRGB:      return DxgiFormatId::B8G8R8A8Unorm;
    case Format::R16G16B16A16_FLOAT: return DxgiFormatId::R16G16B16A16Float;
    case Format::R32G32B32A32_FLOAT: return DxgiFormatId::R32G32B32A32Float;
    case Format::R32G32B32_FLOAT:    return DxgiFormatId::R32G32B32Float;
    case Format::R32G32_FLOAT:       return DxgiFormatId::R32G32Float;
    case Format::R16G16B16A16_UINT:  return DxgiFormatId::R16G16B16A16Uint;
    case Format::D32_FLOAT:
    case Format::D24_UNORM_S8_UINT:
    case Format::Unknown:
        return DxgiFormatId::Unknown;
    }
    return DxgiFormatId::Unknown;
}

DxgiFormatId ToDxgiIndexFormat(IndexType indexType) noexcept
{
    return indexType == IndexType::Uint32 ? DxgiFormatId::R32Uint : DxgiFormatId::R16Uint;
}

DxgiFormatId ToDxgiDepthDsvFormat(TextureFormat format) noexcept
{
    const FormatInfo info = GetFormatInfo(format);
    return info.IsDepthStencil ? info.Format : DxgiFormatId::Unknown;
}

DxgiFormatId ToDxgiDepthSrvFormat(TextureFormat format) noexcept
{
    const FormatInfo info = GetFormatInfo(format);
    return info.IsDepthStencil ? info.SrvFormat : info.Format;
}

DxgiFormatId ToDxgiTypelessFormat(TextureFormat format) noexcept
{
    return GetFormatInfo(format).TypelessFormat;
}

uint32_t ToDx12ResourceState(ResourceState state) noexcept
{
    switch (state)
    {
    case ResourceState::Undefined:
    case ResourceState::Common:           return ResourceStateBits::kCommon;
    case ResourceState::VertexBuffer:
    case ResourceState::ConstantBuffer:   return ResourceStateBits::kVertexAndConstantBuffer;
    case ResourceState::IndexBuffer:      return ResourceStateBits::kIndexBuffer;
    case ResourceState::ShaderResource:   return ResourceStateBits::kAllShaderResource;
    case ResourceState::UnorderedAccess:  return ResourceStateBits::kUnorderedAccess;
    case ResourceState::RenderTarget:     return ResourceStateBits::kRenderTarget;
    case ResourceState::DepthWrite:       return ResourceStateBits::kDepthWrite;
    case ResourceState::DepthRead:        return ResourceStateBits::kDepthRead;
    case ResourceState::DepthSampled:     return ResourceStateBits::kDepthRead | ResourceStateBits::kAllShaderResource;
    case ResourceState::CopySource:       return ResourceStateBits::kCopySource;
    case ResourceState::CopyDest:         return ResourceStateBits::kCopyDest;
    case ResourceState::IndirectArgs:     return ResourceStateBits::kIndirectArgument;
    case ResourceState::ShadingRateImage: return ResourceStateBits::kShadingRateSource;
    }
    return ResourceStateBits::kCommon;
}

EnhancedBarrierState ToDx12EnhancedBarrierState(ResourceState state) noexcept
{
    switch (state)
    {
    case ResourceState::Undefined:
        return {BarrierSyncBits::kNone, BarrierAccessBits::kNoAccess, BarrierLayoutId::Undefined};
    case ResourceState::Common:
        return {BarrierSyncBits::kAll, BarrierAccessBits::kCommon, BarrierLayoutId::Common};
    case ResourceState::VertexBuffer:
        return {BarrierSyncBits::kVertexShading, BarrierAccessBits::kVertexBuffer, BarrierLayoutId::GenericRead};
    case ResourceState::IndexBuffer:
        return {BarrierSyncBits::kIndexInput, BarrierAccessBits::kIndexBuffer, BarrierLayoutId::GenericRead};
    case ResourceState::ConstantBuffer:
        return {BarrierSyncBits::kAllShading, BarrierAccessBits::kConstantBuffer, BarrierLayoutId::GenericRead};
    case ResourceState::ShaderResource:
        return {BarrierSyncBits::kAllShading, BarrierAccessBits::kShaderResource, BarrierLayoutId::ShaderResource};
    case ResourceState::UnorderedAccess:
        return {BarrierSyncBits::kAllShading | BarrierSyncBits::kComputeShading,
                BarrierAccessBits::kUnorderedAccess, BarrierLayoutId::UnorderedAccess};
    case ResourceState::RenderTarget:
        return {BarrierSyncBits::kRenderTarget, BarrierAccessBits::kRenderTarget, BarrierLayoutId::RenderTarget};
    case ResourceState::DepthWrite:
        return {BarrierSyncBits::kDepthStencil, BarrierAccessBits::kDepthStencilWrite,
                BarrierLayoutId::DepthStencilWrite};
    case ResourceState::DepthRead:
        return {BarrierSyncBits::kDepthStencil, BarrierAccessBits::kDepthStencilRead,
                BarrierLayoutId::DepthStencilRead};
    case ResourceState::DepthSampled:
        return {BarrierSyncBits::kDepthStencil | BarrierSyncBits::kAllShading,
                BarrierAccessBits::kDepthStencilRead | BarrierAccessBits::kShaderResource,
                BarrierLayoutId::DepthStencilRead};
    case ResourceState::CopySource:
        return {BarrierSyncBits::kCopy, BarrierAccessBits::kCopySource, BarrierLayoutId::CopySource};
    case ResourceState::CopyDest:
        return {BarrierSyncBits::kCopy, BarrierAccessBits::kCopyDest, BarrierLayoutId::CopyDest};
    case ResourceState::IndirectArgs:
        return {BarrierSyncBits::kExecuteIndirect, BarrierAccessBits::kIndirectArgument, BarrierLayoutId::GenericRead};
    case ResourceState::ShadingRateImage:
        return {BarrierSyncBits::kPixelShading, BarrierAccessBits::kShadingRateSource,
                BarrierLayoutId::ShadingRateSource};
    }
    return {};
}

uint32_t ToDx12BufferResourceFlags(uint32_t engineBufferUsage) noexcept
{
    uint32_t flags = ResourceFlagBits::kNone;
    const auto usage = static_cast<BufferUsage>(engineBufferUsage);
    if ((usage & BufferUsage::Storage) != BufferUsage::None ||
        (usage & BufferUsage::AccelerationStructureStorage) != BufferUsage::None)
    {
        flags |= ResourceFlagBits::kAllowUnorderedAccess;
    }
    return flags;
}

uint32_t ToDx12TextureResourceFlags(uint32_t engineTextureUsage, TextureFormat format) noexcept
{
    uint32_t flags = ResourceFlagBits::kNone;
    const auto usage = static_cast<TextureUsage>(engineTextureUsage);
    const bool isDepth = GetFormatInfo(format).IsDepthStencil;
    const bool allowShaderResource = (usage & TextureUsage::ShaderResource) != TextureUsage::None;

    if ((usage & TextureUsage::RenderTarget) != TextureUsage::None && !isDepth)
    {
        flags |= ResourceFlagBits::kAllowRenderTarget;
    }
    if ((usage & TextureUsage::DepthStencil) != TextureUsage::None || isDepth)
    {
        flags |= ResourceFlagBits::kAllowDepthStencil;
        if (!allowShaderResource)
        {
            flags |= ResourceFlagBits::kDenyShaderResource;
        }
    }
    if ((usage & TextureUsage::UnorderedAccess) != TextureUsage::None && !isDepth)
    {
        flags |= ResourceFlagBits::kAllowUnorderedAccess;
    }
    return flags;
}

BlendId ToDx12BlendFactor(BlendFactor factor) noexcept
{
    switch (factor)
    {
    case BlendFactor::Zero:                  return BlendId::Zero;
    case BlendFactor::One:                   return BlendId::One;
    case BlendFactor::SrcColor:              return BlendId::SrcColor;
    case BlendFactor::OneMinusSrcColor:      return BlendId::InvSrcColor;
    case BlendFactor::DstColor:              return BlendId::DestColor;
    case BlendFactor::OneMinusDstColor:      return BlendId::InvDestColor;
    case BlendFactor::SrcAlpha:              return BlendId::SrcAlpha;
    case BlendFactor::OneMinusSrcAlpha:      return BlendId::InvSrcAlpha;
    case BlendFactor::DstAlpha:              return BlendId::DestAlpha;
    case BlendFactor::OneMinusDstAlpha:      return BlendId::InvDestAlpha;
    case BlendFactor::ConstantColor:
    case BlendFactor::ConstantAlpha:         return BlendId::BlendFactor;
    case BlendFactor::OneMinusConstantColor:
    case BlendFactor::OneMinusConstantAlpha: return BlendId::InvBlendFactor;
    case BlendFactor::AlphaSaturate:         return BlendId::SrcAlphaSat;
    case BlendFactor::Src1Color:             return BlendId::Src1Color;
    case BlendFactor::OneMinusSrc1Color:     return BlendId::InvSrc1Color;
    case BlendFactor::Src1Alpha:             return BlendId::Src1Alpha;
    case BlendFactor::OneMinusSrc1Alpha:     return BlendId::InvSrc1Alpha;
    }
    return BlendId::One;
}

BlendOpId ToDx12BlendOp(BlendOp op) noexcept
{
    switch (op)
    {
    case BlendOp::Add:             return BlendOpId::Add;
    case BlendOp::Subtract:        return BlendOpId::Subtract;
    case BlendOp::ReverseSubtract: return BlendOpId::RevSubtract;
    case BlendOp::Min:             return BlendOpId::Min;
    case BlendOp::Max:             return BlendOpId::Max;
    }
    return BlendOpId::Add;
}

ComparisonFuncId ToDx12ComparisonFunc(CompareOp op) noexcept
{
    switch (op)
    {
    case CompareOp::Never:          return ComparisonFuncId::Never;
    case CompareOp::Less:           return ComparisonFuncId::Less;
    case CompareOp::Equal:          return ComparisonFuncId::Equal;
    case CompareOp::LessOrEqual:    return ComparisonFuncId::LessEqual;
    case CompareOp::Greater:        return ComparisonFuncId::Greater;
    case CompareOp::NotEqual:       return ComparisonFuncId::NotEqual;
    case CompareOp::GreaterOrEqual: return ComparisonFuncId::GreaterEqual;
    case CompareOp::Always:         return ComparisonFuncId::Always;
    }
    return ComparisonFuncId::Always;
}

uint8_t ToDx12ColorWriteMask(uint32_t engineMask) noexcept
{
    return static_cast<uint8_t>(engineMask & 0xFu);
}

CullModeId ToDx12CullMode(CullModeFlags cullMode) noexcept
{
    switch (cullMode)
    {
    case CullModeFlagBits::Front: return CullModeId::Front;
    case CullModeFlagBits::Back:  return CullModeId::Back;
    case CullModeFlagBits::None:
    case CullModeFlagBits::FrontAndBack:
    default:
        return CullModeId::None;
    }
}

FillModeId ToDx12FillMode(PolygonMode polygonMode) noexcept
{
    switch (polygonMode)
    {
    case PolygonMode::Line:  return FillModeId::Wireframe;
    case PolygonMode::Point:
    case PolygonMode::Fill:
        return FillModeId::Solid;
    }
    return FillModeId::Solid;
}

bool ToDx12FrontCounterClockwise(FrontFace frontFace) noexcept
{
    return frontFace == FrontFace::CounterClockwise;
}

PrimitiveTopologyId ToDx12PrimitiveTopology(PrimitiveTopology topology) noexcept
{
    switch (topology)
    {
    case PrimitiveTopology::PointList:                 return PrimitiveTopologyId::PointList;
    case PrimitiveTopology::LineList:                  return PrimitiveTopologyId::LineList;
    case PrimitiveTopology::LineStrip:                 return PrimitiveTopologyId::LineStrip;
    case PrimitiveTopology::TriangleList:              return PrimitiveTopologyId::TriangleList;
    case PrimitiveTopology::TriangleStrip:             return PrimitiveTopologyId::TriangleStrip;
    case PrimitiveTopology::PatchList:                 return PrimitiveTopologyId::PatchList1ControlPoint;
    case PrimitiveTopology::LineListWithAdjacency:     return PrimitiveTopologyId::LineListAdj;
    case PrimitiveTopology::LineStripWithAdjacency:    return PrimitiveTopologyId::LineStripAdj;
    case PrimitiveTopology::TriangleListWithAdjacency: return PrimitiveTopologyId::TriangleListAdj;
    case PrimitiveTopology::TriangleStripWithAdjacency:return PrimitiveTopologyId::TriangleStripAdj;
    }
    return PrimitiveTopologyId::TriangleList;
}

PrimitiveTopologyTypeId ToDx12PrimitiveTopologyType(PrimitiveTopology topology) noexcept
{
    switch (topology)
    {
    case PrimitiveTopology::PointList:
        return PrimitiveTopologyTypeId::Point;
    case PrimitiveTopology::LineList:
    case PrimitiveTopology::LineStrip:
    case PrimitiveTopology::LineListWithAdjacency:
    case PrimitiveTopology::LineStripWithAdjacency:
        return PrimitiveTopologyTypeId::Line;
    case PrimitiveTopology::TriangleList:
    case PrimitiveTopology::TriangleStrip:
    case PrimitiveTopology::TriangleListWithAdjacency:
    case PrimitiveTopology::TriangleStripWithAdjacency:
        return PrimitiveTopologyTypeId::Triangle;
    case PrimitiveTopology::PatchList:
        return PrimitiveTopologyTypeId::Patch;
    }
    return PrimitiveTopologyTypeId::Triangle;
}

ShaderVisibilityId ToDx12ShaderVisibility(uint32_t engineStageMask) noexcept
{
    uint32_t count = 0u;
    ShaderVisibilityId visibility = ShaderVisibilityId::All;
    if (HasFlag(engineStageMask, kShaderStageVertex))
    {
        ++count;
        visibility = ShaderVisibilityId::Vertex;
    }
    if (HasFlag(engineStageMask, kShaderStageFragment))
    {
        ++count;
        visibility = ShaderVisibilityId::Pixel;
    }
    if (HasFlag(engineStageMask, kShaderStageTask))
    {
        ++count;
        visibility = ShaderVisibilityId::Amplification;
    }
    if (HasFlag(engineStageMask, kShaderStageMesh))
    {
        ++count;
        visibility = ShaderVisibilityId::Mesh;
    }
    // Compute pipelines bind root signatures across the compute stage using All visibility.
    if (HasFlag(engineStageMask, kShaderStageCompute))
    {
        return ShaderVisibilityId::All;
    }
    return count == 1u ? visibility : ShaderVisibilityId::All;
}

AddressModeId ToDx12AddressMode(uint32_t engineAddressMode) noexcept
{
    // Engine sampler address modes follow Vulkan's VkSamplerAddressMode order.
    switch (engineAddressMode)
    {
    case 0u: return AddressModeId::Wrap;
    case 1u: return AddressModeId::Mirror;
    case 2u: return AddressModeId::Clamp;
    case 3u: return AddressModeId::Border;
    case 4u: return AddressModeId::MirrorOnce;
    default: return AddressModeId::Clamp;
    }
}

FilterId ToDx12Filter(uint32_t minFilter, uint32_t magFilter, uint32_t mipFilter,
                      bool compareEnable, float maxAnisotropy) noexcept
{
    const bool anisotropic = maxAnisotropy > 1.0f && minFilter != 0u && magFilter != 0u && mipFilter != 0u;
    if (compareEnable)
    {
        if (anisotropic)
        {
            return FilterId::ComparisonAnisotropic;
        }
        return (minFilter == 0u && magFilter == 0u) ? FilterId::ComparisonMinMagMipPoint
                                                    : FilterId::ComparisonMinMagMipLinear;
    }

    if (anisotropic)
    {
        return FilterId::Anisotropic;
    }
    if (minFilter == 0u && magFilter == 0u)
    {
        return mipFilter == 0u ? FilterId::MinMagMipPoint : FilterId::MinMagPointMipLinear;
    }
    return mipFilter == 0u ? FilterId::MinMagLinearMipPoint : FilterId::MinMagMipLinear;
}

RootSignaturePlan BuildRootSignaturePlan(std::span<const DescriptorSetLayoutDesc> setLayouts,
                                         uint32_t pushConstantSizeBytes,
                                         uint32_t pushConstantStagesMask,
                                         bool allowInputAssembler,
                                         uint32_t pushConstantRegisterSpace,
                                         bool enableDirectHeapIndexing)
{
    RootSignaturePlan plan{};
    plan.AllowInputAssembler = allowInputAssembler;
    plan.EnableDirectHeapIndexing = enableDirectHeapIndexing;
    plan.Flags = allowInputAssembler ? RootSignatureFlagBits::kAllowInputAssemblerInputLayout
                                     : RootSignatureFlagBits::kNone;
    if (enableDirectHeapIndexing)
    {
        plan.Flags |= RootSignatureFlagBits::kCbvSrvUavHeapDirectlyIndexed |
                      RootSignatureFlagBits::kSamplerHeapDirectlyIndexed;
    }
    plan.RootConstantSizeBytes = pushConstantSizeBytes;

    // Emit 32-bit root constants first so hot per-draw updates sit at root slot 0.
    if (pushConstantSizeBytes > 0u)
    {
        const uint64_t dwordCount = (static_cast<uint64_t>(pushConstantSizeBytes) + 3ull) / 4ull;
        if (dwordCount > kMaxRootSignatureDwords)
        {
            plan.ErrorMessage = "DX12 root signature push constants exceed the 64-DWORD hardware limit";
            return plan;
        }

        RootParameterPlan param{};
        param.Kind = RootParameterKind::RootConstants;
        param.Visibility = ToDx12ShaderVisibility(pushConstantStagesMask);
        param.ConstantRegister = 0u;
        param.ConstantSpace = pushConstantRegisterSpace;
        param.ConstantCount32Bit = static_cast<uint32_t>(dwordCount);

        plan.RootConstantParamIndex = static_cast<uint32_t>(plan.Parameters.size());
        plan.RootConstantCount32Bit = param.ConstantCount32Bit;
        plan.TotalDwords += param.DwordCost();
        plan.Parameters.push_back(std::move(param));
    }

    for (size_t setIndex = 0; setIndex < setLayouts.size(); ++setIndex)
    {
        const DescriptorSetLayoutDesc& layout = setLayouts[setIndex];
        if (layout.bindings.empty())
        {
            continue;
        }

        RootParameterPlan resourceTable{};
        resourceTable.Kind = RootParameterKind::DescriptorTable;
        resourceTable.DescriptorSetIndex = static_cast<uint32_t>(setIndex);
        resourceTable.IsSamplerTable = false;
        bool hasResourceVisibility = false;

        RootParameterPlan samplerTable{};
        samplerTable.Kind = RootParameterKind::DescriptorTable;
        samplerTable.DescriptorSetIndex = static_cast<uint32_t>(setIndex);
        samplerTable.IsSamplerTable = true;
        bool hasSamplerVisibility = false;

        const uint32_t space = static_cast<uint32_t>(setIndex);

        for (const DescriptorBinding& binding : layout.bindings)
        {
            if (binding.count == 0u)
            {
                plan.ErrorMessage = "DX12 root signature binding has zero descriptor count";
                return plan;
            }

            const ShaderVisibilityId bindingVis = ToDx12ShaderVisibility(binding.shaderStages);
            auto recordResourceVis = [&]()
            {
                resourceTable.Visibility = hasResourceVisibility
                                               ? CombineVisibility(resourceTable.Visibility, bindingVis)
                                               : bindingVis;
                hasResourceVisibility = true;
            };
            auto recordSamplerVis = [&]()
            {
                samplerTable.Visibility = hasSamplerVisibility
                                              ? CombineVisibility(samplerTable.Visibility, bindingVis)
                                              : bindingVis;
                hasSamplerVisibility = true;
            };

            const bool readOnlyStorageBuffer = HasFlag(binding.flags, kDescriptorBindingReadOnlyStorage);
            const bool isUnbounded = (binding.count == kUnboundedDescriptorCount);
            const uint64_t nextResCount = isUnbounded
                                              ? static_cast<uint64_t>(resourceTable.TotalDescriptors)
                                              : static_cast<uint64_t>(resourceTable.TotalDescriptors) + binding.count;
            const uint64_t nextSampCount = isUnbounded
                                               ? static_cast<uint64_t>(samplerTable.TotalDescriptors)
                                               : static_cast<uint64_t>(samplerTable.TotalDescriptors) + binding.count;
            const bool resAlreadyUnbounded = resourceTable.HasUnboundedRange;
            const bool sampAlreadyUnbounded = samplerTable.HasUnboundedRange;
            if ((resAlreadyUnbounded && binding.type != DescriptorType::Sampler) ||
                (sampAlreadyUnbounded &&
                 (binding.type == DescriptorType::Sampler || binding.type == DescriptorType::CombinedImageSampler)))
            {
                plan.ErrorMessage = "DX12 unbounded descriptor range must be the last range in its table";
                return plan;
            }

            switch (binding.type)
            {
            case DescriptorType::UniformBuffer:
                if (nextResCount > std::numeric_limits<uint32_t>::max())
                {
                    plan.ErrorMessage = "DX12 descriptor table count overflow";
                    return plan;
                }
                recordResourceVis();
                AppendRange(resourceTable, DescriptorRangeTypeId::Cbv, binding.binding, space,
                            binding.count, binding.binding);
                break;

            case DescriptorType::StorageBuffer:
                if (nextResCount > std::numeric_limits<uint32_t>::max())
                {
                    plan.ErrorMessage = "DX12 descriptor table count overflow";
                    return plan;
                }
                recordResourceVis();
                AppendRange(resourceTable,
                            readOnlyStorageBuffer ? DescriptorRangeTypeId::Srv : DescriptorRangeTypeId::Uav,
                            binding.binding, space, binding.count, binding.binding);
                break;

            case DescriptorType::Texture:
            case DescriptorType::AccelerationStructure:
                if (nextResCount > std::numeric_limits<uint32_t>::max())
                {
                    plan.ErrorMessage = "DX12 descriptor table count overflow";
                    return plan;
                }
                recordResourceVis();
                AppendRange(resourceTable, DescriptorRangeTypeId::Srv, binding.binding, space,
                            binding.count, binding.binding);
                break;

            case DescriptorType::StorageImage:
                if (nextResCount > std::numeric_limits<uint32_t>::max())
                {
                    plan.ErrorMessage = "DX12 descriptor table count overflow";
                    return plan;
                }
                recordResourceVis();
                AppendRange(resourceTable,
                            binding.storageReadOnly ? DescriptorRangeTypeId::Srv : DescriptorRangeTypeId::Uav,
                            binding.binding, space, binding.count, binding.binding);
                break;

            case DescriptorType::Sampler:
                if (nextSampCount > std::numeric_limits<uint32_t>::max())
                {
                    plan.ErrorMessage = "DX12 sampler table count overflow";
                    return plan;
                }
                recordSamplerVis();
                AppendRange(samplerTable, DescriptorRangeTypeId::Sampler, binding.binding, space,
                            binding.count, binding.binding);
                break;

            case DescriptorType::CombinedImageSampler:
                if (nextResCount > std::numeric_limits<uint32_t>::max() ||
                    nextSampCount > std::numeric_limits<uint32_t>::max())
                {
                    plan.ErrorMessage = "DX12 combined descriptor table count overflow";
                    return plan;
                }
                // D3D12 forbids mixing samplers and CBV/SRV/UAVs in one descriptor table.
                recordResourceVis();
                AppendRange(resourceTable, DescriptorRangeTypeId::Srv, binding.binding, space,
                            binding.count, binding.binding);
                recordSamplerVis();
                AppendRange(samplerTable, DescriptorRangeTypeId::Sampler, binding.binding, space,
                            binding.count, binding.binding);
                break;
            }
        }

        if (!resourceTable.Ranges.empty())
        {
            plan.TotalDwords += resourceTable.DwordCost();
            plan.Parameters.push_back(std::move(resourceTable));
        }
        if (!samplerTable.Ranges.empty())
        {
            plan.TotalDwords += samplerTable.DwordCost();
            plan.Parameters.push_back(std::move(samplerTable));
        }

        if (plan.TotalDwords > kMaxRootSignatureDwords)
        {
            plan.ErrorMessage = "DX12 root signature exceeds the 64-DWORD hardware limit";
            return plan;
        }
    }

    plan.Valid = true;
    return plan;
}

IndirectSignatureSpec GetIndirectSignatureSpec(IndirectSignatureKind kind) noexcept
{
    switch (kind)
    {
    case IndirectSignatureKind::Draw:             return {kind, 16u, 1u};
    case IndirectSignatureKind::DrawIndexed:      return {kind, 20u, 1u};
    case IndirectSignatureKind::Dispatch:         return {kind, 12u, 1u};
    case IndirectSignatureKind::DispatchMesh:     return {kind, 12u, 1u};
    case IndirectSignatureKind::DrawIndexedCount: return {kind, 20u, 1u};
    }
    return {kind, 0u, 0u};
}

MeshPipelineStreamPlan ValidateMeshPipelineStream(bool hasAmplificationShader,
                                                  bool hasMeshShader,
                                                  bool hasPixelShader,
                                                  uint32_t colorTargetCount,
                                                  bool hasDepthTarget,
                                                  uint32_t sampleCount)
{
    MeshPipelineStreamPlan plan{};
    plan.HasAmplificationShader = hasAmplificationShader;
    plan.HasMeshShader = hasMeshShader;
    plan.HasPixelShader = hasPixelShader;
    plan.ColorTargetCount = colorTargetCount;
    plan.HasDepthTarget = hasDepthTarget;
    plan.SampleCount = sampleCount;

    if (!hasMeshShader)
    {
        plan.ErrorMessage = "DX12 mesh pipeline requires a MeshShader stage";
        return plan;
    }
    if (colorTargetCount > 8u)
    {
        plan.ErrorMessage = "DX12 mesh pipeline exceeds 8 simultaneous render targets";
        return plan;
    }
    if (sampleCount == 0u || (sampleCount != 1u && sampleCount != 2u && sampleCount != 4u && sampleCount != 8u))
    {
        plan.ErrorMessage = "DX12 mesh pipeline sample count must be 1, 2, 4, or 8";
        return plan;
    }
    if (colorTargetCount == 0u && !hasDepthTarget)
    {
        plan.ErrorMessage = "DX12 mesh pipeline requires at least one color or depth target";
        return plan;
    }
    plan.Valid = true;
    return plan;
}

HdrNegotiationPlan PlanDx12HdrSwapchain(HdrOutputMode requestedMode,
                                        HdrSwapchainBitDepth bitDepth,
                                        bool supportsHdr10Pq,
                                        bool supportsScRgb) noexcept
{
    HdrNegotiationPlan out{};
    if (requestedMode == HdrOutputMode::Off)
    {
        out.Valid = true;
        return out;
    }

    const bool wantsScRgb = (requestedMode == HdrOutputMode::ScRGB) ||
                            (requestedMode == HdrOutputMode::Auto && bitDepth == HdrSwapchainBitDepth::Float16);
    if (wantsScRgb && supportsScRgb)
    {
        out.Valid = true;
        out.Format = DxgiFormatId::R16G16B16A16Float;
        out.EngineFormat = TextureFormat::R16G16B16A16_FLOAT;
        out.ColorSpace = DxgiColorSpaceId::RgbFullG10NoneP709;
        out.ResolvedMode = HdrOutputMode::ScRGB;
        return out;
    }

    if ((requestedMode == HdrOutputMode::HDR10_PQ || requestedMode == HdrOutputMode::HDR10Plus ||
         requestedMode == HdrOutputMode::Auto || requestedMode == HdrOutputMode::ScRGB) &&
        supportsHdr10Pq)
    {
        out.Valid = true;
        out.Format = DxgiFormatId::R10G10B10A2Unorm;
        out.EngineFormat = TextureFormat::RGB10A2_UNORM;
        out.ColorSpace = DxgiColorSpaceId::RgbFullG2084NoneP2020;
        out.ResolvedMode = HdrOutputMode::HDR10_PQ;
        return out;
    }

    if (requestedMode == HdrOutputMode::Auto && supportsScRgb)
    {
        out.Valid = true;
        out.Format = DxgiFormatId::R16G16B16A16Float;
        out.EngineFormat = TextureFormat::R16G16B16A16_FLOAT;
        out.ColorSpace = DxgiColorSpaceId::RgbFullG10NoneP709;
        out.ResolvedMode = HdrOutputMode::ScRGB;
        return out;
    }

    out.Valid = false;
    return out;
}

ShadingRateId ToDx12ShadingRate(ShadingRate rate) noexcept
{
    switch (rate)
    {
    case ShadingRate::Rate1x1: return ShadingRateId::Rate1x1;
    case ShadingRate::Rate1x2: return ShadingRateId::Rate1x2;
    case ShadingRate::Rate2x1: return ShadingRateId::Rate2x1;
    case ShadingRate::Rate2x2: return ShadingRateId::Rate2x2;
    case ShadingRate::Rate2x4: return ShadingRateId::Rate2x4;
    case ShadingRate::Rate4x2: return ShadingRateId::Rate4x2;
    case ShadingRate::Rate4x4: return ShadingRateId::Rate4x4;
    }
    return ShadingRateId::Rate1x1;
}

ShadingRateCombinerId ToDx12ShadingRateCombiner(ShadingRateCombiner combiner) noexcept
{
    switch (combiner)
    {
    case ShadingRateCombiner::Keep:    return ShadingRateCombinerId::Passthrough;
    case ShadingRateCombiner::Replace: return ShadingRateCombinerId::Override;
    case ShadingRateCombiner::Min:     return ShadingRateCombinerId::Min;
    case ShadingRateCombiner::Max:     return ShadingRateCombinerId::Max;
    case ShadingRateCombiner::Mul:     return ShadingRateCombinerId::Sum;
    }
    return ShadingRateCombinerId::Passthrough;
}

TextureBarrierSubresourcePlan PlanTextureBarrierSubresources(uint32_t baseMip,
                                                             uint32_t levelCount,
                                                             uint32_t baseLayer,
                                                             uint32_t layerCount,
                                                             uint32_t totalMips,
                                                             uint32_t totalLayers) noexcept
{
    TextureBarrierSubresourcePlan plan{};
    const uint32_t safeMips = std::max(1u, totalMips);
    const uint32_t safeLayers = std::max(1u, totalLayers);

    if (levelCount == 0u || layerCount == 0u || baseMip >= safeMips || baseLayer >= safeLayers ||
        (baseMip == 0u && baseLayer == 0u && levelCount >= safeMips && layerCount >= safeLayers))
    {
        return plan;
    }

    plan.IsAllSubresources = false;
    if (levelCount == 1u && layerCount == 1u)
    {
        plan.IndexOrFirstMipLevel = baseMip + baseLayer * safeMips;
        plan.NumMipLevels = 0u;
        return plan;
    }

    plan.IndexOrFirstMipLevel = baseMip;
    plan.NumMipLevels = std::min(levelCount, safeMips - baseMip);
    plan.FirstArraySlice = baseLayer;
    plan.NumArraySlices = std::min(layerCount, safeLayers - baseLayer);
    plan.FirstPlane = 0u;
    plan.NumPlanes = 1u;
    return plan;
}

uint32_t ResolveIndirectCommandStride(IndirectSignatureKind kind,
                                      uint32_t requestedStrideBytes) noexcept
{
    return std::max(GetIndirectSignatureSpec(kind).StrideBytes, requestedStrideBytes);
}

} // namespace GameEngine::Rendering::DX12
