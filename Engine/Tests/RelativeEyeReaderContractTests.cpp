// The shaders that measure from the eye or differentiate the fragment's position read the eye and the position
// relative to the render origin, never the 32-bit full-world values, which step by 31.25 mm at 300 km. The tests read
// the repository source (GE_RENDERER_REPO_ROOT): a shader-only edit does not restage a copy.

#include <gtest/gtest.h>

#include "Engine/Rendering/VolumetricCloudsParamsUBO.h"

#include <filesystem>
#include <fstream>
#include <initializer_list>
#include <iterator>
#include <string>

namespace
{

std::string ReadRepositoryFile(const char* repoRelative)
{
#ifndef GE_RENDERER_REPO_ROOT
    (void)repoRelative;
    return {};
#else
    std::ifstream stream(std::filesystem::path(GE_RENDERER_REPO_ROOT) / repoRelative, std::ios::binary);
    return std::string(std::istreambuf_iterator<char>(stream), std::istreambuf_iterator<char>());
#endif
}

// The surface source holds none of the full-world reads `fullWorldReads` and each of `relativeReads`.
void ExpectReadsInTheRelativeFrame(const char* repoRelative, std::initializer_list<const char*> fullWorldReads,
                                   std::initializer_list<const char*> relativeReads)
{
    const std::string source = ReadRepositoryFile(repoRelative);
    ASSERT_FALSE(source.empty()) << "cannot read " << repoRelative;
    for (const char* fullWorldRead : fullWorldReads)
        EXPECT_EQ(source.find(fullWorldRead), std::string::npos) << repoRelative << " reads " << fullWorldRead;
    for (const char* relativeRead : relativeReads)
        EXPECT_NE(source.find(relativeRead), std::string::npos) << repoRelative << " does not read " << relativeRead;
}

// The source reads neither full-world eye (the view parameters' and the camera block's) and reads `relativeEye`.
void ExpectReadsOnlyTheRelativeEye(const char* repoRelative, const char* relativeEye)
{
    ExpectReadsInTheRelativeFrame(repoRelative, {"ge_cameraPosWS", "uCameraPos"}, {relativeEye});
}

} // namespace

TEST(RelativeEyeReaderContract, TheVolumetricCloudsMarchFromTheRelativeEye)
{
    ExpectReadsOnlyTheRelativeEye("Engine/Modules/VolumetricClouds/Shaders/volumetric_clouds_march.frag",
                                  "ViewParams.ge_cameraPosRel");
}

// The CPU reduces the render origin's noise coordinate at the frequency the march samples at: the march's
// kBaseScale and kVolumetricCloudsNoiseFrequency are one value.
TEST(RelativeEyeReaderContract, TheNoiseOriginUsesTheFrequencyOfTheMarch)
{
    const std::string march = ReadRepositoryFile("Engine/Modules/VolumetricClouds/Shaders/volumetric_clouds_march.frag");
    const std::string declaration = "const float kBaseScale = 1.0 / ";
    const size_t at = march.find(declaration);
    ASSERT_NE(at, std::string::npos) << "the march declares no kBaseScale of the form 1.0 / <meters>";
    const double metersPerTile = std::stod(march.substr(at + declaration.size()));
    EXPECT_DOUBLE_EQ(GameEngine::Engine::Renderer::kVolumetricCloudsNoiseFrequency, 1.0 / metersPerTile);
}
TEST(RelativeEyeReaderContract, TheCloudLayerMarchesFromTheRelativeEye)
{
    ExpectReadsOnlyTheRelativeEye("Engine/Modules/Rendering/Shaders/atmospheric_cloud_layer.frag",
                                  "ViewParams.ge_cameraPosRel");
}

TEST(RelativeEyeReaderContract, ARainStreakMeasuresFromTheRelativeEye)
{
    ExpectReadsOnlyTheRelativeEye("Engine/Modules/Rendering/Shaders/rain_streaks.vert", "ViewParams.ge_cameraPosRel");
    ExpectReadsOnlyTheRelativeEye("Engine/Modules/Rendering/Shaders/rain_streaks.frag", "ViewParams.ge_cameraPosRel");
}

// Outside its Forward+ lit arm, the forward adapter's view vector starts at the relative eye of the pass's camera.
TEST(RelativeEyeReaderContract, TheForwardAdapterOutsideItsLitArmReadsTheRelativeEye)
{
    const std::string adapter = ReadRepositoryFile("Engine/Modules/Rendering/Shaders/Adapters/adapter_forward.glsl");
    ASSERT_FALSE(adapter.empty()) << "cannot read adapter_forward.glsl";
    EXPECT_NE(adapter.find("vec3 eyeRel = GE_CameraEyeRel();"), std::string::npos);
    EXPECT_EQ(adapter.find("vec3 eyeRel = Cam.uCameraPos"), std::string::npos);
}

TEST(RelativeEyeReaderContract, AParticleTurnsTowardTheRelativeEye)
{
    ExpectReadsOnlyTheRelativeEye("Engine/Modules/Rendering/Shaders/Particles/particle_vertex.glsl",
                                  "GE_CameraEyeRel()");
}

TEST(RelativeEyeReaderContract, AGrassBladeMeasuresFromTheRelativeEye)
{
    ExpectReadsOnlyTheRelativeEye(
        "Engine/Modules/TerrainGrass/Shaders/TerrainGrass/terrain_grass_vertex_modifier.glsl", "GE_CameraEyeRel()");
}

// The water's footprint, which fades its detail, takes the view distance from the surface's view vector: the
// forward adapter builds it from the relative eye and the relative position.
TEST(RelativeEyeReaderContract, TheWaterMeasuresItsFootprintFromTheRelativeEye)
{
    ExpectReadsOnlyTheRelativeEye("Engine/Modules/Rendering/Shaders/Water/water_shading.glsl",
                                  "float viewDist = max(length(sIn.viewVectorWS), 1.0);");
}

// GE_SampleShadow projects its receiver through the relative cascade matrices, so the water passes the relative
// position, with no origin added back: outside sector (0,0,0) a world position samples the wrong place.
TEST(RelativePositionReaderContract, TheWaterSamplesItsSunShadowAtTheRelativePosition)
{
    ExpectReadsInTheRelativeFrame("Engine/Modules/Rendering/Shaders/Water/water_shading.glsl",
                                  {"GE_SampleShadow(sIn.positionWS", "sIn.positionRelWS + GE_ViewOrigin()"},
                                  {"GE_SampleShadow(sIn.positionRelWS,"});
}

// The stylized water builds its ripple frame from screen derivatives of the position. The 32-bit world position
// steps by 31.25 mm at 300 km, so its derivatives are steps; the relative position is smooth at any distance.
TEST(RelativePositionReaderContract, TheStylizedWaterDifferentiatesTheRelativePosition)
{
    ExpectReadsInTheRelativeFrame("Apps/Editor/Assets/Examples/Materials/Water/water_stylized.glsl",
                                  {"sIn.positionWS"},
                                  {"GE_WaterPerturbNormal(normalize(sIn.normalWS), sIn.positionRelWS",
                                   "vec3 dpx = dFdx(posRel);", "vec3 dpy = dFdy(posRel);"});
}

// The planar terrain's pixel footprint and its distance and view ray from the CBT eye are in the relative frame,
// with the eye moved into it. The planet-local position stays in the world frame of the planet's center.
TEST(RelativePositionReaderContract, ThePlanarTerrainMeasuresInTheRelativeFrame)
{
    constexpr auto terrain = "Engine/Modules/CBTTerrain/Shaders/CBT/cbt_surface.glsl";
    // The compatibility path shares the two gradients with the meadow. Both must be
    // computed before divergent control flow, with componentwise abs before addition
    // (the GLSL fwidth definition). Taking abs after addition can cancel opposite slopes.
    const auto source = ReadRepositoryFile(terrain);
    const auto branch = source.find("if (isSphere)");
    ASSERT_NE(branch, std::string::npos);
    const auto footprint = source.find("planarFootprintWS = length(abs(planarDx) + abs(planarDy));");
    EXPECT_LT(source.find("planarDx = dFdx(sIn.positionRelWS);"), footprint);
    EXPECT_LT(source.find("planarDy = dFdy(sIn.positionRelWS);"), footprint);
    EXPECT_LT(footprint, branch);

    ExpectReadsInTheRelativeFrame(terrain,
                                  {"fwidth(sIn.positionWS)", "dFdx(sIn.positionWS)", "dFdy(sIn.positionWS)",
                                   "GE_WaterRippleNormal(sIn.positionWS",
                                   "distance(sIn.positionWS", "sIn.positionWS - eye", "eye.xyz - sIn.positionWS",
                                   "sIn.positionRelWS - eye.xyz", "eye.xyz - sIn.positionRelWS",
                                   "distance(sIn.positionRelWS, eye.xyz)"},
                                  {"vec3 eyeRel = eye.xyz - GE_ViewOrigin();",
                                   "distance(sIn.positionRelWS, eyeRel)", "normalize(sIn.positionRelWS - eyeRel)",
                                   "normalize(eyeRel - sIn.positionRelWS)", "pixelFootprintWS = planarFootprintWS;",
                                   "grassAreaWidth = sqrt(length(cross(planarDx, planarDy)));",
                                   "CBT_SurfPixelFootprint(dFdx(sIn.positionRelWS), dFdy(sIn.positionRelWS))",
                                   "GE_WaterRippleNormal(sIn.positionRelWS"});
}

// A grass blade's footprint and its ground UV under the blade take the relative position, and the 32-bit terrain
// corner moves into the same frame on both axes. The material variation keeps its world key, shared with the ground.
TEST(RelativePositionReaderContract, AGrassBladeReadsItsGroundInTheRelativeFrame)
{
    ExpectReadsInTheRelativeFrame("Engine/Modules/TerrainGrass/Shaders/TerrainGrass/terrain_grass_surface.glsl",
                                  {"fwidth(posWS)", "posWS.x - tp.WorldOriginX", "posWS.z - tp.WorldOriginZ",
                                   "posWS.x - (tp.WorldOriginX", "posWS.z - (tp.WorldOriginZ",
                                   "posRelWS.x - tp.WorldOriginX", "posRelWS.z - tp.WorldOriginZ"},
                                  {"fwidth(posRelWS)", "posRelWS.x - (tp.WorldOriginX - originWS.x)",
                                   "posRelWS.z - (tp.WorldOriginZ - originWS.z)"});
}

// Weather and sprite surfaces differentiate relative-origin positions so derivatives never step far from the origin,
// while keeping puddle layout fields anchored in world space across floating-origin sector rebases.
TEST(RelativePositionReaderContract, RainAndPuddleSurfacesDifferentiateInTheRelativeFrame)
{
    ExpectReadsInTheRelativeFrame("Engine/Modules/Rendering/Shaders/Includes/surface_rain_ripples.glsl",
                                  {"dFdx(world)", "dFdy(world)"},
                                  {"dFdx(worldRel)", "dFdy(worldRel)", "GE_PrimaryRainImpact(id, Light.uTimeParams.x)"});
    ExpectReadsInTheRelativeFrame("Engine/Modules/Rendering/Shaders/Surfaces/puddle_ground.glsl",
                                  {"dFdx(world)", "dFdy(world)", "PuddleField(world /",
                                   "PuddleField(sIn.positionRelWS"},
                                  {"GE_SurfaceRainRipples(sIn.positionWS, sIn.positionRelWS",
                                   "PuddleField(worldPos /", "GE_WaterRippleNormal(worldRel"});
    ExpectReadsInTheRelativeFrame("Engine/Modules/Rendering/Shaders/Surfaces/rain_wet_object.glsl",
                                  {"fwidth(horizontal)", "GE_WaterRippleNormal(worldSurface"},
                                  {"fwidth(relSurface.x)", "GE_WaterRippleNormal(relSurface"});
    ExpectReadsInTheRelativeFrame("Engine/Modules/Rendering/Shaders/Surfaces/rain_window.glsl",
                                  {"GE_WaterRippleNormal(worldSurface"},
                                  {"GE_WaterRippleNormal(relSurface"});
    ExpectReadsInTheRelativeFrame("Engine/Modules/Rendering/Shaders/Surfaces/rain_falling.glsl",
                                  {"dFdx(sIn.positionWS", "dFdy(sIn.positionWS"},
                                  {"dFdx(sIn.positionRelWS.xz)", "dFdy(sIn.positionRelWS.xz)"});
    ExpectReadsInTheRelativeFrame("Engine/Modules/Rendering/Shaders/Surfaces/lit_sprite.glsl",
                                  {"dFdx(sIn.positionWS)", "dFdy(sIn.positionWS)"},
                                  {"dFdx(sIn.positionRelWS)", "dFdy(sIn.positionRelWS)"});
}

TEST(RelativePositionReaderContract, RainImpactsHashUsesIntegerHash)
{
    ExpectReadsInTheRelativeFrame("Engine/Modules/Rendering/Shaders/Includes/rain_impacts.glsl",
                                  {"vec2(123.34, 456.21)"},
                                  {"#include \"integer_hash.glsl\"", "GE_HashU32(", "GE_HashUnit("});
}
