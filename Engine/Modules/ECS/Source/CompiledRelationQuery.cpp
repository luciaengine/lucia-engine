#include "ECS/CompiledRelationQuery.h"

#include <algorithm>
#include <cassert>

namespace GameEngine::ECS {

namespace {

bool InsertSortedUnique(std::vector<EntityHandle>& values, EntityHandle handle) {
    auto it = std::lower_bound(values.begin(), values.end(), handle);
    if (it != values.end() && *it == handle) {
        return false;
    }
    values.insert(it, handle);
    return true;
}

bool EraseSorted(std::vector<EntityHandle>& values, EntityHandle handle) {
    auto it = std::lower_bound(values.begin(), values.end(), handle);
    if (it == values.end() || *it != handle) {
        return false;
    }
    values.erase(it);
    return true;
}

bool ContainsSorted(const std::vector<EntityHandle>& values, EntityHandle handle) {
    return std::binary_search(values.begin(), values.end(), handle);
}

bool InsertEdgeSortedUnique(std::vector<RelationEdge>& edges, RelationEdge edge) {
    auto it = std::lower_bound(edges.begin(), edges.end(), edge);
    if (it != edges.end() && *it == edge) {
        return false;
    }
    edges.insert(it, edge);
    return true;
}

bool EraseEdgeSorted(std::vector<RelationEdge>& edges, RelationEdge edge) {
    auto it = std::lower_bound(edges.begin(), edges.end(), edge);
    if (it == edges.end() || *it != edge) {
        return false;
    }
    edges.erase(it);
    return true;
}

constexpr std::uint64_t VarBit(QueryVariable index) {
    return std::uint64_t{1} << index;
}

bool IsOperandReady(const QueryTermOperand& operand, std::uint64_t writtenMask) {
    return operand.IsConstant() || ((writtenMask & VarBit(operand.VariableIndex())) != 0);
}

QueryInstruction BuildNegatedInstruction(const RelationQueryTerm& term, std::uint64_t writtenMask) {
    QueryInstruction inst;
    inst.Op = QueryOp::NotExists;
    inst.Relation = term.Relation;

    if (term.Subject.IsConstant()) {
        inst.SubjectIsConst = true;
        inst.SubjectEntity = term.Subject.Entity();
    } else {
        inst.SubjectVar = term.Subject.VariableIndex();
        inst.SubjectWildcard = (writtenMask & VarBit(inst.SubjectVar)) == 0;
    }

    if (term.Object.IsConstant()) {
        inst.ObjectIsConst = true;
        inst.ObjectEntity = term.Object.Entity();
    } else {
        inst.ObjectVar = term.Object.VariableIndex();
        inst.ObjectWildcard = (writtenMask & VarBit(inst.ObjectVar)) == 0;
    }

    if (inst.SubjectWildcard && inst.ObjectWildcard && inst.SubjectVar == inst.ObjectVar) {
        inst.RequireSameEntity = true;
    }

    return inst;
}

void FlushReadyNegations(std::vector<RelationQueryTerm>& deferredNegations,
                         std::vector<QueryInstruction>& instructions,
                         std::uint64_t writtenMask) {
    std::size_t writeIndex = 0;
    for (std::size_t i = 0; i < deferredNegations.size(); ++i) {
        const RelationQueryTerm& term = deferredNegations[i];
        if (IsOperandReady(term.Subject, writtenMask) && IsOperandReady(term.Object, writtenMask)) {
            instructions.push_back(BuildNegatedInstruction(term, writtenMask));
        } else {
            deferredNegations[writeIndex++] = term;
        }
    }
    deferredNegations.resize(writeIndex);
}

void SetCompileError(QueryCompileResult* outResult, QueryCompileResult::Status status, std::string message) {
    if (!outResult) {
        return;
    }
    outResult->Code = status;
    outResult->ErrorMessage = std::move(message);
}

EntityHandle ResolveEndpoint(bool isConst,
                           EntityHandle constEntity,
                           QueryVariable varIndex,
                           const std::array<EntityHandle, kMaxQueryVariables>& bindings) {
    return isConst ? constEntity : bindings[varIndex];
}

bool HasSelfLoop(std::span<const RelationEdge> edges) {
    for (const RelationEdge& edge : edges) {
        if (edge.Subject == edge.Object) {
            return true;
        }
    }
    return false;
}

} // namespace

// ----------------------------------------------------------------------------
// RelationTable
// ----------------------------------------------------------------------------

const RelationTable::RelationBucket* RelationTable::FindBucket(RelationId relation) const {
    auto it = m_Buckets.find(relation);
    return it != m_Buckets.end() ? &it->second : nullptr;
}

RelationTable::RelationBucket& RelationTable::GetOrCreateBucket(RelationId relation) {
    return m_Buckets[relation];
}

bool RelationTable::AddEdge(RelationId relation, EntityHandle subject, EntityHandle object) {
    if (relation == kInvalidRelationId || !subject.IsValid() || !object.IsValid()) {
        return false;
    }

    RelationBucket& bucket = GetOrCreateBucket(relation);
    const RelationEdge edge{subject, object};
    if (!InsertEdgeSortedUnique(bucket.AllEdges, edge)) {
        return false;
    }

    InsertSortedUnique(bucket.ObjectsBySubject[subject], object);
    InsertSortedUnique(bucket.SubjectsByObject[object], subject);
    return true;
}

bool RelationTable::RemoveEdge(RelationId relation, EntityHandle subject, EntityHandle object) {
    auto bucketIt = m_Buckets.find(relation);
    if (bucketIt == m_Buckets.end()) {
        return false;
    }

    RelationBucket& bucket = bucketIt->second;
    const RelationEdge edge{subject, object};
    if (!EraseEdgeSorted(bucket.AllEdges, edge)) {
        return false;
    }

    if (auto objIt = bucket.ObjectsBySubject.find(subject); objIt != bucket.ObjectsBySubject.end()) {
        EraseSorted(objIt->second, object);
        if (objIt->second.empty()) {
            bucket.ObjectsBySubject.erase(objIt);
        }
    }

    if (auto subjIt = bucket.SubjectsByObject.find(object); subjIt != bucket.SubjectsByObject.end()) {
        EraseSorted(subjIt->second, subject);
        if (subjIt->second.empty()) {
            bucket.SubjectsByObject.erase(subjIt);
        }
    }

    if (bucket.AllEdges.empty()) {
        m_Buckets.erase(bucketIt);
    }
    return true;
}

void RelationTable::ClearRelation(RelationId relation) {
    m_Buckets.erase(relation);
}

void RelationTable::Clear() {
    m_Buckets.clear();
}

std::size_t RelationTable::EdgeCount(RelationId relation) const {
    const RelationBucket* bucket = FindBucket(relation);
    return bucket ? bucket->AllEdges.size() : 0u;
}

std::size_t RelationTable::TotalEdgeCount() const {
    std::size_t total = 0;
    for (const auto& [relation, bucket] : m_Buckets) {
        (void)relation;
        total += bucket.AllEdges.size();
    }
    return total;
}

bool RelationTable::Contains(RelationId relation, EntityHandle subject, EntityHandle object) const {
    const RelationBucket* bucket = FindBucket(relation);
    if (!bucket) {
        return false;
    }

    const auto objIt = bucket->ObjectsBySubject.find(subject);
    if (objIt == bucket->ObjectsBySubject.end()) {
        return false;
    }
    const auto subjIt = bucket->SubjectsByObject.find(object);
    if (subjIt == bucket->SubjectsByObject.end()) {
        return false;
    }

    if (objIt->second.size() <= subjIt->second.size()) {
        return ContainsSorted(objIt->second, object);
    }
    return ContainsSorted(subjIt->second, subject);
}

std::span<const EntityHandle> RelationTable::GetObjects(RelationId relation, EntityHandle subject) const {
    const RelationBucket* bucket = FindBucket(relation);
    if (!bucket) {
        return {};
    }
    const auto it = bucket->ObjectsBySubject.find(subject);
    if (it == bucket->ObjectsBySubject.end()) {
        return {};
    }
    return it->second;
}

std::span<const EntityHandle> RelationTable::GetSubjects(RelationId relation, EntityHandle object) const {
    const RelationBucket* bucket = FindBucket(relation);
    if (!bucket) {
        return {};
    }
    const auto it = bucket->SubjectsByObject.find(object);
    if (it == bucket->SubjectsByObject.end()) {
        return {};
    }
    return it->second;
}

std::span<const RelationEdge> RelationTable::GetAllEdges(RelationId relation) const {
    const RelationBucket* bucket = FindBucket(relation);
    if (!bucket) {
        return {};
    }
    return bucket->AllEdges;
}

// ----------------------------------------------------------------------------
// CompiledRelationQuery
// ----------------------------------------------------------------------------

CompiledRelationQuery CompiledRelationQuery::Compile(std::span<const RelationQueryTerm> terms,
                                                     QueryCompileResult* outResult) {
    CompiledRelationQuery program;

    if (terms.empty()) {
        SetCompileError(outResult, QueryCompileResult::Status::EmptyQuery, "Relationship query has no terms.");
        return program;
    }

    std::uint64_t usedVariableMask = 0;
    std::uint64_t writtenVariableMask = 0;
    std::uint32_t variableSlotCount = 0;

    for (const RelationQueryTerm& term : terms) {
        if (term.Relation == kInvalidRelationId) {
            SetCompileError(outResult, QueryCompileResult::Status::InvalidRelation, "Term uses kInvalidRelationId.");
            return program;
        }
        if (term.Subject.IsVariable()) {
            const QueryVariable var = term.Subject.VariableIndex();
            if (var >= kMaxQueryVariables) {
                SetCompileError(outResult,
                                QueryCompileResult::Status::VariableOutOfRange,
                                "Subject variable index exceeds kMaxQueryVariables (64).");
                return program;
            }
            usedVariableMask |= VarBit(var);
            variableSlotCount = std::max(variableSlotCount, static_cast<std::uint32_t>(var) + 1u);
        }
        if (term.Object.IsVariable()) {
            const QueryVariable var = term.Object.VariableIndex();
            if (var >= kMaxQueryVariables) {
                SetCompileError(outResult,
                                QueryCompileResult::Status::VariableOutOfRange,
                                "Object variable index exceeds kMaxQueryVariables (64).");
                return program;
            }
            usedVariableMask |= VarBit(var);
            variableSlotCount = std::max(variableSlotCount, static_cast<std::uint32_t>(var) + 1u);
        }
    }

    program.m_Instructions.reserve(terms.size() + 1u);
    std::vector<RelationQueryTerm> deferredNegations;

    for (const RelationQueryTerm& term : terms) {
        if (term.Negated) {
            if (IsOperandReady(term.Subject, writtenVariableMask) && IsOperandReady(term.Object, writtenVariableMask)) {
                program.m_Instructions.push_back(BuildNegatedInstruction(term, writtenVariableMask));
            } else {
                deferredNegations.push_back(term);
            }
            continue;
        }

        const bool subjectKnown = IsOperandReady(term.Subject, writtenVariableMask);
        const bool objectKnown = IsOperandReady(term.Object, writtenVariableMask);

        QueryInstruction inst;
        inst.Relation = term.Relation;
        inst.SubjectIsConst = term.Subject.IsConstant();
        inst.ObjectIsConst = term.Object.IsConstant();
        inst.SubjectVar = term.Subject.IsVariable() ? term.Subject.VariableIndex() : 0;
        inst.ObjectVar = term.Object.IsVariable() ? term.Object.VariableIndex() : 0;
        inst.SubjectEntity = term.Subject.IsConstant() ? term.Subject.Entity() : EntityHandle{};
        inst.ObjectEntity = term.Object.IsConstant() ? term.Object.Entity() : EntityHandle{};

        if (subjectKnown && objectKnown) {
            inst.Op = QueryOp::TestBound;
        } else if (subjectKnown) {
            inst.Op = QueryOp::ScanObjects;
            writtenVariableMask |= VarBit(inst.ObjectVar);
        } else if (objectKnown) {
            inst.Op = QueryOp::ScanSubjects;
            writtenVariableMask |= VarBit(inst.SubjectVar);
        } else {
            inst.Op = QueryOp::ScanAll;
            if (inst.SubjectVar == inst.ObjectVar) {
                inst.RequireSameEntity = true;
            }
            writtenVariableMask |= VarBit(inst.SubjectVar);
            writtenVariableMask |= VarBit(inst.ObjectVar);
        }

        program.m_Instructions.push_back(inst);

        if (!deferredNegations.empty()) {
            FlushReadyNegations(deferredNegations, program.m_Instructions, writtenVariableMask);
        }
    }

    // Any remaining negated terms contain at least one variable never bound by a positive term;
    // those unbound slots are compiled as existential wildcards.
    for (const RelationQueryTerm& term : deferredNegations) {
        program.m_Instructions.push_back(BuildNegatedInstruction(term, writtenVariableMask));
    }

    QueryInstruction yieldInst;
    yieldInst.Op = QueryOp::Yield;
    program.m_Instructions.push_back(yieldInst);

    program.m_UsedVariableMask = usedVariableMask;
    program.m_BoundVariableMask = writtenVariableMask;
    program.m_VariableSlotCount = variableSlotCount;
    program.m_Valid = true;
    SetCompileError(outResult, QueryCompileResult::Status::Ok, {});
    return program;
}

CompiledRelationQuery CompiledRelationQuery::Compile(std::initializer_list<RelationQueryTerm> terms,
                                                     QueryCompileResult* outResult) {
    return Compile(std::span<const RelationQueryTerm>(terms.begin(), terms.size()), outResult);
}

std::size_t CompiledRelationQuery::ExecuteRaw(const IRelationStore& store,
                                              ExecutionScratch& scratch,
                                              MatchCallback callback,
                                              void* userData,
                                              QueryStats* outStats) const {
    QueryStats localStats;
    if (!m_Valid || m_Instructions.empty()) {
        if (outStats) {
            *outStats = localStats;
        }
        return 0;
    }

    scratch.ChoiceStack.clear();
    for (std::uint32_t slot = 0; slot < m_VariableSlotCount; ++slot) {
        scratch.Bindings[slot] = EntityHandle{};
    }

    std::uint32_t pc = 0;
    std::uint64_t writtenMask = 0;
    std::size_t resultCount = 0;
    bool backtracking = false;

    const auto finish = [&]() {
        if (outStats) {
            *outStats = localStats;
        }
        return resultCount;
    };

    for (;;) {
        if (backtracking) {
            backtracking = false;
            while (!scratch.ChoiceStack.empty()) {
                ChoicePoint& cp = scratch.ChoiceStack.back();
                const QueryInstruction& choiceInst = m_Instructions[cp.ProgramCounter];
                ++localStats.Backtracks;

                if (choiceInst.Op == QueryOp::ScanObjects) {
                    if (cp.Cursor < cp.EntitySpan.size()) {
                        const EntityHandle candidate = cp.EntitySpan[cp.Cursor++];
                        scratch.Bindings[choiceInst.ObjectVar] = candidate;
                        writtenMask = cp.SavedWrittenMask | VarBit(choiceInst.ObjectVar);
                        pc = cp.ProgramCounter + 1u;
                        if (cp.Cursor >= cp.EntitySpan.size()) {
                            scratch.ChoiceStack.pop_back();
                        }
                        goto dispatch;
                    }
                    scratch.ChoiceStack.pop_back();
                    continue;
                }

                if (choiceInst.Op == QueryOp::ScanSubjects) {
                    if (cp.Cursor < cp.EntitySpan.size()) {
                        const EntityHandle candidate = cp.EntitySpan[cp.Cursor++];
                        scratch.Bindings[choiceInst.SubjectVar] = candidate;
                        writtenMask = cp.SavedWrittenMask | VarBit(choiceInst.SubjectVar);
                        pc = cp.ProgramCounter + 1u;
                        if (cp.Cursor >= cp.EntitySpan.size()) {
                            scratch.ChoiceStack.pop_back();
                        }
                        goto dispatch;
                    }
                    scratch.ChoiceStack.pop_back();
                    continue;
                }

                if (choiceInst.Op == QueryOp::ScanAll) {
                    bool found = false;
                    while (cp.Cursor < cp.EdgeSpan.size()) {
                        const RelationEdge edge = cp.EdgeSpan[cp.Cursor++];
                        if (choiceInst.RequireSameEntity && edge.Subject != edge.Object) {
                            continue;
                        }
                        scratch.Bindings[choiceInst.SubjectVar] = edge.Subject;
                        scratch.Bindings[choiceInst.ObjectVar] = edge.Object;
                        writtenMask = cp.SavedWrittenMask | VarBit(choiceInst.SubjectVar) | VarBit(choiceInst.ObjectVar);
                        pc = cp.ProgramCounter + 1u;
                        found = true;
                        break;
                    }
                    if (found) {
                        if (cp.Cursor >= cp.EdgeSpan.size()) {
                            scratch.ChoiceStack.pop_back();
                        }
                        goto dispatch;
                    }
                    scratch.ChoiceStack.pop_back();
                    continue;
                }

                scratch.ChoiceStack.pop_back();
            }

            return finish();
        }

    dispatch:
        const QueryInstruction& inst = m_Instructions[pc];
        ++localStats.InstructionsExecuted;

        switch (inst.Op) {
            case QueryOp::TestBound: {
                const EntityHandle subject =
                    ResolveEndpoint(inst.SubjectIsConst, inst.SubjectEntity, inst.SubjectVar, scratch.Bindings);
                const EntityHandle object =
                    ResolveEndpoint(inst.ObjectIsConst, inst.ObjectEntity, inst.ObjectVar, scratch.Bindings);
                if (store.Contains(inst.Relation, subject, object)) {
                    ++pc;
                } else {
                    backtracking = true;
                }
                break;
            }

            case QueryOp::ScanObjects: {
                const EntityHandle subject =
                    ResolveEndpoint(inst.SubjectIsConst, inst.SubjectEntity, inst.SubjectVar, scratch.Bindings);
                const std::span<const EntityHandle> objects = store.GetObjects(inst.Relation, subject);
                if (objects.empty()) {
                    backtracking = true;
                    break;
                }
                const std::uint64_t savedMask = writtenMask;
                scratch.Bindings[inst.ObjectVar] = objects[0];
                writtenMask = savedMask | VarBit(inst.ObjectVar);
                if (objects.size() > 1u) {
                    ChoicePoint cp;
                    cp.ProgramCounter = pc;
                    cp.Cursor = 1u;
                    cp.SavedWrittenMask = savedMask;
                    cp.EntitySpan = objects;
                    scratch.ChoiceStack.push_back(cp);
                    localStats.MaxStackDepth = std::max(localStats.MaxStackDepth, scratch.ChoiceStack.size());
                }
                ++pc;
                break;
            }

            case QueryOp::ScanSubjects: {
                const EntityHandle object =
                    ResolveEndpoint(inst.ObjectIsConst, inst.ObjectEntity, inst.ObjectVar, scratch.Bindings);
                const std::span<const EntityHandle> subjects = store.GetSubjects(inst.Relation, object);
                if (subjects.empty()) {
                    backtracking = true;
                    break;
                }
                const std::uint64_t savedMask = writtenMask;
                scratch.Bindings[inst.SubjectVar] = subjects[0];
                writtenMask = savedMask | VarBit(inst.SubjectVar);
                if (subjects.size() > 1u) {
                    ChoicePoint cp;
                    cp.ProgramCounter = pc;
                    cp.Cursor = 1u;
                    cp.SavedWrittenMask = savedMask;
                    cp.EntitySpan = subjects;
                    scratch.ChoiceStack.push_back(cp);
                    localStats.MaxStackDepth = std::max(localStats.MaxStackDepth, scratch.ChoiceStack.size());
                }
                ++pc;
                break;
            }

            case QueryOp::ScanAll: {
                const std::span<const RelationEdge> edges = store.GetAllEdges(inst.Relation);
                std::size_t firstIndex = 0;
                while (firstIndex < edges.size()) {
                    if (!inst.RequireSameEntity || edges[firstIndex].Subject == edges[firstIndex].Object) {
                        break;
                    }
                    ++firstIndex;
                }
                if (firstIndex >= edges.size()) {
                    backtracking = true;
                    break;
                }
                const std::uint64_t savedMask = writtenMask;
                const RelationEdge firstEdge = edges[firstIndex];
                scratch.Bindings[inst.SubjectVar] = firstEdge.Subject;
                scratch.Bindings[inst.ObjectVar] = firstEdge.Object;
                writtenMask = savedMask | VarBit(inst.SubjectVar) | VarBit(inst.ObjectVar);
                if (firstIndex + 1u < edges.size()) {
                    ChoicePoint cp;
                    cp.ProgramCounter = pc;
                    cp.Cursor = static_cast<std::uint32_t>(firstIndex + 1u);
                    cp.SavedWrittenMask = savedMask;
                    cp.EdgeSpan = edges;
                    scratch.ChoiceStack.push_back(cp);
                    localStats.MaxStackDepth = std::max(localStats.MaxStackDepth, scratch.ChoiceStack.size());
                }
                ++pc;
                break;
            }

            case QueryOp::NotExists: {
                bool exists = false;
                if (!inst.SubjectWildcard && !inst.ObjectWildcard) {
                    const EntityHandle subject =
                        ResolveEndpoint(inst.SubjectIsConst, inst.SubjectEntity, inst.SubjectVar, scratch.Bindings);
                    const EntityHandle object =
                        ResolveEndpoint(inst.ObjectIsConst, inst.ObjectEntity, inst.ObjectVar, scratch.Bindings);
                    exists = store.Contains(inst.Relation, subject, object);
                } else if (!inst.SubjectWildcard && inst.ObjectWildcard) {
                    const EntityHandle subject =
                        ResolveEndpoint(inst.SubjectIsConst, inst.SubjectEntity, inst.SubjectVar, scratch.Bindings);
                    exists = !store.GetObjects(inst.Relation, subject).empty();
                } else if (inst.SubjectWildcard && !inst.ObjectWildcard) {
                    const EntityHandle object =
                        ResolveEndpoint(inst.ObjectIsConst, inst.ObjectEntity, inst.ObjectVar, scratch.Bindings);
                    exists = !store.GetSubjects(inst.Relation, object).empty();
                } else {
                    const std::span<const RelationEdge> edges = store.GetAllEdges(inst.Relation);
                    exists = inst.RequireSameEntity ? HasSelfLoop(edges) : !edges.empty();
                }

                if (!exists) {
                    ++pc;
                } else {
                    backtracking = true;
                }
                break;
            }

            case QueryOp::Yield: {
                ++resultCount;
                ++localStats.ResultsYielded;
                if (callback) {
                    const std::span<const EntityHandle> tuple(scratch.Bindings.data(), m_VariableSlotCount);
                    if (!callback(userData, tuple)) {
                        return finish();
                    }
                }
                backtracking = true;
                break;
            }
        }
    }
}

std::size_t CompiledRelationQuery::ExecuteAll(const IRelationStore& store,
                                              ExecutionScratch& scratch,
                                              std::vector<std::array<EntityHandle, kMaxQueryVariables>>& outMatches,
                                              QueryStats* outStats) const {
    outMatches.clear();
    return Execute(
        store,
        scratch,
        [&outMatches](std::span<const EntityHandle> bindings) {
            std::array<EntityHandle, kMaxQueryVariables> row{};
            std::copy(bindings.begin(), bindings.end(), row.begin());
            outMatches.push_back(row);
        },
        outStats);
}

} // namespace GameEngine::ECS
