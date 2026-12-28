cmake_minimum_required(VERSION 3.20)

project(AI LANGUAGES CXX)

# The decision core: response curves, utility option sets, memory records and the state tree. No World, no ECS.
add_library(AI OBJECT
    Source/ActionPlanners.cpp
    Source/EnvironmentQuery.cpp
    Source/FlockingSystem.cpp
    Source/OptionSet.cpp
    Source/PerceptionSystem.cpp
    Source/RecordStore.cpp
    Source/ResponseCurve.cpp
    Source/SmartObjectRegistry.cpp
    Source/StateTree/StateTreeInterpreter.cpp
    Source/StateTree/StateTreeProgram.cpp
)

target_compile_features(AI PUBLIC cxx_std_20)

target_include_directories(AI
    PUBLIC
        ${CMAKE_CURRENT_SOURCE_DIR}/Include
)

target_link_libraries(AI
    PUBLIC
        Types
        Mathematics
)

if(BUILD_TESTING)
    find_package(GTest REQUIRED)
    add_executable(AiCoreTests
        Tests/OptionSetTests.cpp
        Tests/RecordStoreTests.cpp
        Tests/ResponseCurveTests.cpp
        Tests/StateTreeInterpreterTests.cpp
    )
    target_link_libraries(AiCoreTests PRIVATE
        AI
        GTest::gtest
        GTest::gtest_main
    )
    ge_set_output_tests(AiCoreTests)
    ge_stage_runtime_dependencies(AiCoreTests)
    add_test(NAME AiCoreTests COMMAND AiCoreTests)

    add_executable(AiPerceptionAndPlannersTests
        Tests/AiPerceptionAndPlannersTests.cpp
    )
    target_link_libraries(AiPerceptionAndPlannersTests PRIVATE
        AI
        Types
        Mathematics
        GTest::gtest
        GTest::gtest_main
    )
    ge_set_output_tests(AiPerceptionAndPlannersTests)
    ge_stage_runtime_dependencies(AiPerceptionAndPlannersTests)
    add_test(NAME AiPerceptionAndPlannersTests COMMAND AiPerceptionAndPlannersTests)

    add_executable(AiEqsAndSmartObjectsTests
        Tests/EnvironmentQueryAndSmartObjectTests.cpp
    )
    target_link_libraries(AiEqsAndSmartObjectsTests PRIVATE
        AI
        Types
        Mathematics
        GTest::gtest
        GTest::gtest_main
    )
    ge_set_output_tests(AiEqsAndSmartObjectsTests)
    ge_stage_runtime_dependencies(AiEqsAndSmartObjectsTests)
    add_test(NAME AiEqsAndSmartObjectsTests COMMAND AiEqsAndSmartObjectsTests)
endif()
