#pragma once

#include "Mathematics/Vector3.h"
#include "MediaAndSprites.h"
#include "Types/Color.h"
#include "Types/FlatMap.h"

#include <cstdint>
#include <memory>
#include <string>
#include <vector>

namespace GameEngine::SpecialtyShowcase
{

// 28. /headless-balance-testing: Monte Carlo combat/economy win-rate & DPS variance simulator.
struct CombatArchetype
{
    float MaxHp = 100.0f;
    float BaseDamage = 14.0f;
    float AttackIntervalSec = 1.0f;
    float CritChance = 0.15f;
    float CritMultiplier = 1.75f;
    float Armor = 4.0f;
    float Cost = 100.0f;
};

struct BalanceSimulationResult
{
    int Iterations = 0;
    float FighterAWinRate = 0.0f;
    float MeanDurationSec = 0.0f;
    float FighterAMeanDps = 0.0f;
    float FighterADpsVariance = 0.0f;
    float FighterBMeanDps = 0.0f;
    float CostEfficiencyRatio = 1.0f;
};

BalanceSimulationResult RunHeadlessBalanceSimulation(const CombatArchetype& fighterA,
                                                     const CombatArchetype& fighterB,
                                                     int iterations,
                                                     std::uint32_t seed);

// 29. /reversible-game-state: Immutable command/delta undo-redo game state stack.
struct GameSnapshotState
{
    int Health = 100;
    int Gold = 50;
    int Score = 0;
    Mathematics::Vector3 Position{0.0f, 0.0f, 0.0f};

    bool operator==(const GameSnapshotState& o) const
    {
        return Health == o.Health && Gold == o.Gold && Score == o.Score &&
               Position.x == o.Position.x && Position.y == o.Position.y && Position.z == o.Position.z;
    }
};

struct StateDeltaCommand
{
    std::string Label;
    int HealthDelta = 0;
    int GoldDelta = 0;
    int ScoreDelta = 0;
    Mathematics::Vector3 PositionDelta{0.0f, 0.0f, 0.0f};
};

class ReversibleGameStateStack
{
public:
    explicit ReversibleGameStateStack(const GameSnapshotState& initial = {});

    void Apply(const StateDeltaCommand& cmd);
    bool Undo();
    bool Redo();

    const GameSnapshotState& GetState() const { return m_State; }
    int GetUndoCount() const { return static_cast<int>(m_Cursor); }
    int GetRedoCount() const { return static_cast<int>(m_History.size() - m_Cursor); }

private:
    GameSnapshotState m_State;
    std::vector<StateDeltaCommand> m_History;
    std::size_t m_Cursor = 0;
};

// 30. /seeded-scenario-replay: Deterministic PRNG input log record & bit-exact replay verifier.
struct ReplayInputEvent
{
    std::uint32_t Tick = 0;
    std::uint32_t ActionCode = 0;
    std::int32_t Magnitude = 0;
};

struct ReplayRecord
{
    std::uint64_t Seed = 0;
    std::uint32_t TotalTicks = 0;
    std::vector<ReplayInputEvent> Inputs;
    std::vector<std::uint64_t> Checksums;
};

struct ReplayVerifyResult
{
    bool ExactMatch = false;
    std::int32_t FirstDivergenceTick = -1;
    std::uint64_t FinalChecksum = 0;
};

ReplayRecord RecordSeededScenario(std::uint64_t seed,
                                  std::uint32_t totalTicks,
                                  const std::vector<ReplayInputEvent>& inputs);
ReplayVerifyResult VerifySeededScenarioReplay(const ReplayRecord& record,
                                              const std::vector<ReplayInputEvent>& replayInputs);

// 31. /energy-turn-system: Energy-budget action queue turn scheduler.
struct TurnActor
{
    std::string Name;
    float Speed = 10.0f;
    float Energy = 0.0f;
    float ActionCost = 100.0f;
};

struct TurnScheduleResult
{
    std::vector<std::string> TurnOrder;
    int TicksSimulated = 0;
};

TurnScheduleResult SimulateEnergyTurnOrder(std::vector<TurnActor> actors,
                                           int requestedTurns,
                                           float threshold = 100.0f,
                                           float tickDt = 1.0f);

// 32. /wanted-level-system: Heat accumulation, tier escalation, decay & line-of-sight cooldown.
struct WantedState
{
    float Heat = 0.0f;
    int Tier = 0;                    // 0..5
    float CooldownRemainingSec = 0.0f;
    bool InLineOfSight = false;
};

struct WantedParams
{
    float CooldownDurationSec = 6.0f;
    float DecayRatePerSec = 14.0f;
    float MaxHeat = 500.0f;
};

void AddWantedHeat(WantedState& state, float amount, const WantedParams& params);
void StepWantedSystem(WantedState& state, bool spottedThisTick, float dt, const WantedParams& params);

// 33. /plate-armor-penetration: Oblique impact angle effective thickness & penetration probability.
struct ArmorImpactParams
{
    float NominalThicknessMm = 60.0f;
    float ImpactAngleDeg = 40.0f;      // 0 = perpendicular, 90 = parallel
    float ShellPenetrationMm = 95.0f;
    float NormalizationDeg = 5.0f;
    float RicochetAngleDeg = 72.0f;
    float ShellEnergyKj = 1800.0f;
};

struct ArmorImpactResult
{
    bool Ricocheted = false;
    float EffectiveThicknessMm = 0.0f;
    float PenetrationProbability = 0.0f;
    float ResidualEnergyKj = 0.0f;
};

ArmorImpactResult EvaluateArmorPenetration(const ArmorImpactParams& params);

// 34. /in-world-pet-controls: Point-and-command pet state machine (Follow/Stay/Fetch/Guard).
enum class PetState : std::uint8_t
{
    Follow = 0,
    Stay = 1,
    Fetch = 2,
    Guard = 3
};

enum class PetCommand : std::uint8_t
{
    FollowOwner = 0,
    StayHere = 1,
    FetchTarget = 2,
    GuardArea = 3
};

struct PetAgentState
{
    PetState Mode = PetState::Follow;
    Mathematics::Vector3 Position{0.0f, 0.0f, 0.0f};
    Mathematics::Vector3 Anchor{0.0f, 0.0f, 0.0f};
    bool CarryingItem = false;
    int TransitionCount = 0;
};

void IssuePetCommand(PetAgentState& pet, PetCommand cmd, const Mathematics::Vector3& worldTarget);
void StepPetAgent(PetAgentState& pet,
                  const Mathematics::Vector3& ownerPosition,
                  float moveSpeed,
                  float dt);

// 35. /text-name-generation: Seeded Markov syllable/phoneme procedural name generator.
std::string GenerateMarkovName(std::uint32_t seed, int minSyllables = 2, int maxSyllables = 4);
std::vector<std::string> GenerateMarkovNameBatch(std::uint32_t seed, int count);

// 36. /procedural-pixel-creatures: Genome-driven symmetric pixel-art creature sprite synthesizer.
struct PixelCreatureParams
{
    int Size = 12;
    std::uint32_t GenomeSeed = 9001u;
    ColorLinear BodyColor{0.32f, 0.72f, 0.58f, 1.0f};
    ColorLinear AccentColor{0.92f, 0.56f, 0.28f, 1.0f};
    ColorLinear OutlineColor{0.07f, 0.08f, 0.14f, 1.0f};
};

struct PixelCreatureResult
{
    SimpleImage Sprite;
    int SolidPixels = 0;
    int OutlinePixels = 0;
    bool HorizontallySymmetric = false;
};

PixelCreatureResult SynthesizePixelCreature(const PixelCreatureParams& params);

// 37. /procedural-reef-organisms: Radial branching coral L-system & anemone tentacle SDF.
struct BranchSegment3D
{
    Mathematics::Vector3 Start;
    Mathematics::Vector3 End;
    float StartRadius = 0.05f;
    float EndRadius = 0.03f;
    int Depth = 0;
};

struct ReefOrganismResult
{
    std::vector<BranchSegment3D> CoralBranches;
    float TotalBranchVolume = 0.0f;
    int TentacleCount = 0;
    float CenterSdf = 0.0f;
    float ExteriorSdf = 0.0f;
    float BoundingRadius = 0.0f;
};

float EvaluateAnemoneSdf(const Mathematics::Vector3& p, int tentacleCount, float radius, float height);
ReefOrganismResult GenerateReefOrganism(std::uint32_t seed, int coralIterations = 3, int tentacleCount = 8);

// 38. /script-type-inference: Hindley-Milner unification type inferencer with let-polymorphism.
struct ScriptExpr;
using ScriptExprPtr = std::shared_ptr<const ScriptExpr>;

enum class ScriptExprKind : std::uint8_t
{
    IntLit,
    FloatLit,
    BoolLit,
    StringLit,
    Var,
    Lambda,
    App,
    Let,
    If,
    BinOp
};

struct ScriptExpr
{
    ScriptExprKind Kind = ScriptExprKind::IntLit;
    std::string Text;      // var name, param name, let binding name, op ("+", "<", "==")
    ScriptExprPtr First;
    ScriptExprPtr Second;
    ScriptExprPtr Third;

    static ScriptExprPtr Int();
    static ScriptExprPtr Float();
    static ScriptExprPtr Bool();
    static ScriptExprPtr String();
    static ScriptExprPtr Var(std::string name);
    static ScriptExprPtr Lambda(std::string param, ScriptExprPtr body);
    static ScriptExprPtr App(ScriptExprPtr fn, ScriptExprPtr arg);
    static ScriptExprPtr Let(std::string name, ScriptExprPtr value, ScriptExprPtr body);
    static ScriptExprPtr If(ScriptExprPtr cond, ScriptExprPtr thenBranch, ScriptExprPtr elseBranch);
    static ScriptExprPtr BinOp(std::string op, ScriptExprPtr lhs, ScriptExprPtr rhs);
};

struct TypeInferenceResult
{
    bool Success = false;
    std::string InferredType;
    std::string ErrorMessage;
};

TypeInferenceResult InferScriptExpressionType(const ScriptExprPtr& expr);

} // namespace GameEngine::SpecialtyShowcase
