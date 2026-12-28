#include "DX12Pipeline.h"

#if defined(_WIN32) && defined(GE_RENDERING_DX12)

#include "DX12DxilContract.h"
#include "Logger/Logger.h"
#include "Types/Fnv1a.h"

#include <algorithm>
#include <string>

namespace GameEngine::Rendering
{

// Verify portable DX12Mappings ABI constants stay identical to the native Windows SDK headers.
static_assert(static_cast<uint32_t>(DX12::DxgiFormatId::R8G8B8A8Unorm) == DXGI_FORMAT_R8G8B8A8_UNORM);
static_assert(static_cast<uint32_t>(DX12::DxgiFormatId::R8G8B8A8UnormSrgb) == DXGI_FORMAT_R8G8B8A8_UNORM_SRGB);
static_assert(static_cast<uint32_t>(DX12::DxgiFormatId::B8G8R8A8Unorm) == DXGI_FORMAT_B8G8R8A8_UNORM);
static_assert(static_cast<uint32_t>(DX12::DxgiFormatId::R16G16B16A16Float) == DXGI_FORMAT_R16G16B16A16_FLOAT);
static_assert(static_cast<uint32_t>(DX12::DxgiFormatId::R32G32B32A32Float) == DXGI_FORMAT_R32G32B32A32_FLOAT);
static_assert(static_cast<uint32_t>(DX12::DxgiFormatId::D32Float) == DXGI_FORMAT_D32_FLOAT);
static_assert(static_cast<uint32_t>(DX12::DxgiFormatId::D24UnormS8Uint) == DXGI_FORMAT_D24_UNORM_S8_UINT);
static_assert(static_cast<uint32_t>(DX12::DxgiFormatId::D32FloatS8X24Uint) == DXGI_FORMAT_D32_FLOAT_S8X24_UINT);
static_assert(static_cast<uint32_t>(DX12::DxgiFormatId::BC7Unorm) == DXGI_FORMAT_BC7_UNORM);
static_assert(static_cast<uint32_t>(DX12::BlendId::SrcAlpha) == D3D12_BLEND_SRC_ALPHA);
static_assert(static_cast<uint32_t>(DX12::BlendId::InvSrcAlpha) == D3D12_BLEND_INV_SRC_ALPHA);
static_assert(static_cast<uint32_t>(DX12::BlendOpId::Add) == D3D12_BLEND_OP_ADD);
static_assert(static_cast<uint32_t>(DX12::ComparisonFuncId::GreaterEqual) == D3D12_COMPARISON_FUNC_GREATER_EQUAL);
static_assert(static_cast<uint32_t>(DX12::CullModeId::Back) == D3D12_CULL_MODE_BACK);
static_assert(static_cast<uint32_t>(DX12::FillModeId::Solid) == D3D12_FILL_MODE_SOLID);
static_assert(static_cast<uint32_t>(DX12::PrimitiveTopologyId::TriangleList) == D3D_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
static_assert(static_cast<uint32_t>(DX12::PrimitiveTopologyTypeId::Triangle) == D3D12_PRIMITIVE_TOPOLOGY_TYPE_TRIANGLE);
static_assert(static_cast<uint32_t>(DX12::DescriptorRangeTypeId::Srv) == D3D12_DESCRIPTOR_RANGE_TYPE_SRV);
static_assert(static_cast<uint32_t>(DX12::DescriptorRangeTypeId::Uav) == D3D12_DESCRIPTOR_RANGE_TYPE_UAV);
static_assert(static_cast<uint32_t>(DX12::DescriptorRangeTypeId::Cbv) == D3D12_DESCRIPTOR_RANGE_TYPE_CBV);
static_assert(static_cast<uint32_t>(DX12::DescriptorRangeTypeId::Sampler) == D3D12_DESCRIPTOR_RANGE_TYPE_SAMPLER);
static_assert(static_cast<uint32_t>(DX12::ShaderVisibilityId::Pixel) == D3D12_SHADER_VISIBILITY_PIXEL);
static_assert(DX12::ResourceStateBits::kAllShaderResource == D3D12_RESOURCE_STATE_ALL_SHADER_RESOURCE);
static_assert(DX12::ResourceStateBits::kGenericRead == D3D12_RESOURCE_STATE_GENERIC_READ);
static_assert(DX12::ResourceStateBits::kShadingRateSource == D3D12_RESOURCE_STATE_SHADING_RATE_SOURCE);
static_assert(static_cast<uint32_t>(DX12::AddressModeId::Clamp) == D3D12_TEXTURE_ADDRESS_MODE_CLAMP);
static_assert(static_cast<uint32_t>(DX12::FilterId::Anisotropic) == D3D12_FILTER_ANISOTROPIC);
static_assert(static_cast<uint32_t>(DX12::FilterId::ComparisonMinMagMipLinear) == D3D12_FILTER_COMPARISON_MIN_MAG_MIP_LINEAR);

namespace
{
void SetObjectDebugName(ID3D12Object* object, const char* name)
{
    if (object == nullptr || name == nullptr || name[0] == '\0')
    {
        return;
    }
    const int wideCount = ::MultiByteToWideChar(CP_UTF8, 0, name, -1, nullptr, 0);
    if (wideCount <= 0)
    {
        return;
    }
    std::wstring wide(static_cast<size_t>(wideCount), L'\0');
    ::MultiByteToWideChar(CP_UTF8, 0, name, -1, wide.data(), wideCount);
    object->SetName(wide.c_str());
}

void PopulatePushRanges(const PushConstantRange& primary,
                        const std::vector<NamedPushConstantRange>& named,
                        DX12PipelineObject& outPipeline)
{
    outPipeline.PushRanges.clear();
    if (!named.empty())
    {
        uint32_t maxEnd = 0;
        uint32_t combinedMask = 0;
        for (const NamedPushConstantRange& r : named)
        {
            outPipeline.PushRanges.push_back({r.Name, r.Offset, r.Size, r.StageMask});
            maxEnd = std::max(maxEnd, r.Offset + r.Size);
            combinedMask |= r.StageMask;
        }
        outPipeline.PushConstantSize = maxEnd;
        outPipeline.PushConstantStagesMask = combinedMask;
    }
    else if (primary.Size > 0u)
    {
        outPipeline.PushConstantSize = primary.Size;
        outPipeline.PushConstantStagesMask = primary.StageMask;
        outPipeline.PushRanges.push_back({"pushConstants", primary.Offset, primary.Size, primary.StageMask});
    }
}
} // namespace

uint64_t DX12RootSignatureCache::HashPlan(const DX12::RootSignaturePlan& plan) noexcept
{
    uint64_t h = Hashing::kFnv1a64OffsetBasis;
    auto mix = [&h](uint32_t v) { h = Hashing::Fnv1a64Value(h, v); };
    mix(plan.AllowInputAssembler ? 1u : 0u);
    mix(static_cast<uint32_t>(plan.Parameters.size()));
    for (const DX12::RootParameterPlan& param : plan.Parameters)
    {
        mix(static_cast<uint32_t>(param.Kind));
        mix(static_cast<uint32_t>(param.Visibility));
        mix(param.ConstantRegister);
        mix(param.ConstantSpace);
        mix(param.ConstantCount32Bit);
        mix(param.DescriptorSetIndex);
        mix(param.IsSamplerTable ? 1u : 0u);
        mix(static_cast<uint32_t>(param.Ranges.size()));
        for (const DX12::RootDescriptorRangePlan& range : param.Ranges)
        {
            mix(static_cast<uint32_t>(range.RangeType));
            mix(range.BaseRegister);
            mix(range.RegisterSpace);
            mix(range.DescriptorCount);
            mix(range.OffsetInTable);
        }
    }
    return h;
}

Microsoft::WRL::ComPtr<ID3D12RootSignature> DX12RootSignatureCache::GetOrCreate(
    ID3D12Device* device,
    const DX12::RootSignaturePlan& plan,
    const char* debugName)
{
    const uint64_t hash = HashPlan(plan);
    {
        std::lock_guard<std::mutex> lock(m_Mutex);
        auto it = m_Cache.find(hash);
        if (it != m_Cache.end())
        {
            return it->second;
        }
    }

    Microsoft::WRL::ComPtr<ID3D12RootSignature> rootSig;
    if (!DX12PipelineBuilder::CreateRootSignature(device, plan, debugName, rootSig))
    {
        return nullptr;
    }

    std::lock_guard<std::mutex> lock(m_Mutex);
    auto [it, inserted] = m_Cache.emplace(hash, rootSig);
    return it->second;
}

void DX12RootSignatureCache::Clear()
{
    std::lock_guard<std::mutex> lock(m_Mutex);
    m_Cache.clear();
}

namespace DX12PipelineBuilder
{

bool CreateRootSignature(ID3D12Device* device,
                         const DX12::RootSignaturePlan& plan,
                         const char* debugName,
                         Microsoft::WRL::ComPtr<ID3D12RootSignature>& outRootSignature)
{
    outRootSignature.Reset();
    if (device == nullptr || !plan.Valid)
    {
        return false;
    }

    std::vector<D3D12_ROOT_PARAMETER> rootParams;
    std::vector<std::vector<D3D12_DESCRIPTOR_RANGE>> rangeStorage;
    rootParams.reserve(plan.Parameters.size());
    rangeStorage.reserve(plan.Parameters.size());

    for (const DX12::RootParameterPlan& param : plan.Parameters)
    {
        D3D12_ROOT_PARAMETER native{};
        native.ShaderVisibility = static_cast<D3D12_SHADER_VISIBILITY>(param.Visibility);

        if (param.Kind == DX12::RootParameterKind::RootConstants)
        {
            native.ParameterType = D3D12_ROOT_PARAMETER_TYPE_32BIT_CONSTANTS;
            native.Constants.ShaderRegister = param.ConstantRegister;
            native.Constants.RegisterSpace = param.ConstantSpace;
            native.Constants.Num32BitValues = param.ConstantCount32Bit;
        }
        else
        {
            std::vector<D3D12_DESCRIPTOR_RANGE> ranges;
            ranges.reserve(param.Ranges.size());
            for (const DX12::RootDescriptorRangePlan& r : param.Ranges)
            {
                D3D12_DESCRIPTOR_RANGE nativeRange{};
                nativeRange.RangeType = static_cast<D3D12_DESCRIPTOR_RANGE_TYPE>(r.RangeType);
                nativeRange.NumDescriptors = r.DescriptorCount;
                nativeRange.BaseShaderRegister = r.BaseRegister;
                nativeRange.RegisterSpace = r.RegisterSpace;
                nativeRange.OffsetInDescriptorsFromTableStart = r.OffsetInTable;
                ranges.push_back(nativeRange);
            }
            rangeStorage.push_back(std::move(ranges));
            native.ParameterType = D3D12_ROOT_PARAMETER_TYPE_DESCRIPTOR_TABLE;
            native.DescriptorTable.NumDescriptorRanges = static_cast<UINT>(rangeStorage.back().size());
            native.DescriptorTable.pDescriptorRanges = rangeStorage.back().data();
        }
        rootParams.push_back(native);
    }

    D3D12_ROOT_SIGNATURE_DESC rsDesc{};
    rsDesc.NumParameters = static_cast<UINT>(rootParams.size());
    rsDesc.pParameters = rootParams.empty() ? nullptr : rootParams.data();
    rsDesc.Flags = plan.AllowInputAssembler ? D3D12_ROOT_SIGNATURE_FLAG_ALLOW_INPUT_ASSEMBLER_INPUT_LAYOUT
                                            : D3D12_ROOT_SIGNATURE_FLAG_NONE;

    Microsoft::WRL::ComPtr<ID3DBlob> serialized;
    Microsoft::WRL::ComPtr<ID3DBlob> errorBlob;
    HRESULT hr = D3D12SerializeRootSignature(&rsDesc, D3D_ROOT_SIGNATURE_VERSION_1_0, &serialized, &errorBlob);
    if (FAILED(hr))
    {
        const char* errText = errorBlob ? static_cast<const char*>(errorBlob->GetBufferPointer()) : "unknown";
        Logger::Log::Error("DX12Pipeline: D3D12SerializeRootSignature failed (hr=0x{:08x}): {}",
                           static_cast<uint32_t>(hr), errText);
        return false;
    }

    hr = device->CreateRootSignature(0u, serialized->GetBufferPointer(), serialized->GetBufferSize(),
                                     IID_PPV_ARGS(&outRootSignature));
    if (FAILED(hr))
    {
        Logger::Log::Error("DX12Pipeline: CreateRootSignature failed (hr=0x{:08x})", static_cast<uint32_t>(hr));
        return false;
    }

    SetObjectDebugName(outRootSignature.Get(), debugName);
    return true;
}

bool BuildGraphicsPipeline(ID3D12Device* device,
                           DX12RootSignatureCache& rootSigCache,
                           const GraphicsPipelineDesc& desc,
                           std::span<const DescriptorSetLayoutDesc> setLayouts,
                           const PipelineFormatKey& formatKey,
                           DX12PipelineObject& outPipeline,
                           std::string& outError)
{
    if (device == nullptr)
    {
        outError = "DX12 device is null";
        return false;
    }
    if (!desc.VertexShader || desc.VertexShader->empty())
    {
        outError = "DX12 graphics pipeline missing vertex shader DXIL bytecode";
        return false;
    }

    const DX12::DxilContainerMetadata vsMeta = DX12::ValidateDxilContainer(*desc.VertexShader);
    if (!vsMeta.Valid)
    {
        outError = "DX12 vertex shader rejected: " + vsMeta.ErrorMessage;
        return false;
    }

    if (desc.PixelShader && !desc.PixelShader->empty())
    {
        const DX12::DxilContainerMetadata psMeta = DX12::ValidateDxilContainer(*desc.PixelShader);
        if (!psMeta.Valid)
        {
            outError = "DX12 pixel shader rejected: " + psMeta.ErrorMessage;
            return false;
        }
    }

    outPipeline = {};
    outPipeline.Type = PipelineType::Graphics;
    outPipeline.FormatKey = formatKey;
    outPipeline.Topology = static_cast<D3D_PRIMITIVE_TOPOLOGY>(DX12::ToDx12PrimitiveTopology(desc.Topology));
    outPipeline.DebugName = desc.DebugName;
    PopulatePushRanges(desc.PushConstants, desc.NamedPushConstantRanges, outPipeline);

    outPipeline.RootPlan = DX12::BuildRootSignaturePlan(
        setLayouts, outPipeline.PushConstantSize, outPipeline.PushConstantStagesMask,
        !desc.VertexAttributes.empty());
    if (!outPipeline.RootPlan.Valid)
    {
        outError = outPipeline.RootPlan.ErrorMessage;
        return false;
    }

    outPipeline.RootSignature = rootSigCache.GetOrCreate(device, outPipeline.RootPlan, desc.DebugName.c_str());
    if (!outPipeline.RootSignature)
    {
        outError = "DX12 root signature creation failed";
        return false;
    }

    D3D12_GRAPHICS_PIPELINE_STATE_DESC psoDesc{};
    psoDesc.pRootSignature = outPipeline.RootSignature.Get();
    psoDesc.VS = {desc.VertexShader->data(), desc.VertexShader->size()};
    if (desc.PixelShader && !desc.PixelShader->empty())
    {
        psoDesc.PS = {desc.PixelShader->data(), desc.PixelShader->size()};
    }

    // Vertex input layout (uses TEXCOORD<location> semantics matching compiled DXIL convention).
    std::vector<D3D12_INPUT_ELEMENT_DESC> inputElements;
    inputElements.reserve(desc.VertexAttributes.size());
    std::vector<uint32_t> bindingInputRate;
    uint32_t maxBinding = 0u;
    for (const VertexInputBinding& binding : desc.VertexBindings)
    {
        maxBinding = std::max(maxBinding, binding.binding + 1u);
    }
    outPipeline.VertexBindingStrides.assign(maxBinding, 0u);
    bindingInputRate.assign(maxBinding, 0u);
    for (const VertexInputBinding& binding : desc.VertexBindings)
    {
        outPipeline.VertexBindingStrides[binding.binding] = binding.stride;
        bindingInputRate[binding.binding] = binding.inputRate;
    }
    for (const VertexInputAttribute& attr : desc.VertexAttributes)
    {
        D3D12_INPUT_ELEMENT_DESC el{};
        el.SemanticName = "TEXCOORD";
        el.SemanticIndex = attr.location;
        el.Format = static_cast<DXGI_FORMAT>(DX12::ToDxgiVertexFormat(attr.format));
        el.InputSlot = attr.binding;
        el.AlignedByteOffset = attr.offset;
        const bool isInstance = (attr.binding < bindingInputRate.size()) && (bindingInputRate[attr.binding] != 0u);
        el.InputSlotClass = isInstance ? D3D12_INPUT_CLASSIFICATION_PER_INSTANCE_DATA
                                       : D3D12_INPUT_CLASSIFICATION_PER_VERTEX_DATA;
        el.InstanceDataStepRate = isInstance ? 1u : 0u;
        inputElements.push_back(el);
    }
    psoDesc.InputLayout = {inputElements.empty() ? nullptr : inputElements.data(),
                           static_cast<UINT>(inputElements.size())};

    // Rasterizer state.
    psoDesc.RasterizerState.FillMode = static_cast<D3D12_FILL_MODE>(DX12::ToDx12FillMode(desc.Rasterization.polygonMode));
    psoDesc.RasterizerState.CullMode = static_cast<D3D12_CULL_MODE>(DX12::ToDx12CullMode(desc.Rasterization.cullMode));
    psoDesc.RasterizerState.FrontCounterClockwise =
        DX12::ToDx12FrontCounterClockwise(desc.Rasterization.frontFace) ? TRUE : FALSE;
    if (desc.Rasterization.depthBiasEnable)
    {
        psoDesc.RasterizerState.DepthBias = static_cast<INT>(desc.Rasterization.depthBiasConstantFactor);
        psoDesc.RasterizerState.DepthBiasClamp = desc.Rasterization.depthBiasClamp;
        psoDesc.RasterizerState.SlopeScaledDepthBias = desc.Rasterization.depthBiasSlopeFactor;
    }
    psoDesc.RasterizerState.DepthClipEnable = desc.Rasterization.depthClampEnable ? FALSE : TRUE;
    psoDesc.RasterizerState.MultisampleEnable = formatKey.RasterizationSamples > 1u ? TRUE : FALSE;
    psoDesc.RasterizerState.AntialiasedLineEnable = FALSE;
    psoDesc.RasterizerState.ForcedSampleCount = 0u;
    psoDesc.RasterizerState.ConservativeRaster = D3D12_CONSERVATIVE_RASTERIZATION_MODE_OFF;

    // Depth-stencil state.
    psoDesc.DepthStencilState.DepthEnable = desc.DepthStencil.depthTestEnable ? TRUE : FALSE;
    psoDesc.DepthStencilState.DepthWriteMask =
        desc.DepthStencil.depthWriteEnable ? D3D12_DEPTH_WRITE_MASK_ALL : D3D12_DEPTH_WRITE_MASK_ZERO;
    psoDesc.DepthStencilState.DepthFunc =
        static_cast<D3D12_COMPARISON_FUNC>(DX12::ToDx12ComparisonFunc(desc.DepthStencil.depthCompareOp));
    psoDesc.DepthStencilState.StencilEnable = desc.DepthStencil.stencilTestEnable ? TRUE : FALSE;
    psoDesc.DepthStencilState.StencilReadMask = D3D12_DEFAULT_STENCIL_READ_MASK;
    psoDesc.DepthStencilState.StencilWriteMask = D3D12_DEFAULT_STENCIL_WRITE_MASK;
    const D3D12_DEPTH_STENCILOP_DESC defaultStencilOp{
        D3D12_STENCIL_OP_KEEP, D3D12_STENCIL_OP_KEEP, D3D12_STENCIL_OP_KEEP, D3D12_COMPARISON_FUNC_ALWAYS};
    psoDesc.DepthStencilState.FrontFace = defaultStencilOp;
    psoDesc.DepthStencilState.BackFace = defaultStencilOp;

    // Blend state.
    psoDesc.BlendState.AlphaToCoverageEnable = desc.ColorBlend.alphaToCoverageEnable ? TRUE : FALSE;
    psoDesc.BlendState.IndependentBlendEnable = desc.ColorBlend.attachments.size() > 1u ? TRUE : FALSE;
    for (UINT i = 0; i < D3D12_SIMULTANEOUS_RENDER_TARGET_COUNT; ++i)
    {
        D3D12_RENDER_TARGET_BLEND_DESC& dst = psoDesc.BlendState.RenderTarget[i];
        if (i < desc.ColorBlend.attachments.size())
        {
            const ColorBlendAttachmentState& src = desc.ColorBlend.attachments[i];
            dst.BlendEnable = src.blendEnable ? TRUE : FALSE;
            dst.LogicOpEnable = desc.ColorBlend.logicOpEnable ? TRUE : FALSE;
            dst.SrcBlend = static_cast<D3D12_BLEND>(DX12::ToDx12BlendFactor(src.srcColorBlendFactor));
            dst.DestBlend = static_cast<D3D12_BLEND>(DX12::ToDx12BlendFactor(src.dstColorBlendFactor));
            dst.BlendOp = static_cast<D3D12_BLEND_OP>(DX12::ToDx12BlendOp(src.colorBlendOp));
            dst.SrcBlendAlpha = static_cast<D3D12_BLEND>(DX12::ToDx12BlendFactor(src.srcAlphaBlendFactor));
            dst.DestBlendAlpha = static_cast<D3D12_BLEND>(DX12::ToDx12BlendFactor(src.dstAlphaBlendFactor));
            dst.BlendOpAlpha = static_cast<D3D12_BLEND_OP>(DX12::ToDx12BlendOp(src.alphaBlendOp));
            dst.LogicOp = D3D12_LOGIC_OP_NOOP;
            dst.RenderTargetWriteMask = DX12::ToDx12ColorWriteMask(src.colorWriteMask);
        }
        else
        {
            dst.RenderTargetWriteMask = D3D12_COLOR_WRITE_ENABLE_ALL;
        }
    }

    psoDesc.SampleMask = UINT_MAX;
    psoDesc.PrimitiveTopologyType =
        static_cast<D3D12_PRIMITIVE_TOPOLOGY_TYPE>(DX12::ToDx12PrimitiveTopologyType(desc.Topology));

    psoDesc.NumRenderTargets = std::min<UINT>(formatKey.ColorCount, D3D12_SIMULTANEOUS_RENDER_TARGET_COUNT);
    for (UINT i = 0; i < psoDesc.NumRenderTargets; ++i)
    {
        psoDesc.RTVFormats[i] = static_cast<DXGI_FORMAT>(DX12::ToDxgiFormat(formatKey.ColorFormats[i]));
    }
    if (formatKey.DepthFormat != TextureFormat::Unknown)
    {
        psoDesc.DSVFormat = static_cast<DXGI_FORMAT>(DX12::ToDxgiDepthDsvFormat(formatKey.DepthFormat));
    }
    psoDesc.SampleDesc.Count = std::max<UINT>(1u, formatKey.RasterizationSamples);
    psoDesc.SampleDesc.Quality = 0u;

    const HRESULT hr = device->CreateGraphicsPipelineState(&psoDesc, IID_PPV_ARGS(&outPipeline.PipelineState));
    if (FAILED(hr))
    {
        outError = "CreateGraphicsPipelineState failed (hr=0x" + std::to_string(static_cast<uint32_t>(hr)) + ")";
        Logger::Log::Error("DX12Pipeline: CreateGraphicsPipelineState '{}' failed (hr=0x{:08x})",
                           desc.DebugName, static_cast<uint32_t>(hr));
        return false;
    }

    SetObjectDebugName(outPipeline.PipelineState.Get(), desc.DebugName.c_str());
    return true;
}

bool BuildComputePipeline(ID3D12Device* device,
                          DX12RootSignatureCache& rootSigCache,
                          const ComputePipelineDesc& desc,
                          std::span<const DescriptorSetLayoutDesc> setLayouts,
                          DX12PipelineObject& outPipeline,
                          std::string& outError)
{
    if (device == nullptr)
    {
        outError = "DX12 device is null";
        return false;
    }
    if (!desc.ComputeShader || desc.ComputeShader->empty())
    {
        outError = "DX12 compute pipeline missing compute shader DXIL bytecode";
        return false;
    }

    const DX12::DxilContainerMetadata csMeta = DX12::ValidateDxilContainer(*desc.ComputeShader);
    if (!csMeta.Valid)
    {
        outError = "DX12 compute shader rejected: " + csMeta.ErrorMessage;
        return false;
    }

    outPipeline = {};
    outPipeline.Type = PipelineType::Compute;
    outPipeline.DebugName = desc.DebugName;
    PopulatePushRanges(desc.PushConstants, desc.NamedPushConstantRanges, outPipeline);

    outPipeline.RootPlan = DX12::BuildRootSignaturePlan(
        setLayouts, outPipeline.PushConstantSize, outPipeline.PushConstantStagesMask, false);
    if (!outPipeline.RootPlan.Valid)
    {
        outError = outPipeline.RootPlan.ErrorMessage;
        return false;
    }

    outPipeline.RootSignature = rootSigCache.GetOrCreate(device, outPipeline.RootPlan, desc.DebugName.c_str());
    if (!outPipeline.RootSignature)
    {
        outError = "DX12 compute root signature creation failed";
        return false;
    }

    D3D12_COMPUTE_PIPELINE_STATE_DESC psoDesc{};
    psoDesc.pRootSignature = outPipeline.RootSignature.Get();
    psoDesc.CS = {desc.ComputeShader->data(), desc.ComputeShader->size()};

    const HRESULT hr = device->CreateComputePipelineState(&psoDesc, IID_PPV_ARGS(&outPipeline.PipelineState));
    if (FAILED(hr))
    {
        outError = "CreateComputePipelineState failed (hr=0x" + std::to_string(static_cast<uint32_t>(hr)) + ")";
        Logger::Log::Error("DX12Pipeline: CreateComputePipelineState '{}' failed (hr=0x{:08x})",
                           desc.DebugName, static_cast<uint32_t>(hr));
        return false;
    }

    SetObjectDebugName(outPipeline.PipelineState.Get(), desc.DebugName.c_str());
    return true;
}

} // namespace DX12PipelineBuilder

} // namespace GameEngine::Rendering

#endif // defined(_WIN32) && defined(GE_RENDERING_DX12)
