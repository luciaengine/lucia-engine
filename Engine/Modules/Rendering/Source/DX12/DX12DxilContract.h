#pragma once

// Portable DXIL container validator and optional shader-compiler hook contract.
// Uses Types/LittleEndianReader.h to parse untrusted shader blobs safely with
// strict bounds checking, zero exceptions, and zero Win32/DXC header dependencies.

#include <array>
#include <cstdint>
#include <functional>
#include <span>
#include <string>
#include <string_view>
#include <vector>

namespace GameEngine::Rendering::DX12
{

// DXIL container FourCC helper (little-endian packing matching the container ABI).
constexpr uint32_t MakeDxilFourCC(char a, char b, char c, char d) noexcept
{
    return static_cast<uint32_t>(static_cast<uint8_t>(a)) |
           (static_cast<uint32_t>(static_cast<uint8_t>(b)) << 8u) |
           (static_cast<uint32_t>(static_cast<uint8_t>(c)) << 16u) |
           (static_cast<uint32_t>(static_cast<uint8_t>(d)) << 24u);
}

inline constexpr uint32_t kDxbcMagic = MakeDxilFourCC('D', 'X', 'B', 'C');
inline constexpr uint32_t kDxilChunkFourCC = MakeDxilFourCC('D', 'X', 'I', 'L');
inline constexpr uint32_t kDxilReflectionFourCC = MakeDxilFourCC('R', 'D', 'E', 'F');
inline constexpr uint32_t kDxilFeatureInfoFourCC = MakeDxilFourCC('S', 'F', 'I', '0');
inline constexpr uint32_t kDxilPipelineStateValidationFourCC = MakeDxilFourCC('P', 'S', 'V', '0');
inline constexpr uint32_t kDxilContainerHeaderBytes = 32u;
inline constexpr uint32_t kDxilContainerVersionMajor = 1u;
inline constexpr uint32_t kDxilChunkHeaderBytes = 8u;
inline constexpr uint32_t kDxilProgramHeaderBytes = 24u;
inline constexpr uint32_t kDxilMaxPartCount = 256u;

enum class DxilShaderStage : uint16_t
{
    Pixel = 0,
    Vertex = 1,
    Geometry = 2,
    Hull = 3,
    Domain = 4,
    Compute = 5,
    Library = 6,
    RayGeneration = 7,
    Intersection = 8,
    AnyHit = 9,
    ClosestHit = 10,
    Miss = 11,
    Callable = 12,
    Mesh = 13,
    Amplification = 14,
    Unknown = 0xFFFFu,
};

struct DxilContainerMetadata
{
    bool Valid = false;
    std::string ErrorMessage;
    std::array<uint8_t, 16> Digest{};
    uint32_t VersionMajor = 0;
    uint32_t VersionMinor = 0;
    uint32_t TotalSizeBytes = 0;
    uint32_t PartCount = 0;
    bool HasDxilChunk = false;
    bool HasReflectionChunk = false;
    bool HasFeatureInfoChunk = false;
    bool HasPsvChunk = false;
    uint32_t DxilChunkOffset = 0;
    uint32_t DxilChunkSizeBytes = 0;
    uint32_t BitcodeOffset = 0;
    uint32_t BitcodeSizeBytes = 0;
    DxilShaderStage Stage = DxilShaderStage::Unknown;
    uint32_t ShaderModelMajor = 0;
    uint32_t ShaderModelMinor = 0;
    uint32_t ProgramSizeInDwords = 0;
};

struct DxilCompileOptions
{
    DxilShaderStage Stage = DxilShaderStage::Compute;
    uint32_t ShaderModelMajor = 6;
    uint32_t ShaderModelMinor = 6;
    std::string EntryPoint = "main";
    uint32_t OptimizationLevel = 3;
    bool EnableDebugInfo = false;
    bool WarningsAsErrors = true;
    bool PackMatrixRowMajor = false;
    std::vector<std::string> Defines;
    std::vector<std::string> IncludeDirs;
};

struct DxilCompileResult
{
    bool Success = false;
    std::vector<uint8_t> Bytecode;
    std::string Diagnostics;
};

// Optional compiler callback so callers may plug in an external shader compiler
// runtime without coupling the RHI library to a bundled SDK binary.
using DxilCompilerHook = std::function<DxilCompileResult(std::string_view sourceCode,
                                                         const DxilCompileOptions& options)>;

// Validates a DXIL container header, chunk table bounds, and DXIL program header.
// Never throws and performs overflow-checked reads over untrusted bytes.
DxilContainerMetadata ValidateDxilContainer(std::span<const uint8_t> blob);

// Returns a shader target profile string (for example "vs_6_6", "ps_6_6", "cs_6_6").
std::string BuildDxilTargetProfile(DxilShaderStage stage, uint32_t major, uint32_t minor);

const char* DxilShaderStageToString(DxilShaderStage stage) noexcept;

} // namespace GameEngine::Rendering::DX12
