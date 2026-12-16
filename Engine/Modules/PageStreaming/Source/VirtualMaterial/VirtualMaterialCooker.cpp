// Virtual Material Texture cooker & container IO per docs/development/virtual-material-textures.mdx
// and streaming layout adapted from Falcon (MIT, Copyright (c) 2026 Tebarem,
// https://github.com/Tebarem/falcon).

#include "PageStreaming/VirtualMaterial/VirtualMaterialCooker.h"

#include "BlockCompression/BC4.h"
#include "BlockCompression/BC7.h"
#include "JobSystem/ParallelAlgorithms.h"
#include "JobSystem/WorkStealingThreadPool.h"
#include "Mathematics/Interpolation.h"
#include "Mathematics/Vector3.h"
#include "Mathematics/Vector4.h"
#include "PageStreaming/PageAddress.h"
#include "Types/Fnv1a.h"
#include "Types/LittleEndianReader.h"
#include "Types/LittleEndianWriter.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstring>
#include <fstream>

namespace GameEngine::PageStreaming
{
namespace
{

uint32 DivideCeil(uint32 a, uint32 b)
{
    return (a + b - 1u) / b;
}

float32 SrgbByteToLinear(uint8 v)
{
    const float32 s = static_cast<float32>(v) / 255.0f;
    return s <= 0.04045f ? (s / 12.92f) : std::pow((s + 0.055f) / 1.055f, 2.4f);
}

uint8 LinearToSrgbByte(float32 c)
{
    const float32 clamped = Math::Clamp01(c);
    const float32 s = clamped <= 0.0031308f
                          ? (clamped * 12.92f)
                          : (1.055f * std::pow(clamped, 1.0f / 2.4f) - 0.055f);
    return static_cast<uint8>(std::lround(Math::Clamp01(s) * 255.0f));
}

struct MipPlaneSet
{
    uint32 Width = 0;
    uint32 Height = 0;
    std::vector<uint8> Color;
    std::vector<uint8> Normal;
    std::vector<uint8> Orm;
};

MipPlaneSet DownsampleMipPlanes(const MipPlaneSet& src, bool preserveNormalVariance)
{
    MipPlaneSet dst;
    dst.Width = std::max(1u, src.Width / 2u);
    dst.Height = std::max(1u, src.Height / 2u);
    const size_t pixelCount = static_cast<size_t>(dst.Width) * dst.Height;
    dst.Color.resize(pixelCount * 4u);
    dst.Normal.resize(pixelCount * 4u);
    dst.Orm.resize(pixelCount * 4u);

    for (uint32 y = 0; y < dst.Height; ++y)
    {
        for (uint32 x = 0; x < dst.Width; ++x)
        {
            const uint32 sx0 = std::min(src.Width - 1u, x * 2u);
            const uint32 sx1 = std::min(src.Width - 1u, x * 2u + 1u);
            const uint32 sy0 = std::min(src.Height - 1u, y * 2u);
            const uint32 sy1 = std::min(src.Height - 1u, y * 2u + 1u);

            const std::array<size_t, 4> tapIdx{
                (static_cast<size_t>(sy0) * src.Width + sx0) * 4u,
                (static_cast<size_t>(sy0) * src.Width + sx1) * 4u,
                (static_cast<size_t>(sy1) * src.Width + sx0) * 4u,
                (static_cast<size_t>(sy1) * src.Width + sx1) * 4u,
            };

            Mathematics::Vector3 cLin{};
            float32 cAlpha = 0.0f;
            Mathematics::Vector3 nSum{};
            Mathematics::Vector4 oSum{};

            for (size_t idx : tapIdx)
            {
                cLin.x += SrgbByteToLinear(src.Color[idx + 0u]);
                cLin.y += SrgbByteToLinear(src.Color[idx + 1u]);
                cLin.z += SrgbByteToLinear(src.Color[idx + 2u]);
                cAlpha += static_cast<float32>(src.Color[idx + 3u]);

                const float32 nx = (static_cast<float32>(src.Normal[idx + 0u]) / 255.0f) * 2.0f - 1.0f;
                const float32 ny = (static_cast<float32>(src.Normal[idx + 1u]) / 255.0f) * 2.0f - 1.0f;
                const float32 nz = (static_cast<float32>(src.Normal[idx + 2u]) / 255.0f) * 2.0f - 1.0f;
                const float32 len = std::sqrt(nx * nx + ny * ny + nz * nz);
                if (len > 1.0e-5f)
                {
                    nSum.x += nx / len;
                    nSum.y += ny / len;
                    nSum.z += nz / len;
                }
                else
                {
                    nSum.z += 1.0f;
                }

                oSum.x += static_cast<float32>(src.Orm[idx + 0u]) / 255.0f;
                oSum.y += static_cast<float32>(src.Orm[idx + 1u]) / 255.0f;
                oSum.z += static_cast<float32>(src.Orm[idx + 2u]) / 255.0f;
                oSum.w += static_cast<float32>(src.Orm[idx + 3u]) / 255.0f;
            }

            const size_t dstIdx = (static_cast<size_t>(y) * dst.Width + x) * 4u;
            dst.Color[dstIdx + 0u] = LinearToSrgbByte(cLin.x * 0.25f);
            dst.Color[dstIdx + 1u] = LinearToSrgbByte(cLin.y * 0.25f);
            dst.Color[dstIdx + 2u] = LinearToSrgbByte(cLin.z * 0.25f);
            dst.Color[dstIdx + 3u] =
                static_cast<uint8>(std::clamp(std::lround(cAlpha * 0.25f), 0l, 255l));

            const Mathematics::Vector3 avgN = nSum * 0.25f;
            const float32 avgLen = avgN.Length();
            const float32 safeLen = std::max(avgLen, 1.0e-5f);
            dst.Normal[dstIdx + 0u] = static_cast<uint8>(
                std::lround(Math::Clamp01((avgN.x / safeLen) * 0.5f + 0.5f) * 255.0f));
            dst.Normal[dstIdx + 1u] = static_cast<uint8>(
                std::lround(Math::Clamp01((avgN.y / safeLen) * 0.5f + 0.5f) * 255.0f));
            dst.Normal[dstIdx + 2u] = static_cast<uint8>(
                std::lround(Math::Clamp01((avgN.z / safeLen) * 0.5f + 0.5f) * 255.0f));
            dst.Normal[dstIdx + 3u] = 255u;

            float32 roughness = Math::Clamp01(oSum.y * 0.25f);
            if (preserveNormalVariance && avgLen < 0.9999f)
            {
                const float32 clampedLen = std::clamp(avgLen, 0.05f, 1.0f);
                const float32 toksvig = (1.0f - clampedLen) / std::max(clampedLen, 0.05f);
                roughness = std::sqrt(Math::Clamp01(roughness * roughness + toksvig));
            }

            dst.Orm[dstIdx + 0u] = static_cast<uint8>(std::lround(Math::Clamp01(oSum.x * 0.25f) * 255.0f));
            dst.Orm[dstIdx + 1u] = static_cast<uint8>(std::lround(roughness * 255.0f));
            dst.Orm[dstIdx + 2u] = static_cast<uint8>(std::lround(Math::Clamp01(oSum.z * 0.25f) * 255.0f));
            dst.Orm[dstIdx + 3u] = static_cast<uint8>(std::lround(Math::Clamp01(oSum.w * 0.25f) * 255.0f));
        }
    }

    return dst;
}

void EncodeBc7Plane(std::span<const uint8> rgba136x136, std::span<uint8> outBlocks)
{
    constexpr uint32 kDim = kVirtualPagePhysicalSize;
    constexpr uint32 kBlocks = kVirtualPageBlockDim;
    std::vector<uint32> blockTexels(static_cast<size_t>(kBlocks) * kBlocks * 16u);

    for (uint32 by = 0; by < kBlocks; ++by)
    {
        for (uint32 bx = 0; bx < kBlocks; ++bx)
        {
            const size_t blockIdx = static_cast<size_t>(by) * kBlocks + bx;
            for (uint32 ty = 0; ty < 4u; ++ty)
            {
                for (uint32 tx = 0; tx < 4u; ++tx)
                {
                    const uint32 px = bx * 4u + tx;
                    const uint32 py = by * 4u + ty;
                    const size_t src = (static_cast<size_t>(py) * kDim + px) * 4u;
                    const uint32 packed = static_cast<uint32>(rgba136x136[src + 0u]) |
                                          (static_cast<uint32>(rgba136x136[src + 1u]) << 8u) |
                                          (static_cast<uint32>(rgba136x136[src + 2u]) << 16u) |
                                          (static_cast<uint32>(rgba136x136[src + 3u]) << 24u);
                    blockTexels[blockIdx * 16u + ty * 4u + tx] = packed;
                }
            }
        }
    }

    BlockCompression::EncodeBC7Blocks(blockTexels, outBlocks, BlockCompression::BC7EncodeSettings{});
}

void EncodeBc5NormalPlane(std::span<const uint8> rgba136x136, std::span<uint8> outBlocks)
{
    constexpr uint32 kDim = kVirtualPagePhysicalSize;
    constexpr uint32 kBlocks = kVirtualPageBlockDim;
    std::array<uint8, BlockCompression::kBC4BlockValues> channelValues{};

    for (uint32 by = 0; by < kBlocks; ++by)
    {
        for (uint32 bx = 0; bx < kBlocks; ++bx)
        {
            const size_t blockIdx = static_cast<size_t>(by) * kBlocks + bx;
            uint8* dstBlock = outBlocks.data() + blockIdx * 16u;
            for (uint32 ch = 0; ch < 2u; ++ch)
            {
                for (uint32 i = 0; i < 16u; ++i)
                {
                    const uint32 px = bx * 4u + (i % 4u);
                    const uint32 py = by * 4u + (i / 4u);
                    const size_t src = (static_cast<size_t>(py) * kDim + px) * 4u;
                    channelValues[i] = rgba136x136[src + ch];
                }
                BlockCompression::EncodeBC4BlockExactEndpoints(
                    channelValues,
                    std::span<uint8, BlockCompression::kBC4BlockBytes>(dstBlock + ch * 8u, 8u));
            }
        }
    }
}

} // namespace

const VirtualMaterialPageEntry* VirtualMaterialBundleHeader::FindPage(uint8 mipLevel,
                                                                      uint32 pageX,
                                                                      uint32 pageY) const
{
    if (mipLevel >= Mips.size())
        return nullptr;
    const VirtualMaterialMipDesc& mip = Mips[mipLevel];
    if (pageX >= mip.PagesX || pageY >= mip.PagesY)
        return nullptr;

    const size_t end = static_cast<size_t>(mip.FirstEntryIndex) + mip.EntryCount;
    if (end > Directory.size())
        return nullptr;
    for (size_t i = mip.FirstEntryIndex; i < end; ++i)
    {
        const VirtualMaterialPageEntry& entry = Directory[i];
        if (entry.PageX == pageX && entry.PageY == pageY)
            return &entry;
    }
    return nullptr;
}

bool IsVirtualMaterialBc7Available()
{
    return BlockCompression::BC7EncoderVersion() != "none";
}

void ExtractPaddedPageRgba8(std::span<const uint8> mipRgba8, uint32 mipWidth, uint32 mipHeight,
                             uint32 pageX, uint32 pageY, std::span<uint8> out136x136Rgba8,
                             VirtualMaterialWrapMode wrapMode)
{
    if (mipWidth == 0u || mipHeight == 0u ||
        mipRgba8.size() < static_cast<size_t>(mipWidth) * mipHeight * 4u ||
        out136x136Rgba8.size() < kVirtualPageRgba8PlaneBytes)
    {
        return;
    }

    const int32 w = static_cast<int32>(mipWidth);
    const int32 h = static_cast<int32>(mipHeight);
    const int32 originX = static_cast<int32>(pageX * kVirtualPageLogicalSize) -
                          static_cast<int32>(kVirtualPageGutter);
    const int32 originY = static_cast<int32>(pageY * kVirtualPageLogicalSize) -
                          static_cast<int32>(kVirtualPageGutter);

    const auto mapCoord = [wrapMode](int32 coord, int32 extent) -> int32 {
        if (wrapMode == VirtualMaterialWrapMode::Repeat)
        {
            const int32 m = coord % extent;
            return m < 0 ? (m + extent) : m;
        }
        return std::clamp(coord, 0, extent - 1);
    };

    for (uint32 py = 0; py < kVirtualPagePhysicalSize; ++py)
    {
        const int32 sy = mapCoord(originY + static_cast<int32>(py), h);
        for (uint32 px = 0; px < kVirtualPagePhysicalSize; ++px)
        {
            const int32 sx = mapCoord(originX + static_cast<int32>(px), w);
            const size_t srcIdx =
                (static_cast<size_t>(sy) * mipWidth + static_cast<size_t>(sx)) * 4u;
            const size_t dstIdx =
                (static_cast<size_t>(py) * kVirtualPagePhysicalSize + px) * 4u;
            std::memcpy(&out136x136Rgba8[dstIdx], &mipRgba8[srcIdx], 4u);
        }
    }
}

bool CookVirtualMaterialBundle(const VirtualMaterialCookInput& input,
                               CookedVirtualMaterialBundle& outBundle, std::string& outError)
{
    if (input.Width == 0u || input.Height == 0u)
    {
        outError = "Virtual material input dimensions must be non-zero";
        return false;
    }

    const size_t expectedBytes = static_cast<size_t>(input.Width) * input.Height * 4u;
    if (input.ColorRgba8.size() != expectedBytes || input.NormalRgba8.size() != expectedBytes ||
        input.OrmRgba8.size() != expectedBytes)
    {
        outError = "Virtual material input planes must match Width*Height*4 RGBA8 bytes";
        return false;
    }

    if (input.Encoding == VirtualMaterialEncoding::Bc7Bc5 && !IsVirtualMaterialBc7Available())
    {
        outError = "BC7/BC5 encoding requested but bc7e encoder is unavailable";
        return false;
    }

    std::vector<MipPlaneSet> pyramid;
    MipPlaneSet base;
    base.Width = input.Width;
    base.Height = input.Height;
    base.Color.assign(input.ColorRgba8.begin(), input.ColorRgba8.end());
    base.Normal.assign(input.NormalRgba8.begin(), input.NormalRgba8.end());
    base.Orm.assign(input.OrmRgba8.begin(), input.OrmRgba8.end());
    pyramid.push_back(std::move(base));

    while (std::max(pyramid.back().Width, pyramid.back().Height) > kVirtualPageLogicalSize)
    {
        pyramid.push_back(DownsampleMipPlanes(pyramid.back(), input.PreserveNormalVariance));
    }

    outBundle = CookedVirtualMaterialBundle{};
    outBundle.Header.Version = kVirtualMaterialVersion;
    outBundle.Header.Encoding = input.Encoding;
    outBundle.Header.WrapMode = input.WrapMode;
    outBundle.Header.BundleId = input.BundleId;
    outBundle.Header.BaseWidth = input.Width;
    outBundle.Header.BaseHeight = input.Height;
    outBundle.Header.MipCount = static_cast<uint8>(pyramid.size());
    outBundle.Header.TailStartMip = static_cast<uint8>(pyramid.size() - 1u);
    outBundle.Header.LogicalPageSize = kVirtualPageLogicalSize;
    outBundle.Header.GutterTexels = kVirtualPageGutter;
    outBundle.Header.ColorPlaneBytes = VirtualMaterialPlaneBytes(input.Encoding);
    outBundle.Header.NormalPlaneBytes = VirtualMaterialPlaneBytes(input.Encoding);
    outBundle.Header.OrmPlaneBytes = VirtualMaterialPlaneBytes(input.Encoding);

    const uint32 pageBytes = VirtualMaterialPagePayloadBytes(input.Encoding);
    JobSystem::WorkStealingThreadPool* pool = input.Parallel ? input.JobPool : nullptr;

    for (uint8 mipIdx = 0; mipIdx < pyramid.size(); ++mipIdx)
    {
        const MipPlaneSet& mip = pyramid[mipIdx];
        VirtualMaterialMipDesc desc;
        desc.Width = mip.Width;
        desc.Height = mip.Height;
        desc.PagesX = DivideCeil(mip.Width, kVirtualPageLogicalSize);
        desc.PagesY = DivideCeil(mip.Height, kVirtualPageLogicalSize);
        desc.FirstEntryIndex = static_cast<uint32>(outBundle.Header.Directory.size());

        struct CoordMorton
        {
            uint32 X = 0;
            uint32 Y = 0;
            uint64 Morton = 0;
        };
        std::vector<CoordMorton> orderedPages;
        orderedPages.reserve(static_cast<size_t>(desc.PagesX) * desc.PagesY);
        for (uint32 py = 0; py < desc.PagesY; ++py)
        {
            for (uint32 px = 0; px < desc.PagesX; ++px)
                orderedPages.push_back(CoordMorton{px, py, PageMortonCode(px, py)});
        }
        std::sort(orderedPages.begin(), orderedPages.end(),
                  [](const CoordMorton& a, const CoordMorton& b) {
                      if (a.Morton != b.Morton)
                          return a.Morton < b.Morton;
                      return std::tie(a.Y, a.X) < std::tie(b.Y, b.X);
                  });

        const size_t pageCount = orderedPages.size();
        const size_t baseDirIdx = outBundle.Header.Directory.size();
        const size_t basePayloadOffset = outBundle.PayloadBytes.size();
        outBundle.Header.Directory.resize(baseDirIdx + pageCount);
        outBundle.PayloadBytes.resize(basePayloadOffset + pageCount * pageBytes);

        const auto cookPage = [&](size_t localIdx) {
            const CoordMorton& coord = orderedPages[localIdx];
            thread_local std::vector<uint8> tlColor(kVirtualPageRgba8PlaneBytes);
            thread_local std::vector<uint8> tlNormal(kVirtualPageRgba8PlaneBytes);
            thread_local std::vector<uint8> tlOrm(kVirtualPageRgba8PlaneBytes);
            if (tlColor.size() != kVirtualPageRgba8PlaneBytes)
                tlColor.resize(kVirtualPageRgba8PlaneBytes);
            if (tlNormal.size() != kVirtualPageRgba8PlaneBytes)
                tlNormal.resize(kVirtualPageRgba8PlaneBytes);
            if (tlOrm.size() != kVirtualPageRgba8PlaneBytes)
                tlOrm.resize(kVirtualPageRgba8PlaneBytes);

            ExtractPaddedPageRgba8(mip.Color, mip.Width, mip.Height, coord.X, coord.Y, tlColor,
                                   input.WrapMode);
            ExtractPaddedPageRgba8(mip.Normal, mip.Width, mip.Height, coord.X, coord.Y, tlNormal,
                                   input.WrapMode);
            ExtractPaddedPageRgba8(mip.Orm, mip.Width, mip.Height, coord.X, coord.Y, tlOrm,
                                   input.WrapMode);

            const size_t dstByteOffset = basePayloadOffset + localIdx * pageBytes;
            uint8* dstPtr = outBundle.PayloadBytes.data() + dstByteOffset;
            if (input.Encoding == VirtualMaterialEncoding::Rgba8)
            {
                std::memcpy(dstPtr, tlColor.data(), kVirtualPageRgba8PlaneBytes);
                std::memcpy(dstPtr + kVirtualPageRgba8PlaneBytes, tlNormal.data(),
                            kVirtualPageRgba8PlaneBytes);
                std::memcpy(dstPtr + kVirtualPageRgba8PlaneBytes * 2u, tlOrm.data(),
                            kVirtualPageRgba8PlaneBytes);
            }
            else
            {
                const size_t planeBytes = kVirtualPageBcPlaneBytes;
                EncodeBc7Plane(tlColor, std::span<uint8>(dstPtr, planeBytes));
                EncodeBc5NormalPlane(tlNormal,
                                     std::span<uint8>(dstPtr + planeBytes, planeBytes));
                EncodeBc7Plane(tlOrm, std::span<uint8>(dstPtr + planeBytes * 2u, planeBytes));
            }

            VirtualMaterialPageEntry entry;
            entry.BundleId = input.BundleId;
            entry.MipLevel = mipIdx;
            entry.PageX = coord.X;
            entry.PageY = coord.Y;
            entry.MortonCode = coord.Morton;
            entry.ByteOffset = dstByteOffset;
            entry.ByteSize = pageBytes;
            entry.ContentHash = Hashing::Fnv1a64(dstPtr, pageBytes);
            outBundle.Header.Directory[baseDirIdx + localIdx] = entry;
        };

        if (pool && pageCount > 1u)
        {
            JobSystem::ParallelFor(
                pool, pageCount,
                [&](size_t begin, size_t end) {
                    for (size_t i = begin; i < end; ++i)
                        cookPage(i);
                },
                1u);
        }
        else
        {
            for (size_t i = 0; i < pageCount; ++i)
                cookPage(i);
        }

        desc.EntryCount = static_cast<uint32>(pageCount);
        outBundle.Header.Mips.push_back(desc);
    }

    return true;
}

std::vector<uint8> SerializeVirtualMaterialBundle(const CookedVirtualMaterialBundle& bundle)
{
    std::vector<uint8> bytes;
    LittleEndianWriter w(bytes);

    w.Write<uint32>(kVirtualMaterialMagic);
    w.Write<uint32>(bundle.Header.Version);
    w.Write<uint8>(static_cast<uint8>(bundle.Header.Encoding));
    w.Write<uint8>(bundle.Header.MipCount);
    w.Write<uint8>(bundle.Header.TailStartMip);
    w.Write<uint8>(static_cast<uint8>(bundle.Header.WrapMode));
    w.Write<uint32>(bundle.Header.BundleId);
    w.Write<uint32>(bundle.Header.BaseWidth);
    w.Write<uint32>(bundle.Header.BaseHeight);
    w.Write<uint32>(bundle.Header.LogicalPageSize);
    w.Write<uint32>(bundle.Header.GutterTexels);
    w.Write<uint32>(bundle.Header.ColorPlaneBytes);
    w.Write<uint32>(bundle.Header.NormalPlaneBytes);
    w.Write<uint32>(bundle.Header.OrmPlaneBytes);
    w.Write<uint32>(static_cast<uint32>(bundle.Header.Mips.size()));
    w.Write<uint32>(static_cast<uint32>(bundle.Header.Directory.size()));

    for (const VirtualMaterialMipDesc& mip : bundle.Header.Mips)
    {
        w.Write<uint32>(mip.Width);
        w.Write<uint32>(mip.Height);
        w.Write<uint32>(mip.PagesX);
        w.Write<uint32>(mip.PagesY);
        w.Write<uint32>(mip.FirstEntryIndex);
        w.Write<uint32>(mip.EntryCount);
    }

    const uint64 payloadBase =
        static_cast<uint64>(bytes.size()) +
        static_cast<uint64>(bundle.Header.Directory.size()) * (4u * 4u + 4u * 8u);

    for (const VirtualMaterialPageEntry& entry : bundle.Header.Directory)
    {
        w.Write<uint32>(entry.BundleId);
        w.Write<uint8>(entry.MipLevel);
        w.Write<uint8>(0u);
        w.Write<uint16>(0u);
        w.Write<uint32>(entry.PageX);
        w.Write<uint32>(entry.PageY);
        w.Write<uint64>(entry.MortonCode);
        w.Write<uint64>(payloadBase + entry.ByteOffset);
        w.Write<uint32>(entry.ByteSize);
        w.Write<uint32>(0u);
        w.Write<uint64>(entry.ContentHash);
    }

    bytes.insert(bytes.end(), bundle.PayloadBytes.begin(), bundle.PayloadBytes.end());
    return bytes;
}

bool ReadVirtualMaterialBundleHeader(std::span<const uint8> bytes,
                                     VirtualMaterialBundleHeader& outHeader,
                                     std::string& outError)
{
    LittleEndianReader r(bytes);
    uint32 magic = 0u;
    uint32 version = 0u;
    uint8 encoding = 0u;
    uint8 mipCountByte = 0u;
    uint8 tailStart = 0u;
    uint8 pad8 = 0u;
    uint32 numMips = 0u;
    uint32 numDir = 0u;

    if (!r.Read(magic) || !r.Read(version) || !r.Read(encoding) || !r.Read(mipCountByte) ||
        !r.Read(tailStart) || !r.Read(pad8) || !r.Read(outHeader.BundleId) ||
        !r.Read(outHeader.BaseWidth) || !r.Read(outHeader.BaseHeight) ||
        !r.Read(outHeader.LogicalPageSize) || !r.Read(outHeader.GutterTexels) ||
        !r.Read(outHeader.ColorPlaneBytes) || !r.Read(outHeader.NormalPlaneBytes) ||
        !r.Read(outHeader.OrmPlaneBytes) || !r.Read(numMips) || !r.Read(numDir))
    {
        outError = "Truncated virtual material bundle header";
        return false;
    }

    if (magic != kVirtualMaterialMagic || version != kVirtualMaterialVersion)
    {
        outError = "Unsupported virtual material bundle magic/version";
        return false;
    }
    if (encoding > static_cast<uint8>(VirtualMaterialEncoding::Bc7Bc5))
    {
        outError = "Unsupported virtual material encoding";
        return false;
    }

    outHeader.Version = version;
    outHeader.Encoding = static_cast<VirtualMaterialEncoding>(encoding);
    outHeader.WrapMode =
        pad8 == static_cast<uint8>(VirtualMaterialWrapMode::Repeat) ? VirtualMaterialWrapMode::Repeat
                                                                    : VirtualMaterialWrapMode::Clamp;
    outHeader.MipCount = mipCountByte;
    outHeader.TailStartMip = tailStart;
    outHeader.Mips.clear();
    outHeader.Mips.reserve(numMips);
    for (uint32 i = 0; i < numMips; ++i)
    {
        VirtualMaterialMipDesc mip;
        if (!r.Read(mip.Width) || !r.Read(mip.Height) || !r.Read(mip.PagesX) ||
            !r.Read(mip.PagesY) || !r.Read(mip.FirstEntryIndex) || !r.Read(mip.EntryCount))
        {
            outError = "Truncated virtual material mip table";
            return false;
        }
        outHeader.Mips.push_back(mip);
    }

    outHeader.Directory.clear();
    outHeader.Directory.reserve(numDir);
    for (uint32 i = 0; i < numDir; ++i)
    {
        VirtualMaterialPageEntry entry;
        uint8 mip = 0u;
        uint8 p8 = 0u;
        uint16 p16 = 0u;
        uint32 p32 = 0u;
        if (!r.Read(entry.BundleId) || !r.Read(mip) || !r.Read(p8) || !r.Read(p16) ||
            !r.Read(entry.PageX) || !r.Read(entry.PageY) || !r.Read(entry.MortonCode) ||
            !r.Read(entry.ByteOffset) || !r.Read(entry.ByteSize) || !r.Read(p32) ||
            !r.Read(entry.ContentHash))
        {
            outError = "Truncated virtual material page directory";
            return false;
        }
        entry.MipLevel = mip;
        outHeader.Directory.push_back(entry);
    }

    return true;
}

bool ReadVirtualMaterialPagePayload(std::span<const uint8> bundleBytes,
                                    const VirtualMaterialBundleHeader& header, uint8 mipLevel,
                                    uint32 pageX, uint32 pageY,
                                    std::vector<uint8>& outPayload, std::string& outError)
{
    const VirtualMaterialPageEntry* entry = header.FindPage(mipLevel, pageX, pageY);
    if (!entry)
    {
        outError = "Virtual material page not found in directory";
        return false;
    }

    if (entry->ByteOffset > bundleBytes.size() ||
        entry->ByteSize > bundleBytes.size() - entry->ByteOffset)
    {
        outError = "Virtual material page byte range out of bounds";
        return false;
    }

    const uint64 actualHash =
        Hashing::Fnv1a64(bundleBytes.data() + entry->ByteOffset, entry->ByteSize);
    if (actualHash != entry->ContentHash)
    {
        outError = "Virtual material page content hash mismatch";
        return false;
    }

    outPayload.assign(bundleBytes.data() + entry->ByteOffset,
                      bundleBytes.data() + entry->ByteOffset + entry->ByteSize);
    return true;
}

namespace
{

constexpr size_t kBundleFixedHeaderBytes = 52u;
constexpr size_t kBundleMipDescBytes = 24u;
constexpr size_t kBundlePageEntryBytes = 48u;

} // namespace

bool ReadVirtualMaterialBundleHeaderFromFile(const std::filesystem::path& filePath,
                                             VirtualMaterialBundleHeader& outHeader,
                                             std::string& outError)
{
    std::ifstream stream(filePath, std::ios::binary | std::ios::ate);
    if (!stream.is_open())
    {
        outError = "Failed to open virtual material bundle file";
        return false;
    }

    const std::streamoff endPos = stream.tellg();
    if (endPos < static_cast<std::streamoff>(kBundleFixedHeaderBytes))
    {
        outError = "Truncated virtual material bundle file header";
        return false;
    }
    const uint64 fileSize = static_cast<uint64>(endPos);
    stream.seekg(0, std::ios::beg);

    std::vector<uint8> headerBytes(kBundleFixedHeaderBytes);
    if (!stream.read(reinterpret_cast<char*>(headerBytes.data()),
                     static_cast<std::streamsize>(kBundleFixedHeaderBytes)))
    {
        outError = "Failed reading virtual material bundle file header";
        return false;
    }

    LittleEndianReader reader(headerBytes);
    uint32 magic = 0u;
    uint32 version = 0u;
    uint8 encoding = 0u;
    uint8 mipCount = 0u;
    uint8 tailStart = 0u;
    uint8 pad8 = 0u;
    VirtualMaterialBundleHeader tempHeader{};
    uint32 numMips = 0u;
    uint32 numDir = 0u;
    if (!reader.Read(magic) || !reader.Read(version) || !reader.Read(encoding) ||
        !reader.Read(mipCount) || !reader.Read(tailStart) || !reader.Read(pad8) ||
        !reader.Read(tempHeader.BundleId) || !reader.Read(tempHeader.BaseWidth) ||
        !reader.Read(tempHeader.BaseHeight) || !reader.Read(tempHeader.LogicalPageSize) ||
        !reader.Read(tempHeader.GutterTexels) || !reader.Read(tempHeader.ColorPlaneBytes) ||
        !reader.Read(tempHeader.NormalPlaneBytes) || !reader.Read(tempHeader.OrmPlaneBytes) ||
        !reader.Read(numMips) || !reader.Read(numDir))
    {
        outError = "Truncated virtual material bundle header fields";
        return false;
    }
    if (magic != kVirtualMaterialMagic || version != kVirtualMaterialVersion)
    {
        outError = "Unsupported virtual material bundle magic/version";
        return false;
    }

    const uint64 tablesBytes = static_cast<uint64>(numMips) * kBundleMipDescBytes +
                               static_cast<uint64>(numDir) * kBundlePageEntryBytes;
    if (tablesBytes > fileSize - kBundleFixedHeaderBytes)
    {
        outError = "Truncated virtual material bundle mip or page directory table";
        return false;
    }

    headerBytes.resize(kBundleFixedHeaderBytes + static_cast<size_t>(tablesBytes));
    if (tablesBytes > 0u &&
        !stream.read(reinterpret_cast<char*>(headerBytes.data() + kBundleFixedHeaderBytes),
                     static_cast<std::streamsize>(tablesBytes)))
    {
        outError = "Failed reading virtual material bundle directory from file";
        return false;
    }

    return ReadVirtualMaterialBundleHeader(headerBytes, outHeader, outError);
}

bool ReadVirtualMaterialPagePayloadFromFile(const std::filesystem::path& filePath,
                                            const VirtualMaterialBundleHeader& header,
                                            uint8 mipLevel, uint32 pageX, uint32 pageY,
                                            std::vector<uint8>& outPayload, std::string& outError)
{
    const VirtualMaterialPageEntry* entry = header.FindPage(mipLevel, pageX, pageY);
    if (!entry)
    {
        outError = "Virtual material page not found in directory";
        return false;
    }

    std::ifstream stream(filePath, std::ios::binary | std::ios::ate);
    if (!stream.is_open())
    {
        outError = "Failed to open virtual material bundle file";
        return false;
    }
    const std::streamoff endPos = stream.tellg();
    if (endPos < 0 || entry->ByteOffset > static_cast<uint64>(endPos) ||
        entry->ByteSize > static_cast<uint64>(endPos) - entry->ByteOffset)
    {
        outError = "Virtual material page byte range out of file bounds";
        return false;
    }

    outPayload.resize(entry->ByteSize);
    stream.seekg(static_cast<std::streamoff>(entry->ByteOffset), std::ios::beg);
    if (entry->ByteSize > 0u &&
        !stream.read(reinterpret_cast<char*>(outPayload.data()),
                     static_cast<std::streamsize>(entry->ByteSize)))
    {
        outPayload.clear();
        outError = "Failed reading virtual material page payload from file";
        return false;
    }

    const uint64 actualHash = Hashing::Fnv1a64(outPayload.data(), outPayload.size());
    if (actualHash != entry->ContentHash)
    {
        outPayload.clear();
        outError = "Virtual material page content hash mismatch";
        return false;
    }
    return true;
}

} // namespace GameEngine::PageStreaming
