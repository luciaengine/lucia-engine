#pragma once

#include "ECS/ECS.h"
#include "ECS/Systems.h"
#include "StylizedRenderingComponent.h"
#include "Types/Color.h"

#include <cstdint>
#include <mutex>
#include <vector>

namespace GameEngine::StylizedRendering
{

inline constexpr std::uint32_t kToonLutResolution = 64u;

struct StylizedRenderingProfileSnapshot
{
    std::uint64_t WorldId = 0u;
    ECS::EntityHandle Entity{};
    Components::StylizedRendering Parameters{};
    std::uint64_t Revision = 0u;
    // Compact 1D CPU LUT buffers derived from the active component via the StylizedRendering solver.
    std::vector<ColorLinear> ToonLut;
    std::vector<ColorLinear> PaletteLut;
};

// Generates a 1D toon/cel ramp lookup table from the active StylizedRendering component.
std::vector<ColorLinear> BuildToonRampLut(const Components::StylizedRendering& parameters,
                                          std::uint32_t resolution = kToonLutResolution);

// Generates the active built-in retro palette lookup table from the component preset.
std::vector<ColorLinear> BuildPaletteLut(const Components::StylizedRendering& parameters);

// Thread-safe active-profile snapshot service consumed by post-process / shader extraction.
class StylizedRenderingProfileService
{
public:
    static StylizedRenderingProfileService& Get();

    void SetActiveProfile(std::uint64_t worldId,
                          ECS::EntityHandle entity,
                          const Components::StylizedRendering& parameters,
                          std::vector<ColorLinear> toonLut = {},
                          std::vector<ColorLinear> paletteLut = {});
    void SetActiveProfile(const StylizedRenderingProfileSnapshot& snapshot);

    bool TryGetActiveProfile(StylizedRenderingProfileSnapshot& outSnapshot) const;
    bool HasActiveProfile() const;

    void Clear();
    void ClearIfEntity(std::uint64_t worldId, ECS::EntityHandle entity);
    void ClearForWorld(std::uint64_t worldId);

private:
    mutable std::mutex m_Mutex;
    bool m_HasActive = false;
    std::uint64_t m_NextRevision = 1u;
    StylizedRenderingProfileSnapshot m_Active{};
};

// Extraction-phase ECS system that scans StylizedRendering entities and publishes the first
// enabled entity's profile and 1D toon/palette LUT snapshot to StylizedRenderingProfileService.
class StylizedRenderingExtractionSystem : public ECS::ISystem
{
public:
    StylizedRenderingExtractionSystem() = default;
    ~StylizedRenderingExtractionSystem() override = default;

    const char* GetName() const override { return "StylizedRenderingExtraction"; }
    bool RequiresExclusiveUpdate() const override { return true; }
    bool HasScheduledWork(ECS::World& world) override;
    void Update(ECS::World& world, float32 deltaTime) override;
};

} // namespace GameEngine::StylizedRendering
