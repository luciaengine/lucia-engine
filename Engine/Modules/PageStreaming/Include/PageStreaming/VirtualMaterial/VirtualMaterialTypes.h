// Virtual Material Texture types & addressing per docs/development/virtual-material-textures.mdx
// and streaming design adapted from Falcon (MIT, Copyright (c) 2026 Tebarem,
// https://github.com/Tebarem/falcon).

#pragma once

#include "PageStreaming/PageTableEntry.h"
#include "Types/Fnv1a.h"
#include "Types/Types.h"

#include <compare>
#include <cstdint>
#include <span>
#include <string_view>
#include <vector>

namespace GameEngine::PageStreaming
{

inline constexpr uint32 kVirtualMaterialMagic = 0x544D5647u; // 'GVMT'
inline constexpr uint32 kVirtualMaterialVersion = 1u;
inline constexpr uint32 kVirtualPageLogicalSize = 128u;
inline constexpr uint32 kVirtualPageGutter = 4u;
inline constexpr uint32 kVirtualPagePhysicalSize =
    kVirtualPageLogicalSize + 2u * kVirtualPageGutter; // 136x136
inline constexpr uint32 kVirtualPageBlockDim = kVirtualPagePhysicalSize / 4u; // 34x34 blocks
inline constexpr uint32 kVirtualPageRgba8PlaneBytes =
    kVirtualPagePhysicalSize * kVirtualPagePhysicalSize * 4u; // 73,984 B
inline constexpr uint32 kVirtualPageBcPlaneBytes =
    kVirtualPageBlockDim * kVirtualPageBlockDim * 16u; // 18,496 B

enum class VirtualMaterialEncoding : uint8
{
    Rgba8 = 0,
    Bc7Bc5 = 1,
};

enum class VirtualMaterialWrapMode : uint8
{
    Clamp = 0,
    Repeat = 1,
};

inline constexpr uint32 kVirtualMaterialDirectoryMagicV2 = 0x564D5445u; // 'VMTE'
inline constexpr uint32 kVirtualMaterialDirectoryMagicV3 = 0x564D5446u; // 'VMTF'
inline constexpr uint32 kVirtualMaterialDirectLutCap = 1024u;
inline constexpr uint32 kVirtualMaterialGutterMask = 0xFFFFu;
inline constexpr uint32 kVirtualMaterialWrapRepeatFlag = (1u << 16u);

constexpr uint32 PackVirtualMaterialGutterAndFlags(uint32 gutter, VirtualMaterialWrapMode wrap)
{
    return (gutter & kVirtualMaterialGutterMask) |
           (wrap == VirtualMaterialWrapMode::Repeat ? kVirtualMaterialWrapRepeatFlag : 0u);
}

constexpr uint32 UnpackVirtualMaterialGutter(uint32 packedWord3)
{
    return packedWord3 & kVirtualMaterialGutterMask;
}

constexpr VirtualMaterialWrapMode UnpackVirtualMaterialWrapMode(uint32 packedWord3)
{
    return (packedWord3 & kVirtualMaterialWrapRepeatFlag) != 0u
               ? VirtualMaterialWrapMode::Repeat
               : VirtualMaterialWrapMode::Clamp;
}

struct VirtualMaterialMipDesc
{
    uint32 Width = 0;
    uint32 Height = 0;
    uint32 PagesX = 0;
    uint32 PagesY = 0;
    uint32 FirstEntryIndex = 0;
    uint32 EntryCount = 0;
};

struct VirtualMaterialPageEntry
{
    uint32 BundleId = 0;
    uint8 MipLevel = 0;
    uint32 PageX = 0;
    uint32 PageY = 0;
    uint64 MortonCode = 0;
    uint64 ByteOffset = 0;
    uint32 ByteSize = 0;
    uint64 ContentHash = 0;
};

struct VirtualMaterialBundleHeader
{
    uint32 Version = kVirtualMaterialVersion;
    VirtualMaterialEncoding Encoding = VirtualMaterialEncoding::Rgba8;
    VirtualMaterialWrapMode WrapMode = VirtualMaterialWrapMode::Clamp;
    uint32 BundleId = 0;
    uint32 BaseWidth = 0;
    uint32 BaseHeight = 0;
    uint8 MipCount = 0;
    uint8 TailStartMip = 0;
    uint32 LogicalPageSize = kVirtualPageLogicalSize;
    uint32 GutterTexels = kVirtualPageGutter;
    uint32 ColorPlaneBytes = 0;
    uint32 NormalPlaneBytes = 0;
    uint32 OrmPlaneBytes = 0;
    std::vector<VirtualMaterialMipDesc> Mips;
    std::vector<VirtualMaterialPageEntry> Directory;

    const VirtualMaterialPageEntry* FindPage(uint8 mipLevel, uint32 pageX, uint32 pageY) const;
};

struct VirtualMaterialPageKey
{
    uint32 BundleId = 0;
    uint32 Revision = 0;
    uint8 MipLevel = 0;
    uint32 PageX = 0;
    uint32 PageY = 0;

    VirtualMaterialPageKey Parent() const
    {
        return VirtualMaterialPageKey{
            BundleId, Revision, static_cast<uint8>(MipLevel + 1u), PageX / 2u, PageY / 2u};
    }

    bool operator==(const VirtualMaterialPageKey&) const = default;
    auto operator<=>(const VirtualMaterialPageKey&) const = default;
};

struct VirtualMaterialResolvedPage
{
    uint32 PhysicalLayer = kNoPage;
    uint8 ResidentMip = 0xFFu;
    bool IsFallback = false;
};

struct VirtualMaterialPhysicalSample
{
    uint32 PhysicalLayer = kNoPage;
    uint8 ResidentMip = 0xFFu;
    float32 PhysicalU = 0.0f;
    float32 PhysicalV = 0.0f;
    bool Valid = false;
};

struct VirtualMaterialTrilinearSample
{
    VirtualMaterialPhysicalSample Coarse{};
    VirtualMaterialPhysicalSample Fine{};
    float32 BlendFactor = 0.0f;
    bool CollapseToSingleSample = false;
};

constexpr uint32 VirtualMaterialPlaneBytes(VirtualMaterialEncoding encoding)
{
    return encoding == VirtualMaterialEncoding::Bc7Bc5 ? kVirtualPageBcPlaneBytes
                                                       : kVirtualPageRgba8PlaneBytes;
}

constexpr uint32 VirtualMaterialPagePayloadBytes(VirtualMaterialEncoding encoding)
{
    return VirtualMaterialPlaneBytes(encoding) * 3u;
}

inline uint32 DeriveVirtualMaterialBundleId(std::span<const uint8> guidBytes,
                                            std::string_view fallbackKey = {}) noexcept
{
    bool hasNonZero = false;
    for (const uint8 b : guidBytes)
    {
        if (b != 0u)
        {
            hasNonZero = true;
            break;
        }
    }
    const uint64 hash = hasNonZero
                            ? Hashing::Fnv1a64(guidBytes.data(), guidBytes.size())
                            : Hashing::Fnv1a64(fallbackKey);
    const uint32 folded = static_cast<uint32>(hash ^ (hash >> 32u));
    return folded != 0u ? folded : 1u;
}

} // namespace GameEngine::PageStreaming
