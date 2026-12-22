// Adapted from SardineFish/raindrop-fx (MIT License, Copyright (c) 2021 SardineFish).
#pragma once

#include "Engine/Rendering/IRenderFeature.h"
#include "Engine/Rendering/RaindropFxSimulator.h"
#include "Rendering/Core/Handle.h"
#include "Rendering/Core/RenderGraph/RGFrame.h"
#include "Types/FlatMap.h"

#include <cstdint>
#include <mutex>
#include <string>
#include <vector>

namespace GameEngine::Engine::Renderer
{

class RenderServices;

class RainWindowFieldFeature final : public IRenderFeature
{
public:
    ~RainWindowFieldFeature() override = default;

    bool DeclareFrame(Rendering::RenderGraph::RGFrame& frame, RenderServices& services, uint64_t worldId,
                      float rainIntensity, float dropSize, float rippleSpeed, float nowSeconds,
                      Rendering::RenderGraph::RGTexture& outTex, uint32_t& outBindlessIndex);

    void ClearWorld(uint64_t worldId);

private:
    struct WindowState
    {
        RaindropFxSimulator Sim;
        std::vector<uint8_t> PendingRgba;
        std::string TextureName;
        Rendering::TextureHandle LastPhysicalHandle{};
        uint64_t Revision = 0u;
        uint64_t UploadedRevision = 0u;
        double LastStepTime = -1.0;
    };

    mutable std::mutex m_Mutex;
    FlatMap<uint64_t, WindowState> m_Worlds;
};

} // namespace GameEngine::Engine::Renderer
