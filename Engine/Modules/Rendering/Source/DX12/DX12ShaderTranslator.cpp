#include "DX12ShaderTranslator.h"

#include "DX12Mappings.h"
#include "Types/FlatMap.h"
#include "Types/Fnv1a.h"

#if defined(GE_HAS_SPIRV_CROSS_HLSL)
#include <spirv_cross/spirv_hlsl.hpp>
#endif

#if defined(_WIN32) && defined(GE_RENDERING_DX12)
#include <windows.h>
#endif

#if defined(_WIN32) && defined(GE_RENDERING_DX12) && defined(GE_DX12_HAS_DXC)
#include <unknwn.h>
#include <objidl.h>
#include <oleauto.h>
#include <dxcapi.h>
#include <wrl/client.h>
#endif

#include <algorithm>
#include <cstring>
#include <exception>
#include <limits>
#include <mutex>

namespace GameEngine::Rendering::DX12
{

namespace
{

constexpr uint32_t kTranslatorSchemaVersion = 1u;
constexpr uint32_t kSpirvMagicLE = 0x07230203u;

struct CachedTranslation
{
    std::string Hlsl;
    std::string EntryPoint;
    std::string TargetProfile;
    uint32_t LocalSizeX = 0u;
    uint32_t LocalSizeY = 0u;
    uint32_t LocalSizeZ = 0u;
    bool UsesPushConstants = false;
};

std::mutex g_CacheMutex;
FlatMap<uint64_t, CachedTranslation> g_TranslationCache;
FlatMap<uint64_t, std::vector<uint8_t>> g_DxilCache;
uint64_t g_HlslCacheHits = 0u;
uint64_t g_DxilCacheHits = 0u;

#if defined(GE_HAS_SPIRV_CROSS_HLSL)
spv::ExecutionModel ToSpirvExecutionModel(Dx12ShaderStage stage) noexcept
{
    switch (stage)
    {
    case Dx12ShaderStage::Vertex:        return spv::ExecutionModelVertex;
    case Dx12ShaderStage::Pixel:         return spv::ExecutionModelFragment;
    case Dx12ShaderStage::Compute:       return spv::ExecutionModelGLCompute;
    case Dx12ShaderStage::Amplification: return spv::ExecutionModelTaskEXT;
    case Dx12ShaderStage::Mesh:          return spv::ExecutionModelMeshEXT;
    case Dx12ShaderStage::RayGen:        return spv::ExecutionModelRayGenerationKHR;
    case Dx12ShaderStage::Miss:          return spv::ExecutionModelMissKHR;
    case Dx12ShaderStage::ClosestHit:    return spv::ExecutionModelClosestHitKHR;
    case Dx12ShaderStage::AnyHit:        return spv::ExecutionModelAnyHitKHR;
    case Dx12ShaderStage::Intersection:  return spv::ExecutionModelIntersectionKHR;
    case Dx12ShaderStage::Callable:      return spv::ExecutionModelCallableKHR;
    case Dx12ShaderStage::Library:       return spv::ExecutionModelMax;
    }
    return spv::ExecutionModelMax;
}
#endif

#if defined(_WIN32) && defined(GE_RENDERING_DX12) && defined(GE_DX12_HAS_DXC)
std::string ExtractDxcErrors(IDxcBlobUtf8* errors)
{
    if (errors == nullptr || errors->GetStringLength() == 0u)
    {
        return {};
    }
    return std::string(errors->GetStringPointer(), errors->GetStringLength());
}
#endif

} // namespace

#if defined(_WIN32) && defined(GE_RENDERING_DX12)
std::wstring Utf8ToWide(std::string_view text)
{
    if (text.empty())
    {
        return {};
    }
    const int needed = ::MultiByteToWideChar(CP_UTF8, 0, text.data(), static_cast<int>(text.size()), nullptr, 0);
    if (needed <= 0)
    {
        return {};
    }
    std::wstring wide(static_cast<size_t>(needed), L'\0');
    ::MultiByteToWideChar(CP_UTF8, 0, text.data(), static_cast<int>(text.size()), wide.data(), needed);
    return wide;
}
#endif

bool IsSpirvToHlslTranslatorAvailable() noexcept
{
#if defined(GE_HAS_SPIRV_CROSS_HLSL)
    return true;
#else
    return false;
#endif
}

bool IsNativeDxcAvailable() noexcept
{
#if defined(_WIN32) && defined(GE_RENDERING_DX12) && defined(GE_DX12_HAS_DXC)
    return true;
#else
    return false;
#endif
}

DxilShaderStage ToDxilShaderStage(Dx12ShaderStage stage) noexcept
{
    switch (stage)
    {
    case Dx12ShaderStage::Vertex:        return DxilShaderStage::Vertex;
    case Dx12ShaderStage::Pixel:         return DxilShaderStage::Pixel;
    case Dx12ShaderStage::Compute:       return DxilShaderStage::Compute;
    case Dx12ShaderStage::Amplification: return DxilShaderStage::Amplification;
    case Dx12ShaderStage::Mesh:          return DxilShaderStage::Mesh;
    case Dx12ShaderStage::RayGen:        return DxilShaderStage::RayGeneration;
    case Dx12ShaderStage::Miss:          return DxilShaderStage::Miss;
    case Dx12ShaderStage::ClosestHit:    return DxilShaderStage::ClosestHit;
    case Dx12ShaderStage::AnyHit:        return DxilShaderStage::AnyHit;
    case Dx12ShaderStage::Intersection:  return DxilShaderStage::Intersection;
    case Dx12ShaderStage::Callable:      return DxilShaderStage::Callable;
    case Dx12ShaderStage::Library:       return DxilShaderStage::Library;
    }
    return DxilShaderStage::Unknown;
}

bool IsSpirvBlob(std::span<const uint8_t> bytes) noexcept
{
    if (bytes.size() < 20u || (bytes.size() % sizeof(uint32_t)) != 0u)
    {
        return false;
    }
    uint32_t magic = 0u;
    std::memcpy(&magic, bytes.data(), sizeof(magic));
    return magic == kSpirvMagicLE;
}

uint64_t ComputeDx12TranslationHash(std::span<const uint8_t> spirv,
                                    const Dx12ShaderTranslationOptions& options)
{
    uint64_t h = Hashing::kFnv1a64OffsetBasis;
    h = Hashing::Fnv1a64Value(h, kTranslatorSchemaVersion);
    h = Hashing::Fnv1a64Value(h, static_cast<uint32_t>(options.Stage));
    h = Hashing::Fnv1a64Value(h, options.ShaderModelMajor);
    h = Hashing::Fnv1a64Value(h, options.ShaderModelMinor);
    h = Hashing::Fnv1a64Value(h, options.PushConstantRegisterSpace);
    h = Hashing::Fnv1a64Value(h, options.PushConstantSizeBytes);
    const uint32_t flags =
        (options.Enable16BitTypes ? 1u : 0u) |
        (options.EnableBindlessDirectHeap ? 2u : 0u) |
        (options.FlattenMatrixVertexInputSemantics ? 4u : 0u) |
        (options.PreserveStructuredBuffers ? 8u : 0u) |
        (options.PointSizeCompat ? 16u : 0u) |
        (options.NonWritableUavTextureAsSrv ? 32u : 0u);
    h = Hashing::Fnv1a64Value(h, flags);
    h = Hashing::Fnv1a64(options.EntryPoint, h);
    h = Hashing::Fnv1a64Values(h, spirv);
    h = Hashing::Fnv1a64Value(h, static_cast<uint64_t>(options.SetLayouts.size()));
    for (const DescriptorSetLayoutDesc& layout : options.SetLayouts)
    {
        h = Hashing::Fnv1a64Value(h, static_cast<uint64_t>(layout.bindings.size()));
        for (const DescriptorBinding& b : layout.bindings)
        {
            h = Hashing::Fnv1a64Value(h, b.binding);
            h = Hashing::Fnv1a64Value(h, static_cast<uint32_t>(b.type));
            h = Hashing::Fnv1a64Value(h, b.count);
            h = Hashing::Fnv1a64Value(h, b.shaderStages);
            h = Hashing::Fnv1a64Value(h, b.flags);
            h = Hashing::Fnv1a64Value(h, static_cast<uint8_t>(b.storageReadOnly ? 1u : 0u));
        }
    }
    return h;
}

uint64_t ComputeDx12DxilCacheKey(uint64_t translationHash, bool enableDebugInfo) noexcept
{
    uint64_t h = Hashing::kFnv1a64OffsetBasis;
    h = Hashing::Fnv1a64Value(h, kTranslatorSchemaVersion);
    h = Hashing::Fnv1a64Value(h, translationHash);
    h = Hashing::Fnv1a64Value(h, static_cast<uint8_t>(enableDebugInfo ? 1u : 0u));
    return h;
}

std::vector<std::string> BuildDxcCompileArguments(const DxilCompileOptions& options)
{
    std::vector<std::string> args;
    const std::string profile = BuildDxilTargetProfile(
        options.Stage, options.ShaderModelMajor, options.ShaderModelMinor);

    // DXC rejects -E for library targets (lib_6_*); exports are declared in HLSL.
    if (options.Stage != DxilShaderStage::Library)
    {
        args.emplace_back("-E");
        args.emplace_back(options.EntryPoint.empty() ? "main" : options.EntryPoint);
    }
    args.emplace_back("-T");
    args.push_back(profile);
    args.emplace_back("-HV");
    args.emplace_back("2021");
    args.emplace_back("-enable-16bit-types");
    args.emplace_back(options.PackMatrixRowMajor ? "-Zpr" : "-Zpc");

    if (options.WarningsAsErrors)
    {
        args.emplace_back("-WX");
    }
    if (options.EnableDebugInfo)
    {
        args.emplace_back("-Zi");
        args.emplace_back("-Qembed_debug");
        args.emplace_back("-Od");
    }
    else
    {
        switch (std::min<uint32_t>(options.OptimizationLevel, 3u))
        {
        case 0u: args.emplace_back("-O0"); break;
        case 1u: args.emplace_back("-O1"); break;
        case 2u: args.emplace_back("-O2"); break;
        default: args.emplace_back("-O3"); break;
        }
    }

    for (const std::string& def : options.Defines)
    {
        args.emplace_back("-D");
        args.push_back(def);
    }
    for (const std::string& inc : options.IncludeDirs)
    {
        args.emplace_back("-I");
        args.push_back(inc);
    }
    return args;
}

Dx12ShaderTranslationResult TranslateSpirvToHlslSm66(std::span<const uint8_t> spirv,
                                                     const Dx12ShaderTranslationOptions& options)
{
    Dx12ShaderTranslationResult result{};
    result.EntryPoint = options.EntryPoint.empty() ? "main" : options.EntryPoint;
    result.TargetProfile = BuildDxilTargetProfile(
        ToDxilShaderStage(options.Stage), options.ShaderModelMajor, options.ShaderModelMinor);

    if (!IsSpirvBlob(spirv))
    {
        result.Error = "DX12 shader translator input is not a valid 4-byte-aligned SPIR-V module";
        return result;
    }

    if (options.PushConstantSizeBytes > kMaxRootSignatureDwords * sizeof(uint32_t))
    {
        result.Error = "DX12 shader push constants exceed the 64-DWORD root signature limit";
        return result;
    }

    result.CacheKey = ComputeDx12TranslationHash(spirv, options);
    {
        std::lock_guard<std::mutex> lock(g_CacheMutex);
        if (const CachedTranslation* cached = g_TranslationCache.Find(result.CacheKey))
        {
            ++g_HlslCacheHits;
            result.Success = true;
            result.Hlsl = cached->Hlsl;
            result.EntryPoint = cached->EntryPoint;
            result.TargetProfile = cached->TargetProfile;
            result.LocalSizeX = cached->LocalSizeX;
            result.LocalSizeY = cached->LocalSizeY;
            result.LocalSizeZ = cached->LocalSizeZ;
            result.UsesPushConstants = cached->UsesPushConstants;
            result.CacheHit = true;
            return result;
        }
    }

#if !defined(GE_HAS_SPIRV_CROSS_HLSL)
    result.Error = "SPIRV-Cross HLSL translator is not linked in this build";
    return result;
#else
    std::vector<uint32_t> words(spirv.size() / sizeof(uint32_t));
    std::memcpy(words.data(), spirv.data(), spirv.size());

#if defined(__cpp_exceptions)
    try
#endif
    {
        spirv_cross::CompilerHLSL compiler(std::move(words));

        spirv_cross::CompilerHLSL::Options hlslOpts{};
        hlslOpts.shader_model = options.ShaderModelMajor * 10u + options.ShaderModelMinor;
        hlslOpts.point_size_compat = options.PointSizeCompat;
        hlslOpts.point_coord_compat = true;
        hlslOpts.enable_16bit_types = options.Enable16BitTypes;
        hlslOpts.flatten_matrix_vertex_input_semantics = options.FlattenMatrixVertexInputSemantics;
        hlslOpts.preserve_structured_buffers = options.PreserveStructuredBuffers;
        hlslOpts.nonwritable_uav_texture_as_srv = options.NonWritableUavTextureAsSrv;
        hlslOpts.force_storage_buffer_as_uav = false;
        hlslOpts.use_entry_point_name = (options.Stage == Dx12ShaderStage::Library);
        compiler.set_hlsl_options(hlslOpts);

        const spv::ExecutionModel execModel = ToSpirvExecutionModel(options.Stage);
        if (options.Stage != Dx12ShaderStage::Library && execModel != spv::ExecutionModelMax)
        {
            const auto entryPoints = compiler.get_entry_points_and_stages();
            for (const auto& ep : entryPoints)
            {
                if (ep.execution_model == execModel &&
                    (options.EntryPoint.empty() || ep.name == options.EntryPoint))
                {
                    compiler.set_entry_point(ep.name, ep.execution_model);
                    result.EntryPoint = ep.name;
                    break;
                }
            }
        }

        // Bind descriptors using register(b#/t#/u#/s#, space#) matching DX12::BuildRootSignaturePlan.
        for (size_t setIndex = 0u; setIndex < options.SetLayouts.size(); ++setIndex)
        {
            const uint32_t space = static_cast<uint32_t>(setIndex);
            for (const DescriptorBinding& b : options.SetLayouts[setIndex].bindings)
            {
                spirv_cross::HLSLResourceBinding rb{};
                rb.stage = spv::ExecutionModelMax;
                rb.desc_set = space;
                rb.binding = b.binding;
                rb.cbv = {space, b.binding};
                rb.srv = {space, b.binding};
                rb.uav = {space, b.binding};
                rb.sampler = {space, b.binding};
                compiler.add_hlsl_resource_binding(rb);
            }
        }

        const spirv_cross::ShaderResources resources = compiler.get_shader_resources();
        result.UsesPushConstants = !resources.push_constant_buffers.empty();
        if (result.UsesPushConstants)
        {
            spirv_cross::HLSLResourceBinding pushRb{};
            pushRb.stage = spv::ExecutionModelMax;
            pushRb.desc_set = spirv_cross::ResourceBindingPushConstantDescriptorSet;
            pushRb.binding = spirv_cross::ResourceBindingPushConstantBinding;
            pushRb.cbv = {options.PushConstantRegisterSpace, 0u};
            compiler.add_hlsl_resource_binding(pushRb);
        }

        // Query workgroup dimensions for compute / mesh / amplification stages before compile().
        if (options.Stage == Dx12ShaderStage::Compute ||
            options.Stage == Dx12ShaderStage::Mesh ||
            options.Stage == Dx12ShaderStage::Amplification)
        {
            result.LocalSizeX = compiler.get_execution_mode_argument(spv::ExecutionModeLocalSize, 0u);
            result.LocalSizeY = compiler.get_execution_mode_argument(spv::ExecutionModeLocalSize, 1u);
            result.LocalSizeZ = compiler.get_execution_mode_argument(spv::ExecutionModeLocalSize, 2u);
        }

        result.Hlsl = compiler.compile();
        if (options.Stage != Dx12ShaderStage::Library)
        {
            // SPIRV-Cross emits "main" unless use_entry_point_name is enabled.
            result.EntryPoint = "main";
        }

        result.Success = !result.Hlsl.empty();
        if (!result.Success)
        {
            result.Error = "SPIRV-Cross HLSL produced empty output";
            return result;
        }

        CachedTranslation cached{};
        cached.Hlsl = result.Hlsl;
        cached.EntryPoint = result.EntryPoint;
        cached.TargetProfile = result.TargetProfile;
        cached.LocalSizeX = result.LocalSizeX;
        cached.LocalSizeY = result.LocalSizeY;
        cached.LocalSizeZ = result.LocalSizeZ;
        cached.UsesPushConstants = result.UsesPushConstants;
        std::lock_guard<std::mutex> lock(g_CacheMutex);
        g_TranslationCache.InsertOrAssign(result.CacheKey, std::move(cached));
        return result;
    }
#if defined(__cpp_exceptions)
    catch (const std::exception& e)
    {
        result.Success = false;
        result.Error = std::string("SPIRV-Cross HLSL translation failed: ") + e.what();
        return result;
    }
#endif
#endif
}

DxilCompileResult CompileHlslToDxil(std::string_view hlslSource,
                                    const DxilCompileOptions& options,
                                    const DxilCompilerHook& overrideHook)
{
    DxilCompileResult out{};
    if (hlslSource.empty())
    {
        out.Diagnostics = "HLSL source is empty";
        return out;
    }

    if (overrideHook)
    {
        out = overrideHook(hlslSource, options);
        if (!out.Success)
        {
            return out;
        }
        const DxilContainerMetadata meta = ValidateDxilContainer(out.Bytecode);
        if (!meta.Valid)
        {
            out.Success = false;
            out.Diagnostics = "DXIL compiler hook returned invalid DXIL container: " + meta.ErrorMessage;
        }
        return out;
    }

#if defined(_WIN32) && defined(GE_RENDERING_DX12) && defined(GE_DX12_HAS_DXC)
    Microsoft::WRL::ComPtr<IDxcUtils> utils;
    Microsoft::WRL::ComPtr<IDxcCompiler3> compiler;
    if (FAILED(DxcCreateInstance(CLSID_DxcUtils, IID_PPV_ARGS(&utils))) || !utils ||
        FAILED(DxcCreateInstance(CLSID_DxcCompiler, IID_PPV_ARGS(&compiler))) || !compiler)
    {
        out.Diagnostics = "DXC DxcCreateInstance failed for IDxcUtils/IDxcCompiler3";
        return out;
    }

    const std::vector<std::string> utf8Args = BuildDxcCompileArguments(options);
    std::vector<std::wstring> ownedArgs;
    ownedArgs.reserve(utf8Args.size());
    for (const std::string& a : utf8Args)
    {
        ownedArgs.push_back(Utf8ToWide(a));
    }

    std::vector<LPCWSTR> argPtrs;
    argPtrs.reserve(ownedArgs.size());
    for (const std::wstring& a : ownedArgs)
    {
        argPtrs.push_back(a.c_str());
    }

    DxcBuffer sourceBuffer{};
    sourceBuffer.Ptr = hlslSource.data();
    sourceBuffer.Size = hlslSource.size();
    sourceBuffer.Encoding = DXC_CP_UTF8;

    Microsoft::WRL::ComPtr<IDxcResult> result;
    const HRESULT hr = compiler->Compile(
        &sourceBuffer, argPtrs.data(), static_cast<UINT32>(argPtrs.size()), nullptr, IID_PPV_ARGS(&result));
    if (FAILED(hr) || !result)
    {
        out.Diagnostics = "IDxcCompiler3::Compile failed to execute";
        return out;
    }

    Microsoft::WRL::ComPtr<IDxcBlobUtf8> errors;
    if (SUCCEEDED(result->GetOutput(DXC_OUT_ERRORS, IID_PPV_ARGS(&errors), nullptr)))
    {
        out.Diagnostics = ExtractDxcErrors(errors.Get());
    }

    HRESULT compileStatus = E_FAIL;
    if (FAILED(result->GetStatus(&compileStatus)) || FAILED(compileStatus))
    {
        if (out.Diagnostics.empty())
        {
            out.Diagnostics = "DXC compilation returned a failure status";
        }
        return out;
    }

    Microsoft::WRL::ComPtr<IDxcBlob> objectBlob;
    if (FAILED(result->GetOutput(DXC_OUT_OBJECT, IID_PPV_ARGS(&objectBlob), nullptr)) ||
        !objectBlob || objectBlob->GetBufferSize() == 0u)
    {
        out.Diagnostics = "DXC produced an empty DXIL object blob";
        return out;
    }

    // Run IDxcValidator when dxil.dll is available to verify container signing.
    Microsoft::WRL::ComPtr<IDxcValidator> validator;
    if (SUCCEEDED(DxcCreateInstance(CLSID_DxcValidator, IID_PPV_ARGS(&validator))) && validator)
    {
        Microsoft::WRL::ComPtr<IDxcOperationResult> valResult;
        if (SUCCEEDED(validator->Validate(objectBlob.Get(), DxcValidatorFlags_InPlaceEdit, &valResult)) && valResult)
        {
            HRESULT valStatus = S_OK;
            valResult->GetStatus(&valStatus);
            if (FAILED(valStatus))
            {
                Microsoft::WRL::ComPtr<IDxcBlobEncoding> valErr;
                if (SUCCEEDED(valResult->GetErrorBuffer(&valErr)) && valErr)
                {
                    out.Diagnostics += std::string(static_cast<const char*>(valErr->GetBufferPointer()),
                                                   valErr->GetBufferSize());
                }
                return out;
            }
        }
    }

    const auto* bytes = static_cast<const uint8_t*>(objectBlob->GetBufferPointer());
    out.Bytecode.assign(bytes, bytes + objectBlob->GetBufferSize());
    const DxilContainerMetadata meta = ValidateDxilContainer(out.Bytecode);
    if (!meta.Valid)
    {
        out.Diagnostics = "DXC output failed DXIL container validation: " + meta.ErrorMessage;
        out.Bytecode.clear();
        return out;
    }
    out.Success = true;
    return out;
#else
    (void)options;
    out.Diagnostics = "Native DXC (IDxcCompiler3) is not enabled in this build";
    return out;
#endif
}

bool CompileEmbeddedHlslToDxil(std::string_view hlslSource,
                               DxilShaderStage stage,
                               std::string_view entryPoint,
                               std::vector<uint8_t>& outDxil,
                               std::string& outError,
                               const DxilCompilerHook& overrideHook)
{
    outDxil.clear();
    outError.clear();
    if (hlslSource.empty())
    {
        outError = "Embedded HLSL source is empty";
        return false;
    }

    DxilCompileOptions compileOpts{};
    compileOpts.Stage = stage;
    compileOpts.ShaderModelMajor = 6u;
    compileOpts.ShaderModelMinor = 6u;
    compileOpts.EntryPoint = std::string(entryPoint);
    compileOpts.WarningsAsErrors = false;

    const DxilCompileResult compiled = CompileHlslToDxil(hlslSource, compileOpts, overrideHook);
    if (!compiled.Success)
    {
        outError = compiled.Diagnostics;
        return false;
    }
    outDxil = compiled.Bytecode;
    return true;
}

bool TranslateAndCompileSpirvToDxil(std::span<const uint8_t> inputBytes,
                                    const Dx12ShaderTranslationOptions& options,
                                    bool enableDebugInfo,
                                    std::vector<uint8_t>& outDxil,
                                    std::string& outError,
                                    const DxilCompilerHook& overrideHook)
{
    outDxil.clear();
    outError.clear();

    if (inputBytes.empty())
    {
        outError = "Shader bytecode input is empty";
        return false;
    }

    if (!IsSpirvBlob(inputBytes))
    {
        const DxilContainerMetadata meta = ValidateDxilContainer(inputBytes);
        if (!meta.Valid)
        {
            outError = "Shader bytecode is neither valid SPIR-V nor valid DXIL: " + meta.ErrorMessage;
            return false;
        }
        outDxil.assign(inputBytes.begin(), inputBytes.end());
        return true;
    }

    const Dx12ShaderTranslationResult translated = TranslateSpirvToHlslSm66(inputBytes, options);
    if (!translated.Success)
    {
        outError = translated.Error;
        return false;
    }

    const uint64_t dxilCacheKey = ComputeDx12DxilCacheKey(translated.CacheKey, enableDebugInfo);
    if (!overrideHook)
    {
        std::lock_guard<std::mutex> lock(g_CacheMutex);
        if (const std::vector<uint8_t>* cached = g_DxilCache.Find(dxilCacheKey))
        {
            ++g_DxilCacheHits;
            outDxil = *cached;
            return true;
        }
    }

    DxilCompileOptions compileOpts{};
    compileOpts.Stage = ToDxilShaderStage(options.Stage);
    compileOpts.ShaderModelMajor = options.ShaderModelMajor;
    compileOpts.ShaderModelMinor = options.ShaderModelMinor;
    compileOpts.EntryPoint = translated.EntryPoint;
    compileOpts.EnableDebugInfo = enableDebugInfo;
    compileOpts.WarningsAsErrors = false; // SPIRV-Cross output may emit benign unused-var warnings.

    const DxilCompileResult compiled = CompileHlslToDxil(translated.Hlsl, compileOpts, overrideHook);
    if (!compiled.Success)
    {
        outError = compiled.Diagnostics;
        return false;
    }

    outDxil = compiled.Bytecode;
    if (!overrideHook)
    {
        std::lock_guard<std::mutex> lock(g_CacheMutex);
        g_DxilCache.InsertOrAssign(dxilCacheKey, outDxil);
    }
    return true;
}

Dx12ShaderCacheStats GetDx12ShaderCacheStats()
{
    std::lock_guard<std::mutex> lock(g_CacheMutex);
    return {g_TranslationCache.Size(), g_DxilCache.Size(), g_HlslCacheHits, g_DxilCacheHits};
}

void ClearDx12ShaderTranslationCache()
{
    std::lock_guard<std::mutex> lock(g_CacheMutex);
    g_TranslationCache.Clear();
    g_DxilCache.Clear();
    g_HlslCacheHits = 0u;
    g_DxilCacheHits = 0u;
}

} // namespace GameEngine::Rendering::DX12
