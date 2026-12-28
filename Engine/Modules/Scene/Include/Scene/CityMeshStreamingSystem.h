#pragma once

#include "ECS/Systems.h"
#include "Scene/CityMeshStreamer.h"
#include "Types/Types.h"

namespace GameEngine::Scene
{

/// ECS system ticking CityMeshStreamer around the active camera WorldTransform.
class CityMeshStreamingSystem : public ECS::ISystem
{
public:
    static constexpr ECS::SystemCadence Cadence = ECS::SystemCadence::Frame;

    explicit CityMeshStreamingSystem(CityMeshStreamerConfig config = {}, double frameBudgetMs = 2.0);

    const char* GetName() const override { return "CityMeshStreamingSystem"; }
    bool RequiresExclusiveUpdate() const override { return true; }
    void Update(ECS::World& world, float32 deltaTime) override;

    CityMeshStreamer& GetStreamer() { return m_Streamer; }
    const CityMeshStreamer& GetStreamer() const { return m_Streamer; }

    void SetFrameBudgetMs(double budgetMs) { m_FrameBudgetMs = budgetMs >= 0.0 ? budgetMs : 0.0; }
    double GetFrameBudgetMs() const { return m_FrameBudgetMs; }

    void SetRebuildCallback(CityChunkRebuildCallback callback);

    uint64 MarkDirty(CityChunkCoord coord,
                     CityChunkDirtyFlags dirtyFlags,
                     bool urgent = false);

    const CityMeshStreamTelemetry& GetLastTelemetry() const { return m_LastTelemetry; }
    const CityMeshViewState& GetLastViewState() const { return m_LastViewState; }

private:
    CityMeshStreamer m_Streamer;
    double m_FrameBudgetMs = 2.0;
    CityMeshStreamTelemetry m_LastTelemetry{};
    CityMeshViewState m_LastViewState{};
};

} // namespace GameEngine::Scene
