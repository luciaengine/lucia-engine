cmake_minimum_required(VERSION 3.20)

project(NetworkingECS LANGUAGES CXX)

add_library(NetworkingECS OBJECT
    Source/NetworkingECSComponentInstantiations.cpp
    Source/NetworkWorldService.cpp
    Source/Systems/NetworkReplicationSystem.cpp
    Source/Systems/RegisterNetworkingSystems.cpp
    Source/NetworkPhysicsRollbackBridge.cpp
)

target_compile_features(NetworkingECS PUBLIC cxx_std_20)

target_include_directories(NetworkingECS
    PUBLIC
        ${CMAKE_CURRENT_SOURCE_DIR}/Include
    PRIVATE
        ${CMAKE_CURRENT_SOURCE_DIR}/Source
)

target_link_libraries(NetworkingECS
    PUBLIC
        Networking
        Physics
        PhysicsECS
        ECS
        Mathematics
        Types
    PRIVATE
        ECSComponents
        Logger
)

if(BUILD_TESTING)
    find_package(GTest REQUIRED)
    add_executable(NetworkingECSTests
        Tests/NetworkingECSTests.cpp
    )
    target_link_libraries(NetworkingECSTests PRIVATE Engine GTest::gtest GTest::gtest_main)
    set_target_properties(NetworkingECSTests PROPERTIES FOLDER "Engine/Tests")
    ge_set_output_tests(NetworkingECSTests)
    ge_stage_runtime_dependencies(NetworkingECSTests)
    add_test(NAME NetworkingECSTests COMMAND NetworkingECSTests)
endif()
