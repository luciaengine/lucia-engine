#pragma once

// Persistent GPU state for live snow deformation, trunk hollows, 3D Worley powder billows,
// and 3D powder plume volume. Adapted from dxu/wobble-fx (snow/docs/snow/tracks.mjs and
// snow/docs/powder/{billows,cloud,flow}.mjs, MIT License, Copyright (c) 2026 dxu).
// See THIRD_PARTY_NOTICES.md.

#include "Engine/Rendering/IRenderFeature.h"
#include "Engine/Weather/SnowPowderSim.h"
#include "Engine/Weather/SnowTrackField.h"
#include "Engine/Weather/Snowpack.h"
#include "Mathematics/Vector3.h"
#include "Mathematics/Vector4.h"
#include "Rendering/Core/Handle.h"
#include "Rendering/Core/RenderGraph/RGFrame.h"
#include "Types/FlatMap.h"

#include <array>
#include <cstdint>
#include <mutex>
#include <span>
#include <string>
#include <vector>

namespace GameEngine::Engine::Renderer
{

class RenderServices;

struct SnowPowderRenderResources
{
    Rendering::RenderGraph::RGTexture VolumeTex{};
    Rendering::RenderGraph::RGTexture BillowsTex{};
    Mathematics::Vector3 GridCorner{};
    Mathematics::Vector3 GridSize{};
    float AgeSeconds = 0.0f;
    bool Valid = false;
};

/// @brief Manages lazily-allocated GPU textures and simulation state for active snow worlds.
///        Allocates nothing and performs no uploads when snow is disabled.
class SnowFieldFeature final : public IRenderFeature
{
public:
    static constexpr uint32_t kBillowSize = 32u;

    ~SnowFieldFeature() override = default;

    SnowTrackField& AcquireTrackField(uint64_t worldId);
    const SnowTrackField* FindTrackField(uint64_t worldId) const;
    void ClearWorld(uint64_t worldId);

    void SetTrunkHollows(uint64_t worldId, std::span<const Mathematics::Vector4> trunks);
    std::vector<Mathematics::Vector4> GetTrunkHollows(uint64_t worldId) const;

    void PushPowderEvents(uint64_t worldId, std::span<const SnowPowderEvent> events);

    bool DeclareTrackField(Rendering::RenderGraph::RGFrame& frame, RenderServices& services, uint64_t worldId,
                           Rendering::RenderGraph::RGTexture& outTex, SnowFieldGPU& outUbo);

    SnowPowderRenderResources DeclarePowderResources(Rendering::RenderGraph::RGFrame& frame,
                                                     RenderServices& services, uint64_t worldId,
                                                     const SnowGPU& snow,
                                                     const Mathematics::Vector3& focusWorld,
                                                     const Mathematics::Vector3& windVelocity,
                                                     const Mathematics::Vector3& toSunDirection,
                                                     float groundY, float deltaSeconds);

    bool IsPowderBusy(uint64_t worldId) const;

private:
    struct WorldState
    {
        SnowTrackField TrackField{kSnowTrackResolution, kSnowTrackWorldSizeMeters};
        std::vector<uint8_t> TrackRgba16Buffer;
        std::string TrackTextureName;
        Rendering::TextureHandle LastTrackPhysical{};
        uint64_t UploadedTrackRevision = 0u;
        bool TrackInitialized = false;

        std::array<Mathematics::Vector4, kMaxSnowTrunkHollows> Trunks{};
        uint32_t TrunkCount = 0u;

        SnowPowderSim PowderSim;
        std::vector<SnowPowderEvent> PendingPowderEvents;
        std::array<Mathematics::Vector4, 2> LastKicks{};
        std::array<Mathematics::Vector4, 4> LastReleases{};
        std::string PowderTextureName;
        Rendering::TextureHandle LastPowderPhysical{};
        uint64_t UploadedPowderRevision = 0u;
        uint64_t LastPowderStepFrame = 0u;
    };

    bool EnsureBillowsTexture(Rendering::RenderGraph::RGFrame& frame, RenderServices& services,
                              Rendering::RenderGraph::RGTexture& outTex);

    mutable std::mutex m_Mutex;
    FlatMap<uint64_t, WorldState> m_Worlds;
    std::vector<uint8_t> m_BillowBytes;
    Rendering::TextureHandle m_LastBillowPhysical{};
    bool m_BillowGenerated = false;
};

} // namespace GameEngine::Engine::Renderer
