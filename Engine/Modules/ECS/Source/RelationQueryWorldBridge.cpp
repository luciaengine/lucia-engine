#include "ECS/RelationQueryWorldBridge.h"

namespace GameEngine::ECS {

void RelationQueryWorldBridge::UnbindRelation(RelationId relation) {
    m_SyncCallbacks.Erase(relation);
    m_Table.ClearRelation(relation);
}

bool RelationQueryWorldBridge::AddEdge(RelationId relation, EntityHandle subject, EntityHandle object) {
    return m_Table.AddEdge(relation, subject, object);
}

bool RelationQueryWorldBridge::RemoveEdge(RelationId relation, EntityHandle subject, EntityHandle object) {
    return m_Table.RemoveEdge(relation, subject, object);
}

void RelationQueryWorldBridge::ClearRelation(RelationId relation) {
    m_Table.ClearRelation(relation);
}

void RelationQueryWorldBridge::ClearAll() {
    m_SyncCallbacks.Clear();
    m_Table.Clear();
    m_Scratch.Reset();
}

void RelationQueryWorldBridge::SyncFromWorld(World& world) {
    m_SyncCallbacks.ForEach([this, &world](RelationId relation, const RelationSyncCallback& callback) {
        callback(world, m_Table, relation);
    });
}

bool RelationQueryWorldBridge::SyncRelation(RelationId relation, World& world) {
    const RelationSyncCallback* callback = m_SyncCallbacks.Find(relation);
    if (!callback) {
        return false;
    }
    (*callback)(world, m_Table, relation);
    return true;
}

void RelationQueryWorldBridge::ReserveScratch(std::size_t maxDepth) {
    m_Scratch.Reserve(maxDepth);
}

std::size_t RelationQueryWorldBridge::ExecuteRaw(World& world,
                                                 const CompiledRelationQuery& query,
                                                 CompiledRelationQuery::MatchCallback callback,
                                                 void* userData,
                                                 bool syncFirst,
                                                 QueryStats* outStats) {
    if (syncFirst) {
        SyncFromWorld(world);
    }
    return query.ExecuteRaw(m_Table, m_Scratch, callback, userData, outStats);
}

std::size_t RelationQueryWorldBridge::ExecuteAll(World& world,
                                                 const CompiledRelationQuery& query,
                                                 std::vector<std::array<EntityHandle, kMaxQueryVariables>>& outMatches,
                                                 bool syncFirst,
                                                 QueryStats* outStats) {
    if (syncFirst) {
        SyncFromWorld(world);
    }
    return query.ExecuteAll(m_Table, m_Scratch, outMatches, outStats);
}

} // namespace GameEngine::ECS
