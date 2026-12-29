#pragma once

#include "ECS/Systems.h"
#include "LlmNpc.h"

#include <cstddef>
#include <cstdint>
#include <functional>
#include <string>
#include <string_view>

namespace GameEngine::Components
{
struct LlmNpc;
}

namespace GameEngine::LlmNpcs
{

// Optional OpenAI-compatible HTTP chat-completions backend using Platform/HttpClient.h.
// Falls back deterministically to LocalRuleLlmBackend whenever the endpoint URL is empty,
// HTTP transport is unavailable, the request fails, or the response cannot be parsed.
class OpenAiCompatibleLlmBackend final : public ILlmBackend
{
public:
    OpenAiCompatibleLlmBackend(std::string endpointUrl = {},
                               std::string apiKey = {},
                               std::string model = "gpt-4o-mini",
                               std::uint32_t timeoutMs = 5000u);

    const char* GetBackendName() const override { return "OpenAiCompatibleBackend"; }
    LlmResponse Complete(const LlmRequest& request) override;

    const std::string& GetEndpointUrl() const { return m_EndpointUrl; }

private:
    std::string m_EndpointUrl;
    std::string m_ApiKey;
    std::string m_Model;
    std::uint32_t m_TimeoutMs = 5000u;
    LocalRuleLlmBackend m_Fallback;
};

// Play-Mode simulation system maintaining per-entity NPC runtime state
// (NpcAgent, MemoryStream, NpcPlanner, NpcConversationSession) keyed by (worldId, entityBits).
// Advances simulation clock, schedule blocks, memory recency decay, replan queue,
// and reflection threshold synthesis each Simulation tick.
class LlmNpcSystem : public ECS::ISystem
{
public:
    using PromptCallback = std::function<LlmResponse(const LlmRequest&)>;

    static constexpr ECS::SystemCadence Cadence = ECS::SystemCadence::Simulation;
    static constexpr ECS::SystemRunsIn RunsIn = ECS::SystemRunsIn::PlayOnly;

    LlmNpcSystem() = default;

    void Update(ECS::World& world, float32 deltaTime) override;
    const char* GetName() const override { return "LlmNpcSystem"; }
    bool RequiresExclusiveUpdate() const override { return true; }
    bool HasScheduledWork(ECS::World& world) override;

    // Configures optional OpenAI-compatible HTTP endpoint (empty string = offline fallback only).
    static void SetEndpointUrl(std::string endpointUrl,
                               std::string apiKey = {},
                               std::string model = "gpt-4o-mini");
    static std::string GetEndpointUrl();

    // Optional callback hook checked before HTTP and offline fallback.
    static void SetPromptCallback(PromptCallback callback);

    // Controls how many simulated hours elapse per real second in Update().
    static void SetTimeScaleHoursPerSecond(double hoursPerSecond);

    // Ensures an entity's NPC runtime state is initialized from its ECS component.
    static void EnsureInitialized(const ECS::World& world,
                                  ECS::EntityHandle entity,
                                  const Components::LlmNpc& comp);

    // Runtime API keyed by (worldId, entityBits).
    static std::uint64_t AddObservation(std::uint64_t worldId,
                                        std::uint64_t entityBits,
                                        std::string description,
                                        float importance,
                                        std::string tag = {});
    static DialogueTurn SendPrompt(std::uint64_t worldId,
                                   std::uint64_t entityBits,
                                   const std::string& partnerName,
                                   const std::string& message);
    static double GetCurrentHour(std::uint64_t worldId, std::uint64_t entityBits);
    static std::string GetActiveActivity(std::uint64_t worldId, std::uint64_t entityBits);
    static std::size_t GetMemoryCount(std::uint64_t worldId, std::uint64_t entityBits);
    static std::size_t GetReflectionCount(std::uint64_t worldId, std::uint64_t entityBits);
    static void ReleaseEntity(std::uint64_t worldId, std::uint64_t entityBits);
    static void ReleaseAll();

    // Convenience ECS handle overloads.
    static std::uint64_t AddObservation(const ECS::World& world,
                                        ECS::EntityHandle entity,
                                        std::string description,
                                        float importance,
                                        std::string tag = {});
    static DialogueTurn SendPrompt(const ECS::World& world,
                                   ECS::EntityHandle entity,
                                   const std::string& partnerName,
                                   const std::string& message);
    static double GetCurrentHour(const ECS::World& world, ECS::EntityHandle entity);
    static std::string GetActiveActivity(const ECS::World& world, ECS::EntityHandle entity);
    static std::size_t GetMemoryCount(const ECS::World& world, ECS::EntityHandle entity);
    static std::size_t GetReflectionCount(const ECS::World& world, ECS::EntityHandle entity);
    static void ReleaseEntity(const ECS::World& world, ECS::EntityHandle entity);
};

} // namespace GameEngine::LlmNpcs
