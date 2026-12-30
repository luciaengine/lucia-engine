cmake_minimum_required(VERSION 3.20)

project(PhysicsECS LANGUAGES CXX)

add_library(PhysicsECS OBJECT
    Source/PhysicsComponentInstantiations.cpp
    Source/PhysicsECSModule.cpp
    Source/PhysicsEntityEventCallbacks.cpp
    Source/PhysicsScriptApi.cpp
    Source/PhysicsAdvancedControls.cpp
    Source/PhysicsWorldService.cpp
    Source/ProceduralMeshColliders.cpp
    Source/HeightFieldDataProvider.cpp
    Source/HeightFieldCollisionReadiness.cpp
    Source/PhysicsWorldSettingsHelpers.cpp
    Source/MovingPlatformReflection.cpp
    Source/Systems/MovingPlatformSystem.cpp
    Source/Systems/OceanBuoyancySystem.cpp
    Source/Systems/PlatformPathTraversal.cpp
    Source/PhysicsMaterialAsset.cpp
    Source/ContactSurfaceTable.cpp
    Source/Systems/PhysicsWorldBootstrapSystem.cpp
    Source/Systems/PhysicsEventsSystem.cpp
    Source/Systems/PhysicsInitSystem.cpp
    Source/Systems/PhysicsAdvancedSyncSystem.cpp
    Source/Systems/CharacterControllerSystem.cpp
    Source/Systems/CharacterControllerWritebackSystem.cpp
    Source/Systems/DriftVehicleSystem.cpp
    Source/Systems/PhysicsStepSystem.cpp
    Source/Systems/PhysicsPoseWriteback.cpp
    Source/Systems/PhysicsWritebackSystem.cpp
    Source/Systems/PhysicsWorldHooks.cpp
    Source/Systems/RegisterPhysicsSystems.cpp
)

target_compile_features(PhysicsECS PUBLIC cxx_std_20)

target_include_directories(PhysicsECS
    PUBLIC
        ${CMAKE_CURRENT_SOURCE_DIR}/Include
    PRIVATE
        ${CMAKE_CURRENT_SOURCE_DIR}/Source
        $<TARGET_PROPERTY:FileWatcher,INTERFACE_INCLUDE_DIRECTORIES>
        $<TARGET_PROPERTY:GameEngineRendering,INTERFACE_INCLUDE_DIRECTORIES>
)

target_link_libraries(PhysicsECS
    PUBLIC
        Physics
        AssetCore
        GenerationalVector
        ECS
        ECSComponents
        Types
        Mathematics
        Logger
        Spline
        SplineECS
    PRIVATE
        JobSystem
)

if(BUILD_TESTING)
    find_package(GTest REQUIRED)
    add_executable(PhysicsAdvancedMeshSyncTests
        Tests/PhysicsAdvancedMeshSyncTests.cpp
    )
    target_link_libraries(PhysicsAdvancedMeshSyncTests PRIVATE
        Engine
        GTest::gtest
        GTest::gtest_main
    )
    ge_set_output_tests(PhysicsAdvancedMeshSyncTests)
    ge_stage_runtime_dependencies(PhysicsAdvancedMeshSyncTests)
    add_test(NAME PhysicsAdvancedMeshSyncTests COMMAND $<TARGET_FILE:PhysicsAdvancedMeshSyncTests>)
    set_tests_properties(PhysicsAdvancedMeshSyncTests PROPERTIES WORKING_DIRECTORY ${CMAKE_BINARY_DIR})
endif()

