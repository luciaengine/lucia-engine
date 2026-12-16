#pragma once

#include "Engine/Rendering/IRenderFeature.h"
#include "Mathematics/Matrix4x4.h"
#include "Mathematics/Vector3.h"
#include "Mathematics/Vector4.h"
#include "Rendering/Camera/CameraTypes.h"
#include "Rendering/Core/Device.h"
#include "Rendering/Core/Pipeline/PipelineIdentifiers.h"
#include "Rendering/Core/RenderGraph/RGFrame.h"
#include "Types/FlatMap.h"

#include <cstdint>
#include <memory>
#include <mutex>
#include <span>
#include <vector>

namespace GameEngine::Rendering
{
struct ShaderMeta;
}

namespace GameEngine::Engine::Renderer
{

/// GPU record for an OBB-bounded decal projected against world position / VisBuffer G-buffer.
struct alignas(16) VisBufferDecalGPU
{
    Mathematics::Matrix4x4 WorldToLocal{};
    Mathematics::Vector4 AlbedoOpacity{1.0f, 1.0f, 1.0f, 1.0f};
    Mathematics::Vector4 RoughnessMetallicEdge{0.5f, 0.0f, 0.08f, 0.25f}; // z = edgeFeather, w = minNdotD
    Mathematics::Vector4 DecalForwardAndFlags{0.0f, 1.0f, 0.0f, 0.0f};  // w = blendMode (0=alpha, 1=mul, 2=add)
    Mathematics::Vector4 EmissiveAndOrder{0.0f, 0.0f, 0.0f, 0.0f};
};
static_assert(sizeof(VisBufferDecalGPU) == 128u, "VisBufferDecalGPU must match std430");

struct VisBufferDecalInputs
{
    Rendering::RenderGraph::RGTexture SceneColor{};
    Rendering::RenderGraph::RGTexture Depth{};
    Rendering::RenderGraph::RGTexture WorldPosDepth{};
    Rendering::RenderGraph::RGTexture NormalRoughness{};
    Mathematics::Matrix4x4 InvViewProj{};
    Mathematics::Vector3 CameraPos{};
    float NearPlane = 0.1f;
    uint32_t Width = 0u;
    uint32_t Height = 0u;
    std::span<const VisBufferDecalGPU> Decals{};
};

struct VisBufferDecalOutputs
{
    Rendering::RenderGraph::RGTexture OutputColor{};
};

/// Projects deferred/VisBuffer OBB decals with edge feathering and angle fade in a single compute pass.
class VisBufferDecalFeature final : public IRenderFeature
{
  public:
    VisBufferDecalFeature();
    ~VisBufferDecalFeature() override;

    void OnDeviceRebuilt(Rendering::IDevice* device) override;
    void RequestPipelinesAhead(Rendering::IDevice& device);

    void SetViewDecals(Rendering::ViewId viewId, std::vector<VisBufferDecalGPU> decals);
    void ClearViewDecals(Rendering::ViewId viewId);
    std::vector<VisBufferDecalGPU> GetViewDecals(Rendering::ViewId viewId) const;
    bool HasViewDecals(Rendering::ViewId viewId) const;

    VisBufferDecalOutputs DeclarePasses(
        Rendering::RenderGraph::RGFrame& frame,
        Rendering::IDevice& device,
        const VisBufferDecalInputs& inputs,
        Rendering::RenderGraph::RGTexture explicitOutput = {});

    bool IsReady() const { return m_ShadersReady; }

  private:
    bool EnsureResources(Rendering::IDevice& device);
    void ResetCachedResources();

    Rendering::IDevice* m_Device = nullptr;
    bool m_LoadAttempted = false;
    bool m_ShadersReady = false;
    Rendering::ComputePipelineId m_Pipeline{};
    std::unique_ptr<Rendering::ShaderMeta> m_Meta;
    Rendering::DescriptorSetLayoutDesc m_Set0Layout{};
    Rendering::SamplerHandle m_PointSampler{};

    mutable std::mutex m_Mutex;
    FlatMap<uint64_t, std::vector<VisBufferDecalGPU>> m_ViewDecals;
};

} // namespace GameEngine::Engine::Renderer
