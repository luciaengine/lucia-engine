#pragma once

#include "Engine/Rendering/IWorldRenderer.h"
#include "Mathematics/Matrix4x4.h"
#include "Mathematics/Vector4.h"
#include "Rendering/Core/Device.h"
#include "Rendering/Core/Pipeline/PipelineIdentifiers.h"

#include <cstdint>
#include <vector>

namespace GameEngine::Engine::Renderer
{

struct alignas(16) Layered2DSpriteGPU
{
    Mathematics::Vector4 PosSize{0.0f, 0.0f, 1.0f, 1.0f};      // xy center, zw world size
    Mathematics::Vector4 RotDepthPivot{1.0f, 0.0f, 0.0f, 0.0f}; // x=cos, y=sin, z=zDepth, w=unused
    Mathematics::Vector4 UvRect{0.0f, 0.0f, 1.0f, 1.0f};        // u0, v0, u1, v1
    Mathematics::Vector4 TintColor{1.0f, 1.0f, 1.0f, 1.0f};     // linear RGBA
};
static_assert(sizeof(Layered2DSpriteGPU) == 64u, "Layered2DSpriteGPU must match std430");

struct alignas(16) Layered2DViewGPU
{
    Mathematics::Matrix4x4 ViewProj = Mathematics::Matrix4x4::Identity();
};
static_assert(sizeof(Layered2DViewGPU) == 64u, "Layered2DViewGPU must match std140");

/// Lean native 2D / 2.5D IWorldRenderer executing directly on IDevice and RGFrame.
/// Maintains a retained sprite SSBO updated only when sprite state changes and draws all
/// visible quads in a single instanced alpha-blended pass without RenderServices or GPUScene.
class Layered2DWorldRenderer final : public IWorldRenderer
{
  public:
    Layered2DWorldRenderer();
    ~Layered2DWorldRenderer() override;

    bool Initialize(const RendererInitContext& context) override;
    void Shutdown() override;
    Rendering::IDevice* GetDevice() const override { return m_Device; }

    Rendering::ViewId CreateView(std::string_view debugName) override;
    void DestroyView(Rendering::ViewId viewId) override;

    std::span<const ViewRenderOutput> RenderViews(
        Rendering::RenderGraph::RGFrame& frame,
        std::span<const ViewRenderRequest> requests,
        const FrameRenderContext& context) override;

    uint64_t GetSpriteUploadCount() const { return m_SpriteUploadCount; }
    uint32_t GetLastSpriteCount() const { return m_LastSpriteCount; }

  private:
    bool EnsureResources();
    void ResetResources();
    void SyncSprites(ECS::World& world);

    Rendering::IDevice* m_Device = nullptr;
    Rendering::GraphicsPipelineId m_Pipeline{};
    Rendering::DescriptorSetLayoutDesc m_Set0Layout{};
    Rendering::SamplerHandle m_Sampler{};
    Rendering::TextureHandle m_WhiteTexture{};
    Rendering::BufferHandle m_RetainedSpriteBuffer{};
    uint64_t m_RetainedCapacityBytes = 0u;
    uint64_t m_LastSpriteHash = 0u;
    uint64_t m_SpriteUploadCount = 0u;
    uint32_t m_LastSpriteCount = 0u;
    Rendering::ViewId m_NextViewId = 1;
    bool m_LoadAttempted = false;
    bool m_Ready = false;
    std::vector<Layered2DSpriteGPU> m_CpuSprites;
    std::vector<ViewRenderOutput> m_Outputs;
};

} // namespace GameEngine::Engine::Renderer
