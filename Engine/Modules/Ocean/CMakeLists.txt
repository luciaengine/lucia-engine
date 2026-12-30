cmake_minimum_required(VERSION 3.20)

project(Ocean LANGUAGES CXX)

add_library(Ocean OBJECT
    Source/OceanRenderFeature.cpp
    Source/OceanRingMesh.cpp
    Source/OceanFootprintFrustum.cpp
    Source/OceanSimulationDemand.cpp
    Source/OceanShader/OceanShaderProgram.cpp
    Source/OceanPreparedDispatch.cpp
    Source/OceanFFT.cpp
    Source/OceanAnchor.cpp
    Source/OceanCascadeArray.cpp
    Source/OceanSprayGPU.cpp
    Source/OceanWaterMaterial.cpp
    Source/OceanSplineRaster.cpp
    Source/OceanShadowSim.cpp
    Source/OceanFoamSim.cpp
    Source/OceanCombineSim.cpp
    Source/OceanHeightField.cpp
    Source/OceanGPUQuery.cpp
    Source/OceanCollisionProvider.cpp
    Source/OceanQuery.cpp
    Source/OceanFFTCollisionAsset.cpp
    Source/OceanRayTrace.cpp
    Source/OceanInputDrawSource.cpp
    Source/OceanTime.cpp
    Source/OceanSeaLevel.cpp
    Source/OceanSettingsAsset.cpp
    Source/OceanWave/OceanWaveSpectrumPresets.cpp
    Source/OceanPreset/OceanPresetAsset.cpp
    Source/OceanAssetCache.cpp
    Source/OceanPreset/OceanPresetOverrideValidator.cpp
    Source/OceanValidation.cpp
    Source/OceanDepthCacheAsset.cpp
    Source/OceanSeabedDepth.cpp
    Source/OceanSeabedVisibility.cpp
    Source/OceanCpuTextureCache.cpp
    Source/OceanFlowSim.cpp
    Source/OceanWave/OceanWaveMaskSim.cpp
    Source/OceanDynWaves.cpp
    Source/OceanDynWavesReadback.cpp
    Source/WaterRippleSimulation.cpp
    Source/WaterRippleFeature.cpp
    Source/WaterRipplesScriptApi.cpp
    Source/LakeSurfaceAtlas.cpp
    Source/LakeRenderFeature.cpp
    Source/ShallowWaterSimulation.cpp
    Source/ShallowWaterSpray.cpp
    Source/ShallowWaterRenderFeature.cpp
    Source/WaterfallSystem.cpp
    Source/VesselWash.cpp
    Source/OceanClipSim.cpp
    Source/OceanAlbedoSim.cpp
    Source/OceanCaustics.cpp
    Source/OceanForwardContributor.cpp
    Source/OceanSurfaceMaterial.cpp
    Source/Detail/OceanSurfaceDetail.cpp
    Source/OceanCutoutSpray.cpp
    Source/OceanBuoyancyHook.cpp
    Source/OceanBuoyancyCouplingSystem.cpp
    Source/OceanPlanarReflection.cpp
    Source/OceanRasterDepthCapture.cpp
    Source/OceanUnderwater.cpp
    Source/OceanLightShafts.cpp
    Source/OceanRenderNode.cpp
    Source/OceanShader/OceanShaderDirectory.cpp
    Source/Systems/OceanExtractionSystem.cpp
    Source/Systems/OceanBuoyancySystem.cpp
    Source/RainImpact.cpp
    Source/Systems/WaterRippleSystem.cpp
    Source/Systems/LakeExtractionSystem.cpp
    Source/Systems/ShallowWaterSystem.cpp
    Source/Systems/RegisterOceanSystems.cpp
)

target_compile_features(Ocean PUBLIC cxx_std_20)

target_include_directories(Ocean
    PUBLIC
        ${CMAKE_CURRENT_SOURCE_DIR}/Include
    PRIVATE
        ${CMAKE_CURRENT_SOURCE_DIR}/Source
)

target_link_libraries(Ocean
    PUBLIC
        ECS
        ECSComponents
        Types
        Mathematics
        Logger
        GameEngineRendering
        # The data asset headers derive from AssetCore's Asset.
        AssetCore
    PRIVATE
        # Engine intentionally NOT listed: Engine is SHARED and PRIVATE-links
        # Ocean itself. A direct Ocean -> Engine link would create a
        # SHARED<->STATIC cycle. Engine's symbols (RenderServices, Material,
        # IRenderFeature, etc.) resolve when Engine links Ocean.lib. Headers
        # come in via the generator expression below.
        JobSystem
        Physics
        PhysicsECS
        Spline
        SplineECS
        Wind
        WindECS
)

# Engine's public headers are needed by Ocean's implementation. We can't link
# Engine (cycle), so reach into its INTERFACE include directories directly.
target_include_directories(Ocean PRIVATE
    $<TARGET_PROPERTY:Engine,INTERFACE_INCLUDE_DIRECTORIES>
)

if(MSVC)
    target_compile_options(Ocean PRIVATE /W4 /bigobj)
else()
    target_compile_options(Ocean PRIVATE -Wall -Wextra -Wno-unused-parameter)
endif()

if(BUILD_TESTING AND NOT TARGET OceanAddonsTests)
    find_package(GTest CONFIG REQUIRED)
    add_executable(OceanAddonsTests
        Tests/OceanSurfaceDetailTests.cpp
        Tests/OceanCutoutSprayTests.cpp
        Tests/OceanBuoyancyHookTests.cpp
        Tests/WaterfallSystemTests.cpp
        Source/Detail/OceanSurfaceDetail.cpp
        Source/OceanCutoutSpray.cpp
        Source/OceanBuoyancyHook.cpp
        Source/OceanBuoyancyCouplingSystem.cpp
        Source/WaterfallSystem.cpp
    )
    target_include_directories(OceanAddonsTests PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/Include)
    target_link_libraries(OceanAddonsTests PRIVATE Mathematics Types GTest::gtest_main)
    target_compile_features(OceanAddonsTests PRIVATE cxx_std_20)
    if(MSVC)
        target_compile_options(OceanAddonsTests PRIVATE /W4)
    else()
        target_compile_options(OceanAddonsTests PRIVATE -Wall -Wextra -Wpedantic)
    endif()
    ge_set_output_tests(OceanAddonsTests)
    add_test(NAME OceanAddonsTests COMMAND OceanAddonsTests)
    set_tests_properties(OceanAddonsTests PROPERTIES LABELS "Headless;CPU" TIMEOUT 60)
endif()
