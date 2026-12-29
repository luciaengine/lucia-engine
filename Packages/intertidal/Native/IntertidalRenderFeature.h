#pragma once

#include "IntertidalSession.h"
#include "IntertidalSettings.h"

#include "Engine/Rendering/DrawBindings.h"
#include "Engine/Rendering/IRenderFeature.h"
#include "Mathematics/Quaternion.h"
#include "Mathematics/Vector3.h"
#include "Rendering/Core/Device.h"
#include "Rendering/Core/Handle.h"
#include "Rendering/Core/Pipeline/PipelineIdentifiers.h"
#include "Rendering/Materials/Shader/ShaderMeta.h"
#include "Types/ScopedSubscription.h"

#include <array>
#include <atomic>
#include <cstdint>
#include <memory>
#include <mutex>
#include <unordered_map>
#include <vector>

namespace GameEngine::Engine::Renderer
{
class RenderServices;
struct ForwardEmitContext;
}

namespace GameEngine::Intertidal
{

struct IntertidalOceanInteractor
{
    Mathematics::Vector3 PositionW{};
    float Radius = 1.0f;
    Mathematics::Vector3 VelocityW{};
};

struct IntertidalSceneEntity
{
    std::uint64_t EntityKey = 0u;
    std::uint64_t WorldId = 0u;
    IntertidalMode Mode = IntertidalMode::SceneIntersection;
    Mathematics::Vector3 EntityOriginWorld{};
    Mathematics::Vector3 Position{};
    Mathematics::Quaternion Rotation{};
    Mathematics::Vector3 Scale{1.0f, 1.0f, 1.0f};
    IntertidalViewMode ViewMode = IntertidalViewMode::Beauty;
    float ResolutionScale = 0.0f;
    float BoundaryFeather = 0.18f;
    float SeabedDepth = 0.20f;
    float OceanHorizonMeters = 2500.0f;
    float OpenSeaWaveHeight = 1.0f;
    float UnderwaterFogDensity = 0.08f;
    bool FollowCamera = true;
    bool EnableUnderwater = true;
    float SimTime = 0.0f;
    float PocketOffsetX = 0.0f;
    float PocketOffsetY = 0.0f;
    bool HasSceneOcean = false;
    IntertidalSettings Settings{};
    std::vector<IntertidalOceanInteractor> OceanInteractors;
    std::shared_ptr<IntertidalSession> Session;
    std::shared_ptr<std::mutex> SessionMutex;
    std::shared_ptr<std::atomic<bool>> RenderedFlag;
};

// Renders Intertidal Water entities directly inside Lucia's main WorldRenderNode forward pass:
//   - Native GPU infinite ocean radial-ring surface (WholeOcean mode)
//   - Up to 4 simultaneous 3D FLIP/APIC/SPH Intertidal pockets (SceneIntersection / WholeOcean / BasaltCove)
//   - Native fullscreen underwater absorption, caustics, Snell's window, and waterline split
class IntertidalRenderFeature final : public Engine::Renderer::IRenderFeature
{
public:
    explicit IntertidalRenderFeature(Engine::Renderer::RenderServices& services);
    ~IntertidalRenderFeature() override;

    bool WritesDynamicDepth() const override { return m_HasActiveEntities.load(std::memory_order_relaxed); }
    void OnViewReleased(Rendering::ViewId viewId) override;
    void OnDeviceRebuilt(Rendering::IDevice* device) override;

    void SetActiveEntities(std::uint64_t worldId, std::vector<IntertidalSceneEntity> entities);
    void ClearEntities(std::uint64_t worldId);
    void ClearAllEntities();

private:
    struct ImportedRingSlot
    {
        Rendering::TextureHandle HdrTex{};
        Rendering::TextureHandle DepthTex{};
        void* HdrPtr = nullptr;
        void* DepthPtr = nullptr;
    };

    struct EntityViewTextures
    {
        Rendering::TextureHandle HdrTex{};
        Rendering::TextureHandle DepthTex{};
        std::uint32_t Width = 0u;
        std::uint32_t Height = 0u;
        bool Initialized = false;

        std::array<ImportedRingSlot, 4> ImportedSlots{};
        std::uint32_t ImportedW = 0u;
        std::uint32_t ImportedH = 0u;
    };

    struct DrawBindingStorage
    {
        std::array<Engine::Renderer::DrawBindings::BufferEntry, 1> Buffers{};
        std::array<Engine::Renderer::DrawBindings::TextureEntry, 2> Textures{};
    };

    struct SingleUboStorage
    {
        std::array<Engine::Renderer::DrawBindings::BufferEntry, 1> Buffers{};
    };

    struct ViewDrawCache
    {
        std::vector<DrawBindingStorage> Bindings;
        SingleUboStorage OceanBinding{};
        SingleUboStorage UnderwaterBinding{};
    };

    bool Initialize(Rendering::IDevice* device);
    void ReleaseGpuState();
    bool EnsureEntityViewTextures(std::uint64_t entityKey,
                                  Rendering::ViewId viewId,
                                  std::uint32_t width,
                                  std::uint32_t height,
                                  EntityViewTextures& outSlot);
    void DestroyEntityViewTextures(EntityViewTextures& slot);
    void EmitDraws(Engine::Renderer::ForwardEmitContext& context);

    static std::uint64_t MakeTextureKey(std::uint64_t entityKey, Rendering::ViewId viewId) noexcept
    {
        return (entityKey * 0x9E3779B97F4A7C15ULL) ^ (static_cast<std::uint64_t>(viewId) + 0xBF58476D1CE4E5B9ULL);
    }

    ScopedSubscription m_ForwardSubscription;
    Rendering::IDevice* m_Device = nullptr;
    Rendering::GraphicsPipelineId m_PipelineId{};
    Rendering::GraphicsPipelineId m_PostOceanPipelineId{};
    Rendering::ShaderMeta m_ShaderMeta{};
    Rendering::GraphicsPipelineId m_OceanPipelineId{};
    Rendering::ShaderMeta m_OceanShaderMeta{};
    Rendering::GraphicsPipelineId m_UnderwaterPipelineId{};
    Rendering::ShaderMeta m_UnderwaterShaderMeta{};
    Rendering::BufferHandle m_TriangleIndices{};
    Rendering::BufferHandle m_OceanIndices{};
    std::uint32_t m_OceanIndexCount = 0u;
    Rendering::SamplerHandle m_LinearSampler{};
    Rendering::SamplerHandle m_PointSampler{};
    bool m_Initialized = false;
    bool m_InitFailed = false;
    bool m_ZeroCopyUnsupported = false;

    std::mutex m_EntitiesMutex;
    std::unordered_map<std::uint64_t, std::vector<IntertidalSceneEntity>> m_EntitiesByWorld;
    std::atomic<bool> m_HasActiveEntities{false};

    std::mutex m_TexturesMutex;
    std::unordered_map<std::uint64_t, EntityViewTextures> m_EntityViewTextures;
    std::unordered_map<Rendering::ViewId, ViewDrawCache> m_ViewCaches;
};

} // namespace GameEngine::Intertidal
