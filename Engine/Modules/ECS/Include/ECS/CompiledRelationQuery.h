#pragma once

#include "ECS/ECS.h"
#include "ECS/ECSTemplates.h"
#include "ECS/Entity.h"
#include "ECS/RelationIndex.h"
#include "Types/Types.h"

#include <array>
#include <cstddef>
#include <cstdint>
#include <initializer_list>
#include <limits>
#include <span>
#include <string>
#include <type_traits>
#include <vector>

namespace GameEngine::ECS {

/// Identifier for a directed entity relationship type (e.g., ParentOf, Targets, EquippedBy).
using RelationId = std::uint32_t;

/// Invalid sentinel for RelationId.
inline constexpr RelationId kInvalidRelationId = std::numeric_limits<RelationId>::max();

/// Zero-based index of a query variable (0..63).
using QueryVariable = std::uint8_t;

/// Maximum number of variables supported in a single CompiledRelationQuery.
/// Tracked via a 64-bit writtenVariableMask at compile time and during backtracking.
inline constexpr std::size_t kMaxQueryVariables = 64;

/// Operand inside a relationship query term: either a variable slot or a constant entity handle.
struct QueryTermOperand {
    enum class Kind : std::uint8_t {
        Variable,
        Constant
    };

    Kind OperandKind = Kind::Variable;
    QueryVariable VarIndex = 0;
    EntityHandle ConstantEntity{};

    static constexpr QueryTermOperand Variable(QueryVariable index) {
        QueryTermOperand operand;
        operand.OperandKind = Kind::Variable;
        operand.VarIndex = index;
        return operand;
    }

    static constexpr QueryTermOperand Constant(EntityHandle entity) {
        QueryTermOperand operand;
        operand.OperandKind = Kind::Constant;
        operand.ConstantEntity = entity;
        return operand;
    }

    constexpr bool IsVariable() const { return OperandKind == Kind::Variable; }
    constexpr bool IsConstant() const { return OperandKind == Kind::Constant; }
    constexpr QueryVariable VariableIndex() const { return VarIndex; }
    constexpr EntityHandle Entity() const { return ConstantEntity; }
};

/// Declarative relationship query term: (Relation, Subject, Object), optionally negated.
struct RelationQueryTerm {
    RelationId Relation = 0;
    QueryTermOperand Subject{};
    QueryTermOperand Object{};
    bool Negated = false;

    static constexpr RelationQueryTerm Match(RelationId relation, QueryTermOperand subject, QueryTermOperand object) {
        return RelationQueryTerm{relation, subject, object, false};
    }

    static constexpr RelationQueryTerm Exclude(RelationId relation, QueryTermOperand subject, QueryTermOperand object) {
        return RelationQueryTerm{relation, subject, object, true};
    }
};

/// Flat opcode produced by compiling declarative relationship terms into a linear program.
enum class QueryOp : std::uint8_t {
    TestBound,    ///< Both subject and object are known; check edge existence.
    ScanObjects,  ///< Subject is known, object is unbound; enumerate objects for (Relation, subject, ?).
    ScanSubjects, ///< Object is known, subject is unbound; enumerate subjects for (Relation, ?, object).
    ScanAll,      ///< Neither endpoint is known; enumerate all edges for Relation.
    NotExists,    ///< Negative existential check; fails if any matching edge exists.
    Yield         ///< Emit the current binding tuple to the caller callback.
};

/// Single compiled instruction in a flat CompiledRelationQuery program.
struct QueryInstruction {
    QueryOp Op = QueryOp::Yield;
    RelationId Relation = 0;
    bool SubjectIsConst = false;
    bool ObjectIsConst = false;
    bool SubjectWildcard = false;
    bool ObjectWildcard = false;
    bool RequireSameEntity = false;
    QueryVariable SubjectVar = 0;
    QueryVariable ObjectVar = 0;
    EntityHandle SubjectEntity{};
    EntityHandle ObjectEntity{};
};

/// Directed edge stored by IRelationStore / RelationTable.
struct RelationEdge {
    EntityHandle Subject{};
    EntityHandle Object{};

    friend constexpr bool operator==(const RelationEdge& a, const RelationEdge& b) {
        return a.Subject == b.Subject && a.Object == b.Object;
    }

    friend constexpr auto operator<=>(const RelationEdge& a, const RelationEdge& b) {
        if (a.Subject != b.Subject) {
            return a.Subject <=> b.Subject;
        }
        return a.Object <=> b.Object;
    }
};

/// Read-only view over directed entity relationships used by CompiledRelationQuery execution.
/// Returning spans over contiguous storage allows zero-allocation backtracking.
class IRelationStore {
  public:
    virtual ~IRelationStore() = default;

    /// Returns true if the directed edge (subject -> object) exists under `relation`.
    virtual bool Contains(RelationId relation, EntityHandle subject, EntityHandle object) const = 0;

    /// Returns all objects `o` such that (subject -> o) exists under `relation`.
    virtual std::span<const EntityHandle> GetObjects(RelationId relation, EntityHandle subject) const = 0;

    /// Returns all subjects `s` such that (s -> object) exists under `relation`.
    virtual std::span<const EntityHandle> GetSubjects(RelationId relation, EntityHandle object) const = 0;

    /// Returns all directed edges (subject, object) stored under `relation`.
    virtual std::span<const RelationEdge> GetAllEdges(RelationId relation) const = 0;
};

/// Indexed standalone edge table implementing IRelationStore.
/// Maintains sorted forward adjacency, reverse adjacency, and flat edge lists per relation
/// for deterministic iteration, O(log degree) membership tests, and zero-allocation scans.
/// Also provides adapters to populate relations from ECS::World / ECS::RelationIndex.
class RelationTable final : public IRelationStore {
  public:
    /// Inserts (subject -> object) under `relation`. Returns false if invalid or already present.
    bool AddEdge(RelationId relation, EntityHandle subject, EntityHandle object);

    /// Removes (subject -> object) under `relation`. Returns false if not found.
    bool RemoveEdge(RelationId relation, EntityHandle subject, EntityHandle object);

    /// Removes all edges stored under `relation`.
    void ClearRelation(RelationId relation);

    /// Removes all edges across all relations.
    void Clear();

    /// Returns the number of edges stored under `relation`.
    std::size_t EdgeCount(RelationId relation) const;

    /// Returns the total number of edges across all relations.
    std::size_t TotalEdgeCount() const;

    bool Contains(RelationId relation, EntityHandle subject, EntityHandle object) const override;
    std::span<const EntityHandle> GetObjects(RelationId relation, EntityHandle subject) const override;
    std::span<const EntityHandle> GetSubjects(RelationId relation, EntityHandle object) const override;
    std::span<const RelationEdge> GetAllEdges(RelationId relation) const override;

    /// Rebuilds `relation` directly from an ECS component holding a target EntityHandle member.
    /// Directed edge direction matches RelationIndex: (sourceEntity -> targetEntity).
    template <class Component, EntityHandle Component::*TargetMember>
    void PopulateFromComponent(RelationId relation, World& world) {
        ClearRelation(relation);
        Query<Read<Component>> query(&world);
        query.IncludeDisabled();
        query.Each([this, relation](EntityHandle source, const Component& component) {
            const EntityHandle target = component.*TargetMember;
            if (target.IsValid()) {
                AddEdge(relation, source, target);
            }
        });
    }

    /// Rebuilds `relation` by querying an existing RelationIndex over a known set of target entities.
    /// Directed edge direction matches RelationIndex: (sourceEntity -> targetEntity).
    template <class RelationTag, class Component, EntityHandle Component::*TargetMember>
    void PopulateFromRelationIndex(RelationId relation,
                                   World& world,
                                   RelationIndex<RelationTag, Component, TargetMember>& index,
                                   std::span<const EntityHandle> targets) {
        ClearRelation(relation);
        for (const EntityHandle target : targets) {
            if (!target.IsValid()) {
                continue;
            }
            const auto* sources = index.GetSources(world, target);
            if (!sources) {
                continue;
            }
            for (const EntityHandle source : *sources) {
                if (source.IsValid()) {
                    AddEdge(relation, source, target);
                }
            }
        }
    }

  private:
    struct RelationBucket {
        FastHashMap<EntityHandle, std::vector<EntityHandle>, EntityHandleHash> ObjectsBySubject;
        FastHashMap<EntityHandle, std::vector<EntityHandle>, EntityHandleHash> SubjectsByObject;
        std::vector<RelationEdge> AllEdges;
    };

    const RelationBucket* FindBucket(RelationId relation) const;
    RelationBucket& GetOrCreateBucket(RelationId relation);

    FastHashMap<RelationId, RelationBucket> m_Buckets;
};

/// Result metadata returned by CompiledRelationQuery::Compile.
struct QueryCompileResult {
    enum class Status : std::uint8_t {
        Ok,
        EmptyQuery,
        VariableOutOfRange,
        InvalidRelation
    };

    Status Code = Status::Ok;
    std::string ErrorMessage;

    constexpr bool Succeeded() const { return Code == Status::Ok; }
};

/// Diagnostic counters populated during query execution.
struct QueryStats {
    std::size_t InstructionsExecuted = 0;
    std::size_t Backtracks = 0;
    std::size_t ResultsYielded = 0;
    std::size_t MaxStackDepth = 0;
};

/// Compiled flat relationship query executed with an explicit backtracking choice-point stack.
class CompiledRelationQuery {
  public:
    struct ChoicePoint {
        std::uint32_t ProgramCounter = 0;
        std::uint32_t Cursor = 0;
        std::uint64_t SavedWrittenMask = 0;
        std::span<const EntityHandle> EntitySpan{};
        std::span<const RelationEdge> EdgeSpan{};
    };

    /// Reusable per-caller scratch memory. Call Reserve() before Execute() to guarantee
    /// zero heap allocations during query execution.
    struct ExecutionScratch {
        std::vector<ChoicePoint> ChoiceStack;
        std::array<EntityHandle, kMaxQueryVariables> Bindings{};

        void Reserve(std::size_t maxDepth) { ChoiceStack.reserve(maxDepth); }
        void Reset() { ChoiceStack.clear(); }
    };

    using MatchCallback = bool (*)(void* userData, std::span<const EntityHandle> bindings);

    /// Compiles declarative query terms into a linear QueryInstruction program.
    /// Uses a 64-bit writtenVariableMask at compile time to select TestBound, ScanObjects,
    /// ScanSubjects, ScanAll, or NotExists automatically.
    /// Negated terms whose referenced variables are not yet bound are deferred until those
    /// variables are written by positive terms; any variable still unbound at the end is
    /// evaluated as an existential wildcard inside NotExists.
    static CompiledRelationQuery Compile(std::span<const RelationQueryTerm> terms,
                                         QueryCompileResult* outResult = nullptr);

    /// Compiles from an initializer list convenience overload.
    static CompiledRelationQuery Compile(std::initializer_list<RelationQueryTerm> terms,
                                         QueryCompileResult* outResult = nullptr);

    bool IsValid() const { return m_Valid; }
    std::uint64_t GetUsedVariableMask() const { return m_UsedVariableMask; }
    std::uint64_t GetBoundVariableMask() const { return m_BoundVariableMask; }
    std::uint32_t GetVariableSlotCount() const { return m_VariableSlotCount; }
    std::span<const QueryInstruction> GetInstructions() const { return m_Instructions; }

    /// Low-level execution entry point with zero std::function overhead.
    /// Each match invokes `callback(userData, bindings.subspan(0, GetVariableSlotCount()))`.
    /// Returning false from `callback` stops execution early.
    std::size_t ExecuteRaw(const IRelationStore& store,
                           ExecutionScratch& scratch,
                           MatchCallback callback,
                           void* userData,
                           QueryStats* outStats = nullptr) const;

    /// Executes the query, invoking `onMatch(std::span<const EntityHandle>)` for each match.
    /// `onMatch` may return bool (false stops iteration early) or void.
    template <typename Callback>
    std::size_t Execute(const IRelationStore& store,
                        ExecutionScratch& scratch,
                        Callback&& onMatch,
                        QueryStats* outStats = nullptr) const {
        using Decayed = std::decay_t<Callback>;
        auto trampoline = [](void* userData, std::span<const EntityHandle> bindings) -> bool {
            auto* fn = static_cast<Decayed*>(userData);
            if constexpr (std::is_same_v<std::invoke_result_t<Decayed&, std::span<const EntityHandle>>, bool>) {
                return (*fn)(bindings);
            } else {
                (*fn)(bindings);
                return true;
            }
        };
        return ExecuteRaw(store, scratch, trampoline, &onMatch, outStats);
    }

    /// Executes the query and collects full binding snapshots into `outMatches`.
    std::size_t ExecuteAll(const IRelationStore& store,
                           ExecutionScratch& scratch,
                           std::vector<std::array<EntityHandle, kMaxQueryVariables>>& outMatches,
                           QueryStats* outStats = nullptr) const;

  private:
    std::vector<QueryInstruction> m_Instructions;
    std::uint64_t m_UsedVariableMask = 0;
    std::uint64_t m_BoundVariableMask = 0;
    std::uint32_t m_VariableSlotCount = 0;
    bool m_Valid = false;
};

} // namespace GameEngine::ECS
