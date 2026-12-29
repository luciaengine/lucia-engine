#pragma once

#include "Engine/Rendering/DrawCommandProducer.h"
#include "Engine/Rendering/IRenderFeature.h"
#include "Rendering/Materials/Shader/ShaderVariantKey.h"

#include <algorithm>
#include <functional>
#include <memory>
#include <mutex>
#include <vector>

namespace GameEngine::Engine::Renderer
{
// Surfaces generated in the current graph need a valid frame before depth resolve.
// Their color draws also need the actual attachment keywords chosen by the world
// node. The same view may have a color pass without a camera prepass.
class CameraSurfaceFeature final : public IRenderFeature
{
  public:
    struct Callback
    {
        std::function<void(ForwardEmitContext&, Rendering::RenderGraph::RGTexture, Rendering::MaterialKeyword)> Draw;
        // A camera surface already resolves its material channels against its visible depth.
        // Opt into resolving those channels alongside a multisampled world only for that view.
        std::function<bool(Rendering::ViewId)> HasResolvedMaterial;
    };

    bool HasResolvedMaterial(Rendering::ViewId view) const
    {
        std::lock_guard lock(m_Mutex);
        for (const auto& weak : m_Slots)
            if (const auto slot = weak.lock(); slot && slot->HasResolvedMaterial && slot->HasResolvedMaterial(view))
                return true;
        return false;
    }

    std::shared_ptr<Callback> Subscribe(Callback callback)
    {
        auto slot = std::make_shared<Callback>(std::move(callback));
        std::lock_guard lock(m_Mutex);
        std::erase_if(m_Slots, [](const auto& entry)
                      { return entry.expired(); });
        m_Slots.emplace_back(slot);
        return slot;
    }

    void Emit(ForwardEmitContext& context, Rendering::RenderGraph::RGTexture depth,
              Rendering::MaterialKeyword keywords)
    {
        std::lock_guard lock(m_Mutex);
        for (auto& weak : m_Slots)
            if (const auto slot = weak.lock())
                slot->Draw(context, depth, keywords);
    }

  private:
    mutable std::mutex m_Mutex;
    std::vector<std::weak_ptr<Callback>> m_Slots;
};
} // namespace GameEngine::Engine::Renderer
