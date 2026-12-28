#include "DX12RayTracingPipeline.h"

#if defined(_WIN32) && defined(GE_RENDERING_DX12)

#include "DX12Device.h"
#include "DX12Pipeline.h"
#include "DX12ShaderTranslator.h"
#include "Logger/Logger.h"

#include <algorithm>
#include <cstring>
#include <string>

namespace GameEngine::Rendering
{

namespace
{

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

uint64_t AlignUp(uint64_t value, uint64_t alignment) noexcept
{
    if (alignment <= 1ull)
    {
        return value;
    }
    return (value + alignment - 1ull) & ~(alignment - 1ull);
}

bool ValidateAndBuildSbtRegion(DX12Device& device,
                               const ShaderBindingTableBufferRegion& region,
                               bool isRayGen,
                               D3D12_GPU_VIRTUAL_ADDRESS& outStartAddress,
                               uint64_t& outSizeBytes,
                               uint64_t& outStrideBytes)
{
    outStartAddress = 0u;
    outSizeBytes = 0u;
    outStrideBytes = 0u;
    if (!region.Buffer.IsValid() || region.Size == 0u)
    {
        return !isRayGen;
    }

    DX12BufferObject* buf = device.GetBufferObject(region.Buffer);
    if (buf == nullptr || !buf->Resource)
    {
        return false;
    }
    if (region.Offset > buf->SizeBytes || region.Size > (buf->SizeBytes - region.Offset))
    {
        return false;
    }

    const uint64_t alignedOffset = AlignUp(region.Offset, D3D12_RAYTRACING_SHADER_TABLE_BYTE_ALIGNMENT);
    if (alignedOffset != region.Offset)
    {
        return false;
    }

    outStartAddress = buf->Resource->GetGPUVirtualAddress() + region.Offset;
    outSizeBytes = region.Size;
    outStrideBytes = isRayGen ? region.Size : region.Stride;
    return true;
}

} // namespace

DX12RayTracingPipeline::DX12RayTracingPipeline(DX12Device& device, const RayTracingPipelineDesc& desc)
{
    const RayTracingPipelineCapabilities caps = device.GetRayTracingPipelineCapabilities();
    std::string error;
    if (!ValidateRayTracingPipelineDesc(desc, caps, &error))
    {
        Logger::Log::Error("DX12RayTracingPipeline('{}'): invalid descriptor: {}", desc.DebugName, error);
        return;
    }

    Microsoft::WRL::ComPtr<ID3D12Device5> device5;
    if (!device.GetD3D12Device() ||
        FAILED(device.GetD3D12Device()->QueryInterface(IID_PPV_ARGS(&device5))) || !device5)
    {
        Logger::Log::Error("DX12RayTracingPipeline('{}'): ID3D12Device5 unavailable", desc.DebugName);
        return;
    }

    m_RootPlan = DX12::BuildRootSignaturePlan(
        desc.DescriptorSetLayouts, desc.PushConstantSize, desc.PushConstantStagesMask,
        false, 99u, device.GetCapabilities().supportsBindlessResources);
    if (!m_RootPlan.Valid)
    {
        Logger::Log::Error("DX12RayTracingPipeline('{}'): root signature error: {}",
                           desc.DebugName, m_RootPlan.ErrorMessage);
        return;
    }

    if (!DX12PipelineBuilder::CreateRootSignature(
            device5.Get(), m_RootPlan, desc.DebugName.c_str(), m_GlobalRootSignature))
    {
        Logger::Log::Error("DX12RayTracingPipeline('{}'): global root signature creation failed", desc.DebugName);
        return;
    }

    std::vector<std::vector<uint8_t>> libraryBlobs;
    std::vector<std::wstring> exportNames;
    std::vector<D3D12_EXPORT_DESC> exportDescs;
    std::vector<D3D12_DXIL_LIBRARY_DESC> dxilLibraries;
    libraryBlobs.reserve(desc.Stages.size());
    exportNames.reserve(desc.Stages.size());
    exportDescs.reserve(desc.Stages.size());
    dxilLibraries.reserve(desc.Stages.size());

    for (const RayTracingShaderStageDesc& stage : desc.Stages)
    {
        DX12::Dx12ShaderTranslationOptions transOpts{};
        transOpts.Stage = DX12::Dx12ShaderStage::Library;
        transOpts.EntryPoint = stage.EntryPoint.empty() ? "main" : stage.EntryPoint;
        transOpts.PushConstantSizeBytes = desc.PushConstantSize;
        transOpts.SetLayouts = desc.DescriptorSetLayouts;
        transOpts.EnableBindlessDirectHeap = device.GetCapabilities().supportsBindlessResources;

        std::vector<uint8_t> dxil;
        std::string compileErr;
        if (!DX12::TranslateAndCompileSpirvToDxil(stage.SpirvBytecode, transOpts, false, dxil, compileErr))
        {
            Logger::Log::Error("DX12RayTracingPipeline('{}'): stage '{}' failed: {}",
                               desc.DebugName, transOpts.EntryPoint, compileErr);
            return;
        }

        libraryBlobs.push_back(std::move(dxil));
        exportNames.push_back(Utf8ToWide(transOpts.EntryPoint));
    }

    for (size_t i = 0u; i < libraryBlobs.size(); ++i)
    {
        D3D12_EXPORT_DESC exp{};
        exp.Name = exportNames[i].c_str();
        exp.ExportToRename = nullptr;
        exp.Flags = D3D12_EXPORT_FLAG_NONE;
        exportDescs.push_back(exp);
    }

    for (size_t i = 0u; i < libraryBlobs.size(); ++i)
    {
        D3D12_DXIL_LIBRARY_DESC lib{};
        lib.DXILLibrary = {libraryBlobs[i].data(), libraryBlobs[i].size()};
        lib.NumExports = 1u;
        lib.pExports = &exportDescs[i];
        dxilLibraries.push_back(lib);
    }

    std::vector<std::wstring> hitGroupNames;
    std::vector<D3D12_HIT_GROUP_DESC> hitGroupDescs;
    std::vector<std::wstring> groupExportNames;
    hitGroupNames.reserve(desc.Groups.size());
    hitGroupDescs.reserve(desc.Groups.size());
    groupExportNames.reserve(desc.Groups.size());

    for (size_t g = 0u; g < desc.Groups.size(); ++g)
    {
        const RayTracingShaderGroupDesc& group = desc.Groups[g];
        if (group.Type == RayTracingShaderGroupType::General)
        {
            if (group.GeneralShader < exportNames.size())
            {
                groupExportNames.push_back(exportNames[group.GeneralShader]);
            }
            continue;
        }

        std::wstring hgName = L"HitGroup_" + std::to_wstring(g);
        hitGroupNames.push_back(hgName);
        groupExportNames.push_back(hgName);

        D3D12_HIT_GROUP_DESC hg{};
        hg.HitGroupExport = hitGroupNames.back().c_str();
        hg.Type = (group.Type == RayTracingShaderGroupType::ProceduralHitGroup)
                      ? D3D12_HIT_GROUP_TYPE_PROCEDURAL_PRIMITIVE
                      : D3D12_HIT_GROUP_TYPE_TRIANGLES;
        if (group.ClosestHitShader != kInvalidRayTracingShaderIndex && group.ClosestHitShader < exportNames.size())
        {
            hg.ClosestHitShaderImport = exportNames[group.ClosestHitShader].c_str();
        }
        if (group.AnyHitShader != kInvalidRayTracingShaderIndex && group.AnyHitShader < exportNames.size())
        {
            hg.AnyHitShaderImport = exportNames[group.AnyHitShader].c_str();
        }
        if (group.IntersectionShader != kInvalidRayTracingShaderIndex && group.IntersectionShader < exportNames.size())
        {
            hg.IntersectionShaderImport = exportNames[group.IntersectionShader].c_str();
        }
        hitGroupDescs.push_back(hg);
    }

    D3D12_RAYTRACING_SHADER_CONFIG shaderCfg{};
    shaderCfg.MaxPayloadSizeInBytes = 64u;
    shaderCfg.MaxAttributeSizeInBytes = 8u;

    D3D12_GLOBAL_ROOT_SIGNATURE globalRs{};
    globalRs.pGlobalRootSignature = m_GlobalRootSignature.Get();

    D3D12_RAYTRACING_PIPELINE_CONFIG pipelineCfg{};
    pipelineCfg.MaxTraceRecursionDepth = std::max(1u, desc.MaxRayRecursionDepth);

    std::vector<D3D12_STATE_SUBOBJECT> subobjects;
    subobjects.reserve(dxilLibraries.size() + hitGroupDescs.size() + 3u);
    for (const D3D12_DXIL_LIBRARY_DESC& lib : dxilLibraries)
    {
        subobjects.push_back({D3D12_STATE_SUBOBJECT_TYPE_DXIL_LIBRARY, &lib});
    }
    for (const D3D12_HIT_GROUP_DESC& hg : hitGroupDescs)
    {
        subobjects.push_back({D3D12_STATE_SUBOBJECT_TYPE_HIT_GROUP, &hg});
    }
    subobjects.push_back({D3D12_STATE_SUBOBJECT_TYPE_RAYTRACING_SHADER_CONFIG, &shaderCfg});
    subobjects.push_back({D3D12_STATE_SUBOBJECT_TYPE_GLOBAL_ROOT_SIGNATURE, &globalRs});
    subobjects.push_back({D3D12_STATE_SUBOBJECT_TYPE_RAYTRACING_PIPELINE_CONFIG, &pipelineCfg});

    D3D12_STATE_OBJECT_DESC soDesc{};
    soDesc.Type = D3D12_STATE_OBJECT_TYPE_RAYTRACING_PIPELINE;
    soDesc.NumSubobjects = static_cast<UINT>(subobjects.size());
    soDesc.pSubobjects = subobjects.data();

    const HRESULT hr = device5->CreateStateObject(&soDesc, IID_PPV_ARGS(&m_StateObject));
    if (FAILED(hr) || !m_StateObject)
    {
        Logger::Log::Error("DX12RayTracingPipeline('{}'): CreateStateObject failed (hr=0x{:08x})",
                           desc.DebugName, static_cast<uint32_t>(hr));
        return;
    }

    Microsoft::WRL::ComPtr<ID3D12StateObjectProperties> props;
    if (FAILED(m_StateObject.As(&props)) || !props)
    {
        Logger::Log::Error("DX12RayTracingPipeline('{}'): QueryInterface(ID3D12StateObjectProperties) failed",
                           desc.DebugName);
        m_StateObject.Reset();
        return;
    }

    m_GroupCount = static_cast<uint32_t>(desc.Groups.size());
    m_HandleSize = D3D12_SHADER_IDENTIFIER_SIZE_IN_BYTES;
    m_ShaderGroupHandles.assign(static_cast<size_t>(m_GroupCount) * m_HandleSize, 0u);
    for (uint32_t g = 0u; g < m_GroupCount; ++g)
    {
        if (g >= groupExportNames.size())
        {
            continue;
        }
        const void* id = props->GetShaderIdentifier(groupExportNames[g].c_str());
        if (id != nullptr)
        {
            std::memcpy(m_ShaderGroupHandles.data() + static_cast<size_t>(g) * m_HandleSize, id, m_HandleSize);
        }
    }

    ShaderBindingTableCounts counts{};
    for (const RayTracingShaderGroupDesc& group : desc.Groups)
    {
        if (group.Type == RayTracingShaderGroupType::General && group.GeneralShader < desc.Stages.size())
        {
            const RayTracingShaderStage stage = desc.Stages[group.GeneralShader].Stage;
            if (stage == RayTracingShaderStage::RayGen)
            {
                ++counts.RayGenCount;
            }
            else if (stage == RayTracingShaderStage::Miss)
            {
                ++counts.MissCount;
            }
            else if (stage == RayTracingShaderStage::Callable)
            {
                ++counts.CallableCount;
            }
        }
        else if (group.Type == RayTracingShaderGroupType::TrianglesHitGroup ||
                 group.Type == RayTracingShaderGroupType::ProceduralHitGroup)
        {
            ++counts.HitGroupCount;
        }
    }

    if (!ComputeShaderBindingTableLayout(caps, counts, m_DefaultSbtLayout, &error))
    {
        Logger::Log::Warning("DX12RayTracingPipeline('{}'): SBT layout warning: {}", desc.DebugName, error);
    }

    m_Valid = true;
}

DX12RayTracingPipeline::~DX12RayTracingPipeline() = default;

bool DX12RayTracingPipeline::GetShaderGroupHandles(uint32_t firstGroup,
                                                   uint32_t groupCount,
                                                   std::span<uint8_t> outHandles) const
{
    if (!m_Valid || m_HandleSize == 0u)
    {
        return false;
    }
    if (firstGroup > m_GroupCount || groupCount > (m_GroupCount - firstGroup))
    {
        return false;
    }
    const size_t requiredBytes = static_cast<size_t>(groupCount) * m_HandleSize;
    if (outHandles.size() < requiredBytes)
    {
        return false;
    }
    if (requiredBytes > 0u)
    {
        std::memcpy(outHandles.data(),
                    m_ShaderGroupHandles.data() + static_cast<size_t>(firstGroup) * m_HandleSize,
                    requiredBytes);
    }
    return true;
}

bool DX12RayTracingPipeline::BuildNativeDispatchRaysDesc(DX12Device& device,
                                                         const DispatchRaysDesc& desc,
                                                         D3D12_DISPATCH_RAYS_DESC& outNative)
{
    outNative = {};
    if (desc.Width == 0u || desc.Height == 0u || desc.Depth == 0u)
    {
        return false;
    }

    uint64_t dummyStride = 0u;
    if (!ValidateAndBuildSbtRegion(device, desc.RayGen, true,
                                   outNative.RayGenerationShaderRecord.StartAddress,
                                   outNative.RayGenerationShaderRecord.SizeInBytes, dummyStride) ||
        !ValidateAndBuildSbtRegion(device, desc.Miss, false,
                                   outNative.MissShaderTable.StartAddress,
                                   outNative.MissShaderTable.SizeInBytes,
                                   outNative.MissShaderTable.StrideInBytes) ||
        !ValidateAndBuildSbtRegion(device, desc.HitGroup, false,
                                   outNative.HitGroupTable.StartAddress,
                                   outNative.HitGroupTable.SizeInBytes,
                                   outNative.HitGroupTable.StrideInBytes) ||
        !ValidateAndBuildSbtRegion(device, desc.Callable, false,
                                   outNative.CallableShaderTable.StartAddress,
                                   outNative.CallableShaderTable.SizeInBytes,
                                   outNative.CallableShaderTable.StrideInBytes))
    {
        return false;
    }

    outNative.Width = desc.Width;
    outNative.Height = desc.Height;
    outNative.Depth = desc.Depth;
    return true;
}

} // namespace GameEngine::Rendering

#endif // defined(_WIN32) && defined(GE_RENDERING_DX12)
