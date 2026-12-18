#pragma once

#include "Engine/Rendering/RuntimeVirtualTexture/RuntimeVirtualTextureTypes.h"
#include "Mathematics/Matrix4x4.h"

#include <vector>

namespace GameEngine::Rendering
{
struct CameraData;
}

namespace GameEngine::Engine::Renderer
{
class RuntimeVirtualTextureMapping;

/// Per-view page demand for one volume. The mapping stays fixed for the lifetime of the feedback.
class RuntimeVirtualTextureFeedback
{
  public:
    void Update(const RuntimeVirtualTextureMapping& mapping, const Rendering::CameraData& camera,
                uint32 viewportHeight, float cullingRange);
    const std::vector<RuntimeVirtualTexturePageKey>& Pages() const { return m_Pages; }

  private:
    struct Candidate
    {
        RuntimeVirtualTexturePageKey Key;
        float Priority;
        float PixelsPerTexel;
        bool operator<(const Candidate& other) const { return Priority < other.Priority; }
    };

    struct View;
    void Enqueue(const View& view, RuntimeVirtualTexturePageKey key);

    Mathematics::Vector4 m_Eye{};
    Mathematics::Matrix4x4 m_ViewProjection{};
    Mathematics::Matrix4x4 m_Projection{};
    uint32 m_Height = 0u;
    float m_Range = 0.0f;
    std::vector<Candidate> m_Queue;
    std::vector<RuntimeVirtualTexturePageKey> m_Pages;
    std::vector<RuntimeVirtualTexturePageKey> m_Parents;
};
} // namespace GameEngine::Engine::Renderer
