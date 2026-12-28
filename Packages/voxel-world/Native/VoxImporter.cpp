#include "VoxImporter.h"

#include "Types/LittleEndianReader.h"

#include <algorithm>
#include <cstring>
#include <fstream>

namespace GameEngine::VoxelWorld
{
namespace
{

constexpr std::uint32_t kMinSupportedVoxVersion = 150u;
constexpr std::uint32_t kMaxSupportedVoxVersion = 200u;
constexpr std::size_t kMaxVoxFileBytes = 256u * 1024u * 1024u;
constexpr std::size_t kSizeChunkBytes = 12u;
constexpr std::size_t kRgbaChunkBytes = kVoxPaletteSize * 4u;

bool TagEquals(const std::uint8_t* bytes, const char expected[4]) noexcept
{
    return std::memcmp(bytes, expected, 4u) == 0;
}

VoxImportResult MakeError(std::string message)
{
    VoxImportResult result;
    result.Error = std::move(message);
    return result;
}

std::int32_t FloorDiv(std::int32_t value, std::int32_t divisor) noexcept
{
    std::int32_t quotient = value / divisor;
    const std::int32_t remainder = value % divisor;
    if (remainder != 0 && ((remainder < 0) != (divisor < 0)))
        --quotient;
    return quotient;
}

} // namespace

std::array<ColorSRGB, kVoxPaletteSize> GetDefaultVoxPalette()
{
    std::array<ColorSRGB, kVoxPaletteSize> palette{};
    palette[0] = ColorSRGB::FromSRGB255(0u, 0u, 0u, 0u);

    // Deterministic balanced 6x6x6 RGB cube followed by a neutral grayscale ramp.
    for (std::size_t paletteIndex = 1; paletteIndex < kVoxPaletteSize; ++paletteIndex)
    {
        if (paletteIndex <= 216u)
        {
            const std::size_t cubeIndex = paletteIndex - 1u;
            const std::uint8_t red = static_cast<std::uint8_t>((cubeIndex / 36u) * 51u);
            const std::uint8_t green = static_cast<std::uint8_t>(((cubeIndex / 6u) % 6u) * 51u);
            const std::uint8_t blue = static_cast<std::uint8_t>((cubeIndex % 6u) * 51u);
            palette[paletteIndex] = ColorSRGB::FromSRGB255(red, green, blue, 255u);
        }
        else
        {
            const std::size_t rampStep = paletteIndex - 217u;
            const std::uint8_t shade = static_cast<std::uint8_t>(std::min<std::size_t>(255u, rampStep * 6u + 16u));
            palette[paletteIndex] = ColorSRGB::FromSRGB255(shade, shade, shade, 255u);
        }
    }

    return palette;
}

VoxImportResult ImportVoxFromBytes(std::span<const std::uint8_t> bytes)
{
    LittleEndianReader reader(bytes);

    const std::uint8_t* magicBytes = nullptr;
    if (!reader.Take(4u, magicBytes) || !TagEquals(magicBytes, "VOX "))
        return MakeError("Invalid .vox header magic; expected 'VOX '.");

    std::uint32_t version = 0;
    if (!reader.Read(version))
        return MakeError("Truncated .vox header version.");
    if (version < kMinSupportedVoxVersion || version > kMaxSupportedVoxVersion)
        return MakeError("Unsupported .vox format version.");

    const std::uint8_t* rootTag = nullptr;
    if (!reader.Take(4u, rootTag) || !TagEquals(rootTag, "MAIN"))
        return MakeError("Invalid .vox root chunk; expected 'MAIN'.");

    std::uint32_t mainContentBytes = 0;
    std::uint32_t mainChildrenBytes = 0;
    if (!reader.Read(mainContentBytes) || !reader.Read(mainChildrenBytes))
        return MakeError("Truncated MAIN chunk header.");
    if (mainContentBytes != 0u)
        return MakeError("MAIN chunk must have zero content bytes.");

    const std::uint8_t* mainChildrenData = nullptr;
    if (!reader.Take(mainChildrenBytes, mainChildrenData))
        return MakeError("MAIN chunk childrenBytes exceed buffer size.");

    VoxModel model;
    model.Version = version;
    model.Palette = GetDefaultVoxPalette();

    bool hasSize = false;
    bool hasPrimaryVoxels = false;

    LittleEndianReader childReader(std::span<const std::uint8_t>(mainChildrenData, mainChildrenBytes));
    while (!childReader.AtEnd())
    {
        const std::uint8_t* chunkTag = nullptr;
        std::uint32_t contentBytes = 0;
        std::uint32_t childrenBytes = 0;
        if (!childReader.Take(4u, chunkTag) ||
            !childReader.Read(contentBytes) ||
            !childReader.Read(childrenBytes))
        {
            return MakeError("Truncated chunk header inside MAIN container.");
        }

        const std::uint8_t* contentData = nullptr;
        if (!childReader.Take(contentBytes, contentData))
            return MakeError("Chunk contentBytes exceed MAIN container bounds.");

        const std::uint8_t* nestedData = nullptr;
        if (!childReader.Take(childrenBytes, nestedData))
            return MakeError("Chunk childrenBytes exceed MAIN container bounds.");
        (void)nestedData;

        const std::span<const std::uint8_t> contentSpan(contentData, contentBytes);
        LittleEndianReader contentReader(contentSpan);

        if (TagEquals(chunkTag, "SIZE"))
        {
            if (contentBytes != kSizeChunkBytes)
                return MakeError("SIZE chunk must be exactly 12 bytes.");

            std::uint32_t sizeX = 0;
            std::uint32_t sizeY = 0;
            std::uint32_t sizeZ = 0;
            if (!contentReader.Read(sizeX) || !contentReader.Read(sizeY) || !contentReader.Read(sizeZ))
                return MakeError("Failed to read SIZE chunk dimensions.");
            if (sizeX == 0u || sizeY == 0u || sizeZ == 0u ||
                sizeX > kMaxVoxDimension || sizeY > kMaxVoxDimension || sizeZ > kMaxVoxDimension)
            {
                return MakeError("SIZE chunk dimensions are zero or exceed maximum supported bounds.");
            }

            if (!hasSize)
            {
                model.Size = Mathematics::Vector3Int(
                    static_cast<std::int32_t>(sizeX),
                    static_cast<std::int32_t>(sizeY),
                    static_cast<std::int32_t>(sizeZ));
                hasSize = true;
            }
            else
            {
                ++model.SkippedChunkCount;
            }
        }
        else if (TagEquals(chunkTag, "XYZI"))
        {
            if (!hasSize)
                return MakeError("XYZI chunk encountered before SIZE chunk.");
            if (contentBytes < 4u)
                return MakeError("XYZI chunk is smaller than 4-byte voxel count header.");

            std::uint32_t voxelCount = 0;
            if (!contentReader.Read(voxelCount))
                return MakeError("Failed to read XYZI voxel count.");

            const std::size_t payloadBytes = static_cast<std::size_t>(contentBytes) - 4u;
            if (static_cast<std::size_t>(voxelCount) > payloadBytes / 4u ||
                payloadBytes != static_cast<std::size_t>(voxelCount) * 4u)
            {
                return MakeError("XYZI chunk voxel count does not match chunk payload size.");
            }

            if (!hasPrimaryVoxels)
            {
                model.Voxels.reserve(voxelCount);
                for (std::uint32_t voxelIndex = 0; voxelIndex < voxelCount; ++voxelIndex)
                {
                    const std::uint8_t* entryBytes = nullptr;
                    if (!contentReader.Take(4u, entryBytes))
                        return MakeError("Truncated voxel record inside XYZI chunk.");

                    const std::int32_t voxelX = static_cast<std::int32_t>(entryBytes[0]);
                    const std::int32_t voxelY = static_cast<std::int32_t>(entryBytes[1]);
                    const std::int32_t voxelZ = static_cast<std::int32_t>(entryBytes[2]);
                    const std::uint8_t colorIndex = entryBytes[3];

                    if (voxelX >= model.Size.X || voxelY >= model.Size.Y || voxelZ >= model.Size.Z)
                        return MakeError("XYZI voxel coordinate lies outside SIZE chunk bounds.");

                    if (colorIndex == 0u)
                        continue;

                    model.Voxels.push_back(VoxVoxel{Mathematics::Vector3Int(voxelX, voxelY, voxelZ), colorIndex});
                }
                hasPrimaryVoxels = true;
            }
            else
            {
                ++model.SkippedChunkCount;
            }
        }
        else if (TagEquals(chunkTag, "RGBA"))
        {
            if (contentBytes != kRgbaChunkBytes)
                return MakeError("RGBA chunk must be exactly 1024 bytes.");

            model.Palette[0] = ColorSRGB::FromSRGB255(0u, 0u, 0u, 0u);
            for (std::size_t slotIndex = 0; slotIndex < kVoxPaletteSize; ++slotIndex)
            {
                const std::uint8_t* colorBytes = nullptr;
                if (!contentReader.Take(4u, colorBytes))
                    return MakeError("Truncated color entry inside RGBA chunk.");

                // In the .vox format, palette slot 0..254 corresponds to voxel color index 1..255.
                if (slotIndex + 1u < kVoxPaletteSize)
                {
                    model.Palette[slotIndex + 1u] = ColorSRGB::FromSRGB255(
                        colorBytes[0], colorBytes[1], colorBytes[2], colorBytes[3]);
                }
            }
            model.HasCustomPalette = true;
        }
        else
        {
            ++model.SkippedChunkCount;
        }
    }

    if (!hasSize)
        return MakeError("Missing SIZE chunk in .vox container.");

    VoxImportResult result;
    result.Success = true;
    result.Model = std::move(model);
    return result;
}

VoxImportResult ImportVoxFromFile(const std::filesystem::path& path)
{
    std::error_code errorCode;
    if (!std::filesystem::is_regular_file(path, errorCode) || errorCode)
        return MakeError("Unable to find regular .vox file at path.");

    const std::uintmax_t fileSize = std::filesystem::file_size(path, errorCode);
    if (errorCode || fileSize > kMaxVoxFileBytes)
        return MakeError("Invalid or oversized .vox file.");

    std::ifstream stream(path, std::ios::binary);
    if (!stream.is_open())
        return MakeError("Failed to open .vox file for reading.");

    std::vector<std::uint8_t> bytes(static_cast<std::size_t>(fileSize));
    if (fileSize > 0u)
    {
        stream.read(reinterpret_cast<char*>(bytes.data()), static_cast<std::streamsize>(fileSize));
        if (!stream)
            return MakeError("Failed to read complete .vox file payload.");
    }

    return ImportVoxFromBytes(bytes);
}

VoxChunkBuildResult BuildChunksFromVoxModel(const VoxModel& model,
                                            const VoxChunkImportOptions& options)
{
    std::array<bool, kVoxPaletteSize> emissiveMask{};
    for (const std::uint8_t emissiveIndex : options.EmissivePaletteIndices)
        emissiveMask[emissiveIndex] = true;

    VoxChunkBuildResult result;
    for (const VoxVoxel& voxel : model.Voxels)
    {
        if (voxel.ColorIndex == 0u)
            continue;

        Mathematics::Vector3Int targetPos = voxel.Position;
        if (options.ConvertZUpToYUp)
        {
            targetPos = Mathematics::Vector3Int(
                voxel.Position.X,
                voxel.Position.Z,
                std::max(0, model.Size.Y - 1) - voxel.Position.Y);
        }

        const VoxelChunkCoord chunkCoord{
            FloorDiv(targetPos.X, kChunkSize),
            FloorDiv(targetPos.Y, kChunkSize),
            FloorDiv(targetPos.Z, kChunkSize)
        };
        const int localX = targetPos.X - chunkCoord.X * kChunkSize;
        const int localY = targetPos.Y - chunkCoord.Y * kChunkSize;
        const int localZ = targetPos.Z - chunkCoord.Z * kChunkSize;

        VoxelChunk& chunk = result.Chunks.try_emplace(chunkCoord, chunkCoord).first->second;
        const bool isEmissive = emissiveMask[voxel.ColorIndex];
        const VoxelMaterialId material = isEmissive
            ? kMaterialEmissive
            : (options.MapColorIndexToMaterial
                ? static_cast<VoxelMaterialId>(voxel.ColorIndex)
                : kMaterialStone);

        chunk.Set(localX, localY, localZ, material);
        if (isEmissive)
            result.EmissivePositions.push_back(targetPos);
    }

    return result;
}

} // namespace GameEngine::VoxelWorld
