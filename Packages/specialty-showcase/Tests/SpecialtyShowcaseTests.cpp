#include "GameplaySystemsAndTools.h"
#include "MediaAndSprites.h"
#include "OpticalAndSpectral.h"
#include "PhysicsCameraAndGeometry.h"
#include "ShowcaseSceneSpawner.h"
#include "SpecialtyShowcaseCatalog.h"
#include "SpecialtyShowcaseSceneBuilder.h"

#include "Components/Name.h"
#include "Components/Rendering/Camera.h"
#include "Components/Rendering/MeshRenderer.h"
#include "Components/Rendering/Sprite2D.h"
#include "Components/Transform.h"
#include "ECS/Component/ComponentFactory.h"
#include "ECS/Component/ComponentRegistry.h"
#include "ECS/ECSTemplates.h"
#include "ECS/Entity.h"
#include "ECS/World.h"
#include "ECS/WorldTemplateImplementations.inl"
#include "TestTempDir.h"

#include <gtest/gtest.h>

#include <filesystem>

#include <algorithm>
#include <cmath>
#include <numbers>
#include <vector>

using namespace GameEngine;
using namespace GameEngine::SpecialtyShowcase;

namespace
{

bool IsFiniteColor(const ColorLinear& c)
{
    return std::isfinite(c.r) && std::isfinite(c.g) && std::isfinite(c.b) && std::isfinite(c.a);
}

bool IsFiniteVec(const Mathematics::Vector3& v)
{
    return std::isfinite(v.x) && std::isfinite(v.y) && std::isfinite(v.z);
}

SimpleImage MakeRampImage(int w, int h, float bias = 0.0f)
{
    SimpleImage img(w, h, ColorLinear(0.0f, 0.0f, 0.0f, 1.0f));
    for (int y = 0; y < h; ++y)
    {
        for (int x = 0; x < w; ++x)
        {
            const float u = static_cast<float>(x) / static_cast<float>(std::max(1, w - 1));
            const float v = static_cast<float>(y) / static_cast<float>(std::max(1, h - 1));
            img.At(x, y) = ColorLinear(
                std::clamp(u + bias, 0.0f, 1.0f),
                std::clamp(v, 0.0f, 1.0f),
                std::clamp(0.5f * (u + v), 0.0f, 1.0f),
                1.0f);
        }
    }
    return img;
}

SimpleImage MakeDiskSprite(int size, float radius)
{
    SimpleImage img(size, size, ColorLinear(0.0f, 0.0f, 0.0f, 0.0f));
    const float c = 0.5f * static_cast<float>(size - 1);
    for (int y = 0; y < size; ++y)
    {
        for (int x = 0; x < size; ++x)
        {
            if (std::hypot(static_cast<float>(x) - c, static_cast<float>(y) - c) <= radius)
                img.At(x, y) = ColorLinear(0.3f, 0.7f, 0.95f, 1.0f);
        }
    }
    return img;
}

} // namespace

// --- Group 1: Optical & Spectral (10 slugs) ---

TEST(SpecialtyOpticalSpectral, BlackHoleLensingDeflectsAndCaptures)
{
    BlackHoleLensingParams grazing;
    grazing.ImpactParameter = 3.2f;
    const auto gRes = EvaluateBlackHoleLensing(grazing);
    EXPECT_FALSE(gRes.Captured);
    EXPECT_GT(gRes.DeflectionRadians, 0.3f);
    EXPECT_TRUE(IsFiniteColor(gRes.DiskColor));

    BlackHoleLensingParams farRay = grazing;
    farRay.ImpactParameter = 14.0f;
    const auto fRes = EvaluateBlackHoleLensing(farRay);
    EXPECT_LT(fRes.DeflectionRadians, gRes.DeflectionRadians);

    BlackHoleLensingParams plunge = grazing;
    plunge.ImpactParameter = 1.2f;
    EXPECT_TRUE(EvaluateBlackHoleLensing(plunge).Captured);

    const ColorLinear cool = EvaluateBlackbodyLinearRgb(3000.0f);
    const ColorLinear hot = EvaluateBlackbodyLinearRgb(14000.0f);
    EXPECT_GT(cool.r, cool.b);
    EXPECT_GT(hot.b, hot.r);
}

TEST(SpecialtyOpticalSpectral, NebulaSkyIsDeterministicAndBounded)
{
    NebulaSkyParams p;
    const auto r1 = EvaluateNebulaSky(p);
    const auto r2 = EvaluateNebulaSky(p);
    EXPECT_EQ(r1.Radiance, r2.Radiance);
    EXPECT_FLOAT_EQ(r1.IntegratedDensity, r2.IntegratedDensity);
    EXPECT_GE(r1.Transmittance, 0.0f);
    EXPECT_LE(r1.Transmittance, 1.0f);
    EXPECT_TRUE(IsFiniteColor(r1.Radiance));

    p.Seed = 4242u;
    const auto r3 = EvaluateNebulaSky(p);
    EXPECT_NE(r1.IntegratedDensity, r3.IntegratedDensity);
}

TEST(SpecialtyOpticalSpectral, GemstoneDispersionAndThinFilmInterference)
{
    GemstoneShadingParams p;
    const auto r1 = EvaluateGemstoneShading(p);
    EXPECT_GT(r1.IorBlue, r1.IorGreen);
    EXPECT_GT(r1.IorGreen, r1.IorRed);
    EXPECT_GT(r1.DispersionSpreadDegrees, 0.1f);
    EXPECT_TRUE(IsFiniteVec(r1.RefractedRed));
    EXPECT_TRUE(IsFiniteVec(r1.RefractedBlue));
    EXPECT_TRUE(IsFiniteColor(r1.ThinFilmReflectance));

    p.FilmThicknessNm = 680.0f;
    const auto r2 = EvaluateGemstoneShading(p);
    EXPECT_NE(r1.ThinFilmReflectance, r2.ThinFilmReflectance);
}

TEST(SpecialtyOpticalSpectral, FeatherAlphaAndAnisotropicGlint)
{
    FeatherShadingParams rachis;
    rachis.U = 0.5f;
    rachis.V = 0.5f;
    const auto rCenter = EvaluateFeatherShading(rachis);
    EXPECT_FLOAT_EQ(rCenter.RachisMask, 1.0f);
    EXPECT_FLOAT_EQ(rCenter.Alpha, 1.0f);
    EXPECT_TRUE(IsFiniteColor(rCenter.Radiance));

    FeatherShadingParams outside = rachis;
    outside.U = 0.01f;
    outside.V = 0.05f;
    const auto rOut = EvaluateFeatherShading(outside);
    EXPECT_FLOAT_EQ(rOut.Alpha, 0.0f);
}

TEST(SpecialtyOpticalSpectral, SphereSoftShadowVisibilityRange)
{
    SphereSoftShadowParams clear;
    clear.OccluderCenter = {10.0f, 5.0f, 0.0f};
    EXPECT_FLOAT_EQ(EvaluateSphereSoftShadow(clear).Visibility, 1.0f);

    SphereSoftShadowParams blocked = clear;
    blocked.OccluderCenter = {0.0f, 3.0f, 0.0f};
    blocked.OccluderRadius = 2.0f;
    EXPECT_FLOAT_EQ(EvaluateSphereSoftShadow(blocked).Visibility, 0.0f);

    SphereSoftShadowParams partial = clear;
    partial.OccluderCenter = {0.4f, 5.0f, 0.0f};
    partial.OccluderRadius = 0.9f;
    const auto pRes = EvaluateSphereSoftShadow(partial);
    EXPECT_GT(pRes.Visibility, 0.0f);
    EXPECT_LT(pRes.Visibility, 1.0f);
}

TEST(SpecialtyOpticalSpectral, SpectralTransportAndSkyConversion)
{
    SpectralTransportParams nearP;
    nearP.PathDistance = 1.0f;
    SpectralTransportParams farP = nearP;
    farP.PathDistance = 8.0f;

    const auto rNear = EvaluateSpectralTransport(nearP);
    const auto rFar = EvaluateSpectralTransport(farP);
    EXPECT_GT(rNear.MeanTransmittance, rFar.MeanTransmittance);
    EXPECT_TRUE(IsFiniteColor(rNear.LinearRgb));
    for (float wl : rNear.WavelengthsNm)
    {
        EXPECT_GE(wl, 380.0f);
        EXPECT_LE(wl, 780.0f);
    }

    SpectralSkyParams zenith;
    zenith.ViewDirection = {0.0f, 1.0f, 0.0f};
    const auto sky = EvaluateSpectralSky(zenith);
    EXPECT_TRUE(IsFiniteColor(sky.LinearRgb));
    EXPECT_GT(sky.LinearRgb.b, sky.LinearRgb.r);
    EXPECT_GT(sky.ChromaticityX, 0.0f);
    EXPECT_LT(sky.ChromaticityX, 1.0f);
}

TEST(SpecialtyOpticalSpectral, CausticPhotonsConserveEnergyAndFocus)
{
    CausticPhotonParams p;
    p.GridResolution = 24;
    p.PhotonGridSide = 20;
    const auto r = EvaluateCausticPhotonMap(p);
    EXPECT_EQ(r.DepositedPhotons, 400);
    EXPECT_NEAR(r.TotalEnergy, static_cast<float>(p.GridResolution * p.GridResolution), 0.1f);
    EXPECT_GT(r.PeakIrradiance, r.MeanIrradiance);
}

TEST(SpecialtyOpticalSpectral, PaletteRampAndRoomDaylight)
{
    PaletteRampParams dark;
    dark.ShadowAttenuation = 0.0f;
    EXPECT_EQ(EvaluatePaletteRampLighting(dark).SelectedBand, 0);

    PaletteRampParams bright;
    bright.Normal = {0.0f, 1.0f, 0.0f};
    bright.LightDir = {0.0f, 1.0f, 0.0f};
    bright.ShadowAttenuation = 1.0f;
    bright.DitherStrength = 0.0f;
    EXPECT_EQ(EvaluatePaletteRampLighting(bright).SelectedBand, 4);

    RoomDaylightParams nearWin;
    nearWin.PointDistanceFromWall = 1.2f;
    RoomDaylightParams deepRoom = nearWin;
    deepRoom.PointDistanceFromWall = 5.0f;
    const auto dNear = EvaluateRoomDaylight(nearWin);
    const auto dDeep = EvaluateRoomDaylight(deepRoom);
    EXPECT_GT(dNear.SkyFactorPercent, dDeep.SkyFactorPercent);
    EXPECT_GT(dNear.InteriorIrradianceLux, dDeep.InteriorIrradianceLux);
}

// --- Group 2: Media & Sprites (6 slugs) ---

TEST(SpecialtyMediaSprites, TapeDubAndVideoScanProcessor)
{
    std::vector<float> wave(1024, 0.0f);
    constexpr float kTwoPi = 2.0f * std::numbers::pi_v<float>;
    for (std::size_t i = 0; i < wave.size(); ++i)
        wave[i] = 0.8f * std::sin(kTwoPi * 330.0f * static_cast<float>(i) / 48000.0f);

    const auto tapeA = ProcessAnalogTapeDub(wave, {});
    const auto tapeB = ProcessAnalogTapeDub(wave, {});
    ASSERT_EQ(tapeA.Samples.size(), wave.size());
    EXPECT_FLOAT_EQ(tapeA.OutputRms, tapeB.OutputRms);
    EXPECT_GT(tapeA.OutputRms, 0.05f);
    EXPECT_LT(tapeA.PeakMagnitude, 1.5f);

    const SimpleImage dark(8, 8, ColorLinear(0.05f, 0.05f, 0.05f, 1.0f));
    const SimpleImage bright(8, 8, ColorLinear(0.9f, 0.9f, 0.9f, 1.0f));
    VideoScanParams scanParams;
    scanParams.ScanlineDepth = 0.5f;
    scanParams.PhosphorPersistence = 0.6f;
    scanParams.JitterPixels = 0.0f;
    scanParams.GrilleStrength = 0.0f;
    const auto scan = ProcessVideoScanlinePass(dark, bright, scanParams);
    EXPECT_GT(scan.MeanPersistenceContribution, 0.2f);
    EXPECT_GT(scan.Output.At(2, 0).r, scan.Output.At(2, 1).r);
}

TEST(SpecialtyMediaSprites, SpriteStackingAndHullReconstruction)
{
    std::vector<SimpleImage> slices(5, MakeDiskSprite(16, 4.5f));
    const auto stack = RenderSpriteStack(slices, {24, 24, 0.5f, 1.0f, 0.5f});
    EXPECT_EQ(stack.RenderedSlices, 5);
    EXPECT_GT(stack.OpaquePixels, 20);

    const SimpleImage disk = MakeDiskSprite(24, 7.0f);
    const auto hull = ReconstructSpriteHull(disk, 0.5f, 0.4f);
    EXPECT_GE(hull.Contour.size(), 6u);
    EXPECT_EQ(hull.Indices.size(), static_cast<std::size_t>(hull.TriangleCount * 3));
    EXPECT_GT(hull.SignedArea, 10.0f);
    for (std::uint32_t idx : hull.Indices)
        EXPECT_LT(idx, static_cast<std::uint32_t>(hull.Contour.size()));
}

TEST(SpecialtyMediaSprites, TurntableCacheAndDuplicateFrameSuppression)
{
    TurntableSpriteCache cache(2, 8);
    std::uint64_t hash = 0;
    EXPECT_FALSE(cache.FetchOrInsert(0.0f, 11u, hash));
    EXPECT_TRUE(cache.FetchOrInsert(0.01f, 99u, hash));
    EXPECT_EQ(hash, 11u);
    EXPECT_FALSE(cache.FetchOrInsert(1.57f, 22u, hash));
    EXPECT_FALSE(cache.FetchOrInsert(3.14f, 33u, hash)); // evicts bucket 0 (or oldest)
    EXPECT_EQ(cache.GetEntryCount(), 2);
    EXPECT_EQ(cache.GetEvictions(), 1u);
    EXPECT_EQ(cache.GetHits(), 1u);
    EXPECT_EQ(cache.GetMisses(), 3u);
    EXPECT_FLOAT_EQ(cache.GetHitRate(), 0.25f);

    const SimpleImage a = MakeRampImage(16, 16, 0.0f);
    const SimpleImage b = MakeRampImage(16, 16, 0.45f);
    const auto dup = EvaluateDuplicateFrame(a, a, {});
    const auto changed = EvaluateDuplicateFrame(a, b, {});
    EXPECT_TRUE(dup.Suppressed);
    EXPECT_EQ(dup.HammingDistance, 0);
    EXPECT_FLOAT_EQ(dup.NormalizedSad, 0.0f);
    EXPECT_FALSE(changed.Suppressed);
    EXPECT_GT(changed.NormalizedSad, 0.05f);
}

// --- Group 3: Physics, Camera & Geometry (11 slugs) ---

TEST(SpecialtyPhysicsCameraGeo, FlightPhysicsAndTrafficHandoff)
{
    FlightState flight;
    FlightControlInput ctrl;
    FlightBodyParams params;
    for (int i = 0; i < 60; ++i)
        StepFlightPhysics(flight, ctrl, params, 1.0f / 60.0f);
    EXPECT_TRUE(IsFiniteVec(flight.Position));
    EXPECT_GT(flight.Position.z, 25.0f);
    EXPECT_GT(flight.LiftMagnitude, 0.0f);
    EXPECT_GT(flight.DragMagnitude, 0.0f);

    TrafficBodyState body;
    const bool ignored = EvaluateTrafficCollisionHandoff(body, {0, 0, 0}, {0, 0, 11.9f}, 100.0f, 5000.0f);
    EXPECT_FALSE(ignored);
    EXPECT_EQ(body.Mode, TrafficBodyMode::Kinematic);

    const bool tripped = EvaluateTrafficCollisionHandoff(body, {0.5f, 0.0f, 0.0f}, {-12.0f, 0.0f, 0.0f}, 1500.0f, 5000.0f);
    EXPECT_TRUE(tripped);
    EXPECT_EQ(body.Mode, TrafficBodyMode::Dynamic);
    EXPECT_GT(body.AngularVelocity.Length(), 0.0f);
}

TEST(SpecialtyPhysicsCameraGeo, ExactIntersectionsAndCurvedContacts)
{
    float t = 0.0f;
    EXPECT_TRUE(IntersectSegmentTriangle({0.2f, 0.2f, -1.0f}, {0.2f, 0.2f, 1.0f},
                                         {0, 0, 0}, {1, 0, 0}, {0, 1, 0}, t));
    EXPECT_NEAR(t, 0.5f, 1e-4f);
    EXPECT_FALSE(IntersectSegmentTriangle({2.0f, 2.0f, -1.0f}, {2.0f, 2.0f, 1.0f},
                                          {0, 0, 0}, {1, 0, 0}, {0, 1, 0}, t));

    float tMin = 0.0f;
    float tMax = 0.0f;
    EXPECT_TRUE(IntersectSegmentAabb({-3, 0, 0}, {3, 0, 0}, {{-1, -1, -1}, {1, 1, 1}}, tMin, tMax));
    EXPECT_TRUE(IntersectSegmentSphere({-3, 0, 0}, {3, 0, 0}, {0, 0, 0}, 1.0f, t));
    EXPECT_TRUE(IntersectAabbAabb({{0, 0, 0}, {2, 2, 2}}, {{1, 1, 1}, {3, 3, 3}}));
    EXPECT_TRUE(IntersectSphereAabb({2.2f, 0, 0}, 0.5f, {{0, -1, -1}, {2, 1, 1}}));
    EXPECT_FALSE(IntersectObbObb({{0, 0, 0}, {1, 1, 1}, {}}, {{3.5f, 0, 0}, {1, 1, 1}, {}}));

    const auto ss = GenerateSphereSphereContact({0, 0, 0}, 1.0f, {1.5f, 0, 0}, 1.0f);
    ASSERT_TRUE(ss.HasContact);
    EXPECT_NEAR(ss.PenetrationDepth, 0.5f, 1e-4f);
    const auto sc = GenerateSphereCapsuleContact({0.9f, 1.0f, 0.0f}, 0.5f, {{0, 0, 0}, {0, 2, 0}, 0.5f});
    EXPECT_TRUE(sc.HasContact);
    const auto cc = GenerateCapsuleCapsuleContact({{0, 0, 0}, {0, 2, 0}, 0.5f}, {{0.8f, 0, 0}, {0.8f, 2, 0}, 0.5f});
    EXPECT_TRUE(cc.HasContact);
    const auto cyl = GenerateSphereCylinderContact({0.7f, 0.0f, 0.0f}, 0.5f, {{0, 0, 0}, 1.0f, 0.5f});
    EXPECT_TRUE(cyl.HasContact);
}

TEST(SpecialtyPhysicsCameraGeo, CameraRigsJoineryVoxelsSlabAndPhysarum)
{
    SkiCameraState ski;
    for (int i = 0; i < 40; ++i)
        UpdateTerrainAwareSkiCamera(ski, {0, 5, 10}, {0, 0, 1}, 6.0f, -0.4f, {}, 1.0f / 60.0f);
    EXPECT_GE(ski.Position.y, 7.39f);

    NamedCameraViewRegistry views;
    views.SetView("A", {{0, 0, 0}, Mathematics::Quaternion::Identity(), 50.0f});
    views.SetView("B", {{10, 0, 0}, Mathematics::Quaternion::Identity(), 70.0f});
    NamedCameraPose mid;
    ASSERT_TRUE(views.Interpolate("A", "B", 0.5f, mid));
    EXPECT_NEAR(mid.Position.x, 5.0f, 1e-3f);
    EXPECT_NEAR(mid.FovDegrees, 60.0f, 1e-3f);
    NamedCameraPose blend;
    ASSERT_TRUE(views.BlendWeighted({{"A", 3.0f}, {"B", 1.0f}}, blend));
    EXPECT_NEAR(blend.Position.x, 2.5f, 1e-3f);

    FreeCameraOverrideStack freeCam;
    freeCam.PushOverride(mid);
    freeCam.UpdateActive({1.0f, 0.0f, 0.0f, 0.0f, 0.0f, 6.0f}, 1.0f);
    EXPECT_GT((freeCam.GetActivePose().Position - mid.Position).Length(), 1.0f);
    NamedCameraPose restored;
    ASSERT_TRUE(freeCam.PopOverride(restored));
    EXPECT_NEAR((restored.Position - mid.Position).Length(), 0.0f, 1e-5f);

    const auto mt = GenerateTimberJoineryCut({JoineryKind::MortiseAndTenon});
    EXPECT_NEAR(mt.RemovedVolume + mt.RemainingVolume, mt.OriginalVolume, 1e-5f);
    const auto dt = GenerateTimberJoineryCut({JoineryKind::Dovetail});
    EXPECT_GT(dt.TenonTipWidth, dt.TenonBaseWidth);

    constexpr int kRes = 6;
    std::vector<std::uint8_t> fullMask(kRes * kRes, 1u);
    const auto vox = CarveVoxelsFromSilhouettes(kRes, fullMask, fullMask, fullMask);
    EXPECT_EQ(vox.SurvivingVoxels, kRes * kRes * kRes);
    EXPECT_FLOAT_EQ(vox.FillRatio, 1.0f);

    const auto grid = SolveSlabSplitGrid({0, 0, 300, 180}, {1, 2, 1, 3, 2}, 4.0f);
    EXPECT_EQ(grid.Cells.size(), 5u);
    EXPECT_FALSE(grid.HasOverlap);

    const auto slime1 = SimulatePhysarumSlimeMold({});
    const auto slime2 = SimulatePhysarumSlimeMold({});
    EXPECT_FLOAT_EQ(slime1.TotalTrail, slime2.TotalTrail);
    EXPECT_GT(slime1.TotalTrail, 1.0f);
    EXPECT_GT(slime1.NonZeroFraction, 0.1f);
}

// --- Group 4: Gameplay Systems & Tools (11 slugs) ---

TEST(SpecialtyGameplayTools, BalanceHistoryReplayAndTurns)
{
    CombatArchetype strong{160.0f, 22.0f, 0.9f, 0.25f, 1.8f, 6.0f, 100.0f};
    CombatArchetype weak{80.0f, 9.0f, 1.1f, 0.05f, 1.5f, 2.0f, 100.0f};
    const auto bal = RunHeadlessBalanceSimulation(strong, weak, 250, 7u);
    EXPECT_GT(bal.FighterAWinRate, 0.9f);
    EXPECT_GT(bal.FighterAMeanDps, bal.FighterBMeanDps);

    const GameSnapshotState start{100, 20, 0, {0, 0, 0}};
    ReversibleGameStateStack undo(start);
    undo.Apply({"Damage", -30, 0, 0, {1, 0, 0}});
    undo.Apply({"Coin", 0, 15, 10, {0, 2, 0}});
    EXPECT_TRUE(undo.Undo());
    EXPECT_TRUE(undo.Undo());
    EXPECT_EQ(undo.GetState(), start);
    EXPECT_TRUE(undo.Redo());
    EXPECT_EQ(undo.GetState().Health, 70);
    undo.Apply({"Branch", 0, 5, 0, {0, 0, 0}});
    EXPECT_EQ(undo.GetRedoCount(), 0);

    const std::vector<ReplayInputEvent> inputs = {{2, 1, 5}, {7, 3, -2}};
    const auto rec = RecordSeededScenario(98765ULL, 16u, inputs);
    EXPECT_TRUE(VerifySeededScenarioReplay(rec, inputs).ExactMatch);
    auto badInputs = inputs;
    badInputs[1].ActionCode = 9;
    const auto bad = VerifySeededScenarioReplay(rec, badInputs);
    EXPECT_FALSE(bad.ExactMatch);
    EXPECT_EQ(bad.FirstDivergenceTick, 7);

    const auto turns = SimulateEnergyTurnOrder({{"Fast", 20.0f, 0.0f, 100.0f}, {"Slow", 10.0f, 0.0f, 100.0f}}, 9);
    int fastActs = 0;
    for (const auto& name : turns.TurnOrder)
        if (name == "Fast") ++fastActs;
    EXPECT_EQ(fastActs, 6);
}

TEST(SpecialtyGameplayTools, WantedArmorPetNamesCreaturesReefAndTypes)
{
    WantedState w;
    WantedParams wp;
    AddWantedHeat(w, 220.0f, wp);
    EXPECT_EQ(w.Tier, 3);
    StepWantedSystem(w, true, 5.0f, wp);
    EXPECT_FLOAT_EQ(w.CooldownRemainingSec, wp.CooldownDurationSec);
    for (int i = 0; i < 20; ++i)
        StepWantedSystem(w, false, 1.0f, wp);
    EXPECT_LT(w.Heat, 100.0f);
    EXPECT_LT(w.Tier, 2);

    const auto perp = EvaluateArmorPenetration({60.0f, 0.0f, 80.0f, 0.0f, 72.0f, 1500.0f});
    const auto sloped = EvaluateArmorPenetration({60.0f, 55.0f, 80.0f, 5.0f, 72.0f, 1500.0f});
    const auto rico = EvaluateArmorPenetration({60.0f, 78.0f, 150.0f, 5.0f, 72.0f, 1500.0f});
    EXPECT_GT(sloped.EffectiveThicknessMm, perp.EffectiveThicknessMm);
    EXPECT_GT(perp.PenetrationProbability, sloped.PenetrationProbability);
    EXPECT_TRUE(rico.Ricocheted);

    PetAgentState pet;
    IssuePetCommand(pet, PetCommand::FetchTarget, {8.0f, 0.0f, 0.0f});
    for (int i = 0; i < 60; ++i)
        StepPetAgent(pet, {0.0f, 0.0f, 0.0f}, 6.0f, 0.1f);
    EXPECT_EQ(pet.Mode, PetState::Follow);
    EXPECT_GE(pet.TransitionCount, 2);

    EXPECT_EQ(GenerateMarkovName(55u), GenerateMarkovName(55u));
    EXPECT_NE(GenerateMarkovName(55u), GenerateMarkovName(56u));

    const auto creature = SynthesizePixelCreature({});
    EXPECT_TRUE(creature.HorizontallySymmetric);
    EXPECT_GT(creature.SolidPixels, 10);
    EXPECT_GT(creature.OutlinePixels, 8);

    const auto reef = GenerateReefOrganism(123u, 3, 8);
    EXPECT_EQ(reef.CoralBranches.size(), 15u);
    EXPECT_LT(reef.CenterSdf, 0.0f);
    EXPECT_GT(reef.ExteriorSdf, 0.0f);

    // Hindley-Milner checks: id, let-polymorphism, arithmetic, mismatch, occurs-check.
    const auto id = ScriptExpr::Lambda("x", ScriptExpr::Var("x"));
    const auto idRes = InferScriptExpressionType(id);
    EXPECT_TRUE(idRes.Success);
    EXPECT_EQ(idRes.InferredType, "a -> a");

    const auto poly = ScriptExpr::Let(
        "id", id,
        ScriptExpr::If(
            ScriptExpr::App(ScriptExpr::Var("id"), ScriptExpr::Bool()),
            ScriptExpr::App(ScriptExpr::Var("id"), ScriptExpr::Int()),
            ScriptExpr::Int()));
    const auto polyRes = InferScriptExpressionType(poly);
    EXPECT_TRUE(polyRes.Success);
    EXPECT_EQ(polyRes.InferredType, "Int");

    const auto badAdd = ScriptExpr::BinOp("+", ScriptExpr::Int(), ScriptExpr::Bool());
    EXPECT_FALSE(InferScriptExpressionType(badAdd).Success);

    const auto selfApp = ScriptExpr::Lambda("x", ScriptExpr::App(ScriptExpr::Var("x"), ScriptExpr::Var("x")));
    EXPECT_FALSE(InferScriptExpressionType(selfApp).Success);
}

TEST(SpecialtyShowcaseCatalog, All38EvaluatorsPassDeterministically)
{
    const auto& catalog = GetShowcaseCatalog();
    ASSERT_EQ(catalog.size(), 38u);

    const auto first = RunAllShowcaseChecks();
    const auto second = RunAllShowcaseChecks();
    ASSERT_EQ(first.size(), 38u);
    ASSERT_EQ(second.size(), 38u);

    for (std::size_t i = 0; i < catalog.size(); ++i)
    {
        EXPECT_TRUE(first[i].Passed) << "Failed evaluator: " << catalog[i].Slug << " (" << first[i].Summary << ")";
        EXPECT_EQ(first[i].Passed, second[i].Passed) << "Non-deterministic pass flag: " << catalog[i].Slug;
        EXPECT_EQ(first[i].Summary, second[i].Summary) << "Non-deterministic summary: " << catalog[i].Slug;
    }
}

TEST(SpecialtyShowcaseSceneBuilder, SpawnsAll38DemosAndRespectsOverrides)
{
    using GameEngine::GUID;
    namespace Components = GameEngine::Components;
    namespace ECS = GameEngine::ECS;
    namespace TestUtils = GameEngine::TestUtils;
    using namespace GameEngine::SpecialtyShowcase;

    TestUtils::ScopedTempDir temp(TestUtils::MakeUniqueTempDirectory("specialty_showcase_all"));
    const auto& catalog = GetShowcaseCatalog();
    ASSERT_EQ(catalog.size(), 38u);

    const GUID customObj = GUID::Derive(GUID::Null(), "test:showcase-hero");
    const GUID customMat = GUID::Derive(GUID::Null(), "test:showcase-mat");

    for (std::size_t i = 0; i < catalog.size(); ++i)
    {
        ECS::World world;
        ShowcaseSceneOverrides overrides;
        if (i == 0u)
        {
            overrides.SubjectAsset = customObj;
            overrides.SurfaceMaterialAsset = customMat;
        }
        const ShowcaseSceneSpawnReport report = SpawnShowcaseDemoInWorld(
            world, static_cast<int>(i), overrides, temp.Path(), {}, nullptr);
        ASSERT_TRUE(report.RootEntity.IsValid()) << catalog[i].Slug;
        EXPECT_GE(report.EntitiesSpawned, 2) << catalog[i].Slug;
        EXPECT_FALSE(report.WrittenFiles.empty()) << catalog[i].Slug;
        EXPECT_FALSE(report.Summary.empty()) << catalog[i].Slug;

        if (i == 0u)
        {
            bool sawOverride = false;
            world.Query<ECS::Read<Components::MeshRenderer>>().Each(
                [&](ECS::EntityHandle, const Components::MeshRenderer& mr) {
                    if (mr.modelAssetGuid.ToGuid() == customObj && mr.materialAssetGuid.ToGuid() == customMat)
                        sawOverride = true;
                });
            EXPECT_TRUE(sawOverride);
        }
    }

    EXPECT_TRUE(std::filesystem::exists(temp.Path() / "silhouette-voxel-carving" / "carved_voxels.obj"));
    EXPECT_TRUE(std::filesystem::exists(temp.Path() / "procedural-pixel-creatures" / "pixel_creature.png"));
    EXPECT_TRUE(std::filesystem::exists(temp.Path() / "procedural-reef-organisms" / "coral_reef.obj"));
    EXPECT_TRUE(std::filesystem::exists(temp.Path() / "physarum-slime-mold" / "physarum_trail.png"));
}

TEST(ShowcaseSceneSpawner, SkipsUnregisteredAndSpawnsRegisteredComponentsOnRing)
{
    namespace Components = GameEngine::Components;
    namespace ECS = GameEngine::ECS;

    struct TestSdfProceduralGeometry
    {
        float Value = 1.0f;
    };
    struct TestBotanicalGrowth
    {
        float Height = 2.5f;
    };

    const ECS::ComponentTypeId sdfId = ECS::GetComponentTypeId<TestSdfProceduralGeometry>();
    const ECS::ComponentTypeId botId = ECS::GetComponentTypeId<TestBotanicalGrowth>();

    struct ScopedUnregister
    {
        std::vector<ECS::ComponentTypeId> Ids;
        ~ScopedUnregister()
        {
            for (const ECS::ComponentTypeId id : Ids)
            {
                ECS::ComponentFactory::UnregisterForTests(id);
                ECS::ComponentRegistry::UnregisterComponentForTests(id);
            }
        }
    } guard;

    {
        ECS::World emptyWorld;
        EXPECT_EQ(SpawnLiveShowcaseRing(emptyWorld, 10.0f), 0u);
    }

    ECS::ComponentRegistry::RegisterComponent<TestSdfProceduralGeometry>("SdfProceduralGeometry");
    guard.Ids.push_back(sdfId);
    const TestSdfProceduralGeometry sdfDefaults{};
    ECS::ComponentFactory::RegisterDefaultBytes(sdfId, &sdfDefaults, sizeof(sdfDefaults), /*addable=*/true);

    // Register the second component with a namespace prefix to verify suffix fallback matching.
    ECS::ComponentRegistry::RegisterComponent<TestBotanicalGrowth>("GameEngine::Components::BotanicalGrowth");
    guard.Ids.push_back(botId);
    const TestBotanicalGrowth botDefaults{};
    ECS::ComponentFactory::RegisterDefaultBytes(botId, &botDefaults, sizeof(botDefaults), /*addable=*/true);

    ECS::World world;
    constexpr float kRadius = 12.0f;
    const std::size_t spawned = SpawnLiveShowcaseRing(world, kRadius);
    EXPECT_EQ(spawned, 2u);

    bool sawSdf = false;
    bool sawBot = false;
    std::vector<Mathematics::Vector3> positions;
    world.Query<ECS::Read<Components::Name>, ECS::Read<Components::Transform>>().Each(
        [&](ECS::EntityHandle entity, const Components::Name& name, const Components::Transform& xf) {
            const Mathematics::WorldPosition wp = xf.GetPosition();
            const Mathematics::Vector3 pos(static_cast<float>(wp.X),
                                           static_cast<float>(wp.Y),
                                           static_cast<float>(wp.Z));
            positions.push_back(pos);
            EXPECT_NEAR(std::hypot(pos.x, pos.z), kRadius, 1e-3f);
            EXPECT_NEAR(pos.y, 0.0f, 1e-4f);

            const std::string_view view = name.View();
            if (view == "Showcase_SdfProceduralGeometry")
            {
                sawSdf = true;
                EXPECT_TRUE(world.HasComponent(entity, sdfId));
            }
            else if (view == "Showcase_BotanicalGrowth")
            {
                sawBot = true;
                EXPECT_TRUE(world.HasComponent(entity, botId));
            }
        });

    EXPECT_EQ(positions.size(), 2u);
    EXPECT_TRUE(sawSdf);
    EXPECT_TRUE(sawBot);
    if (positions.size() == 2u)
        EXPECT_NEAR((positions[0] - positions[1]).Length(), 2.0f * kRadius, 1e-3f);
}
