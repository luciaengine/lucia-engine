// Virtual Material Texture cooker & container IO per docs/development/virtual-material-textures.mdx
// and streaming layout adapted from Falcon (MIT, Copyright (c) 2026 Tebarem,
// https://github.com/Tebarem/falcon).

#pragma once

#include "PageStreaming/VirtualMaterial/VirtualMaterialTypes.h"

#include <filesystem>
#include <span>
#include <string>
#include <vector>

namespace JobSystem
{
class WorkStealingThreadPool;
}

namespace GameEngine::PageStreaming
{

struct VirtualMaterialCookInput
{
    uint32 BundleId = 0;
    uint32 Width = 0;
    uint32 Height = 0;
    std::span<const uint8> ColorRgba8;
    std::span<const uint8> NormalRgba8;
    std::span<const uint8> OrmRgba8; // R=Occlusion, G=Roughness, B=Metallic, A=255
    VirtualMaterialEncoding Encoding = VirtualMaterialEncoding::Rgba8;
    VirtualMaterialWrapMode WrapMode = VirtualMaterialWrapMode::Clamp;
    bool PreserveNormalVariance = true;
    JobSystem::WorkStealingThreadPool* JobPool = nullptr;
    bool Parallel = true;
};

struct CookedVirtualMaterialBundle
{
    VirtualMaterialBundleHeader Header;
    std::vector<uint8> PayloadBytes;
};

/// True when the build links bc7e for BC7 encoding.
bool IsVirtualMaterialBc7Available();

/// Extracts a 136x136 RGBA8 page centered on [pageX*128, (pageX+1)*128) with 4-texel gutter
/// copied from neighboring regions of the same mip (clamped or modulo-wrapped at texture borders).
void ExtractPaddedPageRgba8(std::span<const uint8> mipRgba8, uint32 mipWidth, uint32 mipHeight,
                             uint32 pageX, uint32 pageY, std::span<uint8> out136x136Rgba8,
                             VirtualMaterialWrapMode wrapMode = VirtualMaterialWrapMode::Clamp);

/// Builds the full mip pyramid (with optional Toksvig normal-variance roughness preservation),
/// slices into Morton-ordered 136x136 guttered pages, encodes Color/Normal/ORM planes, and
/// computes per-page FNV-1a hashes.
bool CookVirtualMaterialBundle(const VirtualMaterialCookInput& input,
                               CookedVirtualMaterialBundle& outBundle, std::string& outError);

std::vector<uint8> SerializeVirtualMaterialBundle(const CookedVirtualMaterialBundle& bundle);

bool ReadVirtualMaterialBundleHeader(std::span<const uint8> bytes,
                                     VirtualMaterialBundleHeader& outHeader,
                                     std::string& outError);

bool ReadVirtualMaterialPagePayload(std::span<const uint8> bundleBytes,
                                    const VirtualMaterialBundleHeader& header, uint8 mipLevel,
                                    uint32 pageX, uint32 pageY,
                                    std::vector<uint8>& outPayload, std::string& outError);

/// Reads only the binary bundle header and page directory from disk without loading page payloads.
bool ReadVirtualMaterialBundleHeaderFromFile(const std::filesystem::path& filePath,
                                             VirtualMaterialBundleHeader& outHeader,
                                             std::string& outError);

/// Seeks to and decodes one verified page payload from disk using `header`'s page directory.
bool ReadVirtualMaterialPagePayloadFromFile(const std::filesystem::path& filePath,
                                            const VirtualMaterialBundleHeader& header,
                                            uint8 mipLevel, uint32 pageX, uint32 pageY,
                                            std::vector<uint8>& outPayload, std::string& outError);

} // namespace GameEngine::PageStreaming
