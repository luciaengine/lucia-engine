#pragma once

#include "Mathematics/Vector3.h"
#include "Types/FlatMap.h"

#include <cstddef>
#include <cstdint>
#include <string>
#include <string_view>
#include <vector>

namespace GameEngine::LlmNpcs
{

enum class MemoryKind : std::uint8_t
{
    Observation = 0,
    Reflection = 1,
    Plan = 2,
};

const char* MemoryKindLabel(MemoryKind kind);

struct MemoryEntry
{
    std::uint64_t Id = 0;
    MemoryKind Kind = MemoryKind::Observation;
    std::string Description;
    double CreatedAtHours = 0.0;
    double LastAccessedAtHours = 0.0;
    float Importance = 5.0f;
    std::vector<float> Embedding;
    std::vector<std::uint64_t> ParentIds;
    std::string Tag;
};

struct RetrievalWeights
{
    float Recency = 1.0f;
    float Importance = 1.0f;
    float Relevance = 1.0f;
    float RecencyDecayRate = 0.05f;

    void Sanitize();
    bool operator==(const RetrievalWeights& other) const = default;
};

struct ScoredMemory
{
    MemoryEntry Entry;
    float RecencyScore = 0.0f;
    float ImportanceScore = 0.0f;
    float RelevanceScore = 0.0f;
    float TotalScore = 0.0f;
};

std::vector<std::string> TokenizeNormalized(std::string_view text);
float ComputeTokenCosineSimilarity(std::string_view query, std::string_view document);
float ComputeVectorCosineSimilarity(const std::vector<float>& a, const std::vector<float>& b);
std::size_t EstimateTokenCount(std::string_view text);

class MemoryStream
{
public:
    std::uint64_t AddMemory(MemoryKind kind,
                            std::string description,
                            double timestampHours,
                            float importance,
                            std::vector<float> embedding = {},
                            std::vector<std::uint64_t> parentIds = {},
                            std::string tag = {});

    std::vector<ScoredMemory> ScoreAll(std::string_view query,
                                       double nowHours,
                                       const RetrievalWeights& weights = {},
                                       const std::vector<float>& queryEmbedding = {}) const;

    std::vector<ScoredMemory> RetrieveTopK(std::string_view query,
                                           double nowHours,
                                           std::size_t topK,
                                           const RetrievalWeights& weights = {},
                                           const std::vector<float>& queryEmbedding = {},
                                           bool touchAccessTime = true);

    const std::vector<MemoryEntry>& GetEntries() const { return m_Entries; }
    const MemoryEntry* FindById(std::uint64_t id) const;
    std::size_t Size() const { return m_Entries.size(); }
    float GetCumulativeImportanceSinceReflection() const { return m_CumulativeImportanceSinceReflection; }
    double GetLastReflectionHours() const { return m_LastReflectionHours; }
    void ResetReflectionAccumulator(double nowHours);
    void Clear();

private:
    std::vector<MemoryEntry> m_Entries;
    std::uint64_t m_NextId = 1;
    float m_CumulativeImportanceSinceReflection = 0.0f;
    double m_LastReflectionHours = 0.0;
};

struct LlmRequest
{
    std::string SystemPrompt;
    std::string UserPrompt;
    std::size_t MaxOutputTokens = 160;
    std::string AgentName;
    std::string Intent;
};

struct LlmResponse
{
    std::string Text;
    bool Succeeded = true;
};

class ILlmBackend
{
public:
    virtual ~ILlmBackend() = default;
    virtual const char* GetBackendName() const = 0;
    virtual LlmResponse Complete(const LlmRequest& request) = 0;
};

// Deterministic zero-network backend suitable for tests, headless tools, and live editor previews.
class LocalRuleLlmBackend final : public ILlmBackend
{
public:
    const char* GetBackendName() const override { return "LocalRuleBackend"; }
    LlmResponse Complete(const LlmRequest& request) override;
};

struct ReflectionConfig
{
    float ImportanceThreshold = 20.0f;
    std::size_t RecentWindowCount = 8;
    float ReflectionImportance = 8.0f;
    std::size_t MaxSynthesizedInsights = 2;

    void Sanitize();
};

class ReflectionEngine
{
public:
    bool ShouldReflect(const MemoryStream& stream, const ReflectionConfig& config = {}) const;

    std::vector<MemoryEntry> ReflectIfNeeded(MemoryStream& stream,
                                             double nowHours,
                                             ILlmBackend& backend,
                                             const std::string& agentName,
                                             const ReflectionConfig& config = {});

    std::vector<MemoryEntry> ForceReflect(MemoryStream& stream,
                                          double nowHours,
                                          ILlmBackend& backend,
                                          const std::string& agentName,
                                          const ReflectionConfig& config = {});
};

struct PlanBlock
{
    double StartHour = 0.0;
    double DurationHours = 1.0;
    std::string Activity;
    std::string Location;
    int Priority = 1;
    bool Interrupted = false;
    bool Completed = false;
};

struct ReplanRequest
{
    std::string TriggerReason;
    double AtHour = 0.0;
    int Priority = 5;
    std::string ReplacementActivity;
    std::string Location;
    double DurationHours = 1.0;
};

class NpcPlanner
{
public:
    void SetDailySchedule(std::vector<PlanBlock> blocks);
    void GenerateDefaultDailyPlan(const std::string& personaName,
                                  const std::string& role,
                                  double dayStartHour,
                                  ILlmBackend& backend);

    void EnqueueReplan(std::string triggerReason,
                       double atHour,
                       int priority,
                       std::string replacementActivity,
                       std::string location,
                       double durationHours = 1.0);

    std::size_t ProcessReplanQueue(double nowHours,
                                   MemoryStream* optionalMemory = nullptr,
                                   ILlmBackend* optionalBackend = nullptr,
                                   const std::string& agentName = {});

    void AdvanceClock(double nowHours);
    const PlanBlock* GetActiveBlock(double nowHours) const;
    const std::vector<PlanBlock>& GetSchedule() const { return m_Schedule; }
    std::size_t GetPendingReplanCount() const { return m_ReplanQueue.size(); }
    void Clear();

private:
    std::vector<PlanBlock> m_Schedule;
    std::vector<ReplanRequest> m_ReplanQueue;
};

struct DialogueTurn
{
    std::string Speaker;
    std::string Text;
    std::string Emotion;
    std::string Action;
    double TimestampHours = 0.0;
};

struct ParsedAgentReply
{
    std::string DialogueText;
    std::string Emotion;
    std::string Action;
};

struct ConversationConfig
{
    std::size_t MaxPromptTokens = 320;
    std::size_t RetrievalTopK = 4;
    std::size_t MaxRecentTurns = 6;
    float ObservationImportance = 5.0f;
    RetrievalWeights Weights;
};

ParsedAgentReply ParseAgentReply(std::string_view rawResponse);

struct NpcPersona
{
    std::string Id;
    std::string Name;
    std::string Role;
    std::string Traits;
    std::string HomeLocation;
    Mathematics::Vector3 Position{0.0f, 0.0f, 0.0f};
};

struct NpcAgent
{
    NpcPersona Persona;
    MemoryStream Memories;
    NpcPlanner Planner;
    std::string CurrentEmotion = "neutral";
};

class NpcConversationSession
{
public:
    std::string BuildPrompt(const NpcAgent& agent,
                            std::string_view partnerName,
                            std::string_view incomingMessage,
                            double nowHours,
                            const ConversationConfig& config = {}) const;

    DialogueTurn SendMessage(NpcAgent& agent,
                             const std::string& partnerName,
                             const std::string& message,
                             double nowHours,
                             ILlmBackend& backend,
                             const ConversationConfig& config = {});

    const std::vector<DialogueTurn>& GetTranscript() const { return m_Transcript; }
    void Clear() { m_Transcript.clear(); }

private:
    std::vector<DialogueTurn> m_Transcript;
};

struct SocialEvent
{
    double TimestampHours = 0.0;
    std::string SourceId;
    std::string TargetId;
    std::string Kind;
    std::string Summary;
};

class NpcSimulation
{
public:
    void AddAgent(NpcAgent agent);
    NpcAgent* FindAgent(const std::string& id);
    const NpcAgent* FindAgent(const std::string& id) const;
    std::vector<std::string> GetAgentIds() const;

    void SeedDefaultTownScenario();
    void BroadcastObservation(const std::string& description,
                              float importance,
                              const Mathematics::Vector3& origin,
                              float radiusMeters,
                              const std::string& tag = {});

    std::size_t Step(double deltaHours,
                     ILlmBackend& backend,
                     const ReflectionConfig& reflectionConfig = {});

    double GetCurrentHour() const { return m_CurrentHour; }
    void SetCurrentHour(double hour) { m_CurrentHour = hour; }
    const std::vector<SocialEvent>& GetEventLog() const { return m_EventLog; }
    void AppendEvent(SocialEvent event);
    std::string FormatClock() const;
    void Clear();

private:
    FlatMap<std::string, NpcAgent> m_Agents;
    ReflectionEngine m_ReflectionEngine;
    std::vector<SocialEvent> m_EventLog;
    double m_CurrentHour = 9.0;
};

} // namespace GameEngine::LlmNpcs
