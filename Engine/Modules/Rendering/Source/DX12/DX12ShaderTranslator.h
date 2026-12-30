#pragma once

// Portable SPIR-V -> HLSL SM 6.6 shader translator, deterministic translation
// cache (keyed by FNV-1a 64-bit hash compatible with DerivedDataCache), and
// DXIL compilation entry point (native IDxcCompiler3 on Windows when DXC is
// available, or injectable DxilCompilerHook for portable unit tests).

#include "DX12DxilContract.h"
#include "Rendering/Core/Device.h"

#include <cstdint>
#include <span>
#include <string>
#include <string_view>
#include <vector>

namespace GameEngine::Rendering::DX12
{

enum class Dx12ShaderStage : uint8_t
{
    Vertex = 0,
    Pixel = 1,
    Compute = 2,
    Amplification = 3,
    Mesh = 4,
    RayGen = 5,
    Miss = 6,
    ClosestHit = 7,
    AnyHit = 8,
    Intersection = 9,
    Callable = 10,
    Library = 11,
};

struct Dx12ShaderTranslationOptions
{
    Dx12ShaderStage Stage = Dx12ShaderStage::Compute;
    std::string EntryPoint = "main";
    uint32_t ShaderModelMajor = 6u;
    uint32_t ShaderModelMinor = 6u;
    uint32_t PushConstantRegisterSpace = 99u;
    uint32_t PushConstantSizeBytes = 0u;
    bool Enable16BitTypes = true;
    bool EnableBindlessDirectHeap = true;
    bool FlattenMatrixVertexInputSemantics = true;
    bool PreserveStructuredBuffers = false;
    bool PointSizeCompat = true;
    bool NonWritableUavTextureAsSrv = true;
    std::vector<DescriptorSetLayoutDesc> SetLayouts;
};

struct Dx12ShaderTranslationResult
{
    bool Success = false;
    std::string Hlsl;
    std::string EntryPoint;
    std::string TargetProfile;
    uint64_t CacheKey = 0u;
    uint32_t LocalSizeX = 0u;
    uint32_t LocalSizeY = 0u;
    uint32_t LocalSizeZ = 0u;
    bool UsesPushConstants = false;
    bool CacheHit = false;
    std::string Error;
};

struct Dx12ShaderCacheStats
{
    size_t HlslEntries = 0u;
    size_t DxilEntries = 0u;
    uint64_t HlslHits = 0u;
    uint64_t DxilHits = 0u;
};

// Returns true when SPIRV-Cross HLSL translation is linked into this build.
bool IsSpirvToHlslTranslatorAvailable() noexcept;

// Returns true when native DXC (IDxcCompiler3) is linked into this build.
bool IsNativeDxcAvailable() noexcept;

// Maps a translator stage enum to the DXIL container stage enum.
DxilShaderStage ToDxilShaderStage(Dx12ShaderStage stage) noexcept;

// Returns true when `bytes` begins with the little-endian SPIR-V magic word
// and has a 4-byte-aligned non-empty payload.
bool IsSpirvBlob(std::span<const uint8_t> bytes) noexcept;

// Computes a deterministic FNV-1a 64-bit hash covering SPIR-V bytes, translator
// schema version, shader model, flags, push-constant metadata, and set layouts.
uint64_t ComputeDx12TranslationHash(std::span<const uint8_t> spirv,
                                    const Dx12ShaderTranslationOptions& options);

// Computes the DXIL bytecode cache key for a translated shader hash and debug flag.
uint64_t ComputeDx12DxilCacheKey(uint64_t translationHash, bool enableDebugInfo) noexcept;

// Builds the DXC command-line arguments for HLSL compilation; omits -E for lib_* targets.
std::vector<std::string> BuildDxcCompileArguments(const DxilCompileOptions& options);

// Translates a SPIR-V module to HLSL Shader Model 6.6 (or the requested model)
// using register(b#/t#/u#/s#, space#) bindings matching DX12::RootSignaturePlan.
// Caches successful translations in-memory keyed by ComputeDx12TranslationHash.
Dx12ShaderTranslationResult TranslateSpirvToHlslSm66(std::span<const uint8_t> spirv,
                                                     const Dx12ShaderTranslationOptions& options);

// Compiles HLSL source into a validated DXIL container. Uses `overrideHook` when
// provided, else native IDxcCompiler3 on Windows when GE_DX12_HAS_DXC is enabled.
DxilCompileResult CompileHlslToDxil(std::string_view hlslSource,
                                    const DxilCompileOptions& options,
                                    const DxilCompilerHook& overrideHook = {});

// Compiles an embedded HLSL helper shader directly into validated DXIL bytecode.
bool CompileEmbeddedHlslToDxil(std::string_view hlslSource,
                               DxilShaderStage stage,
                               std::string_view entryPoint,
                               std::vector<uint8_t>& outDxil,
                               std::string& outError,
                               const DxilCompilerHook& overrideHook = {});

// Accepts either pre-cooked DXIL bytecode (validated directly) or SPIR-V
// bytecode (translated to HLSL SM 6.6 and compiled to validated DXIL).
bool TranslateAndCompileSpirvToDxil(std::span<const uint8_t> inputBytes,
                                    const Dx12ShaderTranslationOptions& options,
                                    bool enableDebugInfo,
                                    std::vector<uint8_t>& outDxil,
                                    std::string& outError,
                                    const DxilCompilerHook& overrideHook = {});

// Returns entry and hit counts for the in-memory HLSL and DXIL caches.
Dx12ShaderCacheStats GetDx12ShaderCacheStats();

#if defined(_WIN32) && defined(GE_RENDERING_DX12)
// Converts UTF-8 text to a Win32 wide string for DXC and DXR export names.
std::wstring Utf8ToWide(std::string_view text);
#endif

// Clears the in-memory SPIR-V -> HLSL and DXIL caches and resets hit counters.
void ClearDx12ShaderTranslationCache();

} // namespace GameEngine::Rendering::DX12
