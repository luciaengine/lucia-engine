#pragma once

#if defined(_WIN32) && defined(GE_RENDERING_DX12)

#include "DX12Mappings.h"
#include "Rendering/RayTracing/RayTracingPipeline.h"

#include <d3d12.h>
#include <wrl/client.h>

#include <cstdint>
#include <span>
#include <vector>

namespace GameEngine::Rendering
{

class DX12Device;

// DirectX 12 DXR 1.1 state-object ray-tracing pipeline implementing IRayTracingPipeline.
// Translates SPIR-V stages into HLSL SM 6.6 libraries (or accepts pre-cooked DXIL),
// builds ID3D12StateObject via ID3D12Device5, extracts 32-byte shader identifiers,
// and computes aligned SBT layouts matching ComputeShaderBindingTableLayout.
class DX12RayTracingPipeline final : public IRayTracingPipeline
{
  public:
    DX12RayTracingPipeline(DX12Device& device, const RayTracingPipelineDesc& desc);
    ~DX12RayTracingPipeline() override;

    DX12RayTracingPipeline(const DX12RayTracingPipeline&) = delete;
    DX12RayTracingPipeline& operator=(const DX12RayTracingPipeline&) = delete;

    bool IsValid() const override { return m_Valid; }
    uint32_t GetShaderGroupCount() const override { return m_GroupCount; }
    uint32_t GetShaderGroupHandleSize() const override { return m_HandleSize; }
    bool GetShaderGroupHandles(uint32_t firstGroup,
                               uint32_t groupCount,
                               std::span<uint8_t> outHandles) const override;
    const ShaderBindingTableLayout& GetDefaultSbtLayout() const override { return m_DefaultSbtLayout; }

    ID3D12StateObject* GetStateObject() const noexcept { return m_StateObject.Get(); }
    ID3D12RootSignature* GetGlobalRootSignature() const noexcept { return m_GlobalRootSignature.Get(); }
    const DX12::RootSignaturePlan& GetRootPlan() const noexcept { return m_RootPlan; }

    static bool BuildNativeDispatchRaysDesc(DX12Device& device,
                                            const DispatchRaysDesc& desc,
                                            D3D12_DISPATCH_RAYS_DESC& outNative);

  private:
    Microsoft::WRL::ComPtr<ID3D12StateObject> m_StateObject;
    Microsoft::WRL::ComPtr<ID3D12RootSignature> m_GlobalRootSignature;
    DX12::RootSignaturePlan m_RootPlan{};
    std::vector<uint8_t> m_ShaderGroupHandles;
    ShaderBindingTableLayout m_DefaultSbtLayout{};
    uint32_t m_GroupCount = 0u;
    uint32_t m_HandleSize = D3D12_SHADER_IDENTIFIER_SIZE_IN_BYTES;
    bool m_Valid = false;
};

} // namespace GameEngine::Rendering

#endif // defined(_WIN32) && defined(GE_RENDERING_DX12)
