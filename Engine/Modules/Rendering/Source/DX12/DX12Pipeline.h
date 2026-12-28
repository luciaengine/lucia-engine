#pragma once

#if defined(_WIN32) && defined(GE_RENDERING_DX12)

#include "DX12Mappings.h"
#include "Rendering/Core/Pipeline/PipelineTypes.h"
#include "Types/Types.h"

#include <d3d12.h>
#include <wrl/client.h>

#include <cstdint>
#include <mutex>
#include <span>
#include <string>
#include <vector>

namespace GameEngine::Rendering
{

struct DX12PushRange
{
    std::string Name;
    uint32_t Offset = 0;
    uint32_t Size = 0;
    uint32_t StagesMask = 0;
};

struct DX12PipelineObject
{
    Microsoft::WRL::ComPtr<ID3D12PipelineState> PipelineState;
    Microsoft::WRL::ComPtr<ID3D12RootSignature> RootSignature;
    DX12::RootSignaturePlan RootPlan{};
    PipelineType Type = PipelineType::Graphics;
    PipelineFormatKey FormatKey{};
    D3D_PRIMITIVE_TOPOLOGY Topology = D3D_PRIMITIVE_TOPOLOGY_TRIANGLELIST;
    std::vector<uint32_t> VertexBindingStrides;
    uint32_t PushConstantSize = 0;
    uint32_t PushConstantStagesMask = 0;
    std::vector<DX12PushRange> PushRanges;
    std::string DebugName;
};

class DX12RootSignatureCache
{
  public:
    Microsoft::WRL::ComPtr<ID3D12RootSignature> GetOrCreate(ID3D12Device* device,
                                                            const DX12::RootSignaturePlan& plan,
                                                            const char* debugName);
    void Clear();

  private:
    static uint64_t HashPlan(const DX12::RootSignaturePlan& plan) noexcept;

    std::mutex m_Mutex;
    FastHashMap<uint64_t, Microsoft::WRL::ComPtr<ID3D12RootSignature>> m_Cache;
};

namespace DX12PipelineBuilder
{

bool CreateRootSignature(ID3D12Device* device,
                         const DX12::RootSignaturePlan& plan,
                         const char* debugName,
                         Microsoft::WRL::ComPtr<ID3D12RootSignature>& outRootSignature);

bool BuildGraphicsPipeline(ID3D12Device* device,
                           DX12RootSignatureCache& rootSigCache,
                           const GraphicsPipelineDesc& desc,
                           std::span<const DescriptorSetLayoutDesc> setLayouts,
                           const PipelineFormatKey& formatKey,
                           DX12PipelineObject& outPipeline,
                           std::string& outError,
                           bool enableDirectHeapIndexing = false);

bool BuildMeshGraphicsPipeline(ID3D12Device* device,
                               DX12RootSignatureCache& rootSigCache,
                               const GraphicsPipelineDesc& desc,
                               std::span<const DescriptorSetLayoutDesc> setLayouts,
                               const PipelineFormatKey& formatKey,
                               DX12PipelineObject& outPipeline,
                               std::string& outError,
                               bool enableDirectHeapIndexing = false);

bool BuildComputePipeline(ID3D12Device* device,
                          DX12RootSignatureCache& rootSigCache,
                          const ComputePipelineDesc& desc,
                          std::span<const DescriptorSetLayoutDesc> setLayouts,
                          DX12PipelineObject& outPipeline,
                          std::string& outError,
                          bool enableDirectHeapIndexing = false);

} // namespace DX12PipelineBuilder

} // namespace GameEngine::Rendering

#endif // defined(_WIN32) && defined(GE_RENDERING_DX12)
