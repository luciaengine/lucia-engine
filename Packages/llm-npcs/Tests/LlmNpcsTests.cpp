#include "LlmNpc.h"

#include <gtest/gtest.h>

#include <cmath>
#include <limits>
#include <string>
#include <vector>

namespace GameEngine::LlmNpcs
{
namespace
{

class RecordingLlmBackend final : public ILlmBackend
{
public:
    const char* GetBackendName() const override { return "RecordingBackend"; }

    LlmResponse Complete(const LlmRequest& request) override
    {
        Requests.push_back(request);
        if (!NextResponse.empty())
            return {NextResponse, true};
        return Fallback.Complete(request);
    }

    std::vector<LlmRequest> Requests;
    std::string NextResponse;
    LocalRuleLlmBackend Fallback;
};

TEST(LlmNpcsTests, RecencyDecayMonotonic)
{
    MemoryStream stream;
    stream.AddMemory(MemoryKind::Observation, "Checked harbor tide markers.", 1.0, 5.0f);
    stream.AddMemory(MemoryKind::Observation, "Checked harbor tide markers.", 6.0, 5.0f);
    stream.AddMemory(MemoryKind::Observation, "Checked harbor tide markers.", 10.0, 5.0f);

    RetrievalWeights weights;
    weights.Recency = 1.0f;
    weights.Importance = 0.0f;
    weights.Relevance = 0.0f;
    weights.RecencyDecayRate = 0.1f;

    const std::vector<ScoredMemory> scored = stream.ScoreAll("", 10.0, weights);
    ASSERT_EQ(scored.size(), 3u);
    EXPECT_NEAR(scored[0].RecencyScore, 1.0f, 1e-4f);
    EXPECT_NEAR(scored[1].RecencyScore, std::exp(-0.4f), 1e-4f);
    EXPECT_NEAR(scored[2].RecencyScore, std::exp(-0.9f), 1e-4f);
    EXPECT_GT(scored[0].TotalScore, scored[1].TotalScore);
    EXPECT_GT(scored[1].TotalScore, scored[2].TotalScore);
}

TEST(LlmNpcsTests, TokenRelevanceAndStopWords)
{
    const std::vector<std::string> tokens = TokenizeNormalized("The clock on the tower is broken!");
    ASSERT_EQ(tokens.size(), 3u);
    EXPECT_EQ(tokens[0], "clock");
    EXPECT_EQ(tokens[1], "tower");
    EXPECT_EQ(tokens[2], "broken");

    const float matchScore = ComputeTokenCosineSimilarity("tower clock repair", "Repaired the brass tower clock");
    const float unrelatedScore = ComputeTokenCosineSimilarity("tower clock repair", "Fresh chamomile tea arrived");
    EXPECT_GT(matchScore, 0.5f);
    EXPECT_NEAR(unrelatedScore, 0.0f, 1e-5f);
}

TEST(LlmNpcsTests, EmbeddingCosineOverride)
{
    MemoryStream stream;
    // Intentionally zero lexical overlap so embedding similarity must drive ranking.
    const std::uint64_t idA = stream.AddMemory(
        MemoryKind::Observation, "Alpha sequence delta.", 10.0, 5.0f, {1.0f, 0.0f, 0.0f});
    const std::uint64_t idB = stream.AddMemory(
        MemoryKind::Observation, "Gamma lantern quartz.", 10.0, 5.0f, {0.0f, 1.0f, 0.0f});

    RetrievalWeights weights;
    weights.Recency = 0.0f;
    weights.Importance = 0.0f;
    weights.Relevance = 1.0f;

    const std::vector<ScoredMemory> results =
        stream.RetrieveTopK("completely unrelated words", 10.0, 2, weights, {0.98f, 0.02f, 0.0f}, false);
    ASSERT_EQ(results.size(), 2u);
    EXPECT_EQ(results[0].Entry.Id, idA);
    EXPECT_EQ(results[1].Entry.Id, idB);
    EXPECT_GT(results[0].RelevanceScore, 0.99f);
    EXPECT_LT(results[1].RelevanceScore, 0.05f);
}

TEST(LlmNpcsTests, WeightedTopKRetrievalOrdering)
{
    MemoryStream stream;
    const std::uint64_t recentLowId = stream.AddMemory(MemoryKind::Observation, "Swept the porch steps.", 9.9, 1.0f);
    const std::uint64_t oldImportantId = stream.AddMemory(MemoryKind::Observation, "Bridge arch cracked during flood.", 0.0, 10.0f);
    const std::uint64_t relevantId = stream.AddMemory(MemoryKind::Observation, "Harbor fog lamp ran low on oil.", 5.0, 5.0f);

    RetrievalWeights importanceHeavy{0.0f, 1.0f, 0.0f, 0.05f};
    const auto byImportance = stream.RetrieveTopK("porch", 10.0, 1, importanceHeavy, {}, false);
    ASSERT_EQ(byImportance.size(), 1u);
    EXPECT_EQ(byImportance[0].Entry.Id, oldImportantId);

    RetrievalWeights recencyHeavy{1.0f, 0.0f, 0.0f, 0.2f};
    const auto byRecency = stream.RetrieveTopK("bridge", 10.0, 1, recencyHeavy, {}, false);
    ASSERT_EQ(byRecency.size(), 1u);
    EXPECT_EQ(byRecency[0].Entry.Id, recentLowId);

    RetrievalWeights relevanceHeavy{0.0f, 0.0f, 1.0f, 0.05f};
    const auto byRelevance = stream.RetrieveTopK("fog lamp oil", 10.0, 1, relevanceHeavy, {}, false);
    ASSERT_EQ(byRelevance.size(), 1u);
    EXPECT_EQ(byRelevance[0].Entry.Id, relevantId);

    // Touching access time should refresh the retrieved entry's recency timestamp.
    (void)stream.RetrieveTopK("fog lamp oil", 15.0, 1, relevanceHeavy, {}, true);
    const MemoryEntry* refreshed = stream.FindById(relevantId);
    ASSERT_NE(refreshed, nullptr);
    EXPECT_DOUBLE_EQ(refreshed->LastAccessedAtHours, 15.0);
}

TEST(LlmNpcsTests, ReflectionThresholdTriggerAndProvenance)
{
    MemoryStream stream;
    const std::uint64_t m1 = stream.AddMemory(MemoryKind::Observation, "Town clock bell rang off-beat.", 8.0, 8.0f);
    const std::uint64_t m2 = stream.AddMemory(MemoryKind::Observation, "Gear oil smelled burnt near the belfry.", 8.5, 7.0f);

    ReflectionConfig config;
    config.ImportanceThreshold = 20.0f;
    config.MaxSynthesizedInsights = 1;

    ReflectionEngine engine;
    LocalRuleLlmBackend backend;
    EXPECT_FALSE(engine.ShouldReflect(stream, config));
    EXPECT_TRUE(engine.ReflectIfNeeded(stream, 9.0, backend, "Rowan", config).empty());

    const std::uint64_t m3 = stream.AddMemory(MemoryKind::Observation, "Ordered replacement brass pinion from harbor forge.", 9.0, 6.0f);
    EXPECT_TRUE(engine.ShouldReflect(stream, config));

    const std::vector<MemoryEntry> created = engine.ReflectIfNeeded(stream, 9.1, backend, "Rowan", config);
    ASSERT_EQ(created.size(), 1u);
    EXPECT_EQ(created[0].Kind, MemoryKind::Reflection);
    ASSERT_EQ(created[0].ParentIds.size(), 3u);
    EXPECT_EQ(created[0].ParentIds[0], m1);
    EXPECT_EQ(created[0].ParentIds[1], m2);
    EXPECT_EQ(created[0].ParentIds[2], m3);
    EXPECT_FLOAT_EQ(stream.GetCumulativeImportanceSinceReflection(), 0.0f);
    EXPECT_FALSE(engine.ShouldReflect(stream, config));
}

TEST(LlmNpcsTests, ForceReflectionResetsAccumulator)
{
    MemoryStream stream;
    stream.AddMemory(MemoryKind::Observation, "Delivered willow tonic.", 8.0, 4.0f);
    stream.AddMemory(MemoryKind::Observation, "Restocked glass vials.", 8.5, 5.0f);

    ReflectionEngine engine;
    LocalRuleLlmBackend backend;
    EXPECT_FLOAT_EQ(stream.GetCumulativeImportanceSinceReflection(), 9.0f);

    const std::vector<MemoryEntry> reflections = engine.ForceReflect(stream, 9.0, backend, "Elena");
    ASSERT_FALSE(reflections.empty());
    EXPECT_FLOAT_EQ(stream.GetCumulativeImportanceSinceReflection(), 0.0f);
    EXPECT_DOUBLE_EQ(stream.GetLastReflectionHours(), 9.0);
}

TEST(LlmNpcsTests, PromptBuilderTokenBudgetTrimming)
{
    NpcAgent agent;
    agent.Persona = {"elena", "Elena", "Apothecary", "kind, careful", "Botanical Shop", {}};
    for (int i = 0; i < 6; ++i)
    {
        agent.Memories.AddMemory(
            MemoryKind::Observation,
            "Long botanical memory entry number " + std::to_string(i) +
                " describing dried herbs, lavender bundles, glass jars, and cellar moisture logs.",
            static_cast<double>(i),
            6.0f);
    }

    NpcConversationSession session;
    LocalRuleLlmBackend backend;
    ConversationConfig seedCfg;
    seedCfg.MaxPromptTokens = 800;
    for (int i = 0; i < 6; ++i)
    {
        session.SendMessage(
            agent, "Visitor",
            "Conversation turn number " + std::to_string(i) + " asking about rare mountain herbs and seasonal tonics.",
            8.0 + static_cast<double>(i) * 0.1,
            backend, seedCfg);
    }

    ConversationConfig tightCfg;
    tightCfg.MaxPromptTokens = 120;
    tightCfg.RetrievalTopK = 6;
    tightCfg.MaxRecentTurns = 6;

    const std::string prompt = session.BuildPrompt(agent, "Visitor", "Any chamomile left?", 10.0, tightCfg);
    EXPECT_LE(EstimateTokenCount(prompt), tightCfg.MaxPromptTokens);
    EXPECT_NE(prompt.find("Character: Elena"), std::string::npos);
    EXPECT_NE(prompt.find("Incoming message: Any chamomile left?"), std::string::npos);
}

TEST(LlmNpcsTests, ParseAgentReplyExtractsTags)
{
    const ParsedAgentReply parsed =
        ParseAgentReply("[emotion: warm] [action: pours herbal tea] Welcome back from the harbor.");
    EXPECT_EQ(parsed.Emotion, "warm");
    EXPECT_EQ(parsed.Action, "pours herbal tea");
    EXPECT_EQ(parsed.DialogueText, "Welcome back from the harbor.");

    const ParsedAgentReply plain = ParseAgentReply("Plain reply without tags.");
    EXPECT_EQ(plain.Emotion, "neutral");
    EXPECT_TRUE(plain.Action.empty());
    EXPECT_EQ(plain.DialogueText, "Plain reply without tags.");
}

TEST(LlmNpcsTests, OfflineConversationTurnRecordsObservations)
{
    NpcAgent agent;
    agent.Persona = {"elena", "Elena", "Apothecary", "warm, observant", "Botanical Shop", {}};
    agent.Memories.AddMemory(MemoryKind::Observation, "Fresh chamomile arrived from the greenhouse.", 8.0, 7.0f);

    NpcConversationSession session;
    LocalRuleLlmBackend backend;
    const std::size_t beforeCount = agent.Memories.Size();

    const DialogueTurn turn = session.SendMessage(agent, "Visitor", "Hello Elena!", 9.0, backend);
    EXPECT_EQ(turn.Speaker, "Elena");
    EXPECT_EQ(turn.Emotion, "warm");
    EXPECT_FALSE(turn.Action.empty());
    EXPECT_NE(turn.Text.find("Good to see you"), std::string::npos);
    EXPECT_EQ(agent.CurrentEmotion, "warm");
    EXPECT_EQ(session.GetTranscript().size(), 2u);
    EXPECT_EQ(agent.Memories.Size(), beforeCount + 2u);
}

TEST(LlmNpcsTests, ScheduleExecutionAndAdvanceClock)
{
    NpcPlanner planner;
    planner.SetDailySchedule({
        {8.0, 2.0, "Open workshop", "Workshop", 2, false, false},
        {10.0, 2.0, "Calibrate clock", "Tower", 3, false, false},
    });

    const PlanBlock* at9 = planner.GetActiveBlock(9.0);
    ASSERT_NE(at9, nullptr);
    EXPECT_EQ(at9->Activity, "Open workshop");

    planner.AdvanceClock(10.5);
    EXPECT_TRUE(planner.GetSchedule()[0].Completed);
    EXPECT_FALSE(planner.GetSchedule()[1].Completed);

    const PlanBlock* at1030 = planner.GetActiveBlock(10.5);
    ASSERT_NE(at1030, nullptr);
    EXPECT_EQ(at1030->Activity, "Calibrate clock");
}

TEST(LlmNpcsTests, ReactiveReplanningInterruptsActiveBlock)
{
    NpcPlanner planner;
    planner.SetDailySchedule({
        {9.0, 3.0, "Routine inventory", "Shop", 2, false, false},
    });

    MemoryStream memory;
    RecordingLlmBackend backend;
    planner.EnqueueReplan("Storm damaged roof shutter", 10.0, 8, "Secure storm shutters", "Rooftop", 1.5);
    EXPECT_EQ(planner.GetPendingReplanCount(), 1u);

    // Not due yet at 9.5h.
    EXPECT_EQ(planner.ProcessReplanQueue(9.5, &memory, &backend, "Elena"), 0u);
    EXPECT_EQ(planner.GetPendingReplanCount(), 1u);

    // Due at 10.0h: interrupts lower-priority routine block and records a plan memory.
    EXPECT_EQ(planner.ProcessReplanQueue(10.0, &memory, &backend, "Elena"), 1u);
    EXPECT_EQ(planner.GetPendingReplanCount(), 0u);

    const PlanBlock* active = planner.GetActiveBlock(10.25);
    ASSERT_NE(active, nullptr);
    EXPECT_EQ(active->Activity, "Secure storm shutters");
    EXPECT_EQ(active->Location, "Rooftop");

    bool foundInterrupted = false;
    for (const PlanBlock& block : planner.GetSchedule())
    {
        if (block.Activity == "Routine inventory" && block.Interrupted)
            foundInterrupted = true;
    }
    EXPECT_TRUE(foundInterrupted);

    bool foundPlanMemory = false;
    for (const MemoryEntry& entry : memory.GetEntries())
    {
        if (entry.Kind == MemoryKind::Plan)
            foundPlanMemory = true;
    }
    EXPECT_TRUE(foundPlanMemory);
}

TEST(LlmNpcsTests, SimulationBroadcastAndMultiAgentStep)
{
    NpcSimulation sim;
    sim.SeedDefaultTownScenario();
    ASSERT_EQ(sim.GetAgentIds().size(), 3u);

    // Broadcast near Elena (0,0,0) and Rowan (6,0,2), excluding Mara (12,0,-4).
    sim.BroadcastObservation("Church bell struck thirteen unexpectedly.", 9.0f, {2.0f, 0.0f, 0.0f}, 6.0f, "event");
    NpcAgent* elena = sim.FindAgent("elena");
    NpcAgent* rowan = sim.FindAgent("rowan");
    NpcAgent* mara = sim.FindAgent("mara");
    ASSERT_NE(elena, nullptr);
    ASSERT_NE(rowan, nullptr);
    ASSERT_NE(mara, nullptr);

    EXPECT_EQ(elena->Memories.Size(), 4u);
    EXPECT_EQ(rowan->Memories.Size(), 3u);
    EXPECT_EQ(mara->Memories.Size(), 2u);

    elena->Planner.EnqueueReplan("Check bell tower chime", 10.0, 9, "Inspect tower bell", "Belfry", 1.0);

    LocalRuleLlmBackend backend;
    ReflectionConfig reflectionConfig;
    reflectionConfig.ImportanceThreshold = 20.0f;

    const std::size_t actions = sim.Step(1.0, backend, reflectionConfig);
    EXPECT_DOUBLE_EQ(sim.GetCurrentHour(), 10.0);
    EXPECT_GE(actions, 2u); // Elena replan + Elena/Rowan reflections triggered.
    EXPECT_FALSE(sim.GetEventLog().empty());
}

TEST(LlmNpcsTests, ClockFormattingAndEdgeCases)
{
    NpcSimulation sim;
    sim.SetCurrentHour(25.5);
    EXPECT_EQ(sim.FormatClock(), "Day 2 - 01:30");

    // NaN/empty vector safety in cosine similarity.
    EXPECT_FLOAT_EQ(ComputeVectorCosineSimilarity({}, {}), 0.0f);
    EXPECT_FLOAT_EQ(ComputeVectorCosineSimilarity({1.0f, 2.0f}, {1.0f}), 0.0f);
    EXPECT_FLOAT_EQ(ComputeVectorCosineSimilarity({0.0f, 0.0f}, {1.0f, 0.0f}), 0.0f);

    RetrievalWeights weights;
    weights.Recency = -5.0f;
    weights.Importance = std::numeric_limits<float>::quiet_NaN();
    weights.Relevance = std::numeric_limits<float>::infinity();
    weights.RecencyDecayRate = 100.0f;
    weights.Sanitize();
    EXPECT_FLOAT_EQ(weights.Recency, 0.0f);
    EXPECT_FLOAT_EQ(weights.Importance, 1.0f);
    EXPECT_FLOAT_EQ(weights.Relevance, 1.0f);
    EXPECT_FLOAT_EQ(weights.RecencyDecayRate, 5.0f);
}

} // namespace
} // namespace GameEngine::LlmNpcs
