#include <gtest/gtest.h>

#include "Scene/BlasSharingClassifier.h"

#include <algorithm>

namespace
{

using namespace GameEngine;
using namespace GameEngine::Scene;

Mathematics::AABB MakeBox(const Mathematics::Vector3& center, float halfExtent)
{
    return Mathematics::AABB{
        Mathematics::Vector3(center.x - halfExtent, center.y - halfExtent, center.z - halfExtent),
        Mathematics::Vector3(center.x + halfExtent, center.y + halfExtent, center.z + halfExtent)};
}

BlasInstanceInput MakeStaticProp(uint64 instanceId,
                                 uint64 geometryId,
                                 uint32 minLod,
                                 uint32 maxLod,
                                 float halfExtent = 2.0f,
                                 uint32 triangles = 2000u,
                                 BlasInstanceFlags flags = BlasInstanceFlags::Opaque)
{
    BlasInstanceInput input{};
    input.InstanceId = instanceId;
    input.GeometryId = geometryId;
    input.Transform = Mathematics::Matrix4x4::Translation(
        Mathematics::Vector3(static_cast<float>(instanceId), 0.0f, 0.0f));
    input.WorldBounds = MakeBox(Mathematics::Vector3(static_cast<float>(instanceId), 0.0f, 0.0f), halfExtent);
    input.MinLod = minLod;
    input.MaxLod = maxLod;
    input.TriangleCount = triangles;
    input.Flags = flags;
    input.IsStatic = true;
    return input;
}

TEST(BlasSharingTests, EmptyBatchReturnsZeroStats)
{
    const BlasSharingResult result = ClassifyBlasSharing({});
    EXPECT_TRUE(result.Instances.empty());
    EXPECT_TRUE(result.GeometryClasses.empty());
    EXPECT_EQ(result.Stats.TotalInstances, 0u);
    EXPECT_EQ(result.Stats.UniqueBlasBuildsRequired, 0u);
    EXPECT_EQ(result.Stats.SharedOrReusedCount, 0u);
    EXPECT_FLOAT_EQ(result.Stats.ReductionRatio, 0.0f);
}

TEST(BlasSharingTests, ElectsDeterministicRepresentativeAcrossPermutations)
{
    const Vector<BlasInstanceInput> base{
        MakeStaticProp(40u, 100u, 0u, 0u, 3.0f, 1500u),
        MakeStaticProp(0u, 100u, 0u, 0u, 3.0f, 1500u),
        MakeStaticProp(15u, 100u, 0u, 0u, 3.0f, 2500u), // highest triangle count wins
        MakeStaticProp(8u, 100u, 0u, 0u, 3.0f, 2500u),  // tie-break: smallest InstanceId (8 < 15)
    };

    Vector<BlasInstanceInput> reversed = base;
    std::reverse(reversed.begin(), reversed.end());

    const BlasSharingResult rBase = ClassifyBlasSharing(base);
    const BlasSharingResult rRev = ClassifyBlasSharing(reversed);

    ASSERT_EQ(rBase.GeometryClasses.size(), 1u);
    ASSERT_EQ(rRev.GeometryClasses.size(), 1u);
    EXPECT_EQ(rBase.GeometryClasses[0].RepresentativeInstanceId, 8u);
    EXPECT_EQ(rRev.GeometryClasses[0].RepresentativeInstanceId, 8u);
    EXPECT_EQ(rBase.Stats.RepresentativeCount, 1u);
    EXPECT_EQ(rBase.Stats.SharedExistingCount, 3u);
    EXPECT_EQ(rBase.Stats.UniqueBlasBuildsRequired, 1u);
    EXPECT_FLOAT_EQ(rBase.Stats.ReductionRatio, 0.75f);

    // InstanceId 0 must not overwrite the elected representative when tied with lower priority.
    const Vector<BlasInstanceInput> zeroWins{
        MakeStaticProp(5u, 200u, 0u, 0u, 3.0f, 1000u),
        MakeStaticProp(0u, 200u, 0u, 0u, 3.0f, 1000u),
        MakeStaticProp(9u, 200u, 0u, 0u, 3.0f, 1000u),
    };
    const BlasSharingResult rZero = ClassifyBlasSharing(zeroWins);
    ASSERT_EQ(rZero.GeometryClasses.size(), 1u);
    EXPECT_EQ(rZero.GeometryClasses[0].RepresentativeInstanceId, 0u);
    EXPECT_EQ(rZero.Instances[1].Routing, BlasRouting::Representative);
    EXPECT_EQ(rZero.Instances[0].Routing, BlasRouting::SharedExisting);
    EXPECT_EQ(rZero.Instances[0].RepresentativeInstanceId, 0u);
    EXPECT_EQ(rZero.Instances[2].Routing, BlasRouting::SharedExisting);
    EXPECT_EQ(rZero.Instances[2].RepresentativeInstanceId, 0u);
}

TEST(BlasSharingTests, DeduplicatesRepeatedStaticPropsAcrossIdenticalLodBuckets)
{
    Vector<BlasInstanceInput> instances;
    // 6 trees at LOD [0, 0]
    for (uint64 i = 1u; i <= 6u; ++i)
        instances.push_back(MakeStaticProp(i, 10u, 0u, 0u));
    // 4 trees at LOD [2, 2]
    for (uint64 i = 7u; i <= 10u; ++i)
        instances.push_back(MakeStaticProp(i, 10u, 2u, 2u));
    // 3 rocks at LOD [1, 1]
    for (uint64 i = 11u; i <= 13u; ++i)
        instances.push_back(MakeStaticProp(i, 20u, 1u, 1u));

    const BlasSharingResult result = ClassifyBlasSharing(instances);

    EXPECT_EQ(result.Stats.TotalInstances, 13u);
    EXPECT_EQ(result.Stats.RepresentativeCount, 3u);
    EXPECT_EQ(result.Stats.SharedExistingCount, 10u);
    EXPECT_EQ(result.Stats.UniqueBlasBuildsRequired, 3u);
    EXPECT_EQ(result.Stats.SharedOrReusedCount, 10u);
    EXPECT_NEAR(result.Stats.ReductionRatio, 10.0f / 13.0f, 1e-5f);

    // Primary representative for tree geometry (10) must come from the most frequent bucket [0, 0].
    ASSERT_EQ(result.GeometryClasses.size(), 2u);
    EXPECT_EQ(result.GeometryClasses[0].GeometryId, 10u);
    EXPECT_EQ(result.GeometryClasses[0].RepresentativeMinLod, 0u);
    EXPECT_EQ(result.GeometryClasses[0].RepresentativeMaxLod, 0u);
    EXPECT_EQ(result.GeometryClasses[0].SharedInstances, 10u);
}

TEST(BlasSharingTests, MaxSharedLodSpreadAllowsCompatibleSingletonToShare)
{
    const Vector<BlasInstanceInput> instances{
        MakeStaticProp(1u, 50u, 0u, 0u),
        MakeStaticProp(2u, 50u, 0u, 0u),
        MakeStaticProp(3u, 50u, 0u, 0u),
        MakeStaticProp(4u, 50u, 1u, 1u), // singleton within spread=1 of [0, 0]
    };

    BlasSharingConfig strictCfg{};
    strictCfg.MaxSharedLodSpread = 0u;
    const BlasSharingResult strictRes = ClassifyBlasSharing(instances, strictCfg);
    EXPECT_EQ(strictRes.Instances[3].Routing, BlasRouting::CachedByLod);
    EXPECT_EQ(strictRes.Stats.UniqueBlasBuildsRequired, 2u);

    BlasSharingConfig relaxedCfg{};
    relaxedCfg.MaxSharedLodSpread = 1u;
    const BlasSharingResult relaxedRes = ClassifyBlasSharing(instances, relaxedCfg);
    EXPECT_EQ(relaxedRes.Instances[3].Routing, BlasRouting::SharedExisting);
    EXPECT_EQ(relaxedRes.Instances[3].RepresentativeInstanceId, 1u);
    EXPECT_EQ(relaxedRes.Stats.UniqueBlasBuildsRequired, 1u);
}

TEST(BlasSharingTests, SplitsDynamicDeformingAndForceUniqueIntoUniqueDynamic)
{
    Vector<BlasInstanceInput> instances;
    instances.push_back(MakeStaticProp(1u, 77u, 0u, 0u));
    instances.push_back(MakeStaticProp(2u, 77u, 0u, 0u));

    BlasInstanceInput dynamicInst = MakeStaticProp(3u, 77u, 0u, 0u);
    dynamicInst.IsStatic = false;
    instances.push_back(dynamicInst);

    BlasInstanceInput deformingInst = MakeStaticProp(4u, 77u, 0u, 0u, 2.0f, 2000u,
                                                     BlasInstanceFlags::Opaque | BlasInstanceFlags::Deforming);
    instances.push_back(deformingInst);

    BlasInstanceInput forceUniqueInst = MakeStaticProp(5u, 77u, 0u, 0u, 2.0f, 2000u,
                                                       BlasInstanceFlags::Opaque | BlasInstanceFlags::ForceUnique);
    instances.push_back(forceUniqueInst);

    BlasInstanceInput prebuiltInst = MakeStaticProp(6u, 77u, 0u, 0u, 2.0f, 2000u,
                                                    BlasInstanceFlags::Opaque | BlasInstanceFlags::Prebuilt);
    instances.push_back(prebuiltInst);

    const BlasSharingResult result = ClassifyBlasSharing(instances);

    EXPECT_EQ(result.Instances[0].Routing, BlasRouting::Representative);
    EXPECT_EQ(result.Instances[1].Routing, BlasRouting::SharedExisting);
    EXPECT_EQ(result.Instances[2].Routing, BlasRouting::UniqueDynamic);
    EXPECT_EQ(result.Instances[3].Routing, BlasRouting::UniqueDynamic);
    EXPECT_EQ(result.Instances[4].Routing, BlasRouting::UniqueDynamic);
    EXPECT_EQ(result.Instances[5].Routing, BlasRouting::Prebuilt);

    EXPECT_EQ(result.Stats.RepresentativeCount, 1u);
    EXPECT_EQ(result.Stats.SharedExistingCount, 1u);
    EXPECT_EQ(result.Stats.UniqueDynamicCount, 3u);
    EXPECT_EQ(result.Stats.PrebuiltCount, 1u);
    EXPECT_EQ(result.Stats.UniqueBlasBuildsRequired, 4u);
    EXPECT_EQ(result.Stats.SharedOrReusedCount, 2u);
}

TEST(BlasSharingTests, MergesSmallStaticSingletonsIntoBatches)
{
    Vector<BlasInstanceInput> instances;
    // 5 distinct small static props: diagonal = sqrt(3) * 0.8 ~= 1.386m <= 2.0m, triangles <= 512
    for (uint64 i = 1u; i <= 5u; ++i)
        instances.push_back(MakeStaticProp(i, 1000u + i, 0u, 0u, 0.4f, 128u));
    // Large static singleton (diagonal > 2.0m) -> CachedByLod
    instances.push_back(MakeStaticProp(6u, 2000u, 0u, 0u, 3.0f, 128u));
    // Small diagonal but too many triangles -> CachedByLod
    instances.push_back(MakeStaticProp(7u, 2001u, 0u, 0u, 0.4f, 2048u));

    BlasSharingConfig config{};
    config.SmallStaticMaxDiagonal = 2.0f;
    config.SmallStaticMaxTriangles = 512u;
    config.MinMergedStaticCount = 2u;
    config.MaxMergedStaticBatchSize = 3u;

    const BlasSharingResult result = ClassifyBlasSharing(instances, config);

    EXPECT_EQ(result.Stats.MergedStaticCount, 5u);
    EXPECT_EQ(result.Stats.MergedStaticBatchCount, 2u);
    EXPECT_EQ(result.Stats.CachedByLodCount, 2u);
    EXPECT_EQ(result.Stats.UniqueBlasBuildsRequired, 4u); // 2 merged batches + 2 cached
    EXPECT_EQ(result.Stats.SharedOrReusedCount, 3u);      // 5 merged - 2 batches

    uint32 batch0Count = 0u;
    uint32 batch1Count = 0u;
    for (size_t i = 0u; i < 5u; ++i)
    {
        EXPECT_EQ(result.Instances[i].Routing, BlasRouting::MergedStatic);
        if (result.Instances[i].BatchOrCacheKey == 0u)
            ++batch0Count;
        else if (result.Instances[i].BatchOrCacheKey == 1u)
            ++batch1Count;
    }
    EXPECT_EQ(batch0Count, 3u);
    EXPECT_EQ(batch1Count, 2u);
    EXPECT_EQ(result.Instances[5].Routing, BlasRouting::CachedByLod);
    EXPECT_EQ(result.Instances[6].Routing, BlasRouting::CachedByLod);
}

TEST(BlasSharingTests, SeparatesIncompatibleFlagClassesAndNormalizesSwappedLod)
{
    const Vector<BlasInstanceInput> instances{
        MakeStaticProp(1u, 300u, 3u, 1u, 2.0f, 1000u, BlasInstanceFlags::Opaque),
        MakeStaticProp(2u, 300u, 1u, 3u, 2.0f, 1000u, BlasInstanceFlags::Opaque),
        MakeStaticProp(3u, 300u, 1u, 3u, 2.0f, 1000u, BlasInstanceFlags::NoCulling),
        MakeStaticProp(4u, 300u, 1u, 99u, 2.0f, 1000u, BlasInstanceFlags::NoCulling),
    };

    BlasSharingConfig config{};
    config.MaxLodLevels = 4u; // Clamps 99 -> 3

    const BlasSharingResult result = ClassifyBlasSharing(instances, config);

    EXPECT_EQ(result.Instances[0].EffectiveMinLod, 1u);
    EXPECT_EQ(result.Instances[0].EffectiveMaxLod, 3u);
    EXPECT_EQ(result.Instances[3].EffectiveMaxLod, 3u);

    EXPECT_EQ(result.Instances[0].Routing, BlasRouting::Representative);
    EXPECT_EQ(result.Instances[1].Routing, BlasRouting::SharedExisting);
    EXPECT_EQ(result.Instances[1].RepresentativeInstanceId, 1u);

    EXPECT_EQ(result.Instances[2].Routing, BlasRouting::Representative);
    EXPECT_EQ(result.Instances[3].Routing, BlasRouting::SharedExisting);
    EXPECT_EQ(result.Instances[3].RepresentativeInstanceId, 3u);
    EXPECT_EQ(result.Stats.RepresentativeCount, 2u);
}

TEST(BlasSharingTests, MixedSceneMaintainsExactStatsInvariant)
{
    Vector<BlasInstanceInput> instances;
    // 10 repeated opaque trees
    for (uint64 i = 1u; i <= 10u; ++i)
        instances.push_back(MakeStaticProp(i, 5u, 0u, 0u, 4.0f, 3000u));
    // 4 small unique rocks (merged into 1 batch)
    for (uint64 i = 11u; i <= 14u; ++i)
        instances.push_back(MakeStaticProp(i, 100u + i, 0u, 0u, 0.3f, 96u));
    // 2 prebuilt buildings
    instances.push_back(MakeStaticProp(15u, 500u, 0u, 0u, 10.0f, 8000u,
                                       BlasInstanceFlags::Opaque | BlasInstanceFlags::Prebuilt));
    instances.push_back(MakeStaticProp(16u, 501u, 0u, 0u, 10.0f, 8000u,
                                       BlasInstanceFlags::Opaque | BlasInstanceFlags::Prebuilt));
    // 1 large unique landmark
    instances.push_back(MakeStaticProp(17u, 900u, 0u, 1u, 15.0f, 10000u));
    // 2 dynamic characters
    BlasInstanceInput dyn1 = MakeStaticProp(18u, 700u, 0u, 0u, 1.0f, 4000u);
    dyn1.IsStatic = false;
    BlasInstanceInput dyn2 = MakeStaticProp(19u, 700u, 0u, 0u, 1.0f, 4000u);
    dyn2.Flags = BlasInstanceFlags::Deforming;
    instances.push_back(dyn1);
    instances.push_back(dyn2);

    const BlasSharingResult result = ClassifyBlasSharing(instances);
    const auto& s = result.Stats;

    EXPECT_EQ(s.TotalInstances, 19u);
    EXPECT_EQ(s.RepresentativeCount, 1u);
    EXPECT_EQ(s.SharedExistingCount, 9u);
    EXPECT_EQ(s.MergedStaticCount, 4u);
    EXPECT_EQ(s.MergedStaticBatchCount, 1u);
    EXPECT_EQ(s.PrebuiltCount, 2u);
    EXPECT_EQ(s.CachedByLodCount, 1u);
    EXPECT_EQ(s.UniqueDynamicCount, 2u);

    EXPECT_EQ(s.UniqueBlasBuildsRequired, 5u); // 1 rep + 1 merged batch + 1 cached + 2 dynamic
    EXPECT_EQ(s.SharedOrReusedCount, 14u);     // 9 shared + 3 merged saved + 2 prebuilt
    EXPECT_EQ(s.UniqueBlasBuildsRequired + s.SharedOrReusedCount, s.TotalInstances);
    EXPECT_NEAR(s.ReductionRatio, 14.0f / 19.0f, 1e-5f);

    uint32 summedGeometryTotal = 0u;
    for (size_t i = 0u; i < result.GeometryClasses.size(); ++i)
    {
        if (i > 0u)
        {
            EXPECT_LT(result.GeometryClasses[i - 1u].GeometryId, result.GeometryClasses[i].GeometryId);
        }
        summedGeometryTotal += result.GeometryClasses[i].TotalInstances;
    }
    EXPECT_EQ(summedGeometryTotal, s.TotalInstances);
}

} // namespace
