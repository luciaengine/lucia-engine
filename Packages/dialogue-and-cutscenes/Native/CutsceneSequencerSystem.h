#pragma once

#include "CutsceneSequencer.h"
#include "ECS/Systems.h"

#include <cstdint>
#include <string_view>
#include <vector>

namespace GameEngine::DialogueAndCutscenes
{

// Play-Mode simulation system maintaining per-entity CutsceneSequencer instances
// keyed by (worldId, entityBits). Ticks active cues and drives the target entity
// Transform pose deterministically while Components::CutscenePlayer::Playing is true.
class CutsceneSequencerSystem : public ECS::ISystem
{
public:
    static constexpr ECS::SystemCadence Cadence = ECS::SystemCadence::Simulation;
    static constexpr ECS::SystemRunsIn RunsIn = ECS::SystemRunsIn::PlayOnly;

    CutsceneSequencerSystem() = default;

    void Update(ECS::World& world, float32 deltaTime) override;
    const char* GetName() const override { return "CutsceneSequencerSystem"; }
    bool RequiresExclusiveUpdate() const override { return true; }
    bool HasScheduledWork(ECS::World& world) override;

    // Runtime API keyed by (worldId, entityBits).
    static void SetCues(std::uint64_t worldId,
                        std::uint64_t entityBits,
                        std::vector<CueDefinition> cues);
    static void PostMessage(std::uint64_t worldId,
                            std::uint64_t entityBits,
                            std::string_view message);
    static void SkipLine(std::uint64_t worldId, std::uint64_t entityBits);
    static std::size_t GetLiveCueCount(std::uint64_t worldId, std::uint64_t entityBits);
    static std::size_t GetCompletedCueCount(std::uint64_t worldId, std::uint64_t entityBits);
    static void ReleaseEntity(std::uint64_t worldId, std::uint64_t entityBits);
    static void ReleaseAll();

    // Convenience ECS handle overloads.
    static void SetCues(const ECS::World& world,
                        ECS::EntityHandle entity,
                        std::vector<CueDefinition> cues);
    static void PostMessage(const ECS::World& world,
                            ECS::EntityHandle entity,
                            std::string_view message);
    static std::size_t GetLiveCueCount(const ECS::World& world, ECS::EntityHandle entity);
    static std::size_t GetCompletedCueCount(const ECS::World& world, ECS::EntityHandle entity);
    static void ReleaseEntity(const ECS::World& world, ECS::EntityHandle entity);
};

} // namespace GameEngine::DialogueAndCutscenes
