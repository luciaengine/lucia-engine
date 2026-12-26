#include "GameplaySystemsAndTools.h"

#include <algorithm>
#include <array>
#include <cctype>
#include <cmath>
#include <numbers>
#include <set>

namespace GameEngine::SpecialtyShowcase
{
namespace
{

constexpr float kPi = std::numbers::pi_v<float>;

std::uint32_t Xorshift32(std::uint32_t& state)
{
    if (state == 0u)
        state = 0xA341316Cu;
    std::uint32_t x = state;
    x ^= x << 13u;
    x ^= x >> 17u;
    x ^= x << 5u;
    state = x;
    return x;
}

float Unit01(std::uint32_t& state)
{
    return static_cast<float>(Xorshift32(state) & 0x00FFFFFFu) / static_cast<float>(0x01000000u);
}

std::uint64_t SplitMix64(std::uint64_t& state)
{
    std::uint64_t z = (state += 0x9E3779B97F4A7C15ULL);
    z = (z ^ (z >> 30u)) * 0xBF58476D1CE4E5B9ULL;
    z = (z ^ (z >> 27u)) * 0x94D049BB133111EBULL;
    return z ^ (z >> 31u);
}

std::uint64_t Fnv1aMix(std::uint64_t hash, std::uint64_t value)
{
    constexpr std::uint64_t kPrime = 1099511628211ULL;
    hash ^= value;
    hash *= kPrime;
    return hash;
}

int ComputeWantedTier(float heat)
{
    if (heat >= 400.0f) return 5;
    if (heat >= 300.0f) return 4;
    if (heat >= 200.0f) return 3;
    if (heat >= 100.0f) return 2;
    if (heat >= 30.0f) return 1;
    return 0;
}

// --- Hindley-Milner internals ---
struct HmType
{
    enum class Kind : std::uint8_t
    {
        Con,
        Var,
        Arrow
    };
    Kind NodeKind = Kind::Con;
    std::string Name;
    int VarId = -1;
    std::shared_ptr<HmType> From;
    std::shared_ptr<HmType> To;
};

using HmTypePtr = std::shared_ptr<HmType>;

HmTypePtr MakeCon(std::string name)
{
    auto t = std::make_shared<HmType>();
    t->NodeKind = HmType::Kind::Con;
    t->Name = std::move(name);
    return t;
}

HmTypePtr MakeVar(int id)
{
    auto t = std::make_shared<HmType>();
    t->NodeKind = HmType::Kind::Var;
    t->VarId = id;
    return t;
}

HmTypePtr MakeArrow(HmTypePtr from, HmTypePtr to)
{
    auto t = std::make_shared<HmType>();
    t->NodeKind = HmType::Kind::Arrow;
    t->From = std::move(from);
    t->To = std::move(to);
    return t;
}

struct TypeScheme
{
    std::vector<int> QuantifiedVars;
    HmTypePtr Body;
};

using Subst = FlatMap<int, HmTypePtr>;
using TypeEnv = FlatMap<std::string, TypeScheme>;

HmTypePtr ApplySubst(const Subst& subst, const HmTypePtr& type)
{
    if (!type)
        return type;
    if (type->NodeKind == HmType::Kind::Var)
    {
        if (const HmTypePtr* found = subst.Find(type->VarId))
            return ApplySubst(subst, *found);
        return type;
    }
    if (type->NodeKind == HmType::Kind::Arrow)
        return MakeArrow(ApplySubst(subst, type->From), ApplySubst(subst, type->To));
    return type;
}

void CollectFreeTypeVars(const HmTypePtr& type, std::set<int>& out)
{
    if (!type)
        return;
    if (type->NodeKind == HmType::Kind::Var)
        out.insert(type->VarId);
    else if (type->NodeKind == HmType::Kind::Arrow)
    {
        CollectFreeTypeVars(type->From, out);
        CollectFreeTypeVars(type->To, out);
    }
}

void CollectFreeEnvVars(const TypeEnv& env, std::set<int>& out)
{
    env.ForEach([&](const std::string&, const TypeScheme& scheme) {
        std::set<int> bodyVars;
        CollectFreeTypeVars(scheme.Body, bodyVars);
        for (int q : scheme.QuantifiedVars)
            bodyVars.erase(q);
        out.insert(bodyVars.begin(), bodyVars.end());
    });
}

Subst ComposeSubst(const Subst& s1, const Subst& s2)
{
    Subst out;
    s2.ForEach([&](int id, const HmTypePtr& t) {
        const int keyCopy = id;
        out.InsertOrAssign(keyCopy, ApplySubst(s1, t));
    });
    s1.ForEach([&](int id, const HmTypePtr& t) {
        if (!out.Contains(id))
        {
            const int keyCopy = id;
            out.InsertOrAssign(keyCopy, t);
        }
    });
    return out;
}

TypeEnv ApplySubstEnv(const Subst& subst, const TypeEnv& env)
{
    TypeEnv out;
    env.ForEach([&](const std::string& name, const TypeScheme& scheme) {
        Subst filtered;
        subst.ForEach([&](int id, const HmTypePtr& t) {
            if (std::find(scheme.QuantifiedVars.begin(), scheme.QuantifiedVars.end(), id) == scheme.QuantifiedVars.end())
            {
                const int keyCopy = id;
                filtered.InsertOrAssign(keyCopy, t);
            }
        });
        const std::string nameCopy = name;
        out.InsertOrAssign(nameCopy, TypeScheme{scheme.QuantifiedVars, ApplySubst(filtered, scheme.Body)});
    });
    return out;
}

bool OccursIn(int varId, const HmTypePtr& type)
{
    if (!type)
        return false;
    if (type->NodeKind == HmType::Kind::Var)
        return type->VarId == varId;
    if (type->NodeKind == HmType::Kind::Arrow)
        return OccursIn(varId, type->From) || OccursIn(varId, type->To);
    return false;
}

bool Unify(const HmTypePtr& aRaw, const HmTypePtr& bRaw, Subst& outSubst, std::string& outError)
{
    const HmTypePtr a = ApplySubst(outSubst, aRaw);
    const HmTypePtr b = ApplySubst(outSubst, bRaw);

    if (a->NodeKind == HmType::Kind::Con && b->NodeKind == HmType::Kind::Con)
    {
        if (a->Name == b->Name)
            return true;
        outError = "Type mismatch: cannot unify " + a->Name + " with " + b->Name;
        return false;
    }
    if (a->NodeKind == HmType::Kind::Var)
    {
        if (b->NodeKind == HmType::Kind::Var && a->VarId == b->VarId)
            return true;
        if (OccursIn(a->VarId, b))
        {
            outError = "Occurs check failed: infinite recursive type";
            return false;
        }
        Subst bind;
        const int keyCopy = a->VarId;
        bind.InsertOrAssign(keyCopy, b);
        outSubst = ComposeSubst(bind, outSubst);
        return true;
    }
    if (b->NodeKind == HmType::Kind::Var)
        return Unify(b, a, outSubst, outError);

    if (a->NodeKind == HmType::Kind::Arrow && b->NodeKind == HmType::Kind::Arrow)
    {
        if (!Unify(a->From, b->From, outSubst, outError))
            return false;
        return Unify(a->To, b->To, outSubst, outError);
    }

    outError = "Structural type mismatch during unification";
    return false;
}

TypeScheme Generalize(const TypeEnv& env, const HmTypePtr& type)
{
    std::set<int> envVars;
    CollectFreeEnvVars(env, envVars);
    std::set<int> typeVars;
    CollectFreeTypeVars(type, typeVars);

    std::vector<int> quantified;
    for (int v : typeVars)
    {
        if (!envVars.contains(v))
            quantified.push_back(v);
    }
    return TypeScheme{std::move(quantified), type};
}

HmTypePtr Instantiate(const TypeScheme& scheme, int& nextVarId)
{
    Subst subst;
    for (int q : scheme.QuantifiedVars)
    {
        const int keyCopy = q;
        subst.InsertOrAssign(keyCopy, MakeVar(nextVarId++));
    }
    return ApplySubst(subst, scheme.Body);
}

std::string FormatType(const HmTypePtr& type, FlatMap<int, std::string>& names, bool isLeftOfArrow = false)
{
    if (!type)
        return "?";
    if (type->NodeKind == HmType::Kind::Con)
        return type->Name;
    if (type->NodeKind == HmType::Kind::Var)
    {
        if (const std::string* existing = names.Find(type->VarId))
            return *existing;
        const int idx = static_cast<int>(names.Size());
        const char letter = static_cast<char>('a' + (idx % 26));
        std::string label(1, letter);
        if (idx >= 26)
            label += std::to_string(idx / 26);
        const int keyCopy = type->VarId;
        names.InsertOrAssign(keyCopy, label);
        return label;
    }
    const std::string inner = FormatType(type->From, names, true) + " -> " + FormatType(type->To, names, false);
    return isLeftOfArrow ? ("(" + inner + ")") : inner;
}

bool AlgorithmW(const ScriptExprPtr& expr,
                const TypeEnv& env,
                int& nextVarId,
                Subst& outSubst,
                HmTypePtr& outType,
                std::string& outError)
{
    if (!expr)
    {
        outError = "Null expression";
        return false;
    }

    switch (expr->Kind)
    {
    case ScriptExprKind::IntLit:
        outType = MakeCon("Int");
        return true;
    case ScriptExprKind::FloatLit:
        outType = MakeCon("Float");
        return true;
    case ScriptExprKind::BoolLit:
        outType = MakeCon("Bool");
        return true;
    case ScriptExprKind::StringLit:
        outType = MakeCon("String");
        return true;
    case ScriptExprKind::Var:
    {
        const TypeScheme* scheme = env.Find(expr->Text);
        if (!scheme)
        {
            outError = "Unbound variable: " + expr->Text;
            return false;
        }
        outType = Instantiate(*scheme, nextVarId);
        return true;
    }
    case ScriptExprKind::Lambda:
    {
        HmTypePtr paramType = MakeVar(nextVarId++);
        TypeEnv bodyEnv = env;
        const std::string nameCopy = expr->Text;
        bodyEnv.InsertOrAssign(nameCopy, TypeScheme{{}, paramType});
        Subst s1;
        HmTypePtr bodyType;
        if (!AlgorithmW(expr->First, bodyEnv, nextVarId, s1, bodyType, outError))
            return false;
        outSubst = ComposeSubst(s1, outSubst);
        outType = MakeArrow(ApplySubst(s1, paramType), bodyType);
        return true;
    }
    case ScriptExprKind::App:
    {
        Subst s1;
        HmTypePtr fnType;
        if (!AlgorithmW(expr->First, env, nextVarId, s1, fnType, outError))
            return false;
        Subst s2;
        HmTypePtr argType;
        if (!AlgorithmW(expr->Second, ApplySubstEnv(s1, env), nextVarId, s2, argType, outError))
            return false;
        HmTypePtr retType = MakeVar(nextVarId++);
        Subst combined = ComposeSubst(s2, s1);
        if (!Unify(ApplySubst(s2, fnType), MakeArrow(argType, retType), combined, outError))
            return false;
        outSubst = ComposeSubst(combined, outSubst);
        outType = ApplySubst(combined, retType);
        return true;
    }
    case ScriptExprKind::Let:
    {
        Subst s1;
        HmTypePtr valType;
        if (!AlgorithmW(expr->First, env, nextVarId, s1, valType, outError))
            return false;
        TypeEnv env1 = ApplySubstEnv(s1, env);
        TypeScheme scheme = Generalize(env1, ApplySubst(s1, valType));
        const std::string nameCopy = expr->Text;
        env1.InsertOrAssign(nameCopy, std::move(scheme));
        Subst s2;
        HmTypePtr bodyType;
        if (!AlgorithmW(expr->Second, env1, nextVarId, s2, bodyType, outError))
            return false;
        outSubst = ComposeSubst(ComposeSubst(s2, s1), outSubst);
        outType = bodyType;
        return true;
    }
    case ScriptExprKind::If:
    {
        Subst s1;
        HmTypePtr condType;
        if (!AlgorithmW(expr->First, env, nextVarId, s1, condType, outError))
            return false;
        if (!Unify(condType, MakeCon("Bool"), s1, outError))
            return false;
        Subst s2;
        HmTypePtr thenType;
        if (!AlgorithmW(expr->Second, ApplySubstEnv(s1, env), nextVarId, s2, thenType, outError))
            return false;
        Subst s12 = ComposeSubst(s2, s1);
        Subst s3;
        HmTypePtr elseType;
        if (!AlgorithmW(expr->Third, ApplySubstEnv(s12, env), nextVarId, s3, elseType, outError))
            return false;
        Subst combined = ComposeSubst(s3, s12);
        if (!Unify(ApplySubst(combined, thenType), ApplySubst(combined, elseType), combined, outError))
            return false;
        outSubst = ComposeSubst(combined, outSubst);
        outType = ApplySubst(combined, thenType);
        return true;
    }
    case ScriptExprKind::BinOp:
    {
        Subst s1;
        HmTypePtr lhsType;
        if (!AlgorithmW(expr->First, env, nextVarId, s1, lhsType, outError))
            return false;
        Subst s2;
        HmTypePtr rhsType;
        if (!AlgorithmW(expr->Second, ApplySubstEnv(s1, env), nextVarId, s2, rhsType, outError))
            return false;
        Subst combined = ComposeSubst(s2, s1);
        if (!Unify(ApplySubst(combined, lhsType), ApplySubst(combined, rhsType), combined, outError))
            return false;
        const HmTypePtr resolved = ApplySubst(combined, lhsType);
        if (expr->Text == "==" || expr->Text == "<" || expr->Text == ">")
        {
            outType = MakeCon("Bool");
        }
        else if (expr->Text == "+" || expr->Text == "-" || expr->Text == "*")
        {
            if (resolved->NodeKind == HmType::Kind::Var)
            {
                if (!Unify(resolved, MakeCon("Int"), combined, outError))
                    return false;
                outType = MakeCon("Int");
            }
            else if (resolved->NodeKind == HmType::Kind::Con && (resolved->Name == "Int" || resolved->Name == "Float"))
            {
                outType = resolved;
            }
            else
            {
                outError = "Operator " + expr->Text + " requires Int or Float";
                return false;
            }
        }
        else
        {
            outError = "Unsupported operator: " + expr->Text;
            return false;
        }
        outSubst = ComposeSubst(combined, outSubst);
        return true;
    }
    }
    outError = "Unknown expression kind";
    return false;
}

} // namespace

BalanceSimulationResult RunHeadlessBalanceSimulation(const CombatArchetype& fighterA,
                                                     const CombatArchetype& fighterB,
                                                     int iterations,
                                                     std::uint32_t seed)
{
    BalanceSimulationResult result;
    const int runs = std::clamp(iterations, 1, 20000);
    result.Iterations = runs;
    std::uint32_t rng = seed;

    int winsA = 0;
    double sumDuration = 0.0;
    double sumDpsA = 0.0;
    double sumDpsASq = 0.0;
    double sumDpsB = 0.0;

    auto rollDamage = [&](const CombatArchetype& attacker, const CombatArchetype& defender) {
        float dmg = std::max(1.0f, attacker.BaseDamage - defender.Armor * 0.45f);
        if (Unit01(rng) < std::clamp(attacker.CritChance, 0.0f, 1.0f))
            dmg *= std::max(1.0f, attacker.CritMultiplier);
        dmg *= (0.90f + 0.20f * Unit01(rng));
        return dmg;
    };

    const float intA = std::max(0.1f, fighterA.AttackIntervalSec);
    const float intB = std::max(0.1f, fighterB.AttackIntervalSec);

    for (int i = 0; i < runs; ++i)
    {
        float hpA = std::max(1.0f, fighterA.MaxHp);
        float hpB = std::max(1.0f, fighterB.MaxHp);
        float nextA = intA;
        float nextB = intB;
        float elapsed = 0.0f;
        float dmgDealtA = 0.0f;
        float dmgDealtB = 0.0f;

        while (hpA > 0.0f && hpB > 0.0f && elapsed < 300.0f)
        {
            if (nextA <= nextB)
            {
                elapsed = nextA;
                const float d = rollDamage(fighterA, fighterB);
                hpB -= d;
                dmgDealtA += d;
                nextA += intA;
            }
            else
            {
                elapsed = nextB;
                const float d = rollDamage(fighterB, fighterA);
                hpA -= d;
                dmgDealtB += d;
                nextB += intB;
            }
        }

        if (hpB <= 0.0f && hpA > 0.0f)
            ++winsA;
        const float safeDur = std::max(0.1f, elapsed);
        const double dpsA = static_cast<double>(dmgDealtA / safeDur);
        const double dpsB = static_cast<double>(dmgDealtB / safeDur);
        sumDuration += static_cast<double>(safeDur);
        sumDpsA += dpsA;
        sumDpsASq += dpsA * dpsA;
        sumDpsB += dpsB;
    }

    const double invN = 1.0 / static_cast<double>(runs);
    const double meanDpsA = sumDpsA * invN;
    result.FighterAWinRate = static_cast<float>(static_cast<double>(winsA) * invN);
    result.MeanDurationSec = static_cast<float>(sumDuration * invN);
    result.FighterAMeanDps = static_cast<float>(meanDpsA);
    result.FighterADpsVariance = static_cast<float>(std::max(0.0, sumDpsASq * invN - meanDpsA * meanDpsA));
    result.FighterBMeanDps = static_cast<float>(sumDpsB * invN);
    const float costRatio = std::max(1.0f, fighterB.Cost) / std::max(1.0f, fighterA.Cost);
    result.CostEfficiencyRatio = (result.FighterAWinRate / std::max(0.05f, 1.0f - result.FighterAWinRate)) * costRatio;
    return result;
}

ReversibleGameStateStack::ReversibleGameStateStack(const GameSnapshotState& initial)
    : m_State(initial)
{
}

void ReversibleGameStateStack::Apply(const StateDeltaCommand& cmd)
{
    if (m_Cursor < m_History.size())
        m_History.erase(m_History.begin() + static_cast<std::ptrdiff_t>(m_Cursor), m_History.end());

    m_State.Health += cmd.HealthDelta;
    m_State.Gold += cmd.GoldDelta;
    m_State.Score += cmd.ScoreDelta;
    m_State.Position = m_State.Position + cmd.PositionDelta;
    m_History.push_back(cmd);
    m_Cursor = m_History.size();
}

bool ReversibleGameStateStack::Undo()
{
    if (m_Cursor == 0)
        return false;
    --m_Cursor;
    const StateDeltaCommand& cmd = m_History[m_Cursor];
    m_State.Health -= cmd.HealthDelta;
    m_State.Gold -= cmd.GoldDelta;
    m_State.Score -= cmd.ScoreDelta;
    m_State.Position = m_State.Position - cmd.PositionDelta;
    return true;
}

bool ReversibleGameStateStack::Redo()
{
    if (m_Cursor >= m_History.size())
        return false;
    const StateDeltaCommand& cmd = m_History[m_Cursor];
    m_State.Health += cmd.HealthDelta;
    m_State.Gold += cmd.GoldDelta;
    m_State.Score += cmd.ScoreDelta;
    m_State.Position = m_State.Position + cmd.PositionDelta;
    ++m_Cursor;
    return true;
}

ReplayRecord RecordSeededScenario(std::uint64_t seed,
                                  std::uint32_t totalTicks,
                                  const std::vector<ReplayInputEvent>& inputs)
{
    ReplayRecord rec;
    rec.Seed = seed;
    rec.TotalTicks = totalTicks;
    rec.Inputs = inputs;
    rec.Checksums.reserve(totalTicks);

    std::uint64_t rngState = seed;
    std::uint64_t checksum = 14695981039346656037ULL;
    std::int64_t simValue = 0;

    for (std::uint32_t tick = 0; tick < totalTicks; ++tick)
    {
        simValue += static_cast<std::int64_t>(SplitMix64(rngState) & 0xFFu) - 128;
        for (const ReplayInputEvent& ev : inputs)
        {
            if (ev.Tick == tick)
                simValue += static_cast<std::int64_t>(ev.ActionCode) * 31 + ev.Magnitude;
        }
        checksum = Fnv1aMix(checksum, static_cast<std::uint64_t>(simValue));
        checksum = Fnv1aMix(checksum, static_cast<std::uint64_t>(tick));
        rec.Checksums.push_back(checksum);
    }
    return rec;
}

ReplayVerifyResult VerifySeededScenarioReplay(const ReplayRecord& record,
                                              const std::vector<ReplayInputEvent>& replayInputs)
{
    ReplayVerifyResult out;
    const ReplayRecord actual = RecordSeededScenario(record.Seed, record.TotalTicks, replayInputs);
    out.FinalChecksum = actual.Checksums.empty() ? 0u : actual.Checksums.back();

    const std::size_t count = std::min(record.Checksums.size(), actual.Checksums.size());
    for (std::size_t i = 0; i < count; ++i)
    {
        if (record.Checksums[i] != actual.Checksums[i])
        {
            out.ExactMatch = false;
            out.FirstDivergenceTick = static_cast<std::int32_t>(i);
            return out;
        }
    }
    out.ExactMatch = (record.Checksums.size() == actual.Checksums.size());
    if (!out.ExactMatch)
        out.FirstDivergenceTick = static_cast<std::int32_t>(count);
    return out;
}

TurnScheduleResult SimulateEnergyTurnOrder(std::vector<TurnActor> actors,
                                           int requestedTurns,
                                           float threshold,
                                           float tickDt)
{
    TurnScheduleResult result;
    if (actors.empty() || requestedTurns <= 0)
        return result;

    const float readyThreshold = std::max(1.0f, threshold);
    const float dt = std::max(0.01f, tickDt);
    const int maxTicks = std::max(100, requestedTurns * 200);

    while (static_cast<int>(result.TurnOrder.size()) < requestedTurns && result.TicksSimulated < maxTicks)
    {
        ++result.TicksSimulated;
        for (TurnActor& a : actors)
            a.Energy += std::max(0.1f, a.Speed) * dt;

        // Act in deterministic highest-energy order (ties broken by actor order).
        while (static_cast<int>(result.TurnOrder.size()) < requestedTurns)
        {
            std::size_t bestIdx = actors.size();
            float bestEnergy = readyThreshold - 1e-5f;
            for (std::size_t i = 0; i < actors.size(); ++i)
            {
                if (actors[i].Energy >= readyThreshold && actors[i].Energy > bestEnergy)
                {
                    bestEnergy = actors[i].Energy;
                    bestIdx = i;
                }
            }
            if (bestIdx >= actors.size())
                break;
            actors[bestIdx].Energy -= std::max(1.0f, actors[bestIdx].ActionCost);
            result.TurnOrder.push_back(actors[bestIdx].Name);
        }
    }
    return result;
}

void AddWantedHeat(WantedState& state, float amount, const WantedParams& params)
{
    state.Heat = std::clamp(state.Heat + std::max(0.0f, amount), 0.0f, std::max(1.0f, params.MaxHeat));
    state.Tier = ComputeWantedTier(state.Heat);
    state.InLineOfSight = true;
    state.CooldownRemainingSec = std::max(0.0f, params.CooldownDurationSec);
}

void StepWantedSystem(WantedState& state, bool spottedThisTick, float dt, const WantedParams& params)
{
    const float stepDt = std::max(0.0f, dt);
    state.InLineOfSight = spottedThisTick;
    if (spottedThisTick && state.Heat > 0.0f)
    {
        state.CooldownRemainingSec = std::max(0.0f, params.CooldownDurationSec);
        return;
    }

    if (state.CooldownRemainingSec > 0.0f)
    {
        state.CooldownRemainingSec = std::max(0.0f, state.CooldownRemainingSec - stepDt);
        return;
    }

    state.Heat = std::max(0.0f, state.Heat - std::max(0.0f, params.DecayRatePerSec) * stepDt);
    state.Tier = ComputeWantedTier(state.Heat);
}

ArmorImpactResult EvaluateArmorPenetration(const ArmorImpactParams& params)
{
    ArmorImpactResult result;
    const float rawAngle = std::clamp(params.ImpactAngleDeg, 0.0f, 89.5f);
    if (rawAngle >= params.RicochetAngleDeg)
    {
        result.Ricocheted = true;
        result.EffectiveThicknessMm = 1e6f;
        result.PenetrationProbability = 0.0f;
        result.ResidualEnergyKj = 0.0f;
        return result;
    }

    const float effAngleDeg = std::max(0.0f, rawAngle - std::max(0.0f, params.NormalizationDeg));
    const float effAngleRad = effAngleDeg * (kPi / 180.0f);
    const float cosA = std::max(0.05f, std::cos(effAngleRad));
    result.EffectiveThicknessMm = std::max(0.1f, params.NominalThicknessMm) / cosA;

    const float marginMm = params.ShellPenetrationMm - result.EffectiveThicknessMm;
    result.PenetrationProbability = 1.0f / (1.0f + std::exp(-0.14f * marginMm));
    if (marginMm > 0.0f)
    {
        const float energyRatio = std::clamp(marginMm / std::max(1.0f, params.ShellPenetrationMm), 0.0f, 1.0f);
        result.ResidualEnergyKj = std::max(0.0f, params.ShellEnergyKj) * energyRatio;
    }
    return result;
}

void IssuePetCommand(PetAgentState& pet, PetCommand cmd, const Mathematics::Vector3& worldTarget)
{
    PetState next = pet.Mode;
    switch (cmd)
    {
    case PetCommand::FollowOwner:
        next = PetState::Follow;
        break;
    case PetCommand::StayHere:
        next = PetState::Stay;
        pet.Anchor = pet.Position;
        break;
    case PetCommand::FetchTarget:
        next = PetState::Fetch;
        pet.Anchor = worldTarget;
        pet.CarryingItem = false;
        break;
    case PetCommand::GuardArea:
        next = PetState::Guard;
        pet.Anchor = worldTarget;
        break;
    }
    if (next != pet.Mode)
    {
        pet.Mode = next;
        ++pet.TransitionCount;
    }
}

void StepPetAgent(PetAgentState& pet,
                  const Mathematics::Vector3& ownerPosition,
                  float moveSpeed,
                  float dt)
{
    const float maxStep = std::max(0.0f, moveSpeed) * std::max(0.0f, dt);
    auto moveToward = [&](const Mathematics::Vector3& target, float stopDist) {
        const Mathematics::Vector3 to = target - pet.Position;
        const float dist = to.Length();
        if (dist <= stopDist || maxStep <= 0.0f)
            return dist;
        const float step = std::min(maxStep, dist - stopDist);
        pet.Position = pet.Position + (to / dist) * step;
        return dist - step;
    };

    switch (pet.Mode)
    {
    case PetState::Follow:
        moveToward(ownerPosition, 1.5f);
        break;
    case PetState::Stay:
        break;
    case PetState::Fetch:
        if (!pet.CarryingItem)
        {
            if (moveToward(pet.Anchor, 0.35f) <= 0.4f)
                pet.CarryingItem = true;
        }
        else
        {
            if (moveToward(ownerPosition, 1.2f) <= 1.25f)
            {
                pet.CarryingItem = false;
                pet.Mode = PetState::Follow;
                ++pet.TransitionCount;
            }
        }
        break;
    case PetState::Guard:
        moveToward(pet.Anchor, 0.5f);
        break;
    }
}

std::string GenerateMarkovName(std::uint32_t seed, int minSyllables, int maxSyllables)
{
    static constexpr std::array<const char*, 12> kStartSyllables = {
        "al", "be", "ca", "da", "el", "fa", "ka", "li", "ma", "no", "ri", "va"
    };
    static constexpr std::array<const char*, 12> kMidSyllables = {
        "ra", "ne", "lo", "vi", "ta", "so", "me", "ri", "da", "ke", "na", "or"
    };
    static constexpr std::array<const char*, 10> kEndSyllables = {
        "en", "is", "or", "an", "el", "ia", "os", "um", "ar", "in"
    };

    std::uint32_t rng = seed;
    const int lo = std::clamp(minSyllables, 2, 5);
    const int hi = std::max(lo, std::clamp(maxSyllables, lo, 6));
    const int count = lo + static_cast<int>(Xorshift32(rng) % static_cast<std::uint32_t>(hi - lo + 1));

    std::string out = kStartSyllables[Xorshift32(rng) % kStartSyllables.size()];
    for (int i = 1; i < count - 1; ++i)
        out += kMidSyllables[Xorshift32(rng) % kMidSyllables.size()];
    out += kEndSyllables[Xorshift32(rng) % kEndSyllables.size()];

    if (!out.empty())
        out[0] = static_cast<char>(std::toupper(static_cast<unsigned char>(out[0])));
    return out;
}

std::vector<std::string> GenerateMarkovNameBatch(std::uint32_t seed, int count)
{
    std::vector<std::string> names;
    const int n = std::clamp(count, 1, 64);
    names.reserve(static_cast<std::size_t>(n));
    for (int i = 0; i < n; ++i)
        names.push_back(GenerateMarkovName(seed + static_cast<std::uint32_t>(i) * 2654435761u, 2, 4));
    return names;
}

PixelCreatureResult SynthesizePixelCreature(const PixelCreatureParams& params)
{
    PixelCreatureResult result;
    const int size = std::clamp(params.Size, 8, 32);
    const int halfW = (size + 1) / 2;
    std::uint32_t rng = params.GenomeSeed;

    std::vector<int> grid(static_cast<std::size_t>(size * size), 0); // 0 empty, 1 body, 2 accent, 3 outline
    const float cx = 0.5f * static_cast<float>(size - 1);
    const float cy = 0.5f * static_cast<float>(size - 1);

    for (int y = 1; y < size - 1; ++y)
    {
        for (int x = 1; x < halfW; ++x)
        {
            const float dx = (cx - static_cast<float>(x)) / std::max(1.0f, static_cast<float>(halfW));
            const float dy = (cy - static_cast<float>(y)) / std::max(1.0f, 0.5f * static_cast<float>(size));
            const float bias = std::max(0.0f, 1.0f - (dx * dx + dy * dy));
            const float roll = Unit01(rng);
            int cell = 0;
            if (roll < bias * 0.92f)
                cell = (roll < bias * 0.28f) ? 2 : 1;
            grid[static_cast<std::size_t>(y * size + x)] = cell;
            grid[static_cast<std::size_t>(y * size + (size - 1 - x))] = cell;
        }
    }

    // Morphological 4-connected outline pass.
    std::vector<int> finalGrid = grid;
    for (int y = 0; y < size; ++y)
    {
        for (int x = 0; x < size; ++x)
        {
            if (grid[static_cast<std::size_t>(y * size + x)] != 0)
                continue;
            const bool touches =
                (x > 0 && grid[static_cast<std::size_t>(y * size + x - 1)] > 0 && grid[static_cast<std::size_t>(y * size + x - 1)] < 3) ||
                (x + 1 < size && grid[static_cast<std::size_t>(y * size + x + 1)] > 0 && grid[static_cast<std::size_t>(y * size + x + 1)] < 3) ||
                (y > 0 && grid[static_cast<std::size_t>((y - 1) * size + x)] > 0 && grid[static_cast<std::size_t>((y - 1) * size + x)] < 3) ||
                (y + 1 < size && grid[static_cast<std::size_t>((y + 1) * size + x)] > 0 && grid[static_cast<std::size_t>((y + 1) * size + x)] < 3);
            if (touches)
                finalGrid[static_cast<std::size_t>(y * size + x)] = 3;
        }
    }

    result.Sprite = SimpleImage(size, size, ColorLinear(0.0f, 0.0f, 0.0f, 0.0f));
    for (int y = 0; y < size; ++y)
    {
        for (int x = 0; x < size; ++x)
        {
            const int v = finalGrid[static_cast<std::size_t>(y * size + x)];
            if (v == 1)
            {
                result.Sprite.At(x, y) = params.BodyColor;
                ++result.SolidPixels;
            }
            else if (v == 2)
            {
                result.Sprite.At(x, y) = params.AccentColor;
                ++result.SolidPixels;
            }
            else if (v == 3)
            {
                result.Sprite.At(x, y) = params.OutlineColor;
                ++result.OutlinePixels;
            }
        }
    }

    result.HorizontallySymmetric = true;
    for (int y = 0; y < size && result.HorizontallySymmetric; ++y)
    {
        for (int x = 0; x < halfW; ++x)
        {
            if (result.Sprite.At(x, y).a != result.Sprite.At(size - 1 - x, y).a)
            {
                result.HorizontallySymmetric = false;
                break;
            }
        }
    }
    return result;
}

float EvaluateAnemoneSdf(const Mathematics::Vector3& p, int tentacleCount, float radius, float height)
{
    const float r = std::max(0.05f, radius);
    const float h = std::max(0.05f, height);
    const float radial = std::hypot(p.x, p.z);
    const float angle = std::atan2(p.z, p.x);
    const int n = std::max(3, tentacleCount);
    const float lobe = 0.5f + 0.5f * std::cos(static_cast<float>(n) * angle);
    const float baseSphere = p.Length() - r * (0.68f + 0.32f * lobe);
    const float heightCap = std::fabs(p.y - 0.5f * h) - 0.5f * h;
    const float stemDist = radial - r * (0.45f + 0.25f * lobe * std::clamp(p.y / h, 0.0f, 1.0f));
    return std::max(std::min(baseSphere, stemDist), heightCap);
}

ReefOrganismResult GenerateReefOrganism(std::uint32_t seed, int coralIterations, int tentacleCount)
{
    ReefOrganismResult result;
    result.TentacleCount = std::max(3, tentacleCount);
    std::uint32_t rng = seed;
    const int maxDepth = std::clamp(coralIterations, 1, 5);

    std::vector<BranchSegment3D> frontier;
    frontier.push_back(BranchSegment3D{
        Mathematics::Vector3(0.0f, 0.0f, 0.0f),
        Mathematics::Vector3(0.0f, 0.42f, 0.0f),
        0.07f,
        0.048f,
        0
    });
    result.CoralBranches.push_back(frontier.front());

    for (int depth = 1; depth <= maxDepth; ++depth)
    {
        std::vector<BranchSegment3D> nextFrontier;
        for (const BranchSegment3D& parent : frontier)
        {
            const Mathematics::Vector3 parentDir = (parent.End - parent.Start).NormalizeOr(Mathematics::Vector3(0.0f, 1.0f, 0.0f));
            const int childCount = 2;
            for (int c = 0; c < childCount; ++c)
            {
                const float az = (c == 0 ? -1.0f : 1.0f) * (0.85f + 0.65f * Unit01(rng)) + static_cast<float>(depth) * 1.1f;
                const float spread = 0.42f + 0.20f * Unit01(rng);
                const Mathematics::Vector3 childDir = (parentDir * std::cos(spread) +
                    Mathematics::Vector3(std::cos(az), 0.25f, std::sin(az)) * std::sin(spread))
                    .NormalizeOr(Mathematics::Vector3(0.0f, 1.0f, 0.0f));
                const float len = (parent.End - parent.Start).Length() * 0.74f;
                const BranchSegment3D seg{
                    parent.End,
                    parent.End + childDir * len,
                    parent.EndRadius,
                    parent.EndRadius * 0.72f,
                    depth
                };
                result.CoralBranches.push_back(seg);
                nextFrontier.push_back(seg);
            }
        }
        frontier.swap(nextFrontier);
    }

    for (const BranchSegment3D& seg : result.CoralBranches)
    {
        const float len = (seg.End - seg.Start).Length();
        const float r1 = seg.StartRadius;
        const float r2 = seg.EndRadius;
        result.TotalBranchVolume += (kPi * len / 3.0f) * (r1 * r1 + r1 * r2 + r2 * r2);
        result.BoundingRadius = std::max(result.BoundingRadius, seg.End.Length() + seg.EndRadius);
    }

    result.CenterSdf = EvaluateAnemoneSdf(Mathematics::Vector3(0.0f, 0.2f, 0.0f), result.TentacleCount, 0.45f, 0.5f);
    result.ExteriorSdf = EvaluateAnemoneSdf(Mathematics::Vector3(2.5f, 0.2f, 0.0f), result.TentacleCount, 0.45f, 0.5f);
    return result;
}

ScriptExprPtr ScriptExpr::Int() { auto e = std::make_shared<ScriptExpr>(); e->Kind = ScriptExprKind::IntLit; return e; }
ScriptExprPtr ScriptExpr::Float() { auto e = std::make_shared<ScriptExpr>(); e->Kind = ScriptExprKind::FloatLit; return e; }
ScriptExprPtr ScriptExpr::Bool() { auto e = std::make_shared<ScriptExpr>(); e->Kind = ScriptExprKind::BoolLit; return e; }
ScriptExprPtr ScriptExpr::String() { auto e = std::make_shared<ScriptExpr>(); e->Kind = ScriptExprKind::StringLit; return e; }

ScriptExprPtr ScriptExpr::Var(std::string name)
{
    auto e = std::make_shared<ScriptExpr>();
    e->Kind = ScriptExprKind::Var;
    e->Text = std::move(name);
    return e;
}

ScriptExprPtr ScriptExpr::Lambda(std::string param, ScriptExprPtr body)
{
    auto e = std::make_shared<ScriptExpr>();
    e->Kind = ScriptExprKind::Lambda;
    e->Text = std::move(param);
    e->First = std::move(body);
    return e;
}

ScriptExprPtr ScriptExpr::App(ScriptExprPtr fn, ScriptExprPtr arg)
{
    auto e = std::make_shared<ScriptExpr>();
    e->Kind = ScriptExprKind::App;
    e->First = std::move(fn);
    e->Second = std::move(arg);
    return e;
}

ScriptExprPtr ScriptExpr::Let(std::string name, ScriptExprPtr value, ScriptExprPtr body)
{
    auto e = std::make_shared<ScriptExpr>();
    e->Kind = ScriptExprKind::Let;
    e->Text = std::move(name);
    e->First = std::move(value);
    e->Second = std::move(body);
    return e;
}

ScriptExprPtr ScriptExpr::If(ScriptExprPtr cond, ScriptExprPtr thenBranch, ScriptExprPtr elseBranch)
{
    auto e = std::make_shared<ScriptExpr>();
    e->Kind = ScriptExprKind::If;
    e->First = std::move(cond);
    e->Second = std::move(thenBranch);
    e->Third = std::move(elseBranch);
    return e;
}

ScriptExprPtr ScriptExpr::BinOp(std::string op, ScriptExprPtr lhs, ScriptExprPtr rhs)
{
    auto e = std::make_shared<ScriptExpr>();
    e->Kind = ScriptExprKind::BinOp;
    e->Text = std::move(op);
    e->First = std::move(lhs);
    e->Second = std::move(rhs);
    return e;
}

TypeInferenceResult InferScriptExpressionType(const ScriptExprPtr& expr)
{
    TypeInferenceResult result;
    TypeEnv env;
    Subst subst;
    HmTypePtr type;
    int nextVarId = 0;

    if (!AlgorithmW(expr, env, nextVarId, subst, type, result.ErrorMessage))
    {
        result.Success = false;
        return result;
    }

    const HmTypePtr resolved = ApplySubst(subst, type);
    FlatMap<int, std::string> names;
    result.InferredType = FormatType(resolved, names);
    result.Success = true;
    return result;
}

} // namespace GameEngine::SpecialtyShowcase
