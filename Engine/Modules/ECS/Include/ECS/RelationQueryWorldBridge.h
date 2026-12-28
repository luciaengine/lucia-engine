#pragma once

#include "ECS/CompiledRelationQuery.h"
#include "ECS/Entity.h"
#include "ECS/RelationIndex.h"
#include "ECS/World.h"
#include "Types/FlatMap.h"

#include <array>
#include <cstddef>
#include <functional>
#include <span>
#include <type_traits>
#include <utility>
#include <vector>

namespace GameEngine::ECS {

/// Live ECS::World adapter for CompiledRelationQuery.
/// Binds component-based entity-handle relations and optional manual edges into a reusable
/// RelationTable + ExecutionScratch so compiled queries evaluate cleanly over live world state.
class RelationQueryWorldBridge {
  public:
    using RelationSyncCallback = std::function<void(World& world, RelationTable& table, RelationId relation)>;

    /// Binds `relation` to an ECS component holding a target EntityHandle member.
    /// Edge direction matches RelationIndex: (sourceEntity -> targetEntity).
    /// Dead target handles are filtered out during synchronization.
    template <class Component, EntityHandle Component::*TargetMember>
    void BindComponentRelation(RelationId relation, bool includeDisabled = true) {
        m_SyncCallbacks.InsertOrAssign(
            relation,
            [includeDisabled](World& world, RelationTable& table, RelationId rel) {
                table.ClearRelation(rel);
                Query<Read<Component>> query(&world);
                if (includeDisabled) {
                    query.IncludeDisabled();
                }
                query.Each([&world, &table, rel](EntityHandle source, const Component& component) {
                    const EntityHandle target = component.*TargetMember;
                    if (target.IsValid() && world.IsValid(target)) {
                        table.AddEdge(rel, source, target);
                    }
                });
            });
    }

    /// Removes a previously bound sync callback for `relation` and clears its edges.
    void UnbindRelation(RelationId relation);

    /// Synchronizes `relation` directly from an existing RelationIndex over `targets`.
    template <class RelationTag, class Component, EntityHandle Component::*TargetMember>
    void SyncFromRelationIndex(RelationId relation,
                               World& world,
                               RelationIndex<RelationTag, Component, TargetMember>& index,
                               std::span<const EntityHandle> targets) {
        m_Table.ClearRelation(relation);
        for (const EntityHandle target : targets) {
            if (!target.IsValid() || !world.IsValid(target)) {
                continue;
            }
            const auto* sources = index.GetSources(world, target);
            if (!sources) {
                continue;
            }
            for (const EntityHandle source : *sources) {
                if (source.IsValid() && world.IsValid(source)) {
                    m_Table.AddEdge(relation, source, target);
                }
            }
        }
    }

    /// Adds or removes manual edges for ad-hoc or non-component relations.
    bool AddEdge(RelationId relation, EntityHandle subject, EntityHandle object);
    bool RemoveEdge(RelationId relation, EntityHandle subject, EntityHandle object);
    void ClearRelation(RelationId relation);
    void ClearAll();

    /// Refreshes all bound component relations from live `world` entities.
    void SyncFromWorld(World& world);

    /// Refreshes a single bound component relation from live `world` entities.
    /// Returns false if no sync callback is bound for `relation`.
    bool SyncRelation(RelationId relation, World& world);

    /// Pre-allocates the reusable backtracking choice-point stack.
    void ReserveScratch(std::size_t maxDepth);

    /// Executes `query` against the live table, syncing bound relations first when `syncFirst` is true.
    std::size_t ExecuteRaw(World& world,
                           const CompiledRelationQuery& query,
                           CompiledRelationQuery::MatchCallback callback,
                           void* userData,
                           bool syncFirst = true,
                           QueryStats* outStats = nullptr);

    /// Executes `query`, invoking `onMatch(std::span<const EntityHandle>)` for each match.
    template <typename Callback>
    std::size_t Execute(World& world,
                        const CompiledRelationQuery& query,
                        Callback&& onMatch,
                        bool syncFirst = true,
                        QueryStats* outStats = nullptr) {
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
        return ExecuteRaw(world, query, trampoline, &onMatch, syncFirst, outStats);
    }

    /// Executes `query` and collects full binding snapshots into `outMatches`.
    std::size_t ExecuteAll(World& world,
                           const CompiledRelationQuery& query,
                           std::vector<std::array<EntityHandle, kMaxQueryVariables>>& outMatches,
                           bool syncFirst = true,
                           QueryStats* outStats = nullptr);

    const RelationTable& GetTable() const { return m_Table; }
    RelationTable& GetTable() { return m_Table; }

    std::size_t EdgeCount(RelationId relation) const { return m_Table.EdgeCount(relation); }
    std::size_t TotalEdgeCount() const { return m_Table.TotalEdgeCount(); }

  private:
    RelationTable m_Table;
    CompiledRelationQuery::ExecutionScratch m_Scratch;
    FlatMap<RelationId, RelationSyncCallback> m_SyncCallbacks;
};

} // namespace GameEngine::ECS
