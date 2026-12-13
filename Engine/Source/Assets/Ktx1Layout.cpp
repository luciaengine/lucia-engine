#include "Assets/Ktx1Layout.h"

#include "Types/LittleEndianReader.h"

#include <algorithm>
#include <array>
#include <bit>
#include <format>

namespace GameEngine {

namespace
{
    constexpr std::array<uint8, 12> kIdentifier{0xAB, 'K', 'T', 'X', ' ', '1', '1', 0xBB, '\r', '\n', 0x1A, '\n'};
    // The endianness field of a file written in the byte order of the reader.
    constexpr uint32 kSameEndianness = 0x04030201;
    constexpr uint32 kSwappedEndianness = 0x01020304;
    constexpr uint32 kCubeFaces = 6;
    // The largest 2D texture side that Vulkan, Metal and WebGPU desktop devices take.
    constexpr uint32 kMaxSide = 16384;

    constexpr uint32 kGlUnsignedByte = 0x1401;
    constexpr uint32 kGlRgba = 0x1908;

    // The 32-bit fields of the KTX1 header, after the identifier, by index.
    namespace HeaderWord
    {
        constexpr size_t kEndianness = 0;
        constexpr size_t kGlType = 1;
        constexpr size_t kGlTypeSize = 2;
        constexpr size_t kGlFormat = 3;
        constexpr size_t kGlInternalFormat = 4;
        constexpr size_t kPixelWidth = 6;
        constexpr size_t kPixelHeight = 7;
        constexpr size_t kPixelDepth = 8;
        constexpr size_t kArrayElements = 9;
        constexpr size_t kFaces = 10;
        constexpr size_t kMipLevels = 11;
        constexpr size_t kKeyValueBytes = 12;
        constexpr size_t kCount = 13;
    } // namespace HeaderWord

    using Header = std::array<uint32, HeaderWord::kCount>;

    struct Ktx1Format
    {
        TextureFormat Format = TextureFormat::Unknown;
        uint32 Channels = 0;
        TextureColorSpace ColorSpace = TextureColorSpace::Linear;
    };

    constexpr Ktx1Format Srgb(Ktx1Format format)
    {
        format.ColorSpace = TextureColorSpace::SRGB;
        return format;
    }

    constexpr Ktx1Format kRgba8{TextureFormat::RGBA8, 4};
    constexpr Ktx1Format kBC1{TextureFormat::BC1, 4};
    constexpr Ktx1Format kBC3{TextureFormat::BC3, 4};
    constexpr Ktx1Format kBC7{TextureFormat::BC7, 4};

    std::optional<Ktx1Format> FormatOfGlInternalFormat(uint32 glInternalFormat)
    {
        switch (glInternalFormat)
        {
        case 0x8058: return kRgba8;                              // GL_RGBA8
        case 0x8C43: return Srgb(kRgba8);                        // GL_SRGB8_ALPHA8
        case 0x83F0:                                             // GL_COMPRESSED_RGB_S3TC_DXT1_EXT
        case 0x83F1: return kBC1;                                // GL_COMPRESSED_RGBA_S3TC_DXT1_EXT
        case 0x8C4C:                                             // GL_COMPRESSED_SRGB_S3TC_DXT1_EXT
        case 0x8C4D: return Srgb(kBC1);                          // GL_COMPRESSED_SRGB_ALPHA_S3TC_DXT1_EXT
        case 0x83F3: return kBC3;                                // GL_COMPRESSED_RGBA_S3TC_DXT5_EXT
        case 0x8C4F: return Srgb(kBC3);                          // GL_COMPRESSED_SRGB_ALPHA_S3TC_DXT5_EXT
        case 0x8DBB: return Ktx1Format{TextureFormat::BC4, 1};   // GL_COMPRESSED_RED_RGTC1
        case 0x8DBD: return Ktx1Format{TextureFormat::BC5, 2};   // GL_COMPRESSED_RG_RGTC2
        case 0x8E8F: return Ktx1Format{TextureFormat::BC6H, 3};  // GL_COMPRESSED_RGB_BPTC_UNSIGNED_FLOAT
        case 0x8E8C: return kBC7;                                // GL_COMPRESSED_RGBA_BPTC_UNORM
        case 0x8E8D: return Srgb(kBC7);                          // GL_COMPRESSED_SRGB_ALPHA_BPTC_UNORM
        default: return std::nullopt;
        }
    }

    constexpr const char* kSupportedFormats =
        "save it as RGBA8, SRGB8_ALPHA8, BC1, BC3, BC4, BC5, BC6H (unsigned) or BC7, or as a KTX2 file";
    constexpr const char* kMobileFormatFix =
        "which the engine cannot decode for a device that does not sample it; save it as a KTX2 file with Basis "
        "Universal, which transcodes to ASTC or ETC2 where the device needs it, or as BC7";

    // The cause and the fix for a known format that does not load. Empty for every other format.
    std::string RefusalOfGlInternalFormat(uint32 glInternalFormat)
    {
        switch (glInternalFormat)
        {
        case 0x83F2:   // GL_COMPRESSED_RGBA_S3TC_DXT3_EXT
        case 0x8C4E:   // GL_COMPRESSED_SRGB_ALPHA_S3TC_DXT3_EXT
            return "BC2 (DXT3), which does not load; save it as BC3 (DXT5) or BC7";
        case 0x8DBC: return "signed BC4, which does not load; save it as unsigned BC4";
        case 0x8DBE: return "signed BC5, which does not load; save it as unsigned BC5";
        case 0x8E8E: return "signed BC6H, which does not load; save it as unsigned BC6H";
        case 0x8D64: return std::format("ETC1, {}", kMobileFormatFix); // GL_ETC1_RGB8_OES
        default: break;
        }
        if (glInternalFormat >= 0x9270 && glInternalFormat <= 0x9279) // GL_COMPRESSED_R11_EAC to SRGB8_ALPHA8_ETC2_EAC
            return std::format("ETC2 or EAC, {}", kMobileFormatFix);
        if ((glInternalFormat >= 0x93B0 && glInternalFormat <= 0x93BD) || (glInternalFormat >= 0x93D0 && glInternalFormat <= 0x93DD))
            return std::format("ASTC, {}", kMobileFormatFix);
        return {};
    }

    // An uncompressed format names its texel layout by glType and glFormat. A compressed format sets both to 0.
    bool HasTypeOfFormat(const Header& header, TextureFormat format)
    {
        if (header[HeaderWord::kGlTypeSize] != 1)
            return false;
        if (format == TextureFormat::RGBA8)
            return header[HeaderWord::kGlType] == kGlUnsignedByte && header[HeaderWord::kGlFormat] == kGlRgba;
        return header[HeaderWord::kGlType] == 0 && header[HeaderWord::kGlFormat] == 0;
    }

    uint64 LevelBytes(TextureFormat format, uint32 width, uint32 height)
    {
        if (const uint64 blockBytes = TextureFormatBlockBytes(format))
            return ((static_cast<uint64>(width) + 3) / 4) * ((static_cast<uint64>(height) + 3) / 4) * blockBytes;
        return static_cast<uint64>(width) * height * 4;
    }

    // Reads the next 32-bit field in the byte order of the file.
    bool ReadWord(LittleEndianReader& reader, bool bigEndian, uint32& word)
    {
        const uint8* bytes = nullptr;
        if (!reader.Take(sizeof(uint32), bytes))
            return false;
        word = 0;
        for (size_t index = 0; index < sizeof(uint32); ++index)
            word |= static_cast<uint32>(bytes[bigEndian ? 3 - index : index]) << (8 * index);
        return true;
    }

    std::optional<Ktx1Layout> ReadHeader(LittleEndianReader& reader, size_t fileBytes, bool& bigEndian,
                                         uint32& keyValueBytes, std::string& error)
    {
        const uint8* identifier = nullptr;
        if (!reader.Take(kIdentifier.size(), identifier) || !std::equal(kIdentifier.begin(), kIdentifier.end(), identifier))
        {
            error = "not a KTX1 file: the file does not start with the KTX 11 identifier";
            return std::nullopt;
        }
        Header header{};
        bigEndian = false;
        for (size_t index = 0; index < header.size(); ++index)
        {
            if (!ReadWord(reader, bigEndian, header[index]))
            {
                error = std::format("truncated KTX1 header: the file has {} bytes, the header needs {}", fileBytes,
                                    kKtx1HeaderBytes);
                return std::nullopt;
            }
            if (index == HeaderWord::kEndianness && header[index] == kSwappedEndianness)
                bigEndian = true;
            else if (index == HeaderWord::kEndianness && header[index] != kSameEndianness)
            {
                error = std::format("corrupt KTX1 header: endianness field {:#010x}, expected {:#010x} or {:#010x}",
                                    header[index], kSameEndianness, kSwappedEndianness);
                return std::nullopt;
            }
        }

        const uint32 glInternalFormat = header[HeaderWord::kGlInternalFormat];
        const std::optional<Ktx1Format> format = FormatOfGlInternalFormat(glInternalFormat);
        if (!format)
        {
            const std::string refusal = RefusalOfGlInternalFormat(glInternalFormat);
            if (refusal.empty())
                error = std::format("KTX1 glInternalFormat {:#06x} is not supported; {}", glInternalFormat, kSupportedFormats);
            else
                error = std::format("KTX1 glInternalFormat {:#06x} is {}", glInternalFormat, refusal);
            return std::nullopt;
        }
        if (!HasTypeOfFormat(header, format->Format))
        {
            error = std::format("corrupt KTX1 header: glInternalFormat {:#06x} with glType {:#x}, glTypeSize {} and "
                                "glFormat {:#x}",
                                glInternalFormat, header[HeaderWord::kGlType], header[HeaderWord::kGlTypeSize],
                                header[HeaderWord::kGlFormat]);
            return std::nullopt;
        }

        const uint32 width = header[HeaderWord::kPixelWidth];
        const uint32 height = header[HeaderWord::kPixelHeight];
        const uint32 depth = header[HeaderWord::kPixelDepth];
        const uint32 arrayElements = header[HeaderWord::kArrayElements];
        const uint32 faces = header[HeaderWord::kFaces];
        if (height == 0 || depth != 0 || arrayElements != 0 || faces != 1)
        {
            error = std::format("only a single 2D texture loads; this KTX1 file has height {}, depth {}, {} array "
                                "element(s) and {} face(s){}",
                                height, depth, arrayElements, faces, faces == kCubeFaces ? " (a cube map)" : "");
            return std::nullopt;
        }
        if (width == 0 || width > kMaxSide || height > kMaxSide)
        {
            error = std::format("KTX1 size of width {} and height {} is out of range; each side must be 1 to {}", width,
                                height, kMaxSide);
            return std::nullopt;
        }
        // A mip count of 0 asks the reader to make the levels. The file holds level 0 only.
        const uint32 fullChain = static_cast<uint32>(std::bit_width(std::max(width, height)));
        const uint32 levels = std::max(header[HeaderWord::kMipLevels], 1u);
        if (levels > fullChain)
        {
            error = std::format("KTX1 mip count {} is larger than the {} levels of a {}x{} texture", levels, fullChain,
                                width, height);
            return std::nullopt;
        }

        Ktx1Layout layout;
        layout.Width = width;
        layout.Height = height;
        layout.Channels = format->Channels;
        layout.Format = format->Format;
        layout.ColorSpace = format->ColorSpace;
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
        keyValueBytes = header[HeaderWord::kKeyValueBytes];
        return layout;
    }
} // namespace

bool IsKtx1(std::span<const uint8> prefix)
{
    return prefix.size() >= kIdentifier.size() && std::equal(kIdentifier.begin(), kIdentifier.end(), prefix.begin());
}

std::optional<Ktx1Layout> ReadKtx1Header(std::span<const uint8> prefix, std::string& error)
{
    LittleEndianReader reader(prefix);
    bool bigEndian = false;
    uint32 keyValueBytes = 0;
    return ReadHeader(reader, prefix.size(), bigEndian, keyValueBytes, error);
}

std::optional<Ktx1Layout> ReadKtx1Layout(std::span<const uint8> file, std::string& error)
{
    LittleEndianReader reader(file);
    bool bigEndian = false;
    uint32 keyValueBytes = 0;
    std::optional<Ktx1Layout> layout = ReadHeader(reader, file.size(), bigEndian, keyValueBytes, error);
    if (!layout)
        return std::nullopt;
    const uint8* skipped = nullptr;
    if (!reader.Take(keyValueBytes, skipped))
    {
        error = std::format("truncated KTX1 file: its key/value data needs {} bytes, the file has {} after the header",
                            keyValueBytes, file.size() - kKtx1HeaderBytes);
        return std::nullopt;
    }
    for (size_t level = 0; level < layout->MipChain.size(); ++level)
    {
        const TextureMipDesc& mip = layout->MipChain[level];
        uint32 imageSize = 0;
        if (!ReadWord(reader, bigEndian, imageSize))
        {
            error = std::format("truncated KTX1 file: it ends before the image size of level {}", level);
            return std::nullopt;
        }
        if (imageSize != mip.Size)
        {
            error = std::format("corrupt KTX1 file: level {} has an image size of {} bytes, a {}x{} level of its format "
                                "has {}",
                                level, imageSize, mip.Width, mip.Height, mip.Size);
            return std::nullopt;
        }
        // Each level is padded to a multiple of 4 bytes.
        const uint64 paddedBytes = (static_cast<uint64>(imageSize) + 3) & ~uint64{3};
        if (!reader.Take(static_cast<size_t>(paddedBytes), skipped))
        {
            error = std::format("truncated KTX1 file: level {} needs {} bytes, the file has {} left", level, paddedBytes,
                                file.size() - reader.Offset());
            return std::nullopt;
        }
    }
    return layout;
}

} // namespace GameEngine
