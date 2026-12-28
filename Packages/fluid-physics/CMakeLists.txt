# Fluid & Granular Physics package (clean-room C++20 solvers).
if(NOT EMSCRIPTEN AND (BUILD_EDITOR OR (BUILD_PLAYER AND NOT GE_MOBILE)))
    add_library(FluidPhysicsCore STATIC
        Native/SphFluidSolver.cpp
        Native/SphFluidSolver.h
        Native/FlipGridSolver.cpp
        Native/FlipGridSolver.h
        Native/GranularSoilDeposition.cpp
        Native/GranularSoilDeposition.h
        Native/MlsMpmSolver.cpp
        Native/MlsMpmSolver.h
        Native/StiffRodSolver.cpp
        Native/StiffRodSolver.h)
    set_target_properties(FluidPhysicsCore PROPERTIES
        POSITION_INDEPENDENT_CODE ON
        UNITY_BUILD OFF
        FOLDER "Packages/fluid-physics")
    target_compile_features(FluidPhysicsCore PUBLIC cxx_std_20)
    target_include_directories(FluidPhysicsCore PUBLIC
        "${CMAKE_CURRENT_SOURCE_DIR}/Native")
    target_link_libraries(FluidPhysicsCore PUBLIC Engine)
    if(MSVC)
        target_compile_options(FluidPhysicsCore PRIVATE /W4)
    else()
        target_compile_options(FluidPhysicsCore PRIVATE -Wall -Wextra -Wpedantic)
    endif()

    ge_add_engine_package_module(GePkgModule_FluidPhysics
        PACKAGE fluid-physics
        MODULE_NAME FluidPhysics
        SOURCE_ROOT "${CMAKE_CURRENT_SOURCE_DIR}/Native"
        KIND runtime
        PREBUILT_SUBDIR Binaries/Runtime)
    if(MSVC)
        target_compile_options(GePkgModule_FluidPhysics PRIVATE /W4)
    else()
        target_compile_options(GePkgModule_FluidPhysics PRIVATE -Wall -Wextra -Wpedantic)
    endif()

    if(BUILD_TESTING AND (GTest_FOUND OR TARGET GTest::gtest))
        add_executable(FluidPhysicsTests
            Tests/FluidPhysicsTests.cpp
            Tests/MlsMpmSolverTests.cpp
            Native/FluidPhysicsSceneSchema.cpp
            Native/FluidPhysicsSystem.cpp
            Native/MlsMpmSimulationSystem.cpp)
        set_target_properties(FluidPhysicsTests PROPERTIES
            UNITY_BUILD OFF
            FOLDER "Tests/Packages")
        target_compile_features(FluidPhysicsTests PRIVATE cxx_std_20)
        target_include_directories(FluidPhysicsTests PRIVATE
            "${CMAKE_CURRENT_SOURCE_DIR}/Native"
            "${CMAKE_SOURCE_DIR}/Engine/Tests"
            "${CMAKE_SOURCE_DIR}/Tests")
        target_link_libraries(FluidPhysicsTests PRIVATE
            Engine
            FluidPhysicsCore
            GTest::gtest
            GTest::gtest_main)
        if(MSVC)
            target_compile_options(FluidPhysicsTests PRIVATE /W4)
        else()
            target_compile_options(FluidPhysicsTests PRIVATE -Wall -Wextra -Wpedantic)
        endif()
        ge_set_output_tests(FluidPhysicsTests)
        ge_stage_runtime_dependencies(FluidPhysicsTests)
        add_dependencies(FluidPhysicsTests StageTestAssets)
        add_test(NAME FluidPhysicsTests COMMAND $<TARGET_FILE:FluidPhysicsTests>)
    endif()
endif()
