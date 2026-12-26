#include "SpecialtyShowcaseCatalog.h"

#include "GameplaySystemsAndTools.h"
#include "MediaAndSprites.h"
#include "OpticalAndSpectral.h"
#include "PhysicsCameraAndGeometry.h"
#include "Types/FormatNumber.h"

#include <algorithm>
#include <cmath>
#include <numbers>

namespace GameEngine::SpecialtyShowcase
{
namespace
{

constexpr float kPi = std::numbers::pi_v<float>;

bool AllFinite(const ColorLinear& c)
{
    return std::isfinite(c.r) && std::isfinite(c.g) && std::isfinite(c.b) && std::isfinite(c.a);
}

bool AllFinite(const Mathematics::Vector3& v)
{
    return std::isfinite(v.x) && std::isfinite(v.y) && std::isfinite(v.z);
}

SimpleImage MakeTestGradient(int w, int h, float shift = 0.0f)
{
    SimpleImage img(w, h, ColorLinear(0.0f, 0.0f, 0.0f, 1.0f));
    for (int y = 0; y < h; ++y)
    {
        for (int x = 0; x < w; ++x)
        {
            const float u = static_cast<float>(x) / static_cast<float>(std::max(1, w - 1));
            const float v = static_cast<float>(y) / static_cast<float>(std::max(1, h - 1));
            img.At(x, y) = ColorLinear(
                std::clamp(u + shift, 0.0f, 1.0f),
                std::clamp(v, 0.0f, 1.0f),
                std::clamp(0.5f * (1.0f - u + v), 0.0f, 1.0f),
                1.0f);
        }
    }
    return img;
}

SimpleImage MakeCircleSprite(int size, float radius)
{
    SimpleImage img(size, size, ColorLinear(0.0f, 0.0f, 0.0f, 0.0f));
    const float c = 0.5f * static_cast<float>(size - 1);
    for (int y = 0; y < size; ++y)
    {
        for (int x = 0; x < size; ++x)
        {
            if (std::hypot(static_cast<float>(x) - c, static_cast<float>(y) - c) <= radius)
                img.At(x, y) = ColorLinear(0.45f, 0.78f, 0.96f, 1.0f);
        }
    }
    return img;
}

// --- Group 1: Optical & Spectral (10) ---
ShowcaseCheckResult DemoBlackHole()
{
    BlackHoleLensingParams p;
    p.ImpactParameter = 3.2f;
    const auto r = EvaluateBlackHoleLensing(p);
    const bool ok = std::isfinite(r.DeflectionRadians) && AllFinite(r.DiskColor) &&
                    r.DeflectionRadians > 0.2f && !r.Captured;
    return {ok, "deflect=" + FormatFixed(r.DeflectionRadians, 3) + " rad, rMin=" +
                FormatFixed(r.ClosestApproachRadius, 2) + ", T=" + FormatFixed(r.DiskTemperatureKelvin, 0) + "K"};
}

ShowcaseCheckResult DemoNebula()
{
    NebulaSkyParams p;
    const auto r = EvaluateNebulaSky(p);
    const bool ok = AllFinite(r.Radiance) && std::isfinite(r.IntegratedDensity) && r.Transmittance >= 0.0f && r.Transmittance <= 1.0f;
    return {ok, "density=" + FormatFixed(r.IntegratedDensity, 3) + ", T=" + FormatFixed(r.Transmittance, 3) +
                ", rgb=(" + FormatFixed(r.Radiance.r, 2) + "," + FormatFixed(r.Radiance.g, 2) + "," + FormatFixed(r.Radiance.b, 2) + ")"};
}

ShowcaseCheckResult DemoGemstone()
{
    GemstoneShadingParams p;
    const auto r = EvaluateGemstoneShading(p);
    const bool ok = AllFinite(r.RefractedRed) && AllFinite(r.RefractedBlue) && AllFinite(r.ThinFilmReflectance) &&
                    r.IorBlue > r.IorRed && r.DispersionSpreadDegrees > 0.1f;
    return {ok, "nR=" + FormatFixed(r.IorRed, 3) + ", nB=" + FormatFixed(r.IorBlue, 3) +
                ", spread=" + FormatFixed(r.DispersionSpreadDegrees, 2) + " deg"};
}

ShowcaseCheckResult DemoFeather()
{
    FeatherShadingParams p;
    const auto r = EvaluateFeatherShading(p);
    const bool ok = AllFinite(r.Radiance) && std::isfinite(r.Alpha) && r.Alpha >= 0.0f && r.Alpha <= 1.0f;
    return {ok, "alpha=" + FormatFixed(r.Alpha, 3) + ", glint1=" + FormatFixed(r.PrimaryGlint, 3) +
                ", glint2=" + FormatFixed(r.SecondaryGlint, 3)};
}

ShowcaseCheckResult DemoSphereShadow()
{
    SphereSoftShadowParams p;
    const auto r = EvaluateSphereSoftShadow(p);
    const bool ok = std::isfinite(r.Visibility) && r.Visibility > 0.0f && r.Visibility < 1.0f;
    return {ok, "vis=" + FormatFixed(r.Visibility, 3) + ", occluded=" + FormatFixed(r.OccludedFraction, 3) +
                ", omegaL=" + FormatFixed(r.LightSolidAngle, 3) + " sr"};
}

ShowcaseCheckResult DemoSpectralTransport()
{
    SpectralTransportParams p;
    const auto r = EvaluateSpectralTransport(p);
    const bool ok = AllFinite(r.CieXyz) && AllFinite(r.LinearRgb) && r.MeanTransmittance > 0.0f && r.MeanTransmittance < 1.0f;
    return {ok, "meanT=" + FormatFixed(r.MeanTransmittance, 3) + ", Y=" + FormatFixed(r.CieXyz.y, 3) +
                ", hero=" + FormatFixed(r.WavelengthsNm[0], 0) + "nm"};
}

ShowcaseCheckResult DemoSpectralSky()
{
    SpectralSkyParams p;
    const auto r = EvaluateSpectralSky(p);
    const bool ok = AllFinite(r.LinearRgb) && r.RelativeLuminance > 0.0f && r.ChromaticityX > 0.0f && r.ChromaticityY > 0.0f;
    return {ok, "xy=(" + FormatFixed(r.ChromaticityX, 3) + "," + FormatFixed(r.ChromaticityY, 3) +
                "), Y=" + FormatFixed(r.RelativeLuminance, 3)};
}

ShowcaseCheckResult DemoCaustics()
{
    CausticPhotonParams p;
    const auto r = EvaluateCausticPhotonMap(p);
    const bool ok = r.DepositedPhotons == p.PhotonGridSide * p.PhotonGridSide &&
                    std::isfinite(r.PeakIrradiance) && r.PeakIrradiance > r.MeanIrradiance;
    return {ok, "photons=" + std::to_string(r.DepositedPhotons) + ", peak=" + FormatFixed(r.PeakIrradiance, 2) +
                ", mean=" + FormatFixed(r.MeanIrradiance, 2)};
}

ShowcaseCheckResult DemoPaletteRamp()
{
    PaletteRampParams p;
    const auto r = EvaluatePaletteRampLighting(p);
    const bool ok = AllFinite(r.Color) && r.SelectedBand >= 0 && r.SelectedBand <= 4;
    return {ok, "band=" + std::to_string(r.SelectedBand) + ", raw=" + FormatFixed(r.RawTone, 3) +
                ", dither=" + FormatFixed(r.DitheredTone, 3)};
}

ShowcaseCheckResult DemoRoomDaylight()
{
    RoomDaylightParams p;
    const auto r = EvaluateRoomDaylight(p);
    const bool ok = r.SkySolidAngleSr > 0.0f && r.SkyFactorPercent > 0.0f && r.InteriorIrradianceLux > 0.0f;
    return {ok, "omega=" + FormatFixed(r.SkySolidAngleSr, 3) + " sr, DF=" + FormatFixed(r.DaylightFactorPercent, 2) +
                "%, lux=" + FormatFixed(r.InteriorIrradianceLux, 0)};
}

// --- Group 2: Media & Sprites (6) ---
ShowcaseCheckResult DemoTapeDub()
{
    std::vector<float> wave(512, 0.0f);
    for (std::size_t i = 0; i < wave.size(); ++i)
        wave[i] = 0.7f * std::sin(2.0f * kPi * 440.0f * static_cast<float>(i) / 48000.0f);
    const auto r = ProcessAnalogTapeDub(wave, {});
    const bool ok = r.Samples.size() == wave.size() && std::isfinite(r.OutputRms) && r.OutputRms > 0.05f;
    return {ok, "inRms=" + FormatFixed(r.InputRms, 3) + ", outRms=" + FormatFixed(r.OutputRms, 3) +
                ", peak=" + FormatFixed(r.PeakMagnitude, 3)};
}

ShowcaseCheckResult DemoVideoScan()
{
    const SimpleImage cur = MakeTestGradient(16, 16, 0.05f);
    const SimpleImage prev = MakeTestGradient(16, 16, 0.0f);
    const auto r = ProcessVideoScanlinePass(cur, prev, {});
    const bool ok = r.Output.IsValid() && std::isfinite(r.MeanLuminance) && r.MeanLuminance > 0.0f;
    return {ok, "meanLuma=" + FormatFixed(r.MeanLuminance, 3) + ", persist=" + FormatFixed(r.MeanPersistenceContribution, 3)};
}

ShowcaseCheckResult DemoSpriteStack()
{
    std::vector<SimpleImage> slices(6, MakeCircleSprite(18, 5.5f));
    const auto r = RenderSpriteStack(slices, {28, 28, 0.7f, 1.0f, 0.55f});
    const bool ok = r.RenderedSlices == 6 && r.OpaquePixels > 20;
    return {ok, "slices=" + std::to_string(r.RenderedSlices) + ", opaque=" + std::to_string(r.OpaquePixels) +
                ", shade=" + FormatFixed(r.MeanHeightShade, 3)};
}

ShowcaseCheckResult DemoSpriteHull()
{
    const SimpleImage sprite = MakeCircleSprite(20, 6.0f);
    const auto hull = ReconstructSpriteHull(sprite, 0.5f, 0.4f);
    const bool ok = hull.Contour.size() >= 3 && hull.TriangleCount >= 1 && hull.SignedArea > 1.0f;
    return {ok, "verts=" + std::to_string(hull.Contour.size()) + ", tris=" + std::to_string(hull.TriangleCount) +
                ", area=" + FormatFixed(hull.SignedArea, 1)};
}

ShowcaseCheckResult DemoTurntableCache()
{
    TurntableSpriteCache cache(4, 16);
    std::uint64_t outHash = 0;
    cache.FetchOrInsert(0.0f, 101u, outHash);
    cache.FetchOrInsert(0.02f, 999u, outHash);
    cache.FetchOrInsert(1.57f, 202u, outHash);
    cache.FetchOrInsert(1.58f, 999u, outHash);
    const bool ok = cache.GetHits() == 2 && cache.GetMisses() == 2;
    return {ok, "hits=" + std::to_string(cache.GetHits()) + ", misses=" + std::to_string(cache.GetMisses()) +
                ", rate=" + FormatFixed(cache.GetHitRate() * 100.0f, 0) + "%"};
}

ShowcaseCheckResult DemoDuplicateFrame()
{
    const SimpleImage a = MakeTestGradient(16, 16, 0.0f);
    const SimpleImage b = MakeTestGradient(16, 16, 0.5f);
    const auto same = EvaluateDuplicateFrame(a, a, {});
    const auto diff = EvaluateDuplicateFrame(a, b, {});
    const bool ok = same.Suppressed && !diff.Suppressed;
    return {ok, "sameSkip=" + std::string(same.Suppressed ? "true" : "false") +
                ", diffSAD=" + FormatFixed(diff.NormalizedSad, 3) + ", hamming=" + std::to_string(diff.HammingDistance)};
}

// --- Group 3: Physics, Camera & Geometry (11) ---
ShowcaseCheckResult DemoFlightPhysics()
{
    FlightState state;
    FlightControlInput input;
    FlightBodyParams params;
    for (int i = 0; i < 60; ++i)
        StepFlightPhysics(state, input, params, 1.0f / 60.0f);
    const bool ok = AllFinite(state.Position) && AllFinite(state.Velocity) && state.Position.z > 20.0f && state.LiftMagnitude > 0.0f;
    return {ok, "z=" + FormatFixed(state.Position.z, 1) + "m, lift=" + FormatFixed(state.LiftMagnitude, 0) +
                "N, drag=" + FormatFixed(state.DragMagnitude, 0) + "N"};
}

ShowcaseCheckResult DemoTrafficHandoff()
{
    TrafficBodyState body;
    const bool switched = EvaluateTrafficCollisionHandoff(
        body, Mathematics::Vector3(0.5f, 0.5f, 0.0f), Mathematics::Vector3(-8.0f, 0.0f, 2.0f), 1600.0f, 4000.0f);
    const bool ok = switched && body.Mode == TrafficBodyMode::Dynamic && body.LastImpactImpulse >= 4000.0f;
    return {ok, "mode=" + std::string(body.Mode == TrafficBodyMode::Dynamic ? "Dynamic" : "Kinematic") +
                ", impulse=" + FormatFixed(body.LastImpactImpulse, 0) + " Ns"};
}

ShowcaseCheckResult DemoIntersections()
{
    float tTri = 0.0f;
    const bool hitTri = IntersectSegmentTriangle(
        {0.2f, 0.2f, -1.0f}, {0.2f, 0.2f, 1.0f},
        {0.0f, 0.0f, 0.0f}, {1.0f, 0.0f, 0.0f}, {0.0f, 1.0f, 0.0f}, tTri);
    float tMin = 0.0f;
    float tMax = 0.0f;
    const bool hitAabb = IntersectSegmentAabb({-2.0f, 0.0f, 0.0f}, {2.0f, 0.0f, 0.0f}, {{-1, -1, -1}, {1, 1, 1}}, tMin, tMax);
    const bool hitObb = IntersectObbObb({{0, 0, 0}, {1, 1, 1}, {}}, {{1.5f, 0, 0}, {1, 1, 1}, {}});
    const bool ok = hitTri && hitAabb && hitObb;
    return {ok, "tri=" + std::string(hitTri ? "hit" : "miss") + " (t=" + FormatFixed(tTri, 2) +
                "), aabb=hit, obb=hit"};
}

ShowcaseCheckResult DemoCurvedContacts()
{
    const auto ss = GenerateSphereSphereContact({0, 0, 0}, 1.0f, {1.4f, 0, 0}, 1.0f);
    const auto cc = GenerateCapsuleCapsuleContact({{0, 0, 0}, {0, 2, 0}, 0.5f}, {{0.7f, 0.5f, 0}, {0.7f, 2.5f, 0}, 0.5f});
    const auto sc = GenerateSphereCylinderContact({0.8f, 0.2f, 0}, 0.5f, {{0, 0, 0}, 1.0f, 0.5f});
    const bool ok = ss.HasContact && cc.HasContact && sc.HasContact;
    return {ok, "ssPen=" + FormatFixed(ss.PenetrationDepth, 2) + ", ccPen=" + FormatFixed(cc.PenetrationDepth, 2) +
                ", scPen=" + FormatFixed(sc.PenetrationDepth, 2)};
}

ShowcaseCheckResult DemoSkiCamera()
{
    SkiCameraState cam;
    for (int i = 0; i < 30; ++i)
        UpdateTerrainAwareSkiCamera(cam, {0.0f, 2.0f, 10.0f}, {0.0f, -0.2f, 1.0f}, 2.5f, -0.35f, {}, 1.0f / 60.0f);
    const bool ok = AllFinite(cam.Position) && cam.SmoothedClearance >= 1.39f;
    return {ok, "clearance=" + FormatFixed(cam.SmoothedClearance, 2) + "m, pitch=" + FormatFixed(cam.SmoothedPitchRad, 2) + " rad"};
}

ShowcaseCheckResult DemoNamedViews()
{
    NamedCameraViewRegistry reg;
    reg.SetView("Wide", {{0, 4, -12}, Mathematics::Quaternion::Identity(), 65.0f});
    reg.SetView("Close", {{0, 2, -3}, Mathematics::Quaternion::FromAxisAngle({0, 1, 0}, 0.4f), 42.0f});
    NamedCameraPose blended;
    const bool ok = reg.Interpolate("Wide", "Close", 0.5f, blended) && blended.Position.z > -12.0f && blended.Position.z < -3.0f;
    return {ok, "views=" + std::to_string(reg.GetViewCount()) + ", midZ=" + FormatFixed(blended.Position.z, 2) +
                ", fov=" + FormatFixed(blended.FovDegrees, 1)};
}

ShowcaseCheckResult DemoFreeCamera()
{
    FreeCameraOverrideStack stack;
    const NamedCameraPose saved{{1, 2, 3}, Mathematics::Quaternion::Identity(), 58.0f};
    stack.PushOverride(saved);
    stack.UpdateActive({1.0f, 0.0f, 0.5f, 0.1f, -0.05f, 10.0f}, 0.5f);
    NamedCameraPose restored;
    const bool popped = stack.PopOverride(restored);
    const bool ok = popped && (restored.Position - saved.Position).Length() < 1e-4f && !stack.IsOverrideActive();
    return {ok, "restored=(" + FormatFixed(restored.Position.x, 1) + "," + FormatFixed(restored.Position.y, 1) + "," +
                FormatFixed(restored.Position.z, 1) + ")"};
}

ShowcaseCheckResult DemoTimberJoinery()
{
    const auto mt = GenerateTimberJoineryCut({JoineryKind::MortiseAndTenon});
    const auto dt = GenerateTimberJoineryCut({JoineryKind::Dovetail});
    const bool ok = mt.RemovedVolume > 0.0f && std::fabs((mt.RemovedVolume + mt.RemainingVolume) - mt.OriginalVolume) < 1e-5f &&
                    dt.TenonTipWidth > dt.TenonBaseWidth;
    return {ok, "removed=" + FormatFixed(mt.RemovedVolume * 1e6f, 0) + " cm^3, dtTip=" +
                FormatFixed(dt.TenonTipWidth * 1000.0f, 1) + " mm"};
}

ShowcaseCheckResult DemoVoxelCarving()
{
    const int res = 8;
    std::vector<std::uint8_t> front(static_cast<std::size_t>(res * res), 0u);
    std::vector<std::uint8_t> side(static_cast<std::size_t>(res * res), 0u);
    std::vector<std::uint8_t> top(static_cast<std::size_t>(res * res), 0u);
    for (int a = 2; a < 6; ++a)
    {
        for (int b = 2; b < 6; ++b)
        {
            front[static_cast<std::size_t>(a * res + b)] = 1u;
            side[static_cast<std::size_t>(a * res + b)] = 1u;
            top[static_cast<std::size_t>(a * res + b)] = 1u;
        }
    }
    const auto r = CarveVoxelsFromSilhouettes(res, front, side, top);
    const bool ok = r.SurvivingVoxels == 64;
    return {ok, "voxels=" + std::to_string(r.SurvivingVoxels) + ", fill=" + FormatFixed(r.FillRatio * 100.0f, 1) + "%"};
}

ShowcaseCheckResult DemoSlabGrid()
{
    const auto r = SolveSlabSplitGrid({0.0f, 0.0f, 400.0f, 200.0f}, {2.0f, 1.0f, 1.0f, 3.0f}, 4.0f);
    const bool ok = r.Cells.size() == 4 && !r.HasOverlap && r.TotalCellArea > 0.0f;
    return {ok, "cells=" + std::to_string(r.Cells.size()) + ", overlap=" + std::string(r.HasOverlap ? "yes" : "no") +
                ", area=" + FormatFixed(r.TotalCellArea, 0)};
}

ShowcaseCheckResult DemoPhysarum()
{
    const auto r = SimulatePhysarumSlimeMold({});
    const bool ok = r.TotalTrail > 1.0f && r.MaxTrail > 0.05f && r.NonZeroFraction > 0.1f;
    return {ok, "total=" + FormatFixed(r.TotalTrail, 1) + ", max=" + FormatFixed(r.MaxTrail, 2) +
                ", coverage=" + FormatFixed(r.NonZeroFraction * 100.0f, 0) + "%"};
}

// --- Group 4: Gameplay Systems & Tools (11) ---
ShowcaseCheckResult DemoBalanceTest()
{
    const auto r = RunHeadlessBalanceSimulation({}, {110.0f, 12.0f, 1.05f, 0.10f, 1.6f, 5.0f, 100.0f}, 200, 101u);
    const bool ok = r.Iterations == 200 && r.FighterAWinRate >= 0.0f && r.FighterAWinRate <= 1.0f && r.FighterAMeanDps > 0.0f;
    return {ok, "winA=" + FormatFixed(r.FighterAWinRate * 100.0f, 1) + "%, dpsA=" +
                FormatFixed(r.FighterAMeanDps, 1) + ", dur=" + FormatFixed(r.MeanDurationSec, 1) + "s"};
}

ShowcaseCheckResult DemoReversibleState()
{
    GameSnapshotState init{100, 50, 0, {0, 0, 0}};
    ReversibleGameStateStack stack(init);
    stack.Apply({"Hit", -25, 0, 10, {1, 0, 0}});
    stack.Apply({"Loot", 0, 40, 25, {0, 0, 2}});
    stack.Undo();
    stack.Undo();
    const bool restored = (stack.GetState() == init);
    stack.Redo();
    const bool ok = restored && stack.GetState().Health == 75;
    return {ok, "restored=" + std::string(restored ? "true" : "false") + ", redoHp=" + std::to_string(stack.GetState().Health)};
}

ShowcaseCheckResult DemoSeededReplay()
{
    const std::vector<ReplayInputEvent> inputs = {{3, 1, 10}, {9, 2, -5}, {15, 3, 4}};
    const auto rec = RecordSeededScenario(12345ULL, 24u, inputs);
    const auto good = VerifySeededScenarioReplay(rec, inputs);
    auto altered = inputs;
    altered[1].Magnitude = -4;
    const auto bad = VerifySeededScenarioReplay(rec, altered);
    const bool ok = good.ExactMatch && !bad.ExactMatch && bad.FirstDivergenceTick == 9;
    return {ok, "match=" + std::string(good.ExactMatch ? "exact" : "fail") +
                ", divergeTick=" + std::to_string(bad.FirstDivergenceTick)};
}

ShowcaseCheckResult DemoEnergyTurns()
{
    const std::vector<TurnActor> actors = {{"Fast", 20.0f, 0.0f, 100.0f}, {"Slow", 10.0f, 0.0f, 100.0f}};
    const auto r = SimulateEnergyTurnOrder(actors, 6);
    int fastCount = 0;
    for (const auto& name : r.TurnOrder)
        if (name == "Fast") ++fastCount;
    const bool ok = r.TurnOrder.size() == 6 && fastCount == 4;
    return {ok, "turns=6, fastActs=" + std::to_string(fastCount) + ", ticks=" + std::to_string(r.TicksSimulated)};
}

ShowcaseCheckResult DemoWantedLevel()
{
    WantedState w;
    WantedParams p;
    AddWantedHeat(w, 120.0f, p);
    const int peakTier = w.Tier;
    for (int i = 0; i < 12; ++i)
        StepWantedSystem(w, false, 1.0f, p);
    const bool ok = peakTier == 2 && w.Heat < 120.0f;
    return {ok, "peakTier=" + std::to_string(peakTier) + ", cooledHeat=" + FormatFixed(w.Heat, 1) +
                ", tier=" + std::to_string(w.Tier)};
}

ShowcaseCheckResult DemoArmorPen()
{
    const auto r = EvaluateArmorPenetration({});
    const auto ric = EvaluateArmorPenetration({60.0f, 78.0f, 120.0f, 5.0f, 72.0f, 1800.0f});
    const bool ok = !r.Ricocheted && r.EffectiveThicknessMm > 60.0f && ric.Ricocheted;
    return {ok, "effT=" + FormatFixed(r.EffectiveThicknessMm, 1) + "mm, pPen=" +
                FormatFixed(r.PenetrationProbability * 100.0f, 1) + "%, ric=true"};
}

ShowcaseCheckResult DemoPetControls()
{
    PetAgentState pet;
    IssuePetCommand(pet, PetCommand::FetchTarget, {6.0f, 0.0f, 0.0f});
    for (int i = 0; i < 40; ++i)
        StepPetAgent(pet, {0.0f, 0.0f, 0.0f}, 5.0f, 0.1f);
    const bool ok = pet.Mode == PetState::Follow && !pet.CarryingItem && pet.TransitionCount >= 2;
    return {ok, "transitions=" + std::to_string(pet.TransitionCount) + ", finalDist=" + FormatFixed(pet.Position.Length(), 2) + "m"};
}

ShowcaseCheckResult DemoNameGen()
{
    const std::string a = GenerateMarkovName(42u, 2, 4);
    const std::string b = GenerateMarkovName(42u, 2, 4);
    const std::string c = GenerateMarkovName(99u, 2, 4);
    const bool ok = !a.empty() && a == b && a != c;
    return {ok, "sample=" + a + ", alt=" + c};
}

ShowcaseCheckResult DemoPixelCreature()
{
    const auto r = SynthesizePixelCreature({});
    const bool ok = r.HorizontallySymmetric && r.SolidPixels > 10 && r.OutlinePixels > 8;
    return {ok, "solid=" + std::to_string(r.SolidPixels) + ", outline=" + std::to_string(r.OutlinePixels) + ", sym=true"};
}

ShowcaseCheckResult DemoReefOrganism()
{
    const auto r = GenerateReefOrganism(2025u, 3, 8);
    const bool ok = r.CoralBranches.size() == 15 && r.TotalBranchVolume > 0.0f && r.CenterSdf < 0.0f && r.ExteriorSdf > 0.0f;
    return {ok, "branches=" + std::to_string(r.CoralBranches.size()) + ", sdfIn=" + FormatFixed(r.CenterSdf, 2) +
                ", sdfOut=" + FormatFixed(r.ExteriorSdf, 2)};
}

ShowcaseCheckResult DemoTypeInference()
{
    // let id = \x. x in id (id 1) : Int
    const auto idExpr = ScriptExpr::Lambda("x", ScriptExpr::Var("x"));
    const auto letPoly = ScriptExpr::Let("id", idExpr, ScriptExpr::App(ScriptExpr::Var("id"), ScriptExpr::Int()));
    const auto res = InferScriptExpressionType(letPoly);
    const auto idRes = InferScriptExpressionType(idExpr);
    const bool ok = res.Success && res.InferredType == "Int" && idRes.Success && idRes.InferredType == "a -> a";
    return {ok, "id : " + idRes.InferredType + ", letPoly : " + res.InferredType};
}

} // namespace

const char* ShowcaseCategoryLabel(ShowcaseCategory category)
{
    switch (category)
    {
    case ShowcaseCategory::All: return "All";
    case ShowcaseCategory::OpticalAndSpectral: return "Optical & Spectral";
    case ShowcaseCategory::MediaAndSprites: return "Media & Sprites";
    case ShowcaseCategory::PhysicsCameraAndGeometry: return "Physics & Geometry";
    case ShowcaseCategory::GameplaySystemsAndTools: return "Gameplay & Tools";
    }
    return "All";
}

const std::vector<ShowcaseModuleDescriptor>& GetShowcaseCatalog()
{
    static const std::vector<ShowcaseModuleDescriptor> kCatalog = {
        {1, ShowcaseCategory::OpticalAndSpectral, "/black-hole-lensing", "Black Hole Lensing", "Schwarzschild null-geodesic ray deflection & accretion blackbody color.", &DemoBlackHole},
        {2, ShowcaseCategory::OpticalAndSpectral, "/procedural-nebula-skies", "Procedural Nebula Skies", "Layered fBM volumetric emission nebula and hashed starfield radiance.", &DemoNebula},
        {3, ShowcaseCategory::OpticalAndSpectral, "/iridescent-gemstone-shading", "Iridescent Gemstone Shading", "Snell refraction, Cauchy RGB dispersion, and thin-film interference.", &DemoGemstone},
        {4, ShowcaseCategory::OpticalAndSpectral, "/procedural-feather-rendering", "Procedural Feather Rendering", "Directional barb/rachis anisotropic glint and barbule alpha mask.", &DemoFeather},
        {5, ShowcaseCategory::OpticalAndSpectral, "/analytic-sphere-soft-shadows", "Analytic Sphere Soft Shadows", "Solid-angle sphere-occluder soft shadow visibility factor.", &DemoSphereShadow},
        {6, ShowcaseCategory::OpticalAndSpectral, "/spectral-light-transport", "Spectral Light Transport", "Hero-wavelength transmittance and CIE 1931 XYZ integration.", &DemoSpectralTransport},
        {7, ShowcaseCategory::OpticalAndSpectral, "/spectral-sky-color-conversion", "Spectral Sky Color Conversion", "Rayleigh/Mie spectral radiance to linear sRGB via CIE matching.", &DemoSpectralSky},
        {8, ShowcaseCategory::OpticalAndSpectral, "/caustic-photon-mapping", "Caustic Photon Mapping", "Refractive heightfield photon splat accumulation and normalization.", &DemoCaustics},
        {9, ShowcaseCategory::OpticalAndSpectral, "/baked-palette-ramp-lighting", "Baked Palette Ramp Lighting", "Quantized N*L + shadow ramp lookup with 4x4 ordered dithering.", &DemoPaletteRamp},
        {10, ShowcaseCategory::OpticalAndSpectral, "/room-daylight-estimation", "Room Daylight Estimation", "Window solid-angle sky-factor and interior irradiance estimator.", &DemoRoomDaylight},

        {11, ShowcaseCategory::MediaAndSprites, "/analog-tape-dub-emulation", "Analog Tape Dub Emulation", "Wow/flutter pitch wobble, soft tape saturation, LPF smear, and hiss.", &DemoTapeDub},
        {12, ShowcaseCategory::MediaAndSprites, "/video-scan-processor", "Video Scan Processor", "Scanline attenuation mask, phosphor persistence, and row jitter.", &DemoVideoScan},
        {13, ShowcaseCategory::MediaAndSprites, "/sprite-stacking-renderer", "Sprite Stacking Renderer", "Rotated slice-layer offset projection and alpha-over compositing.", &DemoSpriteStack},
        {14, ShowcaseCategory::MediaAndSprites, "/sprite-geometry-reconstruction", "Sprite Geometry Reconstruction", "Alpha contour tracing, RDP simplification, and ear clipping.", &DemoSpriteHull},
        {15, ShowcaseCategory::MediaAndSprites, "/turntable-sprite-caching", "Turntable Sprite Caching", "LRU quantized yaw-angle sprite cache with hit/miss telemetry.", &DemoTurntableCache},
        {16, ShowcaseCategory::MediaAndSprites, "/duplicate-frame-suppression", "Duplicate Frame Suppression", "Perceptual difference hash and SAD delta frame skipping.", &DemoDuplicateFrame},

        {17, ShowcaseCategory::PhysicsCameraAndGeometry, "/fixed-step-flight-physics", "Fixed-Step Flight Physics", "Lift/drag/thrust/torque aerodynamic rigid-body integrator.", &DemoFlightPhysics},
        {18, ShowcaseCategory::PhysicsCameraAndGeometry, "/traffic-collision-handoff", "Traffic Collision Handoff", "Kinematic-to-dynamic handoff triggered by impact impulse threshold.", &DemoTrafficHandoff},
        {19, ShowcaseCategory::PhysicsCameraAndGeometry, "/exact-primitive-intersection-tests", "Exact Primitive Intersections", "Segment, triangle, AABB, sphere, and OBB intersection predicates.", &DemoIntersections},
        {20, ShowcaseCategory::PhysicsCameraAndGeometry, "/curved-shape-contact-generation", "Curved Shape Contacts", "Analytic sphere, capsule, and cylinder contact manifold generator.", &DemoCurvedContacts},
        {21, ShowcaseCategory::PhysicsCameraAndGeometry, "/terrain-aware-ski-camera", "Terrain-Aware Ski Camera", "Slope-aligned pitch and minimum ground clearance camera rig.", &DemoSkiCamera},
        {22, ShowcaseCategory::PhysicsCameraAndGeometry, "/named-camera-views", "Named Camera Views", "Named pose presets with smooth cubic interpolation and blending.", &DemoNamedViews},
        {23, ShowcaseCategory::PhysicsCameraAndGeometry, "/free-camera-override", "Free Camera Override", "Non-destructive free-camera takeover and clean handback stack.", &DemoFreeCamera},
        {24, ShowcaseCategory::PhysicsCameraAndGeometry, "/timber-joinery-cutting", "Timber Joinery Cutting", "Mortise/tenon and dovetail boolean CSG cut volume solver.", &DemoTimberJoinery},
        {25, ShowcaseCategory::PhysicsCameraAndGeometry, "/silhouette-voxel-carving", "Silhouette Voxel Carving", "Multi-view orthographic silhouette intersection voxel carver.", &DemoVoxelCarving},
        {26, ShowcaseCategory::PhysicsCameraAndGeometry, "/slab-split-grid-solving", "Slab Split Grid Solving", "Recursive axis-aligned slab subdivision layout solver.", &DemoSlabGrid},
        {27, ShowcaseCategory::PhysicsCameraAndGeometry, "/physarum-slime-mold", "Physarum Slime Mold", "Multi-agent sense/turn/deposit/diffuse/decay trail simulation.", &DemoPhysarum},

        {28, ShowcaseCategory::GameplaySystemsAndTools, "/headless-balance-testing", "Headless Balance Testing", "Monte Carlo combat win-rate, duration, and DPS variance simulator.", &DemoBalanceTest},
        {29, ShowcaseCategory::GameplaySystemsAndTools, "/reversible-game-state", "Reversible Game State", "Delta-based undo/redo game state history stack.", &DemoReversibleState},
        {30, ShowcaseCategory::GameplaySystemsAndTools, "/seeded-scenario-replay", "Seeded Scenario Replay", "Deterministic PRNG input log recorder and checksum verifier.", &DemoSeededReplay},
        {31, ShowcaseCategory::GameplaySystemsAndTools, "/energy-turn-system", "Energy Turn System", "Energy-budget priority action queue turn scheduler.", &DemoEnergyTurns},
        {32, ShowcaseCategory::GameplaySystemsAndTools, "/wanted-level-system", "Wanted Level System", "Heat accumulation, tier escalation, cooldown, and decay.", &DemoWantedLevel},
        {33, ShowcaseCategory::GameplaySystemsAndTools, "/plate-armor-penetration", "Plate Armor Penetration", "Oblique impact effective thickness and penetration probability.", &DemoArmorPen},
        {34, ShowcaseCategory::GameplaySystemsAndTools, "/in-world-pet-controls", "In-World Pet Controls", "Point-and-command companion state machine (Follow/Stay/Fetch/Guard).", &DemoPetControls},
        {35, ShowcaseCategory::GameplaySystemsAndTools, "/text-name-generation", "Text Name Generation", "Seeded Markov syllable procedural name generator.", &DemoNameGen},
        {36, ShowcaseCategory::GameplaySystemsAndTools, "/procedural-pixel-creatures", "Procedural Pixel Creatures", "Genome-driven symmetric pixel-art creature sprite synthesizer.", &DemoPixelCreature},
        {37, ShowcaseCategory::GameplaySystemsAndTools, "/procedural-reef-organisms", "Procedural Reef Organisms", "Branching coral L-system and radial anemone tentacle SDF.", &DemoReefOrganism},
        {38, ShowcaseCategory::GameplaySystemsAndTools, "/script-type-inference", "Script Type Inference", "Hindley-Milner unification type inferencer with let-polymorphism.", &DemoTypeInference}
    };
    return kCatalog;
}

std::vector<ShowcaseCheckResult> RunAllShowcaseChecks()
{
    const auto& catalog = GetShowcaseCatalog();
    std::vector<ShowcaseCheckResult> results;
    results.reserve(catalog.size());
    for (const auto& entry : catalog)
        results.push_back(entry.RunDemo ? entry.RunDemo() : ShowcaseCheckResult{false, "Missing demo runner"});
    return results;
}

} // namespace GameEngine::SpecialtyShowcase
