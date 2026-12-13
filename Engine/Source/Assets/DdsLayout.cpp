#include "Assets/DdsLayout.h"

#include "Types/LittleEndianReader.h"

#include <algorithm>
#include <array>
#include <bit>
#include <format>

namespace GameEngine {

namespace
{
    constexpr uint32 MakeFourCC(char a, char b, char c, char d)
    {
        return static_cast<uint32>(static_cast<uint8>(a)) | (static_cast<uint32>(static_cast<uint8>(b)) << 8) |
               (static_cast<uint32>(static_cast<uint8>(c)) << 16) | (static_cast<uint32>(static_cast<uint8>(d)) << 24);
    }

    constexpr uint32 kDdsMagic = MakeFourCC('D', 'D', 'S', ' ');
    constexpr uint32 kFourCCDx10 = MakeFourCC('D', 'X', '1', '0');
    constexpr uint32 kHeaderBytes = 124;
    constexpr uint32 kPixelFormatBytes = 32;
    constexpr uint32 kHeaderFlagDepth = 0x800000;
    constexpr uint32 kPixelFormatFlagFourCC = 0x4;
    constexpr uint32 kPixelFormatFlagRgb = 0x40;
    constexpr uint32 kCaps2CubeMap = 0x200;
    constexpr uint32 kCaps2Volume = 0x200000;
    constexpr uint32 kDx10DimensionTexture2D = 3;
    constexpr uint32 kDx10MiscTextureCube = 0x4;
    // The largest 2D texture side that Vulkan, Metal and WebGPU desktop devices take.
    constexpr uint32 kMaxSide = 16384;

    // The 32-bit words of the DDS header, after the magic number, by index.
    namespace HeaderWord
    {
        constexpr size_t kSize = 0;
        constexpr size_t kFlags = 1;
        constexpr size_t kHeight = 2;
        constexpr size_t kWidth = 3;
        constexpr size_t kDepth = 5;
        constexpr size_t kMipMapCount = 6;
        constexpr size_t kPixelFormatSize = 18;
        constexpr size_t kPixelFormatFlags = 19;
        constexpr size_t kFourCC = 20;
        constexpr size_t kRgbBitCount = 21;
        constexpr size_t kRedMask = 22;
        constexpr size_t kGreenMask = 23;
        constexpr size_t kBlueMask = 24;
        constexpr size_t kAlphaMask = 25;
        constexpr size_t kCaps2 = 27;
        constexpr size_t kCount = kHeaderBytes / 4;
    } // namespace HeaderWord

    // The words of the DX10 header extension, by index.
    namespace Dx10Word
    {
        constexpr size_t kDxgiFormat = 0;
        constexpr size_t kResourceDimension = 1;
        constexpr size_t kMiscFlag = 2;
        constexpr size_t kArraySize = 3;
        constexpr size_t kCount = 5;
    } // namespace Dx10Word

    using Header = std::array<uint32, HeaderWord::kCount>;

    struct DdsFormat
    {
        TextureFormat Format = TextureFormat::Unknown;
        uint32 Channels = 0;
        TextureColorSpace ColorSpace = TextureColorSpace::Linear;
        bool SwapRedBlue = false;
    };

    constexpr DdsFormat kBC1{TextureFormat::BC1, 4};
    constexpr DdsFormat kBC3{TextureFormat::BC3, 4};
    constexpr DdsFormat kBC4{TextureFormat::BC4, 1};
    constexpr DdsFormat kBC5{TextureFormat::BC5, 2};
    constexpr DdsFormat kRgba8{TextureFormat::RGBA8, 4};
    constexpr DdsFormat kRgba32F{TextureFormat::RGBA32F, 4};

    constexpr DdsFormat Srgb(DdsFormat format)
    {
        format.ColorSpace = TextureColorSpace::SRGB;
        return format;
    }

    constexpr DdsFormat SwappedRedBlue(DdsFormat format)
    {
        format.SwapRedBlue = true;
        return format;
    }

    std::optional<DdsFormat> FormatOfDxgi(uint32 dxgiFormat)
    {
        switch (dxgiFormat)
        {
        case 2: return kRgba32F;                        // R32G32B32A32_FLOAT
        case 28: return kRgba8;                         // R8G8B8A8_UNORM
        case 29: return Srgb(kRgba8);                   // R8G8B8A8_UNORM_SRGB
        case 71: return kBC1;                           // BC1_UNORM
        case 72: return Srgb(kBC1);                     // BC1_UNORM_SRGB
        case 77: return kBC3;                           // BC3_UNORM
        case 78: return Srgb(kBC3);                     // BC3_UNORM_SRGB
        case 80: return kBC4;                           // BC4_UNORM
        case 83: return kBC5;                           // BC5_UNORM
        case 87: return SwappedRedBlue(kRgba8);         // B8G8R8A8_UNORM
        case 91: return Srgb(SwappedRedBlue(kRgba8));   // B8G8R8A8_UNORM_SRGB
        case 95: return DdsFormat{TextureFormat::BC6H, 3}; // BC6H_UF16
        case 98: return DdsFormat{TextureFormat::BC7, 4};  // BC7_UNORM
        case 99: return Srgb(DdsFormat{TextureFormat::BC7, 4}); // BC7_UNORM_SRGB
        default: return std::nullopt;
        }
    }

    // A header without the DX10 extension names its format by a FourCC code or by its channel masks.
    std::optional<DdsFormat> FormatOfLegacyHeader(const Header& header)
    {
        const uint32 flags = header[HeaderWord::kPixelFormatFlags];
        if (flags & kPixelFormatFlagFourCC)
        {
            switch (header[HeaderWord::kFourCC])
            {
            case MakeFourCC('D', 'X', 'T', '1'): return kBC1;
            case MakeFourCC('D', 'X', 'T', '5'): return kBC3;
            case MakeFourCC('A', 'T', 'I', '1'):
            case MakeFourCC('B', 'C', '4', 'U'): return kBC4;
            case MakeFourCC('A', 'T', 'I', '2'):
            case MakeFourCC('B', 'C', '5', 'U'): return kBC5;
            case 116: return kRgba32F; // D3DFMT_A32B32G32R32F
            default: return std::nullopt;
            }
        }
        if (!(flags & kPixelFormatFlagRgb) || header[HeaderWord::kRgbBitCount] != 32 || header[HeaderWord::kGreenMask] != 0x0000ff00u ||
            header[HeaderWord::kAlphaMask] != 0xff000000u)
            return std::nullopt;
        if (header[HeaderWord::kRedMask] == 0x000000ffu && header[HeaderWord::kBlueMask] == 0x00ff0000u)
            return kRgba8;
        if (header[HeaderWord::kRedMask] == 0x00ff0000u && header[HeaderWord::kBlueMask] == 0x000000ffu)
            return SwappedRedBlue(kRgba8);
        return std::nullopt;
    }

    constexpr const char* kBc2Refusal = "BC2, which does not load; save it as BC3 (DXT5) or BC7";

    // The cause and the fix for a BC2 or premultiplied-alpha FourCC code. Null for every other code.
    const char* RefusalOfFourCC(uint32 fourCC)
    {
        switch (fourCC)
        {
        case MakeFourCC('D', 'X', 'T', '2'):
            return "BC2 with premultiplied alpha, which does not load; save it as BC3 (DXT5) or BC7 with straight alpha";
        case MakeFourCC('D', 'X', 'T', '3'): return kBc2Refusal;
        case MakeFourCC('D', 'X', 'T', '4'):
            return "BC3 with premultiplied alpha, which does not load; save it as BC3 (DXT5) or BC7 with straight alpha";
        default: return nullptr;
        }
    }

    // The cause and the fix for a BC2 DXGI format. Null for every other format.
    const char* RefusalOfDxgi(uint32 dxgiFormat)
    {
        return dxgiFormat == 74 || dxgiFormat == 75 ? kBc2Refusal : nullptr; // BC2_UNORM, BC2_UNORM_SRGB
    }

    std::string DescribeFourCC(uint32 fourCC)
    {
        std::string text;
        for (uint32 byte = 0; byte < 4; ++byte)
        {
            const char character = static_cast<char>((fourCC >> (8 * byte)) & 0xff);
            if (character < ' ' || character > '~')
                return std::format("FourCC {}", fourCC);
            text += character;
        }
        return std::format("FourCC '{}'", text);
    }

    std::string DescribeLegacyFormat(const Header& header)
    {
        if (header[HeaderWord::kPixelFormatFlags] & kPixelFormatFlagFourCC)
            return DescribeFourCC(header[HeaderWord::kFourCC]);
        return std::format("a {}-bit format with masks R {:#x}, G {:#x}, B {:#x}, A {:#x}", header[HeaderWord::kRgbBitCount],
                           header[HeaderWord::kRedMask], header[HeaderWord::kGreenMask], header[HeaderWord::kBlueMask], header[HeaderWord::kAlphaMask]);
    }

    uint64 LevelBytes(TextureFormat format, uint32 width, uint32 height)
    {
        if (const uint64 blockBytes = TextureFormatBlockBytes(format))
            return ((static_cast<uint64>(width) + 3) / 4) * ((static_cast<uint64>(height) + 3) / 4) * blockBytes;
        const uint64 texelBytes = format == TextureFormat::RGBA32F ? 16 : 4;
        return static_cast<uint64>(width) * height * texelBytes;
    }

    constexpr const char* kSupportedFormats =
        "save it as BC1, BC3, BC4, BC5, BC6H (unsigned), BC7, RGBA8, BGRA8 or RGBA32F";
} // namespace

std::optional<DdsLayout> ReadDdsHeader(std::span<const uint8> prefix, std::string& error)
{
    LittleEndianReader reader(prefix);
    uint32 magic = 0;
    if (!reader.Read(magic) || magic != kDdsMagic)
    {
        error = "not a DDS file: the file does not start with 'DDS '";
        return std::nullopt;
    }
    Header header{};
    for (uint32& word : header)
    {
        if (!reader.Read(word))
        {
            error = std::format("truncated DDS header: the file has {} bytes", prefix.size());
            return std::nullopt;
        }
    }
    if (header[HeaderWord::kSize] != kHeaderBytes || header[HeaderWord::kPixelFormatSize] != kPixelFormatBytes)
    {
        error = std::format("corrupt DDS header: header size {} and pixel format size {}, expected {} and {}",
                            header[HeaderWord::kSize], header[HeaderWord::kPixelFormatSize], kHeaderBytes, kPixelFormatBytes);
        return std::nullopt;
    }

    std::optional<DdsFormat> format;
    if ((header[HeaderWord::kPixelFormatFlags] & kPixelFormatFlagFourCC) && header[HeaderWord::kFourCC] == kFourCCDx10)
    {
        std::array<uint32, Dx10Word::kCount> dx10{};
        for (uint32& word : dx10)
        {
            if (!reader.Read(word))
            {
                error = std::format("truncated DDS DX10 header: the file has {} bytes", prefix.size());
                return std::nullopt;
            }
        }
        if (dx10[Dx10Word::kResourceDimension] != kDx10DimensionTexture2D || (dx10[Dx10Word::kMiscFlag] & kDx10MiscTextureCube) ||
            dx10[Dx10Word::kArraySize] != 1)
        {
            error = std::format("only a single 2D texture loads; this DDS file has resource dimension {}, {} "
                                "array element(s){}",
                                dx10[Dx10Word::kResourceDimension], dx10[Dx10Word::kArraySize],
                                (dx10[Dx10Word::kMiscFlag] & kDx10MiscTextureCube) ? " and is a cube map" : "");
            return std::nullopt;
        }
        format = FormatOfDxgi(dx10[Dx10Word::kDxgiFormat]);
        if (!format)
        {
            const uint32 dxgiFormat = dx10[Dx10Word::kDxgiFormat];
            if (const char* refusal = RefusalOfDxgi(dxgiFormat))
                error = std::format("DXGI format {} is {}", dxgiFormat, refusal);
            else
                error = std::format("DXGI format {} is not supported; {}", dxgiFormat, kSupportedFormats);
            return std::nullopt;
        }
    }
    else
    {
        format = FormatOfLegacyHeader(header);
        if (!format)
        {
            const char* refusal = (header[HeaderWord::kPixelFormatFlags] & kPixelFormatFlagFourCC)
                                      ? RefusalOfFourCC(header[HeaderWord::kFourCC])
                                      : nullptr;
            if (refusal)
                error = std::format("{} is {}", DescribeLegacyFormat(header), refusal);
            else
                error = std::format("{} is not supported; {}", DescribeLegacyFormat(header), kSupportedFormats);
            return std::nullopt;
        }
    }

    if ((header[HeaderWord::kCaps2] & (kCaps2CubeMap | kCaps2Volume)) || ((header[HeaderWord::kFlags] & kHeaderFlagDepth) && header[HeaderWord::kDepth] > 1))
    {
        error = "only a single 2D texture loads; this DDS file is a cube map or a volume";
        return std::nullopt;
    }
    const uint32 width = header[HeaderWord::kWidth];
    const uint32 height = header[HeaderWord::kHeight];
    if (width == 0 || height == 0 || width > kMaxSide || height > kMaxSide)
    {
        error = std::format("DDS size {}x{} is out of range; each side must be 1 to {}", width, height, kMaxSide);
        return std::nullopt;
    }
    const uint32 fullChain = static_cast<uint32>(std::bit_width(std::max(width, height)));
    const uint32 levels = std::max(header[HeaderWord::kMipMapCount], 1u);
    if (levels > fullChain)
    {
        error = std::format("DDS mip count {} is larger than the {} levels of a {}x{} texture", levels, fullChain,
                            width, height);
        return std::nullopt;
    }

    DdsLayout layout;
    layout.Width = width;
    layout.Height = height;
    layout.Channels = format->Channels;
    layout.Format = format->Format;
    layout.ColorSpace = format->ColorSpace;
    layout.SwapRedBlue = format->SwapRedBlue;
    layout.DataOffset = reader.Offset();
    layout.MipChain.reserve(levels);
    for (uint32 level = 0; level < levels; ++level)
    {
        TextureMipDesc mip;
        mip.Width = std::max(width >> level, 1u);
        mip.Height = std::max(height >> level, 1u);
        mip.Offset = layout.DataBytes;
        mip.Size = LevelBytes(layout.Format, mip.Width, mip.Height);
        layout.DataBytes += mip.Size;
        layout.MipChain.push_back(mip);
    }
    return layout;
}

std::optional<DdsLayout> ReadDdsLayout(std::span<const uint8> file, std::string& error)
{
    std::optional<DdsLayout> layout = ReadDdsHeader(file, error);
    if (layout && layout->DataBytes > file.size() - layout->DataOffset)
    {
        error = std::format("truncated DDS file: its {} level(s) need {} bytes after the header, the file has {}",
                            layout->MipChain.size(), layout->DataBytes, file.size() - layout->DataOffset);
        return std::nullopt;
    }
    return layout;
}

} // namespace GameEngine
