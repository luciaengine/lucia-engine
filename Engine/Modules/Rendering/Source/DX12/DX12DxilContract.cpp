#include "DX12DxilContract.h"

#include "Types/LittleEndianReader.h"

#include <cstring>
#include <limits>

namespace GameEngine::Rendering::DX12
{

namespace
{
DxilShaderStage DecodeDxilStage(uint16_t rawKind) noexcept
{
    if (rawKind <= static_cast<uint16_t>(DxilShaderStage::Amplification))
    {
        return static_cast<DxilShaderStage>(rawKind);
    }
    return DxilShaderStage::Unknown;
}

bool AddFits(uint64_t a, uint64_t b, uint64_t limit) noexcept
{
    return a <= limit && b <= (limit - a);
}
} // namespace

DxilContainerMetadata ValidateDxilContainer(std::span<const uint8_t> blob)
{
    DxilContainerMetadata out{};

    if (blob.size() < kDxilContainerHeaderBytes)
    {
        out.ErrorMessage = "DXIL container is truncated before the 32-byte header";
        return out;
    }

    LittleEndianReader reader(blob);
    uint32_t magic = 0u;
    if (!reader.Read(magic) || magic != kDxbcMagic)
    {
        out.ErrorMessage = "DXIL container magic does not match 'DXBC'";
        return out;
    }

    const uint8_t* digestPtr = nullptr;
    if (!reader.Take(out.Digest.size(), digestPtr))
    {
        out.ErrorMessage = "DXIL container digest field is truncated";
        return out;
    }
    std::memcpy(out.Digest.data(), digestPtr, out.Digest.size());

    uint16_t major = 0u;
    uint16_t minor = 0u;
    uint32_t totalSize = 0u;
    uint32_t partCount = 0u;
    if (!reader.Read(major) || !reader.Read(minor) || !reader.Read(totalSize) || !reader.Read(partCount))
    {
        out.ErrorMessage = "DXIL container header fields are truncated";
        return out;
    }

    if (major != kDxilContainerVersionMajor)
    {
        out.ErrorMessage = "DXIL container major version is unsupported";
        return out;
    }
    if (totalSize < kDxilContainerHeaderBytes || static_cast<size_t>(totalSize) > blob.size())
    {
        out.ErrorMessage = "DXIL container total size is out of bounds";
        return out;
    }
    if (partCount == 0u || partCount > kDxilMaxPartCount)
    {
        out.ErrorMessage = "DXIL container part count is invalid";
        return out;
    }

    const uint64_t offsetTableBytes = static_cast<uint64_t>(partCount) * sizeof(uint32_t);
    if (!AddFits(kDxilContainerHeaderBytes, offsetTableBytes, totalSize))
    {
        out.ErrorMessage = "DXIL container part offset table overflows container bounds";
        return out;
    }

    out.VersionMajor = major;
    out.VersionMinor = minor;
    out.TotalSizeBytes = totalSize;
    out.PartCount = partCount;

    const std::span<const uint8_t> bounded = blob.subspan(0u, totalSize);
    for (uint32_t i = 0u; i < partCount; ++i)
    {
        uint32_t partOffset = 0u;
        if (!reader.Read(partOffset))
        {
            out.ErrorMessage = "DXIL container part offset entry is truncated";
            return out;
        }
        const uint64_t minPartStart = kDxilContainerHeaderBytes + offsetTableBytes;
        if (partOffset < minPartStart || !AddFits(partOffset, kDxilChunkHeaderBytes, totalSize))
        {
            out.ErrorMessage = "DXIL container chunk header offset is out of bounds";
            return out;
        }

        LittleEndianReader chunkReader(bounded.subspan(partOffset));
        uint32_t fourCC = 0u;
        uint32_t chunkSize = 0u;
        if (!chunkReader.Read(fourCC) || !chunkReader.Read(chunkSize))
        {
            out.ErrorMessage = "DXIL container chunk header is truncated";
            return out;
        }

        const uint64_t payloadOffset = static_cast<uint64_t>(partOffset) + kDxilChunkHeaderBytes;
        if (!AddFits(payloadOffset, chunkSize, totalSize))
        {
            out.ErrorMessage = "DXIL container chunk payload exceeds container bounds";
            return out;
        }

        if (fourCC == kDxilReflectionFourCC)
        {
            out.HasReflectionChunk = true;
        }
        else if (fourCC == kDxilFeatureInfoFourCC)
        {
            out.HasFeatureInfoChunk = true;
        }
        else if (fourCC == kDxilPipelineStateValidationFourCC)
        {
            out.HasPsvChunk = true;
        }
        else if (fourCC == kDxilChunkFourCC)
        {
            if (out.HasDxilChunk)
            {
                out.ErrorMessage = "DXIL container declares duplicate 'DXIL' chunks";
                return out;
            }
            if (chunkSize < kDxilProgramHeaderBytes)
            {
                out.ErrorMessage = "DXIL chunk is smaller than the 24-byte program header";
                return out;
            }

            const std::span<const uint8_t> payload = bounded.subspan(static_cast<size_t>(payloadOffset), chunkSize);
            LittleEndianReader dxilReader(payload);
            uint32_t programVersion = 0u;
            uint32_t programSizeDwords = 0u;
            uint32_t dxilMagic = 0u;
            uint32_t dxilVersion = 0u;
            uint32_t bitcodeOffsetFromMagic = 0u;
            uint32_t bitcodeSize = 0u;
            if (!dxilReader.Read(programVersion) || !dxilReader.Read(programSizeDwords) ||
                !dxilReader.Read(dxilMagic) || !dxilReader.Read(dxilVersion) ||
                !dxilReader.Read(bitcodeOffsetFromMagic) || !dxilReader.Read(bitcodeSize))
            {
                out.ErrorMessage = "DXIL program header is truncated";
                return out;
            }
            if (dxilMagic != kDxilChunkFourCC)
            {
                out.ErrorMessage = "DXIL program magic does not match 'DXIL'";
                return out;
            }

            const uint64_t programSizeBytes = static_cast<uint64_t>(programSizeDwords) * sizeof(uint32_t);
            if (programSizeBytes < kDxilProgramHeaderBytes || programSizeBytes > chunkSize)
            {
                out.ErrorMessage = "DXIL program size is outside chunk bounds";
                return out;
            }

            // Bitcode offset in the DXIL program header is measured from the `dxilMagic` field (byte offset 8).
            constexpr uint64_t kBitcodeOriginOffset = 8u;
            if (!AddFits(kBitcodeOriginOffset, bitcodeOffsetFromMagic, chunkSize))
            {
                out.ErrorMessage = "DXIL bitcode offset is out of bounds";
                return out;
            }
            const uint64_t bitcodeStartInPayload = kBitcodeOriginOffset + bitcodeOffsetFromMagic;
            if (bitcodeStartInPayload < kDxilProgramHeaderBytes ||
                !AddFits(bitcodeStartInPayload, bitcodeSize, chunkSize))
            {
                out.ErrorMessage = "DXIL bitcode range is outside chunk bounds";
                return out;
            }

            const uint16_t rawStage = static_cast<uint16_t>((programVersion >> 16u) & 0xFFFFu);
            const DxilShaderStage stage = DecodeDxilStage(rawStage);
            if (stage == DxilShaderStage::Unknown)
            {
                out.ErrorMessage = "DXIL program header declares an unknown shader stage";
                return out;
            }

            out.HasDxilChunk = true;
            out.DxilChunkOffset = static_cast<uint32_t>(payloadOffset);
            out.DxilChunkSizeBytes = chunkSize;
            out.BitcodeOffset = static_cast<uint32_t>(payloadOffset + bitcodeStartInPayload);
            out.BitcodeSizeBytes = bitcodeSize;
            out.Stage = stage;
            out.ShaderModelMajor = (programVersion >> 4u) & 0xFu;
            out.ShaderModelMinor = programVersion & 0xFu;
            out.ProgramSizeInDwords = programSizeDwords;
            (void)dxilVersion;
        }
    }

    if (!out.HasDxilChunk)
    {
        out.ErrorMessage = "DXIL container does not contain a 'DXIL' bytecode chunk";
        return out;
    }

    out.Valid = true;
    return out;
}

std::string BuildDxilTargetProfile(DxilShaderStage stage, uint32_t major, uint32_t minor)
{
    const char* prefix = "cs";
    switch (stage)
    {
    case DxilShaderStage::Pixel:         prefix = "ps"; break;
    case DxilShaderStage::Vertex:        prefix = "vs"; break;
    case DxilShaderStage::Geometry:      prefix = "gs"; break;
    case DxilShaderStage::Hull:          prefix = "hs"; break;
    case DxilShaderStage::Domain:        prefix = "ds"; break;
    case DxilShaderStage::Compute:       prefix = "cs"; break;
    case DxilShaderStage::Library:
    case DxilShaderStage::RayGeneration:
    case DxilShaderStage::Intersection:
    case DxilShaderStage::AnyHit:
    case DxilShaderStage::ClosestHit:
    case DxilShaderStage::Miss:
    case DxilShaderStage::Callable:      prefix = "lib"; break;
    case DxilShaderStage::Mesh:          prefix = "ms"; break;
    case DxilShaderStage::Amplification: prefix = "as"; break;
    case DxilShaderStage::Unknown:       return {};
    }
    return std::string(prefix) + "_" + std::to_string(major) + "_" + std::to_string(minor);
}

const char* DxilShaderStageToString(DxilShaderStage stage) noexcept
{
    switch (stage)
    {
    case DxilShaderStage::Pixel:         return "Pixel";
    case DxilShaderStage::Vertex:        return "Vertex";
    case DxilShaderStage::Geometry:      return "Geometry";
    case DxilShaderStage::Hull:          return "Hull";
    case DxilShaderStage::Domain:        return "Domain";
    case DxilShaderStage::Compute:       return "Compute";
    case DxilShaderStage::Library:       return "Library";
    case DxilShaderStage::RayGeneration: return "RayGeneration";
    case DxilShaderStage::Intersection:  return "Intersection";
    case DxilShaderStage::AnyHit:        return "AnyHit";
    case DxilShaderStage::ClosestHit:    return "ClosestHit";
    case DxilShaderStage::Miss:          return "Miss";
    case DxilShaderStage::Callable:      return "Callable";
    case DxilShaderStage::Mesh:          return "Mesh";
    case DxilShaderStage::Amplification: return "Amplification";
    case DxilShaderStage::Unknown:       return "Unknown";
    }
    return "Unknown";
}

} // namespace GameEngine::Rendering::DX12
