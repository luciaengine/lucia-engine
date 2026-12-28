#include "HydrologyRiversComponent.h"
#include "HydrologyRiversExtractionSystem.h"
#include "HydrologyRiversMeshBuilder.h"
#include "HydrologyRiversSceneSchema.h"
#include "HydrologySolver.h"
#include "VectorRiverNetwork.h"

#include "Assets/ModelAsset.h"
#include "Components/Transform.h"
#include "ECS/Component/ComponentFactory.h"
#include "ECS/Component/ComponentRegistry.h"
#include "ECS/ECSTemplates.h"
#include "ECS/World.h"
#include "ECS/WorldTemplateImplementations.inl"
#include "Engine/Rendering/ExternalProceduralProviders.h"
#include "Engine/Rendering/ProceduralMeshInstanceService.h"
#include "Scene/SceneSchemaRegistry.h"

#include <gtest/gtest.h>

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <limits>
#include <vector>

namespace GameEngine::HydrologyRivers
{
namespace
{

Heightfield MakeEnclosedBowl(std::uint32_t width,
                             std::uint32_t height,
                             float cellSize,
                             float rimHeight,
                             float bowlDepth)
{
    Heightfield field(width, height, cellSize, rimHeight);
    const float cx = (static_cast<float>(width) - 1.0f) * 0.5f;
    const float cy = (static_cast<float>(height) - 1.0f) * 0.5f;
    const float radius = static_cast<float>(std::min(width, height)) * 0.34f;

    for (std::uint32_t y = 0; y < height; ++y)
    {
        for (std::uint32_t x = 0; x < width; ++x)
        {
            const float dx = static_cast<float>(x) - cx;
            const float dy = static_cast<float>(y) - cy;
            const float dist = std::sqrt(dx * dx + dy * dy);
            if (dist < radius)
            {
                const float norm = dist / radius;
                const float carve = bowlDepth * (1.0f - norm * norm);
                field.At(x, y) = rimHeight - carve;
            }
            else
            {
                // Slight outward slope outside the rim so overflow exits cleanly to the border.
                field.At(x, y) = rimHeight - (dist - radius) * 0.08f;
            }
        }
    }
    return field;
}

Heightfield MakeYConfluenceTerrain(std::uint32_t width, std::uint32_t height, float cellSize)
{
    Heightfield field(width, height, cellSize, 0.0f);
    for (std::uint32_t y = 0; y < height; ++y)
    {
        const float v = static_cast<float>(y) / static_cast<float>(height - 1u);
        for (std::uint32_t x = 0; x < width; ++x)
        {
            const float u = static_cast<float>(x) / static_cast<float>(width - 1u);
            const float slopeDown = (1.0f - v) * 45.0f;

            float valley = 100.0f;
            if (v < 0.48f)
            {
                const float leftAxis = 0.24f + (v / 0.48f) * 0.26f;
                const float rightAxis = 0.76f - (v / 0.48f) * 0.26f;
                const float dist = std::min(std::abs(u - leftAxis), std::abs(u - rightAxis));
                valley = 55.0f * dist;
            }
            else
            {
                valley = 55.0f * std::abs(u - 0.5f);
            }

            field.At(x, y) = 10.0f + slopeDown + valley;
        }
    }
    return field;
}

float MaxDeviationFromStraightY(const RiverPolyline& river, float baseY)
{
    float maxDev = 0.0f;
    for (const RiverVertex& vertex : river.Vertices)
        maxDev = std::max(maxDev, std::abs(vertex.Position.y - baseY));
    return maxDev;
}

TEST(HydrologyRiversTests, PriorityFloodRoutesAllCellsCycleFreeToBorder)
{
    const std::vector<BasinPreset> presets = {
        BasinPreset::MountainValley,
        BasinPreset::TwinLakes,
        BasinPreset::AridPlateau};

    HydrologyParams params;
    for (BasinPreset preset : presets)
    {
        const Heightfield terrain = GenerateBasinPreset(preset, 48u, 48u, 10.0f);
        const HydrologyResult result = SolveHydrology(terrain, params);

        ASSERT_TRUE(result.IsValid());
        EXPECT_TRUE(result.IsCycleFree());
        EXPECT_TRUE(result.RoutesAllCellsToBorder());

        for (std::size_t i = 0; i < terrain.Elevations.size(); ++i)
        {
            EXPECT_TRUE(std::isfinite(result.FilledElevations[i]));
            EXPECT_GE(result.FilledElevations[i] + 1e-5f, terrain.Elevations[i]);
        }
    }

    // Also test a completely flat plateau containing a deep enclosed depression.
    const Heightfield bowl = MakeEnclosedBowl(32u, 32u, 10.0f, 30.0f, 20.0f);
    const HydrologyResult bowlResult = SolveHydrology(bowl, params);
    ASSERT_TRUE(bowlResult.IsValid());
    EXPECT_TRUE(bowlResult.IsCycleFree());
    EXPECT_TRUE(bowlResult.RoutesAllCellsToBorder());
    EXPECT_FALSE(bowlResult.Basins.empty());
}

TEST(HydrologyRiversTests, TopologicalFlowAccumulationIsMonotonicAndConservesRunoff)
{
    const Heightfield terrain = GenerateBasinPreset(BasinPreset::MountainValley, 48u, 48u, 10.0f);
    HydrologyParams params;
    params.AnnualRunoff = 1.25f;
    params.AnnualEvaporation = 0.85f;

    const HydrologyResult result = SolveHydrology(terrain, params);
    ASSERT_TRUE(result.IsValid());

    const std::size_t cellCount = terrain.CellCount();
    const float cellArea = terrain.CellSize * terrain.CellSize;
    ASSERT_EQ(result.TopologicalOrder.size(), cellCount);

    std::vector<std::uint8_t> seen(cellCount, 0u);
    for (std::uint32_t cell : result.TopologicalOrder)
    {
        ASSERT_LT(cell, cellCount);
        EXPECT_EQ(seen[cell], 0u);
        seen[cell] = 1u;
    }

    // Accumulation area must strictly increase downstream along every link.
    double borderRawDischarge = 0.0;
    for (std::size_t i = 0; i < cellCount; ++i)
    {
        const std::int32_t downstream = result.FlowDirection[i];
        if (downstream >= 0)
        {
            const std::size_t dIdx = static_cast<std::size_t>(downstream);
            EXPECT_GE(result.AccumulationArea[dIdx] + 1e-3f, result.AccumulationArea[i] + cellArea);
            EXPECT_GE(result.Discharge[dIdx] + 1e-3f, result.Discharge[i]);
        }
        else
        {
            borderRawDischarge += static_cast<double>(result.Discharge[i]);
        }
    }

    EXPECT_NEAR(borderRawDischarge, result.TotalRunoffProduced, result.TotalRunoffProduced * 1e-4);

    // Water balance with lakes must conserve total produced runoff exactly.
    const double accounted = static_cast<double>(result.TotalBorderOutflow) +
                             static_cast<double>(result.TotalEvaporationLoss);
    EXPECT_NEAR(accounted, result.TotalRunoffProduced, result.TotalRunoffProduced * 1e-4);
}

TEST(HydrologyRiversTests, LakeWaterBalanceClassifiesSpillingEndorheicAndDry)
{
    const Heightfield bowl = MakeEnclosedBowl(36u, 36u, 10.0f, 40.0f, 22.0f);

    // Case 1: High runoff vs low evaporation -> SpillingLake.
    HydrologyParams spillingParams;
    spillingParams.AnnualRunoff = 2.0f;
    spillingParams.AnnualEvaporation = 0.4f;
    const HydrologyResult spillingResult = SolveHydrology(bowl, spillingParams);
    ASSERT_GE(spillingResult.Basins.size(), 1u);
    EXPECT_GE(spillingResult.SpillingLakeCount, 1u);
    const DepressionBasin& spillBasin = spillingResult.Basins.front();
    EXPECT_EQ(spillBasin.Classification, LakeClassification::SpillingLake);
    EXPECT_NEAR(spillBasin.EquilibriumWaterLevel, spillBasin.SpillElevation, 1e-3f);
    EXPECT_GT(spillBasin.SpillOverflow, 0.0f);
    EXPECT_GT(spillBasin.LakeVolume, 0.0f);

    // Case 2: Low runoff vs high evaporation -> EndorheicLake below spill elevation.
    HydrologyParams endorheicParams;
    endorheicParams.AnnualRunoff = 0.35f;
    endorheicParams.AnnualEvaporation = 2.8f;
    const HydrologyResult endorheicResult = SolveHydrology(bowl, endorheicParams);
    ASSERT_GE(endorheicResult.Basins.size(), 1u);
    EXPECT_GE(endorheicResult.EndorheicLakeCount, 1u);
    const DepressionBasin& endorheicBasin = endorheicResult.Basins.front();
    EXPECT_EQ(endorheicBasin.Classification, LakeClassification::EndorheicLake);
    EXPECT_GT(endorheicBasin.EquilibriumWaterLevel, endorheicBasin.FloorElevation);
    EXPECT_LT(endorheicBasin.EquilibriumWaterLevel, endorheicBasin.SpillElevation);
    EXPECT_NEAR(endorheicBasin.SpillOverflow, 0.0f, 1e-4f);
    EXPECT_GT(endorheicBasin.LakeVolume, 0.0f);

    // Case 3: Zero runoff -> DryBasin.
    HydrologyParams dryParams;
    dryParams.AnnualRunoff = 0.0f;
    dryParams.AnnualEvaporation = 2.0f;
    const HydrologyResult dryResult = SolveHydrology(bowl, dryParams);
    ASSERT_GE(dryResult.Basins.size(), 1u);
    EXPECT_EQ(dryResult.DryBasinCount, dryResult.Basins.size());
    const DepressionBasin& dryBasin = dryResult.Basins.front();
    EXPECT_EQ(dryBasin.Classification, LakeClassification::DryBasin);
    EXPECT_NEAR(dryBasin.LakeVolume, 0.0f, 1e-5f);
    EXPECT_NEAR(dryBasin.EquilibriumWaterLevel, dryBasin.FloorElevation, 1e-4f);
}

TEST(HydrologyRiversTests, PresetsDetectRealisticDepressionsAndBalance)
{
    const Heightfield twinLakes = GenerateBasinPreset(BasinPreset::TwinLakes, 64u, 64u, 10.0f);
    HydrologyParams wetParams;
    wetParams.AnnualRunoff = 1.4f;
    wetParams.AnnualEvaporation = 0.5f;
    const HydrologyResult twinResult = SolveHydrology(twinLakes, wetParams);
    ASSERT_TRUE(twinResult.IsValid());
    EXPECT_GE(twinResult.Basins.size(), 2u);
    EXPECT_GE(twinResult.SpillingLakeCount, 1u);

    const Heightfield arid = GenerateBasinPreset(BasinPreset::AridPlateau, 64u, 64u, 10.0f);
    HydrologyParams aridParams;
    aridParams.AnnualRunoff = 0.18f;
    aridParams.AnnualEvaporation = 2.6f;
    const HydrologyResult aridResult = SolveHydrology(arid, aridParams);
    ASSERT_TRUE(aridResult.IsValid());
    EXPECT_GE(aridResult.Basins.size(), 1u);
    EXPECT_GE(aridResult.EndorheicLakeCount + aridResult.DryBasinCount, 1u);
}

TEST(HydrologyRiversTests, VectorRiverExtractionComputesStrahlerOrderAndSqrtWidth)
{
    const Heightfield terrain = MakeYConfluenceTerrain(64u, 64u, 10.0f);
    HydrologyParams hydroParams;
    hydroParams.AnnualRunoff = 1.0f;
    const HydrologyResult hydro = SolveHydrology(terrain, hydroParams);
    ASSERT_TRUE(hydro.IsValid());

    RiverParams riverParams;
    riverParams.StreamThresholdArea = 1500.0f;
    riverParams.WidthScale = 0.20f;
    riverParams.MinWidth = 1.0f;
    riverParams.MaxWidth = 60.0f;
    const RiverNetworkResult network = ExtractVectorRivers(hydro, riverParams);

    ASSERT_GE(network.Rivers.size(), 3u);
    EXPECT_GE(network.MaxStrahlerOrder, 2u);
    EXPECT_GT(network.TotalLength, 0.0f);

    bool foundLinkedTributary = false;
    for (const RiverPolyline& river : network.Rivers)
    {
        ASSERT_GE(river.Vertices.size(), 2u);
        if (river.DownstreamRiverId >= 0)
        {
            ASSERT_LT(static_cast<std::size_t>(river.DownstreamRiverId), network.Rivers.size());
            foundLinkedTributary = true;
        }

        for (std::size_t i = 0; i < river.Vertices.size(); ++i)
        {
            const RiverVertex& v = river.Vertices[i];
            const float expectedWidth = std::clamp(
                riverParams.WidthScale * std::sqrt(std::max(0.0f, v.Discharge)),
                riverParams.MinWidth,
                riverParams.MaxWidth);
            EXPECT_NEAR(v.Width, expectedWidth, 1e-3f);
            if (i > 0u)
                EXPECT_LE(v.Elevation, river.Vertices[i - 1u].Elevation + 1e-4f);
        }
    }
    EXPECT_TRUE(foundLinkedTributary);
}

TEST(HydrologyRiversTests, VectorRiverExtractionOnPresetsProducesValidPolylines)
{
    const Heightfield terrain = GenerateBasinPreset(BasinPreset::MountainValley, 64u, 64u, 10.0f);
    HydrologyParams hydroParams;
    const HydrologyResult hydro = SolveHydrology(terrain, hydroParams);

    RiverParams riverParams;
    riverParams.StreamThresholdArea = 1800.0f;
    const RiverNetworkResult network = ExtractVectorRivers(hydro, riverParams);

    ASSERT_FALSE(network.Rivers.empty());
    EXPECT_GT(network.TotalLength, 0.0f);
    for (const RiverPolyline& river : network.Rivers)
    {
        ASSERT_GE(river.Vertices.size(), 2u);
        for (std::size_t i = 0; i < river.Vertices.size(); ++i)
        {
            const RiverVertex& v = river.Vertices[i];
            EXPECT_TRUE(std::isfinite(v.Position.x));
            EXPECT_TRUE(std::isfinite(v.Position.y));
            EXPECT_TRUE(std::isfinite(v.Elevation));
            EXPECT_TRUE(std::isfinite(v.Width));
            if (i > 0u)
                EXPECT_LE(v.Elevation, river.Vertices[i - 1u].Elevation + 1e-4f);
        }
    }
}

TEST(HydrologyRiversTests, ConfinedMeanderMigrationGrowsBendWithinCorridor)
{
    RiverNetworkResult network;
    RiverPolyline river;
    river.Id = 0u;
    river.StrahlerOrder = 1u;

    const std::size_t sampleCount = 32u;
    const float baseY = 100.0f;
    for (std::size_t i = 0; i < sampleCount; ++i)
    {
        const float t = static_cast<float>(i) / static_cast<float>(sampleCount - 1u);
        const float x = t * 300.0f;
        const float y = baseY + 5.0f * std::sin(t * 6.2831853f * 2.0f);
        RiverVertex v;
        v.Position = Mathematics::Vector2(x, y);
        v.Elevation = 50.0f - t * 20.0f;
        v.Discharge = 4000.0f;
        v.Width = 6.0f;
        river.Vertices.push_back(v);
        // Corridor axis is the straight valley centerline.
        river.InitialCenterline.push_back(Mathematics::Vector2(x, baseY));
    }
    network.Rivers.push_back(river);

    const float initialAmplitude = MaxDeviationFromStraightY(network.Rivers.front(), baseY);

    RiverParams params;
    params.MeanderIterations = 14u;
    params.MeanderRate = 0.45f;
    params.ConfinementHalfWidth = 16.0f;
    params.CutoffDistanceRatio = 0.2f; // Keep loop open to measure pure amplitude growth.
    MigrateRiverMeanders(network, params);

    const RiverPolyline& migrated = network.Rivers.front();
    const float migratedAmplitude = MaxDeviationFromStraightY(migrated, baseY);

    EXPECT_GT(migratedAmplitude, initialAmplitude + 1.0f);
    EXPECT_LE(migrated.MaxLateralDisplacement, params.ConfinementHalfWidth + 1e-3f);
    for (const RiverVertex& v : migrated.Vertices)
        EXPECT_LE(v.ConfinementOffset, params.ConfinementHalfWidth + 1e-3f);
}

TEST(HydrologyRiversTests, PinchCutoffRemovesSelfIntersectingLoop)
{
    RiverNetworkResult network;
    RiverPolyline river;
    river.Id = 0u;
    river.StrahlerOrder = 1u;

    // Explicit omega loop that crosses back over itself.
    const std::vector<Mathematics::Vector2> pts = {
        {0.0f, 0.0f},
        {20.0f, 0.0f},
        {40.0f, 20.0f},
        {45.0f, 45.0f},
        {25.0f, 55.0f},
        {10.0f, 35.0f},
        {22.0f, 2.0f},
        {55.0f, 0.0f},
        {80.0f, 0.0f}
    };
    for (std::size_t i = 0; i < pts.size(); ++i)
    {
        RiverVertex v;
        v.Position = pts[i];
        v.Elevation = 40.0f - static_cast<float>(i) * 2.0f;
        v.Discharge = 2500.0f;
        v.Width = 5.0f;
        river.Vertices.push_back(v);
        river.InitialCenterline.push_back(pts[i]);
    }
    const std::size_t originalVertexCount = river.Vertices.size();
    network.Rivers.push_back(river);

    RiverParams params;
    params.MeanderIterations = 2u;
    params.MeanderRate = 0.05f;
    params.ConfinementHalfWidth = 60.0f;
    params.CutoffDistanceRatio = 1.0f;
    MigrateRiverMeanders(network, params);

    const RiverPolyline& result = network.Rivers.front();
    EXPECT_GT(result.CutoffCount, 0u);
    EXPECT_GT(network.TotalCutoffs, 0u);
    EXPECT_LT(result.Vertices.size(), originalVertexCount);
    EXPECT_NEAR(result.Vertices.front().Position.x, pts.front().x, 1e-4f);
    EXPECT_NEAR(result.Vertices.back().Position.x, pts.back().x, 1e-4f);
}

TEST(HydrologyRiversTests, ValleyCarvingProducesMonotonicRiverbedAndPositiveVolume)
{
    const Heightfield terrain = GenerateBasinPreset(BasinPreset::MountainValley, 64u, 64u, 10.0f);
    const std::vector<float> originalCopy = terrain.Elevations;

    HydrologyParams hydroParams;
    const HydrologyResult hydro = SolveHydrology(terrain, hydroParams);

    RiverParams riverParams;
    riverParams.StreamThresholdArea = 1800.0f;
    riverParams.CarveDepth = 8.0f;
    riverParams.Profile = ValleyProfile::UShaped;
    const RiverNetworkResult network = ExtractVectorRivers(hydro, riverParams);
    ASSERT_FALSE(network.Rivers.empty());

    float carvedVolume = 0.0f;
    const Heightfield carved = CarveRiverValleys(terrain, network, riverParams, &carvedVolume);

    // Input terrain must never be mutated.
    EXPECT_EQ(terrain.Elevations, originalCopy);
    EXPECT_GT(carvedVolume, 0.0f);

    for (std::size_t i = 0; i < terrain.Elevations.size(); ++i)
    {
        EXPECT_TRUE(std::isfinite(carved.Elevations[i]));
        EXPECT_LE(carved.Elevations[i], terrain.Elevations[i] + 1e-5f);
    }

    // Centerline sampled along the carved heightfield must remain monotonically descending.
    const RiverPolyline& longest = *std::max_element(
        network.Rivers.begin(), network.Rivers.end(),
        [](const RiverPolyline& a, const RiverPolyline& b) { return a.Length < b.Length; });

    float prevElevation = std::numeric_limits<float>::infinity();
    for (const RiverVertex& v : longest.Vertices)
    {
        const float gx = v.Position.x / carved.CellSize - 0.5f;
        const float gy = v.Position.y / carved.CellSize - 0.5f;
        const float sampled = carved.SampleBilinear(gx, gy);
        EXPECT_LE(sampled, prevElevation + 1.5f);
        prevElevation = std::min(prevElevation, sampled);
    }
}

TEST(HydrologyRiversTests, ValleyProfilesDifferInBankGeometry)
{
    Heightfield plane(48u, 48u, 5.0f, 50.0f);
    for (std::uint32_t y = 0; y < plane.Height; ++y)
    {
        for (std::uint32_t x = 0; x < plane.Width; ++x)
            plane.At(x, y) = 60.0f - static_cast<float>(x) * 0.25f;
    }

    RiverNetworkResult network;
    RiverPolyline straight;
    straight.Id = 0u;
    straight.StrahlerOrder = 1u;
    for (std::uint32_t x = 2u; x < 46u; ++x)
    {
        RiverVertex v;
        v.Position = Mathematics::Vector2((static_cast<float>(x) + 0.5f) * plane.CellSize,
                                          24.5f * plane.CellSize);
        v.Elevation = 60.0f - static_cast<float>(x) * 0.25f;
        v.Discharge = 8000.0f;
        v.Width = 10.0f;
        straight.Vertices.push_back(v);
    }
    network.Rivers.push_back(straight);

    RiverParams vParams;
    vParams.CarveDepth = 12.0f;
    vParams.ValleyWidthMultiplier = 4.0f;
    vParams.Profile = ValleyProfile::VShaped;
    float vVol = 0.0f;
    const Heightfield vCarved = CarveRiverValleys(plane, network, vParams, &vVol);

    RiverParams uParams = vParams;
    uParams.Profile = ValleyProfile::UShaped;
    float uVol = 0.0f;
    const Heightfield uCarved = CarveRiverValleys(plane, network, uParams, &uVol);

    RiverParams tParams = vParams;
    tParams.Profile = ValleyProfile::Terraced;
    float tVol = 0.0f;
    const Heightfield tCarved = CarveRiverValleys(plane, network, tParams, &tVol);

    EXPECT_GT(vVol, 0.0f);
    EXPECT_GT(uVol, 0.0f);
    EXPECT_GT(tVol, 0.0f);

    // At the mid-bank cell, terraced carving removes more material than linear V-shaped carving.
    const float vBank = vCarved.At(24u, 27u);
    const float uBank = uCarved.At(24u, 27u);
    const float tBank = tCarved.At(24u, 27u);
    EXPECT_NE(vBank, uBank);
    EXPECT_LT(tBank, vBank);
}

TEST(HydrologyRiversTests, SanitizationHandlesExtremeAndNonFiniteInputs)
{
    Heightfield field(16u, 16u, 10.0f, 20.0f);
    field.At(5u, 5u) = std::numeric_limits<float>::quiet_NaN();
    field.At(6u, 5u) = std::numeric_limits<float>::infinity();

    HydrologyParams hydroParams;
    hydroParams.AnnualRunoff = std::numeric_limits<float>::quiet_NaN();
    hydroParams.AnnualEvaporation = -5.0f;
    hydroParams.MinDepressionDepth = -1.0f;
    hydroParams.FillEpsilon = 0.0f;

    const HydrologyResult hydro = SolveHydrology(field, hydroParams);
    ASSERT_TRUE(hydro.IsValid());
    EXPECT_TRUE(hydro.IsCycleFree());
    EXPECT_TRUE(hydro.RoutesAllCellsToBorder());

    RiverParams riverParams;
    riverParams.StreamThresholdArea = -10.0f;
    riverParams.WidthScale = std::numeric_limits<float>::infinity();
    riverParams.CarveDepth = std::numeric_limits<float>::quiet_NaN();
    RiverNetworkResult network = ExtractVectorRivers(hydro, riverParams);
    MigrateRiverMeanders(network, riverParams);
    const Heightfield carved = CarveRiverValleys(field, network, riverParams);
    ASSERT_TRUE(carved.IsValid());
}

TEST(HydrologyRiversTests, ComponentRegistrationFactoryAndSceneSchemaRoundTrip)
{
    ECS::ComponentRegistry::RegisterComponent<Components::HydrologyRiver>("HydrologyRiver");
    const Components::HydrologyRiver defaults{};
    ECS::ComponentFactory::RegisterDefaultBytes(
        ECS::GetComponentTypeId<Components::HydrologyRiver>(),
        &defaults,
        sizeof(defaults),
        /*addable=*/true);
    RegisterHydrologyRiversSceneSchemas();

    const ECS::ComponentTypeId typeId = ECS::GetComponentTypeId<Components::HydrologyRiver>();
    EXPECT_TRUE(ECS::ComponentFactory::Has(typeId));
    std::vector<std::uint8_t> defaultBytes;
    ASSERT_TRUE(ECS::ComponentFactory::GetDefaultBytes(typeId, defaultBytes));
    EXPECT_EQ(defaultBytes.size(), sizeof(Components::HydrologyRiver));
    const auto addableTypes = ECS::ComponentFactory::RegisteredTypes();
    EXPECT_NE(std::find(addableTypes.begin(), addableTypes.end(), typeId), addableTypes.end());

    ECS::World world;
    const ECS::EntityHandle entity = world.CreateEntity();
    ASSERT_TRUE(ECS::ComponentFactory::Create(world, entity, typeId));
    ASSERT_TRUE(world.HasComponent<Components::HydrologyRiver>(entity));

    Components::HydrologyRiver edited{};
    edited.Preset = BasinPreset::TwinLakes;
    edited.Profile = ValleyProfile::Terraced;
    edited.AnnualRunoff = 1.75f;
    edited.AnnualEvaporation = 0.65f;
    edited.StreamThresholdArea = 2400.0f;
    edited.MeanderIterations = 12u;
    edited.CarveDepth = 9.5f;
    world.AddComponentImmediate(entity, edited);

    const auto* stored = world.GetComponent<Components::HydrologyRiver>(entity);
    ASSERT_NE(stored, nullptr);
    EXPECT_EQ(*stored, edited);

    const auto* schema = Scene::SceneSchemaRegistry::Find("HydrologyRiver");
    ASSERT_NE(schema, nullptr);
    EXPECT_TRUE(schema->IsPresent(world, entity));

    std::vector<std::string> lines;
    schema->Serialize(world, entity, Scene::SceneWriteContext::WithoutWorld(), lines);
    ASSERT_FALSE(lines.empty());

    const ECS::EntityHandle loaded = world.CreateEntity();
    const Scene::SceneReadContext readCtx{};
    for (const std::string& line : lines)
    {
        const std::size_t dot = line.find('.');
        const std::size_t eq = line.find(" = ");
        ASSERT_NE(dot, std::string::npos);
        ASSERT_NE(eq, std::string::npos);
        const std::string_view prop(line.data() + dot + 1u, eq - dot - 1u);
        const std::string_view val(line.data() + eq + 3u, line.size() - eq - 3u);
        std::string err;
        EXPECT_TRUE(schema->ApplyProperty(world, loaded, readCtx, prop, val, &err)) << err;
    }

    const auto* roundTripped = world.GetComponent<Components::HydrologyRiver>(loaded);
    ASSERT_NE(roundTripped, nullptr);
    EXPECT_EQ(roundTripped->Preset, edited.Preset);
    EXPECT_EQ(roundTripped->Profile, edited.Profile);
    EXPECT_FLOAT_EQ(roundTripped->AnnualRunoff, edited.AnnualRunoff);
    EXPECT_FLOAT_EQ(roundTripped->AnnualEvaporation, edited.AnnualEvaporation);
    EXPECT_FLOAT_EQ(roundTripped->StreamThresholdArea, edited.StreamThresholdArea);
    EXPECT_EQ(roundTripped->MeanderIterations, edited.MeanderIterations);
    EXPECT_FLOAT_EQ(roundTripped->CarveDepth, edited.CarveDepth);
}

TEST(HydrologyRiversTests, MeshBuilderProducesValid3DRiverMeshAcrossPresetsAndProfiles)
{
    const BasinPreset presets[] = {
        BasinPreset::MountainValley,
        BasinPreset::TwinLakes,
        BasinPreset::AridPlateau,
    };

    std::uint64_t prevHash = 0u;
    for (BasinPreset preset : presets)
    {
        Components::HydrologyRiver comp{};
        comp.Preset = preset;
        const std::uint64_t hash = HashHydrologyRiversMesh(comp);
        EXPECT_NE(hash, 0u);
        EXPECT_EQ(hash, HashHydrologyRiversMesh(comp));
        EXPECT_NE(hash, prevHash);
        prevHash = hash;

        const HydrologyRiversMeshOutput out = BuildHydrologyRiversMesh(comp);
        ASSERT_NE(out.CpuMesh, nullptr);
        EXPECT_EQ(out.Hash, hash);
        EXPECT_TRUE(out.DoubleSided);
        EXPECT_LT(out.Roughness, 0.2f);
        EXPECT_FALSE(out.IsTreeOrFoliage);
        EXPECT_GT(out.CpuMesh->Vertices.size(), 0u);
        EXPECT_GT(out.CpuMesh->Indices.size(), 0u);
        EXPECT_EQ(out.CpuMesh->Indices.size() % 3u, 0u);
        EXPECT_GT(out.LocalBounds.halfExtents.Length(), 0.0f);

        const std::uint32_t vertCount = static_cast<std::uint32_t>(out.CpuMesh->Vertices.size());
        for (std::uint32_t idx : out.CpuMesh->Indices)
            EXPECT_LT(idx, vertCount);

        float avgNormalY = 0.0f;
        for (const Vertex& v : out.CpuMesh->Vertices)
        {
            EXPECT_TRUE(std::isfinite(v.Position[0]) && std::isfinite(v.Position[1]) && std::isfinite(v.Position[2]));
            EXPECT_TRUE(std::isfinite(v.Normal[0]) && std::isfinite(v.Normal[1]) && std::isfinite(v.Normal[2]));
            const float nLen = std::sqrt(v.Normal[0] * v.Normal[0] +
                                         v.Normal[1] * v.Normal[1] +
                                         v.Normal[2] * v.Normal[2]);
            EXPECT_NEAR(nLen, 1.0f, 1e-3f);
            EXPECT_TRUE(std::isfinite(v.TexCoords[0]) && std::isfinite(v.TexCoords[1]));
            avgNormalY += v.Normal[1];
        }
        avgNormalY /= static_cast<float>(out.CpuMesh->Vertices.size());
        EXPECT_GT(avgNormalY, 0.25f);
    }

    // Extreme dry threshold exercises the basin fallback surface path and must still yield valid geometry.
    Components::HydrologyRiver dryComp{};
    dryComp.Preset = BasinPreset::AridPlateau;
    dryComp.AnnualRunoff = 0.05f;
    dryComp.StreamThresholdArea = 8000.0f;
    const HydrologyRiversMeshOutput dryOut = BuildHydrologyRiversMesh(dryComp);
    ASSERT_NE(dryOut.CpuMesh, nullptr);
    EXPECT_GT(dryOut.CpuMesh->Vertices.size(), 0u);
    EXPECT_GT(dryOut.CpuMesh->Indices.size(), 0u);
}

TEST(HydrologyRiversTests, ExtractionSystemCachesAndResolvesExternalMeshHeadlessly)
{
    auto& service = Engine::Renderer::ProceduralMeshInstanceService::Get();
    service.ReleaseProvider(kProceduralProviderId, nullptr);

    ECS::World world;
    const ECS::EntityHandle entity = world.CreateEntity();
    Components::HydrologyRiver comp{};
    comp.Preset = BasinPreset::MountainValley;
    comp.Profile = ValleyProfile::UShaped;
    world.AddComponentImmediate(entity, comp);
    world.AddComponentImmediate(entity, Components::WorldTransform{});

    HydrologyRiversExtractionSystem system(nullptr);
    system.Update(world, 0.016f);

    Engine::Renderer::ExternalProceduralMeshInfo info{};
    ASSERT_TRUE(service.ResolveExternalMesh(kProceduralProviderId, world, entity, info));
    ASSERT_NE(info.CpuMesh, nullptr);
    EXPECT_GT(info.CpuMesh->Vertices.size(), 0u);
    EXPECT_EQ(info.GeometryRevision, HashHydrologyRiversMesh(comp));
    EXPECT_FALSE(info.IsTreeOrFoliage);
    EXPECT_FALSE(info.MeshGuid.IsNull());

    const std::shared_ptr<const Mesh> cachedMesh = info.CpuMesh;

    // Second update with identical parameters reuses cached CPU mesh pointer.
    system.Update(world, 0.016f);
    Engine::Renderer::ExternalProceduralMeshInfo infoSecond{};
    ASSERT_TRUE(service.ResolveExternalMesh(kProceduralProviderId, world, entity, infoSecond));
    EXPECT_EQ(infoSecond.CpuMesh.get(), cachedMesh.get());
    EXPECT_EQ(infoSecond.GeometryRevision, info.GeometryRevision);

    // Changing preset/carve depth triggers a rebuild and updates the revision.
    comp.Preset = BasinPreset::TwinLakes;
    comp.CarveDepth = 10.0f;
    world.AddComponentImmediate(entity, comp);
    system.Update(world, 0.016f);
    Engine::Renderer::ExternalProceduralMeshInfo infoUpdated{};
    ASSERT_TRUE(service.ResolveExternalMesh(kProceduralProviderId, world, entity, infoUpdated));
    EXPECT_EQ(infoUpdated.GeometryRevision, HashHydrologyRiversMesh(comp));
    EXPECT_NE(infoUpdated.GeometryRevision, info.GeometryRevision);
    EXPECT_NE(infoUpdated.CpuMesh.get(), cachedMesh.get());

    // Destroying the entity releases its cached entry on the next update.
    world.DestroyEntityImmediate(entity);
    system.Update(world, 0.016f);
    Engine::Renderer::ExternalProceduralMeshInfo infoAfterDestroy{};
    EXPECT_FALSE(service.ResolveExternalMesh(kProceduralProviderId, world, entity, infoAfterDestroy));

    service.ReleaseProvider(kProceduralProviderId, nullptr);
}

} // namespace
} // namespace GameEngine::HydrologyRivers
