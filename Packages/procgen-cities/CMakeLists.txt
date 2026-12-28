# Procgen Cities package: clean-room procedural road networks, block lot filling, lane graphs,
# building massing/facade grammar, irregular relaxed quad grids, and modular voxel assembly.
set(PROCGEN_CITIES_CORE_SOURCES
    "${CMAKE_CURRENT_SOURCE_DIR}/Native/RoadNetwork.cpp"
    "${CMAKE_CURRENT_SOURCE_DIR}/Native/BlockLotFiller.cpp"
    "${CMAKE_CURRENT_SOURCE_DIR}/Native/LaneGraph.cpp"
    "${CMAKE_CURRENT_SOURCE_DIR}/Native/BuildingGrammar.cpp"
    "${CMAKE_CURRENT_SOURCE_DIR}/Native/CityTextures.cpp"
    "${CMAKE_CURRENT_SOURCE_DIR}/Native/IrregularQuadGrid.cpp"
    "${CMAKE_CURRENT_SOURCE_DIR}/Native/ModularAssembly.cpp"
    "${CMAKE_CURRENT_SOURCE_DIR}/Native/ProcgenCitiesPipeline.cpp"
    "${CMAKE_CURRENT_SOURCE_DIR}/Native/ProcgenCitiesSceneBuilder.cpp"
    "${CMAKE_CURRENT_SOURCE_DIR}/Native/ProcgenCitySceneSchema.cpp"
    "${CMAKE_CURRENT_SOURCE_DIR}/Native/ProcgenCityMeshBuilder.cpp"
    "${CMAKE_CURRENT_SOURCE_DIR}/Native/ProcgenCityExtractionSystem.cpp")

if(BUILD_EDITOR OR (BUILD_PLAYER AND NOT GE_MOBILE))
    ge_add_engine_package_module(GePkgModule_ProcgenCities
        PACKAGE procgen-cities
        MODULE_NAME ProcgenCities
        SOURCE_ROOT "${CMAKE_CURRENT_SOURCE_DIR}/Native"
        KIND runtime
        PREBUILT_SUBDIR Binaries/Runtime)
endif()

if(BUILD_EDITOR)
    ge_add_engine_package_module(GePkgModule_ProcgenCitiesEditor
        PACKAGE procgen-cities
        MODULE_NAME ProcgenCities.Editor
        SOURCE_ROOT "${CMAKE_CURRENT_SOURCE_DIR}/Editor"
        KIND editor
        PREBUILT_SUBDIR Binaries/Editor
        EXTRA_INCLUDE_DIRS "${CMAKE_CURRENT_SOURCE_DIR}/Native")
    target_sources(GePkgModule_ProcgenCitiesEditor PRIVATE ${PROCGEN_CITIES_CORE_SOURCES})
endif()

if(BUILD_TESTING)
    find_package(GTest REQUIRED)
    add_executable(ProcgenCitiesTests
        Tests/ProcgenCitiesTests.cpp
        ${PROCGEN_CITIES_CORE_SOURCES})
    set_target_properties(ProcgenCitiesTests PROPERTIES
        UNITY_BUILD OFF
        FOLDER "Tests/Packages")
    target_include_directories(ProcgenCitiesTests PRIVATE
        "${CMAKE_CURRENT_SOURCE_DIR}/Native"
        "${CMAKE_SOURCE_DIR}/Engine/Tests"
        "${CMAKE_SOURCE_DIR}/Tests")
    target_link_libraries(ProcgenCitiesTests PRIVATE Engine GTest::gtest GTest::gtest_main)
    target_compile_features(ProcgenCitiesTests PRIVATE cxx_std_20)
    ge_set_output_tests(ProcgenCitiesTests)
    ge_stage_runtime_dependencies(ProcgenCitiesTests)
    add_dependencies(ProcgenCitiesTests StageTestAssets)
    add_test(NAME ProcgenCitiesTests COMMAND $<TARGET_FILE:ProcgenCitiesTests>)
endif()

# Use the engine's polygon library to form one continuous pavement through junctions.
if(BUILD_EDITOR OR (BUILD_PLAYER AND NOT GE_MOBILE) OR BUILD_TESTING)
    find_package(Clipper2 CONFIG REQUIRED)
    foreach(target IN ITEMS GePkgModule_ProcgenCities GePkgModule_ProcgenCitiesEditor ProcgenCitiesTests)
        if(TARGET ${target})
            target_link_libraries(${target} PRIVATE Clipper2::Clipper2)
        endif()
    endforeach()
endif()
