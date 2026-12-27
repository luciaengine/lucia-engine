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

struct IntertidalSceneEntity
{
    std::uint64_t EntityKey = 0u;
    std::uint64_t WorldId = 0u;
    Mathematics::Vector3 Position{};
    Mathematics::Quaternion Rotation{};
    Mathematics::Vector3 Scale{1.0f, 1.0f, 1.0f};
    IntertidalViewMode ViewMode = IntertidalViewMode::Beauty;
    float ResolutionScale = 0.0f;
    std::shared_ptr<IntertidalSession> Session;
    std::shared_ptr<std::mutex> SessionMutex;
};

// Renders Intertidal Water entities directly inside Lucia's main WorldRenderNode
// forward pass using the active 3D view camera, linear HDR color, and Reverse-Z depth.
class IntertidalRenderFeature final : public Engine::Renderer::IRenderFeature
{
public:
    explicit IntertidalRenderFeature(Engine::Renderer::RenderServices& services);
    ~IntertidalRenderFeature() override;

    bool WritesDynamicDepth() const override { return true; }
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

    struct ViewDrawCache
    {
        std::vector<DrawBindingStorage> Bindings;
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
    Rendering::ShaderMeta m_ShaderMeta{};
    Rendering::BufferHandle m_TriangleIndices{};
    Rendering::SamplerHandle m_LinearSampler{};
    Rendering::SamplerHandle m_PointSampler{};
    bool m_Initialized = false;
    bool m_InitFailed = false;
    bool m_ZeroCopyUnsupported = false;

    std::mutex m_EntitiesMutex;
    std::unordered_map<std::uint64_t, std::vector<IntertidalSceneEntity>> m_EntitiesByWorld;

    std::mutex m_TexturesMutex;
    std::unordered_map<std::uint64_t, EntityViewTextures> m_EntityViewTextures;
    std::unordered_map<Rendering::ViewId, ViewDrawCache> m_ViewCaches;
};

} // namespace GameEngine::Intertidal
