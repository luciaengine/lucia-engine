#pragma once

#include "Engine/Rendering/HairStrandTypes.h"
#include "Engine/Rendering/IRenderFeature.h"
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

struct HairSimulateInputs
{
    Rendering::RenderGraph::RGBuffer HeadersBuffer{};
    uint64_t HeadersBytes = 0u;
    Rendering::RenderGraph::RGBuffer VerticesBuffer{};
    uint64_t VerticesBytes = 0u;
    Rendering::RenderGraph::RGBuffer CollidersBuffer{};
    uint64_t CollidersBytes = 0u;
    uint32_t StrandCount = 0u;
    uint32_t ColliderCount = 0u;
    HairSimSettings Settings{};
};

struct HairShadeInputs
{
    Rendering::RenderGraph::RGTexture SceneColor{};
    Rendering::RenderGraph::RGTexture SceneDepth{};
    Rendering::RenderGraph::RGBuffer HeadersBuffer{};
    uint64_t HeadersBytes = 0u;
    Rendering::RenderGraph::RGBuffer VerticesBuffer{};
    uint64_t VerticesBytes = 0u;
    Rendering::RenderGraph::RGBuffer MaterialsBuffer{};
    uint64_t MaterialsBytes = 0u;
    uint32_t StrandCount = 0u;
    uint32_t MaterialCount = 1u;
    HairShadeSettings Settings{};
    Mathematics::Vector4 OpacityBounds{}; // Groom center and inverse diameter. Zero disables deep opacity.
};

/// Per-view groom source data staged into persistent render-graph buffers on creation/update.
struct HairGroomBuffers
{
    std::vector<HairStrandHeaderGPU> Headers;
    std::vector<HairStrandVertexGPU> Vertices;
    std::vector<HairMaterialParamsGPU> Materials;
    std::vector<float> BaseMaterialWetness;
    std::vector<uint8_t> MaterialFollowsWeather;
    std::vector<HairCapsuleColliderGPU> Colliders;
    HairSimSettings SimSettings{};
    Mathematics::Vector4 OpacityBounds{};
    uint64_t Revision = 0u;
    mutable uint64_t UploadedRevision = 0u;
    uint64_t MaterialRevision = 0u;
    mutable uint64_t UploadedMaterialRevision = 0u;
};

/// Strand-based groom pipeline: XPBD simulation + Marschner dual-scattering compute rasterization.
class HairRenderFeature final : public IRenderFeature
{
  public:
    HairRenderFeature();
    ~HairRenderFeature() override;

    void OnDeviceRebuilt(Rendering::IDevice* device) override;
    void RequestPipelinesAhead(Rendering::IDevice& device);

    void DeclareSimulatePass(
        Rendering::RenderGraph::RGFrame& frame,
        Rendering::IDevice& device,
        const HairSimulateInputs& inputs);

    Rendering::RenderGraph::RGTexture DeclareShadePass(
        Rendering::RenderGraph::RGFrame& frame,
        Rendering::IDevice& device,
        const HairShadeInputs& inputs,
        Rendering::RenderGraph::RGTexture explicitOutput = {});

    void SetViewGroom(
        Rendering::ViewId viewId,
        std::span<const HairStrandHeaderGPU> headers,
        std::span<const HairStrandVertexGPU> vertices,
        std::span<const HairMaterialParamsGPU> materials,
        std::span<const HairCapsuleColliderGPU> colliders = {},
        const HairSimSettings& simSettings = {},
        std::span<const uint8_t> materialFollowsWeather = {});
    void UpdateViewWeatherWetness(Rendering::ViewId viewId, float weatherWetness);
    void ClearViewGrooms(Rendering::ViewId viewId);
    bool HasViewGrooms(Rendering::ViewId viewId) const;
    const HairGroomBuffers* GetViewGroom(Rendering::ViewId viewId) const;

    bool IsReady() const { return m_ShadersReady; }

  private:
    enum Program : size_t
    {
        Simulate = 0,
        Shade = 1,
        Opacity = 2,
        ProgramCount = 3,
    };

    struct ComputeProgram
    {
        Rendering::ComputePipelineId Pipeline{};
        std::unique_ptr<Rendering::ShaderMeta> Meta;
        Rendering::DescriptorSetLayoutDesc Set0Layout{};
    };

    bool EnsureResources(Rendering::IDevice& device);
    void ResetCachedResources();

    Rendering::IDevice* m_Device = nullptr;
    bool m_LoadAttempted = false;
    bool m_ShadersReady = false;
    std::array<ComputeProgram, ProgramCount> m_Programs{};
    Rendering::SamplerHandle m_PointSampler{};

    mutable std::mutex m_GroomMutex;
    uint64_t m_NextRevision = 1u;
    FlatMap<uint64_t, HairGroomBuffers> m_ViewGrooms;
};

} // namespace GameEngine::Engine::Renderer
