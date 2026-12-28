#include "ECS/CompiledRelationQuery.h"
#include "ECS/RelationQueryWorldBridge.h"
#include "ECS/ECSTemplates.h"
#include "ECS/Entity.h"
#include "ECS/RelationIndex.h"
#include "ECS/World.h"
#include "Memory/AllocationCountScope.h"

#include <gtest/gtest.h>

#include <algorithm>
#include <array>
#include <cstdint>
#include <set>
#include <utility>
#include <vector>

namespace {

using GameEngine::ECS::CompiledRelationQuery;
using GameEngine::ECS::EntityHandle;
using GameEngine::ECS::kInvalidRelationId;
using GameEngine::ECS::kMaxQueryVariables;
using GameEngine::ECS::QueryCompileResult;
using GameEngine::ECS::QueryOp;
using GameEngine::ECS::QueryStats;
using GameEngine::ECS::QueryTermOperand;
using GameEngine::ECS::QueryVariable;
using GameEngine::ECS::RelationId;
using GameEngine::ECS::RelationIndex;
using GameEngine::ECS::RelationQueryTerm;
using GameEngine::ECS::RelationTable;
using GameEngine::ECS::World;

constexpr RelationId kParentOf = 1;
constexpr RelationId kLikes = 2;
constexpr RelationId kHostileTo = 3;
constexpr RelationId kEquippedBy = 4;
constexpr RelationId kBlocked = 5;

constexpr EntityHandle MakeEntity(std::uint32_t index, std::uint32_t version = 1) {
    return EntityHandle{index, version};
}

struct TestParentTag {};

struct TestParentLink {
    EntityHandle Target{};
};

} // namespace

TEST(CompiledRelationQuery, CompilesExpectedOpcodesFromWrittenVariableMask) {
    const EntityHandle root = MakeEntity(1);
    const EntityHandle target = MakeEntity(2);

    QueryCompileResult result;
    const CompiledRelationQuery program = CompiledRelationQuery::Compile(
        {
            // Subject constant, object var 0 unbound -> ScanObjects (writes var 0)
            RelationQueryTerm::Match(kParentOf, QueryTermOperand::Constant(root), QueryTermOperand::Variable(0)),
            // Subject var 1 unbound, object var 0 bound -> ScanSubjects (writes var 1)
            RelationQueryTerm::Match(kLikes, QueryTermOperand::Variable(1), QueryTermOperand::Variable(0)),
            // Both var 1 and constant target known -> TestBound
            RelationQueryTerm::Match(kHostileTo, QueryTermOperand::Variable(1), QueryTermOperand::Constant(target)),
            // Both var 2 and var 3 unbound -> ScanAll (writes vars 2, 3)
            RelationQueryTerm::Match(kEquippedBy, QueryTermOperand::Variable(2), QueryTermOperand::Variable(3)),
            // Var 1 and var 2 bound -> NotExists
            RelationQueryTerm::Exclude(kBlocked, QueryTermOperand::Variable(1), QueryTermOperand::Variable(2)),
        },
        &result);

    ASSERT_TRUE(result.Succeeded());
    ASSERT_TRUE(program.IsValid());

    const auto ops = program.GetInstructions();
    ASSERT_EQ(ops.size(), 6u);
    EXPECT_EQ(ops[0].Op, QueryOp::ScanObjects);
    EXPECT_EQ(ops[1].Op, QueryOp::ScanSubjects);
    EXPECT_EQ(ops[2].Op, QueryOp::TestBound);
    EXPECT_EQ(ops[3].Op, QueryOp::ScanAll);
    EXPECT_EQ(ops[4].Op, QueryOp::NotExists);
    EXPECT_EQ(ops[5].Op, QueryOp::Yield);

    EXPECT_EQ(program.GetUsedVariableMask(), 0b1111u);
    EXPECT_EQ(program.GetBoundVariableMask(), 0b1111u);
    EXPECT_EQ(program.GetVariableSlotCount(), 4u);
}

TEST(CompiledRelationQuery, RejectsEmptyInvalidRelationAndOutOfRangeVariables) {
    QueryCompileResult result;

    const CompiledRelationQuery empty = CompiledRelationQuery::Compile({}, &result);
    EXPECT_FALSE(empty.IsValid());
    EXPECT_EQ(result.Code, QueryCompileResult::Status::EmptyQuery);

    const CompiledRelationQuery badRel = CompiledRelationQuery::Compile(
        {RelationQueryTerm::Match(kInvalidRelationId, QueryTermOperand::Variable(0), QueryTermOperand::Variable(1))},
        &result);
    EXPECT_FALSE(badRel.IsValid());
    EXPECT_EQ(result.Code, QueryCompileResult::Status::InvalidRelation);

    const CompiledRelationQuery badVar = CompiledRelationQuery::Compile(
        {RelationQueryTerm::Match(kParentOf, QueryTermOperand::Variable(64), QueryTermOperand::Variable(0))},
        &result);
    EXPECT_FALSE(badVar.IsValid());
    EXPECT_EQ(result.Code, QueryCompileResult::Status::VariableOutOfRange);

    // Variable 63 (highest valid slot in 64-bit mask) compiles cleanly.
    const CompiledRelationQuery maxVar = CompiledRelationQuery::Compile(
        {RelationQueryTerm::Match(kParentOf, QueryTermOperand::Variable(0), QueryTermOperand::Variable(63))},
        &result);
    EXPECT_TRUE(maxVar.IsValid());
    EXPECT_EQ(result.Code, QueryCompileResult::Status::Ok);
    EXPECT_EQ(maxVar.GetBoundVariableMask(), (std::uint64_t{1} << 0) | (std::uint64_t{1} << 63));
    EXPECT_EQ(maxVar.GetVariableSlotCount(), 64u);
}

TEST(CompiledRelationQuery, GroundTestBoundMatchesPresenceAndAbsence) {
    const EntityHandle a = MakeEntity(10);
    const EntityHandle b = MakeEntity(20);
    const EntityHandle c = MakeEntity(30);

    RelationTable table;
    EXPECT_TRUE(table.AddEdge(kLikes, a, b));
    EXPECT_FALSE(table.AddEdge(kLikes, a, b)); // duplicate rejected
    EXPECT_EQ(table.EdgeCount(kLikes), 1u);

    const CompiledRelationQuery present = CompiledRelationQuery::Compile({
        RelationQueryTerm::Match(kLikes, QueryTermOperand::Constant(a), QueryTermOperand::Constant(b)),
    });
    const CompiledRelationQuery absent = CompiledRelationQuery::Compile({
        RelationQueryTerm::Match(kLikes, QueryTermOperand::Constant(a), QueryTermOperand::Constant(c)),
    });

    ASSERT_EQ(present.GetInstructions()[0].Op, QueryOp::TestBound);
    EXPECT_EQ(present.GetVariableSlotCount(), 0u);

    CompiledRelationQuery::ExecutionScratch scratch;
    scratch.Reserve(8);

    std::size_t hits = present.Execute(table, scratch, [](std::span<const EntityHandle> bindings) {
        EXPECT_TRUE(bindings.empty());
    });
    EXPECT_EQ(hits, 1u);

    hits = absent.Execute(table, scratch, [](std::span<const EntityHandle>) {});
    EXPECT_EQ(hits, 0u);

    EXPECT_TRUE(table.RemoveEdge(kLikes, a, b));
    EXPECT_FALSE(table.RemoveEdge(kLikes, a, b));
    EXPECT_EQ(table.EdgeCount(kLikes), 0u);
    hits = present.Execute(table, scratch, [](std::span<const EntityHandle>) {});
    EXPECT_EQ(hits, 0u);
}

TEST(CompiledRelationQuery, MultiHopJoinWithBacktrackingAndNegation) {
    const EntityHandle grandparent = MakeEntity(1);
    const EntityHandle parentA = MakeEntity(2);
    const EntityHandle parentB = MakeEntity(3);
    const EntityHandle childA1 = MakeEntity(4);
    const EntityHandle childA2 = MakeEntity(5);
    const EntityHandle childB1 = MakeEntity(6);

    RelationTable table;
    // Direction: child -> parent
    table.AddEdge(kParentOf, parentA, grandparent);
    table.AddEdge(kParentOf, parentB, grandparent);
    table.AddEdge(kParentOf, childA1, parentA);
    table.AddEdge(kParentOf, childA2, parentA);
    table.AddEdge(kParentOf, childB1, parentB);
    table.AddEdge(kBlocked, childA2, grandparent);

    // Find all (child=0, parent=1) whose parent is a child of grandparent, excluding blocked pairs.
    const CompiledRelationQuery query = CompiledRelationQuery::Compile({
        RelationQueryTerm::Match(kParentOf, QueryTermOperand::Variable(1), QueryTermOperand::Constant(grandparent)),
        RelationQueryTerm::Match(kParentOf, QueryTermOperand::Variable(0), QueryTermOperand::Variable(1)),
        RelationQueryTerm::Exclude(kBlocked, QueryTermOperand::Variable(0), QueryTermOperand::Constant(grandparent)),
    });

    ASSERT_TRUE(query.IsValid());
    const auto ops = query.GetInstructions();
    ASSERT_EQ(ops.size(), 4u);
    EXPECT_EQ(ops[0].Op, QueryOp::ScanSubjects);
    EXPECT_EQ(ops[1].Op, QueryOp::ScanSubjects);
    EXPECT_EQ(ops[2].Op, QueryOp::NotExists);
    EXPECT_EQ(ops[3].Op, QueryOp::Yield);

    CompiledRelationQuery::ExecutionScratch scratch;
    scratch.Reserve(16);
    std::vector<std::array<EntityHandle, kMaxQueryVariables>> matches;
    QueryStats stats;

    const std::size_t count = query.ExecuteAll(table, scratch, matches, &stats);
    EXPECT_EQ(count, 2u);
    EXPECT_EQ(stats.ResultsYielded, 2u);
    EXPECT_GT(stats.Backtracks, 0u);

    std::set<std::pair<std::uint32_t, std::uint32_t>> actual;
    for (const auto& row : matches) {
        actual.emplace(row[0].Index, row[1].Index);
    }
    const std::set<std::pair<std::uint32_t, std::uint32_t>> expected = {
        {childA1.Index, parentA.Index},
        {childB1.Index, parentB.Index},
    };
    EXPECT_EQ(actual, expected);
}

TEST(CompiledRelationQuery, DeferredNegationAndExistentialWildcard) {
    const EntityHandle e1 = MakeEntity(1);
    const EntityHandle e2 = MakeEntity(2);
    const EntityHandle e3 = MakeEntity(3);
    const EntityHandle e4 = MakeEntity(4);

    RelationTable table;
    // Tree: e2 -> e1, e3 -> e2, e4 -> e1. Leaves are e3 and e4.
    table.AddEdge(kParentOf, e2, e1);
    table.AddEdge(kParentOf, e3, e2);
    table.AddEdge(kParentOf, e4, e1);

    // Exclude appears before Match, and variable 2 is never bound (acts as wildcard: "has no child").
    const CompiledRelationQuery leaves = CompiledRelationQuery::Compile({
        RelationQueryTerm::Exclude(kParentOf, QueryTermOperand::Variable(2), QueryTermOperand::Variable(0)),
        RelationQueryTerm::Match(kParentOf, QueryTermOperand::Variable(0), QueryTermOperand::Variable(1)),
    });

    ASSERT_TRUE(leaves.IsValid());
    const auto ops = leaves.GetInstructions();
    ASSERT_EQ(ops.size(), 3u);
    EXPECT_EQ(ops[0].Op, QueryOp::ScanAll);
    EXPECT_EQ(ops[1].Op, QueryOp::NotExists);
    EXPECT_TRUE(ops[1].SubjectWildcard);
    EXPECT_FALSE(ops[1].ObjectWildcard);
    EXPECT_EQ(ops[2].Op, QueryOp::Yield);

    CompiledRelationQuery::ExecutionScratch scratch;
    scratch.Reserve(16);
    std::set<std::uint32_t> leafIndices;
    const std::size_t count = leaves.Execute(table, scratch, [&](std::span<const EntityHandle> bindings) {
        leafIndices.insert(bindings[0].Index);
    });

    EXPECT_EQ(count, 2u);
    const std::set<std::uint32_t> expected = {e3.Index, e4.Index};
    EXPECT_EQ(leafIndices, expected);
}

TEST(CompiledRelationQuery, SelfLoopMatchAndNegation) {
    const EntityHandle a = MakeEntity(1);
    const EntityHandle b = MakeEntity(2);
    const EntityHandle c = MakeEntity(3);

    RelationTable table;
    table.AddEdge(kLikes, a, b);
    table.AddEdge(kLikes, b, b);
    table.AddEdge(kLikes, c, c);
    table.AddEdge(kLikes, c, a);

    const CompiledRelationQuery selfLoops = CompiledRelationQuery::Compile({
        RelationQueryTerm::Match(kLikes, QueryTermOperand::Variable(0), QueryTermOperand::Variable(0)),
    });
    ASSERT_EQ(selfLoops.GetInstructions()[0].Op, QueryOp::ScanAll);
    EXPECT_TRUE(selfLoops.GetInstructions()[0].RequireSameEntity);

    CompiledRelationQuery::ExecutionScratch scratch;
    scratch.Reserve(8);
    std::vector<std::uint32_t> found;
    selfLoops.Execute(table, scratch, [&](std::span<const EntityHandle> bindings) {
        found.push_back(bindings[0].Index);
    });

    ASSERT_EQ(found.size(), 2u);
    EXPECT_EQ(found[0], b.Index);
    EXPECT_EQ(found[1], c.Index);

    // Negated self-loop wildcard succeeds only when no entity likes itself.
    const CompiledRelationQuery noSelfLoops = CompiledRelationQuery::Compile({
        RelationQueryTerm::Exclude(kLikes, QueryTermOperand::Variable(0), QueryTermOperand::Variable(0)),
    });
    EXPECT_EQ(noSelfLoops.Execute(table, scratch, [](std::span<const EntityHandle>) {}), 0u);

    table.RemoveEdge(kLikes, b, b);
    table.RemoveEdge(kLikes, c, c);
    EXPECT_EQ(noSelfLoops.Execute(table, scratch, [](std::span<const EntityHandle>) {}), 1u);
}

TEST(CompiledRelationQuery, EarlyStopAndZeroChoiceStackReallocation) {
    RelationTable table;
    const EntityHandle root = MakeEntity(100);
    for (std::uint32_t i = 1; i <= 20; ++i) {
        const EntityHandle mid = MakeEntity(200 + i);
        table.AddEdge(kParentOf, mid, root);
        table.AddEdge(kLikes, mid, MakeEntity(300 + i));
    }

    const CompiledRelationQuery query = CompiledRelationQuery::Compile({
        RelationQueryTerm::Match(kParentOf, QueryTermOperand::Variable(0), QueryTermOperand::Constant(root)),
        RelationQueryTerm::Match(kLikes, QueryTermOperand::Variable(0), QueryTermOperand::Variable(1)),
    });

    CompiledRelationQuery::ExecutionScratch scratch;
    scratch.Reserve(64);
    const std::size_t initialCapacity = scratch.ChoiceStack.capacity();
    const auto* initialData = scratch.ChoiceStack.data();

    // Early stop after 5 results.
    std::size_t seen = 0;
    const std::size_t returned = query.Execute(table, scratch, [&](std::span<const EntityHandle>) {
        ++seen;
        return seen < 5u;
    });
    EXPECT_EQ(returned, 5u);
    EXPECT_EQ(seen, 5u);

    // Full execution reuses reserved ChoiceStack without reallocation or heap allocations.
    std::size_t fullCount = 0;
    {
        GameEngine::Memory::AllocationCountScope scope(GameEngine::Memory::CountWindow::ThisThread);
        fullCount = query.Execute(table, scratch, [](std::span<const EntityHandle>) {});
        EXPECT_EQ(scope.Count(), 0u);
    }
    EXPECT_EQ(fullCount, 20u);
    EXPECT_EQ(scratch.ChoiceStack.capacity(), initialCapacity);
    EXPECT_EQ(scratch.ChoiceStack.data(), initialData);
}

TEST(CompiledRelationQuery, IntegratesWithDeepChainWithoutRecursion) {
    // Build a 12-hop chain and ensure the explicit choice-point stack handles it cleanly.
    constexpr std::uint32_t kDepth = 12;
    RelationTable table;
    std::vector<EntityHandle> nodes;
    nodes.reserve(kDepth + 1);
    for (std::uint32_t i = 0; i <= kDepth; ++i) {
        nodes.push_back(MakeEntity(1000 + i));
    }
    for (std::uint32_t i = 0; i < kDepth; ++i) {
        table.AddEdge(kParentOf, nodes[i + 1], nodes[i]);
    }
    // Add a decoy branch at node 0 that dies out after 2 hops.
    const EntityHandle decoy1 = MakeEntity(2001);
    const EntityHandle decoy2 = MakeEntity(2002);
    table.AddEdge(kParentOf, decoy1, nodes[0]);
    table.AddEdge(kParentOf, decoy2, decoy1);

    std::vector<RelationQueryTerm> terms;
    terms.reserve(kDepth);
    for (std::uint32_t i = 0; i < kDepth; ++i) {
        const QueryTermOperand parent =
            (i == 0) ? QueryTermOperand::Constant(nodes[0]) : QueryTermOperand::Variable(static_cast<QueryVariable>(i - 1));
        const QueryTermOperand child = QueryTermOperand::Variable(static_cast<QueryVariable>(i));
        terms.push_back(RelationQueryTerm::Match(kParentOf, child, parent));
    }

    const CompiledRelationQuery query = CompiledRelationQuery::Compile(terms);
    ASSERT_TRUE(query.IsValid());
    EXPECT_EQ(query.GetVariableSlotCount(), kDepth);

    CompiledRelationQuery::ExecutionScratch scratch;
    scratch.Reserve(kDepth * 2u);
    QueryStats stats;
    std::size_t hits = query.Execute(
        table,
        scratch,
        [&](std::span<const EntityHandle> bindings) {
            EXPECT_EQ(bindings[kDepth - 1], nodes[kDepth]);
        },
        &stats);
    EXPECT_EQ(hits, 1u);
    EXPECT_EQ(stats.ResultsYielded, 1u);
    EXPECT_LE(stats.MaxStackDepth, kDepth);
}

TEST(CompiledRelationQuery, PopulatesFromWorldAndRelationIndex) {
    World world;
    const EntityHandle root = world.CreateEntity();
    const EntityHandle childA = world.CreateEntity();
    const EntityHandle childB = world.CreateEntity();
    const EntityHandle grandChild = world.CreateEntity();

    world.AddComponentImmediate<TestParentLink>(childA, TestParentLink{root});
    world.AddComponentImmediate<TestParentLink>(childB, TestParentLink{root});
    world.AddComponentImmediate<TestParentLink>(grandChild, TestParentLink{childA});

    RelationTable fromComponents;
    fromComponents.PopulateFromComponent<TestParentLink, &TestParentLink::Target>(kParentOf, world);
    EXPECT_EQ(fromComponents.EdgeCount(kParentOf), 3u);

    RelationIndex<TestParentTag, TestParentLink, &TestParentLink::Target> parentIndex;
    const std::array<EntityHandle, 4> targets = {root, childA, childB, grandChild};
    RelationTable fromIndex;
    fromIndex.PopulateFromRelationIndex(kParentOf, world, parentIndex, targets);
    EXPECT_EQ(fromIndex.EdgeCount(kParentOf), 3u);

    const CompiledRelationQuery grandchildren = CompiledRelationQuery::Compile({
        RelationQueryTerm::Match(kParentOf, QueryTermOperand::Variable(0), QueryTermOperand::Constant(root)),
        RelationQueryTerm::Match(kParentOf, QueryTermOperand::Variable(1), QueryTermOperand::Variable(0)),
    });

    CompiledRelationQuery::ExecutionScratch scratch;
    scratch.Reserve(16);

    for (const RelationTable* table : {&fromComponents, &fromIndex}) {
        std::vector<std::array<EntityHandle, kMaxQueryVariables>> matches;
        const std::size_t count = grandchildren.ExecuteAll(*table, scratch, matches);
        ASSERT_EQ(count, 1u);
        EXPECT_EQ(matches[0][0], childA);
        EXPECT_EQ(matches[0][1], grandChild);
    }
}

TEST(RelationQueryWorldBridge, SyncsLiveComponentRelationsAndExecutesCompiledQuery) {
    World world;
    const EntityHandle root = world.CreateEntity();
    const EntityHandle childA = world.CreateEntity();
    const EntityHandle childB = world.CreateEntity();
    const EntityHandle grandChild = world.CreateEntity();
    const EntityHandle deadTarget = world.CreateEntity();

    world.AddComponentImmediate<TestParentLink>(childA, TestParentLink{root});
    world.AddComponentImmediate<TestParentLink>(childB, TestParentLink{root});
    world.AddComponentImmediate<TestParentLink>(grandChild, TestParentLink{childA});
    // Edge to a destroyed entity should be filtered out on sync.
    const EntityHandle dangling = world.CreateEntity();
    world.AddComponentImmediate<TestParentLink>(dangling, TestParentLink{deadTarget});
    world.DestroyEntityImmediate(deadTarget);

    GameEngine::ECS::RelationQueryWorldBridge bridge;
    bridge.ReserveScratch(16u);
    bridge.BindComponentRelation<TestParentLink, &TestParentLink::Target>(kParentOf);
    // Add a manual exclusion edge blocking childA from matching.
    bridge.AddEdge(kBlocked, childA, grandChild);

    const CompiledRelationQuery grandchildren = CompiledRelationQuery::Compile({
        RelationQueryTerm::Match(kParentOf, QueryTermOperand::Variable(0), QueryTermOperand::Constant(root)),
        RelationQueryTerm::Match(kParentOf, QueryTermOperand::Variable(1), QueryTermOperand::Variable(0)),
        RelationQueryTerm::Exclude(kBlocked, QueryTermOperand::Variable(0), QueryTermOperand::Variable(1)),
    });
    ASSERT_TRUE(grandchildren.IsValid());

    std::vector<std::array<EntityHandle, kMaxQueryVariables>> matches;
    EXPECT_EQ(bridge.ExecuteAll(world, grandchildren, matches), 0u);
    EXPECT_EQ(bridge.EdgeCount(kParentOf), 3u);

    bridge.RemoveEdge(kBlocked, childA, grandChild);
    ASSERT_EQ(bridge.ExecuteAll(world, grandchildren, matches, false), 1u);
    EXPECT_EQ(matches[0][0], childA);
    EXPECT_EQ(matches[0][1], grandChild);

    // Updating a component link refreshes results automatically on the next synced Execute.
    *world.GetComponentForWrite<TestParentLink>(grandChild) = TestParentLink{childB};
    ASSERT_EQ(bridge.ExecuteAll(world, grandchildren, matches, true), 1u);
    EXPECT_EQ(matches[0][0], childB);
    EXPECT_EQ(matches[0][1], grandChild);

    // SyncFromRelationIndex populates directly from a RelationIndex over known targets.
    RelationIndex<TestParentTag, TestParentLink, &TestParentLink::Target> parentIndex;
    const std::array<EntityHandle, 4> targets = {root, childA, childB, grandChild};
    bridge.UnbindRelation(kParentOf);
    bridge.SyncFromRelationIndex(kParentOf, world, parentIndex, targets);
    EXPECT_EQ(bridge.EdgeCount(kParentOf), 3u);
    ASSERT_EQ(bridge.ExecuteAll(world, grandchildren, matches, false), 1u);
    EXPECT_EQ(matches[0][0], childB);
    EXPECT_EQ(matches[0][1], grandChild);
}
