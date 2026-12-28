# Fire Simulation package: clean-room 60 Hz cellular fire spread and volumetric fire rendering.
if(BUILD_EDITOR OR (BUILD_PLAYER AND NOT GE_MOBILE))
    add_library(FireSimulationCore STATIC
        Native/FireSpreadGrid.cpp
        Native/FireSpreadGrid.h
        Native/VolumetricFireParams.cpp
        Native/VolumetricFireParams.h)
    set_target_properties(FireSimulationCore PROPERTIES
        POSITION_INDEPENDENT_CODE ON
        UNITY_BUILD OFF
        CXX_STANDARD 20
        CXX_STANDARD_REQUIRED ON
        CXX_EXTENSIONS OFF
        FOLDER "Packages/fire-simulation")
    target_compile_features(FireSimulationCore PUBLIC cxx_std_20)
    target_include_directories(FireSimulationCore
        PUBLIC
            "${CMAKE_CURRENT_SOURCE_DIR}/Native")
    target_link_libraries(FireSimulationCore
        PUBLIC
            Engine)
    if(MSVC)
        target_compile_options(FireSimulationCore PRIVATE /W4)
    else()
        target_compile_options(FireSimulationCore PRIVATE -Wall -Wextra)
    endif()

    ge_add_engine_package_module(GePkgModule_FireSimulation
        PACKAGE fire-simulation
        MODULE_NAME FireSimulation
        SOURCE_ROOT "${CMAKE_CURRENT_SOURCE_DIR}/Native"
        KIND runtime
        PREBUILT_SUBDIR Binaries/Runtime)
    if(MSVC)
        target_compile_options(GePkgModule_FireSimulation PRIVATE /W4)
    else()
        target_compile_options(GePkgModule_FireSimulation PRIVATE -Wall -Wextra)
    endif()

    if(BUILD_TESTING AND (GTest_FOUND OR TARGET GTest::gtest))
        find_package(GTest REQUIRED)
        add_executable(FireSimulationTests
            Tests/FireSimulationTests.cpp
            Native/FireSimulationSceneSchema.cpp
            Native/FireSimulationSystem.cpp)
        set_target_properties(FireSimulationTests PROPERTIES
            UNITY_BUILD OFF
            CXX_STANDARD 20
            CXX_STANDARD_REQUIRED ON
            CXX_EXTENSIONS OFF
            FOLDER "Tests/Packages")
        target_compile_features(FireSimulationTests PRIVATE cxx_std_20)
        target_include_directories(FireSimulationTests PRIVATE
            "${CMAKE_CURRENT_SOURCE_DIR}/Native"
            "${CMAKE_SOURCE_DIR}/Engine/Tests"
            "${CMAKE_SOURCE_DIR}/Tests")
        target_link_libraries(FireSimulationTests PRIVATE
            Engine
            FireSimulationCore
            GTest::gtest
            GTest::gtest_main)
        if(MSVC)
            target_compile_options(FireSimulationTests PRIVATE /W4)
        else()
            target_compile_options(FireSimulationTests PRIVATE -Wall -Wextra)
        endif()
        ge_set_output_tests(FireSimulationTests)
        ge_stage_runtime_dependencies(FireSimulationTests)
        add_dependencies(FireSimulationTests StageTestAssets)
        add_test(NAME FireSimulationTests COMMAND $<TARGET_FILE:FireSimulationTests>)
    endif()
endif()
