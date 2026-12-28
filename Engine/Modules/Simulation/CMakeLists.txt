cmake_minimum_required(VERSION 3.20)

project(Simulation LANGUAGES CXX)

# Engine-independent deterministic simulation state store, replay verifier, and flat C ABI.
# Links only header-only Types so native C++ and WASM targets can consume it without Engine/ECS.
add_library(Simulation OBJECT
    Source/TransactionalState.cpp
    Source/ReplayVerifier.cpp
    Source/SimulationCAbi.cpp
)

target_compile_features(Simulation PUBLIC cxx_std_20)
set_target_properties(Simulation PROPERTIES
    POSITION_INDEPENDENT_CODE ON
    FOLDER "Simulation"
)

target_include_directories(Simulation
    PUBLIC
        ${CMAKE_CURRENT_SOURCE_DIR}/Include
    PRIVATE
        ${CMAKE_CURRENT_SOURCE_DIR}/Source
)

target_link_libraries(Simulation
    PUBLIC
        Types
)

if(BUILD_TESTING AND NOT GE_WASM AND NOT EMSCRIPTEN)
    find_package(GTest QUIET)
    if(GTest_FOUND)
        add_executable(SimulationTests
            Tests/TransactionalStateTests.cpp
            Tests/ReplayVerifierTests.cpp
            Tests/SimulationCAbiTests.cpp
        )
        # Engine already splices Simulation's objects into Engine.dll; link Engine alone
        # so the engine module duplication check passes and Windows DLL imports match.
        target_link_libraries(SimulationTests PRIVATE
            Engine
            GTest::gtest
            GTest::gtest_main
        )
        set_target_properties(SimulationTests PROPERTIES
            CXX_STANDARD 20
            CXX_STANDARD_REQUIRED ON
            FOLDER "Simulation/Tests"
        )
        ge_set_output_tests(SimulationTests)
        ge_stage_runtime_dependencies(SimulationTests)
        add_test(NAME SimulationTests COMMAND SimulationTests)
        set_tests_properties(SimulationTests PROPERTIES
            TIMEOUT 30
            LABELS "Simulation;Unit"
        )
    else()
        message(STATUS "GTest not found, skipping SimulationTests")
    endif()
endif()
