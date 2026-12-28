#pragma once

#include "Mathematics/WorldPosition.h"
#include "Scene/SceneIO.h"
#include "Scene/WorldPartitionGrid.h"

#include <chrono>
#include <memory>
#include <vector>

namespace JobSystem { class WorkStealingThreadPool; }

namespace GameEngine::Scene
{
struct WorldStreamSettings
{
    double LoadRadius = 150.0;
    double KeepRadius = 200.0;
    double LookAheadSeconds = 0.75;
    double MaxPredictionMeters = 256.0;
    size_t MaxCells = 16;
    size_t MaxConcurrentReads = 2;
    double HlodEnterRadius = 0.0;
    double HlodExitRadius = 0.0;
    bool EnableHlodHandoff = false;
};

struct WorldStreamProgress
{
    size_t Resident = 0;
    size_t Reading = 0;
    size_t Staging = 0;
    size_t Operations = 0;
    size_t Wanted = 0;
    size_t Published = 0;
    std::string Error;
    size_t HlodOnly = 0;
    size_t Loading = 0;
    size_t Unloading = 0;
};

/// The owner thread drives one streamer per baked catalog. The world, pool and resolver must outlive it.
/// Destroy before replacing the world. Destruction cancels and removes its owned entities.
class WorldStreamer
{
    struct Impl;
    struct OpenKey {};

public:
    WorldStreamer(OpenKey, std::unique_ptr<Impl> impl);
    static std::unique_ptr<WorldStreamer> Open(ECS::World& world, JobSystem::WorkStealingThreadPool& pool,
        const std::filesystem::path& catalog, const WorldStreamSettings& settings, std::string& error,
        const SceneActivationOptions& options = {});
    ~WorldStreamer();

    /// Position in meters, motion in meters per second. A zero velocity suppresses lookahead after a teleport.
    /// The operation/time budget covers staged ECS work. I/O and decoding run on the job pool.
    WorldStreamProgress Update(Mathematics::WorldPosition eye, Mathematics::Vector3F64 velocity,
        size_t maxOperations, std::chrono::microseconds budget);

    /// Transitions recorded during the most recent Update call (populated when EnableHlodHandoff is true).
    const std::vector<WorldCellTransition>& GetLastTransitions() const;

private:
    std::unique_ptr<Impl> m_Impl;
};
}
