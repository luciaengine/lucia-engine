#include "IntertidalCamera.h"
#include "IntertidalComponent.h"
#include "IntertidalGpu.h"
#include "IntertidalPace.h"
#include "IntertidalSceneSchema.h"
#include "IntertidalSession.h"
#include "IntertidalSettings.h"
#include "IntertidalWaves.h"

#include "ECS/ECSTemplates.h"
#include "ECS/World.h"
#include "ECS/WorldTemplateImplementations.inl"
#include "Scene/SceneSchemaRegistry.h"

#include <gtest/gtest.h>

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <numeric>
#include <string>
#include <vector>

using namespace GameEngine;
using namespace GameEngine::Intertidal;

namespace
{

void WritePpmIfRequested(const char* name, const std::vector<std::uint8_t>& rgba,
                         std::uint32_t width, std::uint32_t height)
{
    const char* dumpDir = std::getenv("GE_INTERTIDAL_TEST_DUMP_DIR");
    if (!dumpDir || dumpDir[0] == '\0' || rgba.size() < static_cast<std::size_t>(width) * height * 4u)
        return;

    std::filesystem::create_directories(dumpDir);
    const std::filesystem::path outPath = std::filesystem::path(dumpDir) / (std::string(name) + ".ppm");
    std::ofstream out(outPath, std::ios::binary);
    if (!out)
        return;
    out << "P6\n" << width << " " << height << "\n255\n";
    for (std::size_t i = 0; i < static_cast<std::size_t>(width) * height; ++i)
    {
        out.put(static_cast<char>(rgba[i * 4u + 0u]));
        out.put(static_cast<char>(rgba[i * 4u + 1u]));
        out.put(static_cast<char>(rgba[i * 4u + 2u]));
    }
}

double ComputeRgbVariance(const std::vector<std::uint8_t>& rgba)
{
    if (rgba.size() < 4u)
        return 0.0;
    const std::size_t pixels = rgba.size() / 4u;
    double sum = 0.0;
    double sumSq = 0.0;
    for (std::size_t i = 0; i < pixels; ++i)
    {
        const double luma =
            0.299 * rgba[i * 4u + 0u] + 0.587 * rgba[i * 4u + 1u] + 0.114 * rgba[i * 4u + 2u];
        sum += luma;
        sumSq += luma * luma;
    }
    const double mean = sum / static_cast<double>(pixels);
    return (sumSq / static_cast<double>(pixels)) - mean * mean;
}

} // namespace

TEST(IntertidalSettings, BlocksMatchUpstreamDefaults)
{
    const IntertidalSettings defaults{};
    const auto look = BuildLookBlock(defaults);
    EXPECT_NEAR(look[0], 0.03f, 1e-4f);
    EXPECT_NEAR(look[1], 0.31f, 1e-4f);
    EXPECT_NEAR(look[2], 0.335f, 1e-4f);
    EXPECT_NEAR(look[3], 1.0f, 1e-5f);
    EXPECT_NEAR(look[4], 17.0f, 1e-3f);
    EXPECT_NEAR(look[5], 7.0f, 1e-3f);
    EXPECT_NEAR(look[6], 6.2f, 1e-3f);
    EXPECT_NEAR(look[7], 1.0f, 1e-5f);
    EXPECT_NEAR(look[8], 1.0f, 1e-4f);
    EXPECT_NEAR(look[9], 1.0f, 1e-4f);
    EXPECT_NEAR(look[10], 1.0f, 1e-4f);
    EXPECT_NEAR(look[11], 1.0f, 1e-5f);
    EXPECT_NEAR(look[12], 0.0f, 1e-5f);
    EXPECT_NEAR(look[13], 0.0f, 1e-5f);
    EXPECT_NEAR(look[14], 0.0f, 1e-5f);
    EXPECT_NEAR(look[15], 1.0f, 1e-5f);

    const auto light = BuildLightBlock(defaults);
    EXPECT_NEAR(light[3], 0.0f, 1e-6f);
    EXPECT_NEAR(light[4], 4.95f, 1e-2f);
    EXPECT_NEAR(light[5], 4.75f, 1e-2f);
    EXPECT_NEAR(light[6], 4.4f, 1e-2f);
    EXPECT_NEAR(light[8], 1.0f, 1e-2f);
    EXPECT_NEAR(light[12], 1.0f, 1e-2f);
    EXPECT_NEAR(light[16], 0.0f, 1e-3f);

    const auto motion = BuildMotionBlock(defaults);
    EXPECT_NEAR(motion[9], 1.0f, 1e-5f);  // APIC
    EXPECT_NEAR(motion[11], 0.0f, 1e-5f); // calm = 0 at waves = 1
    EXPECT_NEAR(motion[13], 5.0f, 1e-5f); // stiffness
    EXPECT_NEAR(motion[14], 3.0f, 1e-5f); // viscosity

    IntertidalSettings calm = defaults;
    calm.MotionWaves = 0.0f;
    EXPECT_NEAR(BuildMotionBlock(calm)[11], 1.0f, 1e-5f);

    const SunAngles noon = SunAt(0.5f);
    EXPECT_NEAR(noon.DirectionDeg, 0.0f, 1e-4f);
    EXPECT_NEAR(noon.HeightDeg, 55.0f, 1e-3f);
    EXPECT_NEAR(DayOf(noon.DirectionDeg), 0.5f, 1e-3f);
}

TEST(IntertidalWaves, DeterministicLayoutAndSurges)
{
    std::array<float, 180> paramsA{};
    std::array<float, 180> paramsB{};
    WriteWaves(paramsA.data(), 0.0f, 1.25f, 1.0f);
    WriteWaves(paramsB.data(), 0.0f, 1.25f, 1.0f);
    EXPECT_EQ(paramsA, paramsB);

    EXPECT_NEAR(paramsA[kParamSwellWord + 2u], 1.25f, 1e-5f);
    EXPECT_NEAR(paramsA[kParamSwellWord + 3u], 1.0f, 1e-5f);

    // At t = 0.0, multiple surges are active within [-2.6, 2.6].
    int activeSurges = 0;
    for (std::size_t i = 0; i < kMaxSurges; ++i)
    {
        if (paramsA[kParamSurgeWord + 4u * i + 1u] > 0.0f)
            ++activeSurges;
    }
    EXPECT_GE(activeSurges, 2);

    // All 12 chop waves must have positive wavenumber and angular frequency.
    for (std::size_t i = 0; i < kChopWaveCount; ++i)
    {
        EXPECT_GT(paramsA[kParamChopWavesWord + 4u * i + 2u], 0.0f);
        EXPECT_GT(paramsA[kParamChopWavesWord + 4u * i + 3u], 0.0f);
        EXPECT_GT(paramsA[kParamChopStateWord + 4u * i + 0u], 0.0f);
    }
}

TEST(IntertidalCamera, OrbitZoomClampAndSeaPlaneHit)
{
    IntertidalCamera cam;
    const auto hit = cam.Hit(0.0f, 0.0f, 16.0f / 9.0f, kSeaLevelMeters);
    ASSERT_TRUE(hit.has_value());
    EXPECT_NEAR(hit->z, kSeaLevelMeters, 1e-4f);

    cam.Orbit(5000.0f, -5000.0f);
    EXPECT_NEAR(cam.Goal().YawRad, -0.75f, 1e-4f);
    EXPECT_NEAR(cam.Goal().PitchRad, 0.24f, 1e-4f);

    cam.Zoom(0.01f);
    EXPECT_NEAR(cam.Goal().Distance, 0.55f, 1e-4f);
    cam.Zoom(100.0f);
    EXPECT_NEAR(cam.Goal().Distance, 1.75f, 1e-4f);

    EXPECT_TRUE(cam.Update(0.016f));
    cam.Home();
    for (int i = 0; i < 60; ++i)
        cam.Update(0.05f);
    EXPECT_NEAR(cam.Current().YawRad, 0.0f, 1e-3f);
}

TEST(IntertidalPace, ScalesDownUnderLoadAndRecovers)
{
    IntertidalPace pace;
    EXPECT_FLOAT_EQ(pace.Scale(), 0.75f);
    EXPECT_FLOAT_EQ(pace.TimeScale(), 1.0f);

    PaceLoad heavy{};
    heavy.IntervalMs = 30.0f;
    heavy.BusyMs = 28.0f;
    heavy.HasGpuTimings = false;
    for (int i = 0; i < 60; ++i)
        pace.Update(heavy, true);
    EXPECT_LT(pace.Scale(), 0.75f);

    pace.Reset();
    EXPECT_FLOAT_EQ(pace.TimeScale(), 1.0f);
}

TEST(IntertidalSceneSchema, RoundTripsAllFields)
{
    RegisterIntertidalSceneSchemas();
    const auto* schema = Scene::SceneSchemaRegistry::Find("IntertidalWater");
    ASSERT_NE(schema, nullptr);

    ECS::World world;
    const ECS::EntityHandle entity = world.CreateEntity();
    Components::IntertidalWater authored{};
    authored.Enabled = false;
    authored.Solver = IntertidalSolver::Sph;
    authored.Quality = IntertidalQuality::High;
    authored.ViewMode = IntertidalViewMode::Particles;
    authored.SplitRatio = 0.52f;
    authored.WaterClarity = 1.85f;
    authored.FoamCohesion = 2.1f;
    authored.SprayDrag = 0.65f;
    world.AddComponentImmediate(entity, authored);

    std::vector<std::string> lines;
    const Scene::SceneWriteContext writeCtx = Scene::SceneWriteContext::WithoutWorld();
    schema->Serialize(world, entity, writeCtx, lines);
    EXPECT_GE(lines.size(), 30u);

    const ECS::EntityHandle restoredEntity = world.CreateEntity();
    Scene::SceneReadContext readCtx{};
    for (const std::string& line : lines)
    {
        const std::size_t eq = line.find(" = ");
        ASSERT_NE(eq, std::string::npos);
        const std::string lhs = line.substr(0u, eq);
        const std::string rhs = line.substr(eq + 3u);
        const std::size_t dot = lhs.find('.');
        ASSERT_NE(dot, std::string::npos);
        std::string err;
        EXPECT_TRUE(schema->ApplyProperty(world, restoredEntity, readCtx, lhs.substr(dot + 1u), rhs, &err))
            << err;
    }

    const auto* restored = world.GetComponent<Components::IntertidalWater>(restoredEntity);
    ASSERT_NE(restored, nullptr);
    EXPECT_EQ(restored->Enabled, authored.Enabled);
    EXPECT_EQ(restored->Solver, authored.Solver);
    EXPECT_EQ(restored->Quality, authored.Quality);
    EXPECT_EQ(restored->ViewMode, authored.ViewMode);
    EXPECT_NEAR(restored->SplitRatio, authored.SplitRatio, 1e-4f);
    EXPECT_NEAR(restored->WaterClarity, authored.WaterClarity, 1e-4f);
    EXPECT_NEAR(restored->FoamCohesion, authored.FoamCohesion, 1e-4f);
    EXPECT_NEAR(restored->SprayDrag, authored.SprayDrag, 1e-4f);
}

TEST(IntertidalShaders, LoadsAll81UpstreamShadersAndParsesBindings)
{
    const std::filesystem::path dir = ResolveDefaultShadersDirectory();
    ASSERT_FALSE(dir.empty());

    ShaderLibrary lib;
    std::string err;
    ASSERT_TRUE(lib.LoadFromDirectory(dir, &err)) << err;
    EXPECT_EQ(lib.Size(), 81u);

    const std::string* post = lib.Find("post");
    ASSERT_NE(post, nullptr);
    const auto postSlots = ParseWgslBindings(*post);
    EXPECT_EQ(postSlots.size(), 4u);

    const std::string* emit = lib.Find("emit");
    ASSERT_NE(emit, nullptr);
    std::array<std::uint32_t, 3> wg{};
    EXPECT_TRUE(ParseWgslWorkgroupSize(*emit, "main", wg));
    EXPECT_EQ(wg[0], 256u);

    // Commented-out declarations must be ignored.
    const auto commented = ParseWgslBindings(
        "// @group(0) @binding(9) var<uniform> fake: vec4f;\n"
        "/* @group(1) @binding(8) var<storage, read> fake2: array<u32>; */\n"
        "@group(0) @binding(0) var<uniform> realBuf: vec4f;\n");
    ASSERT_EQ(commented.size(), 1u);
    EXPECT_EQ(commented[0].Name, "realBuf");
}

#if defined(GE_INTERTIDAL_HAS_WGPU)
TEST(IntertidalGpu, RunsAllSolversAndRendersAllFiveViews)
{
    IntertidalSession session;
    std::string err;
    ASSERT_TRUE(session.Initialize(IntertidalQuality::Lite, IntertidalSolver::Adaptive, {}, &err)) << err;

    // Warm up briefly so breaking surge + foam/spray are present.
    session.Warmup(0.6f);
    session.Tick(1.0f / 60.0f, 320u, 180u);

    const std::array<IntertidalViewMode, 5> modes{
        IntertidalViewMode::Beauty,
        IntertidalViewMode::Clay,
        IntertidalViewMode::Particles,
        IntertidalViewMode::Wetness,
        IntertidalViewMode::Mesh,
    };

    for (IntertidalViewMode mode : modes)
    {
        session.SetViewMode(mode);
        session.SetSplit(mode == IntertidalViewMode::Beauty ? 0.36f : 0.0f);
        session.RenderOnly(320u, 180u);

        std::vector<std::uint8_t> pixels;
        std::uint32_t w = 0u;
        std::uint32_t h = 0u;
        ASSERT_TRUE(session.ReadbackFrameRgba8(pixels, w, h));
        EXPECT_EQ(w, 320u);
        EXPECT_EQ(h, 180u);
        EXPECT_GT(ComputeRgbVariance(pixels), 25.0) << "View " << ViewModeName(mode) << " rendered flat/blank";

        const std::string dumpName = std::string("intertidal_adaptive_") + ViewModeName(mode);
        WritePpmIfRequested(dumpName.c_str(), pixels, w, h);
    }

    // Verify PIC/APIC solver compiles and runs cleanly.
    ASSERT_TRUE(session.SetSolver(IntertidalSolver::Apic, &err)) << err;
    session.SetViewMode(IntertidalViewMode::Beauty);
    session.RenderOnly(320u, 180u);
    {
        std::vector<std::uint8_t> pixels;
        std::uint32_t w = 0u, h = 0u;
        ASSERT_TRUE(session.ReadbackFrameRgba8(pixels, w, h));
        EXPECT_GT(ComputeRgbVariance(pixels), 25.0);
        WritePpmIfRequested("intertidal_apic_Beauty", pixels, w, h);
    }

    // Verify SPH solver compiles and runs cleanly.
    ASSERT_TRUE(session.SetSolver(IntertidalSolver::Sph, &err)) << err;
    session.SetViewMode(IntertidalViewMode::Beauty);
    session.RenderOnly(320u, 180u);
    {
        std::vector<std::uint8_t> pixels;
        std::uint32_t w = 0u, h = 0u;
        ASSERT_TRUE(session.ReadbackFrameRgba8(pixels, w, h));
        EXPECT_GT(ComputeRgbVariance(pixels), 25.0);
        WritePpmIfRequested("intertidal_sph_Beauty", pixels, w, h);
    }

    const auto gpuErrors = session.DrainGpuErrors();
    EXPECT_TRUE(gpuErrors.empty()) << (gpuErrors.empty() ? "" : gpuErrors.front());
}
#endif
