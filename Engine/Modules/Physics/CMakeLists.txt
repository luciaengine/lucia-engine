cmake_minimum_required(VERSION 3.20)

project(Physics LANGUAGES CXX)

add_library(Physics OBJECT
    Source/BatchedPhysicsQuery.cpp
    Source/ClothCollision.cpp
    Source/ClothSimulation.cpp
    Source/ClothVbdSolver.cpp
    Source/DriftVehicleAbi.cpp
    Source/DriftVehicleModel.cpp
    Source/NeuralClothSolver.cpp
    Source/GeometryCollection.cpp
    Source/GranularSimulation.cpp
    Source/OceanBuoyancy.cpp
    Source/PhysicsBackend.cpp
    Source/PhysicsGameplayVolumes.cpp
    Source/PhysicsPlacementSolver.cpp
    Source/PhysicsWorld.cpp
)

target_compile_features(Physics PUBLIC cxx_std_20)

target_include_directories(Physics
    PUBLIC
        ${CMAKE_CURRENT_SOURCE_DIR}/Include
)

# Core dependencies
target_link_libraries(Physics
    PUBLIC
        Types
        Mathematics
        GenerationalVector
        Logger
    PRIVATE
        # JoltPhysicsBackend.cpp runs Jolt's jobs on the engine's JobSystem pool.
        JobSystem
)

# Jolt via vcpkg. vcpkg manifest feature: `physics`.
# Auto-detect availability and gracefully degrade to a stub backend if the
# user opted out of the `physics` feature in VCPKG_MANIFEST_FEATURES.
option(GE_PHYSICS_BACKEND_JOLT "Enable Jolt backend for Physics module" ON)
if(GE_PHYSICS_BACKEND_JOLT)
    # The exported CMake package/targets vary by port version; support both layouts.
    # - Newer ports install a config package named "Jolt" under lib/cmake/Jolt
    # - Some environments expose "unofficial-joltphysics" with target unofficial::joltphysics::Jolt
    find_package(Jolt CONFIG QUIET)
    if(NOT (TARGET Jolt::Jolt OR TARGET Jolt))
        find_package(unofficial-joltphysics CONFIG QUIET)
    endif()
    if(NOT (TARGET Jolt::Jolt OR TARGET Jolt OR TARGET unofficial::joltphysics::Jolt))
        message(STATUS "Physics: Jolt not found (vcpkg manifest feature 'physics' disabled?) — using stub backend")
        set(GE_PHYSICS_BACKEND_JOLT OFF CACHE BOOL "Enable Jolt backend for Physics module" FORCE)
    endif()
endif()

if(GE_PHYSICS_BACKEND_JOLT)
    # JoltPhysicsBackend.cpp includes <Jolt/Jolt.h> unconditionally, so only
    # compile it when Jolt is present.
    target_sources(Physics PRIVATE Source/Backend/JoltPhysicsBackend.cpp Source/Backend/HeightFieldRing.cpp
        Source/Backend/JoltPoolJobSystem/JoltPoolJobSystem.cpp
        Source/Backend/JoltPoolJobSystem/JoltPoolJobSystemNoRtti.cpp)
    # Jolt builds without RTTI, so the adapter's vtable file does too (Clang and GCC; MSVC needs no flag: it has no
    # key function rule). That file throws and catches nothing: a TU without RTTI defines its own type info for each
    # exception type it uses, and the linker binds Engine to it.
    set_source_files_properties(Source/Backend/JoltPoolJobSystem/JoltPoolJobSystemNoRtti.cpp PROPERTIES
        COMPILE_OPTIONS "$<$<NOT:$<CXX_COMPILER_ID:MSVC>>:-fno-rtti>")
    if(TARGET Jolt::Jolt)
        target_link_libraries(Physics PRIVATE Jolt::Jolt)
    elseif(TARGET Jolt)
        target_link_libraries(Physics PRIVATE Jolt)
    else()
        target_link_libraries(Physics PRIVATE unofficial::joltphysics::Jolt)
    endif()
    target_compile_definitions(Physics PRIVATE GE_PHYSICS_BACKEND_JOLT=1)
else()
    target_compile_definitions(Physics PRIVATE GE_PHYSICS_BACKEND_JOLT=0)
endif()


foreach(package IN ITEMS box2d box3d)
    string(TOUPPER "${package}" name)
    option(GE_PHYSICS_BACKEND_${name} "Enable the ${package} physics backend" ON)
    if(GE_PHYSICS_BACKEND_${name})
        find_package(${package} CONFIG QUIET)
        if(TARGET ${package}::${package})
            string(REPLACE "BOX" "Box" backend "${name}")
            target_sources(Physics PRIVATE Source/Backend/${backend}PhysicsBackend.cpp)
            target_link_libraries(Physics PRIVATE ${package}::${package})
            target_compile_definitions(Physics PRIVATE GE_PHYSICS_HAS_${name}=1)
        endif()
    endif()
endforeach()

if(BUILD_TESTING)
    find_package(GTest REQUIRED)
    add_executable(GeometryCollectionTests
        Tests/GeometryCollectionTests.cpp
    )
    # Engine alone: Physics is spliced into Engine, and a second copy here
    # would fail the engine module duplication check.
    target_link_libraries(GeometryCollectionTests PRIVATE
        Engine
        GTest::gtest
        GTest::gtest_main
    )
    ge_set_output_tests(GeometryCollectionTests)
    ge_stage_runtime_dependencies(GeometryCollectionTests)
    add_test(NAME GeometryCollectionTests COMMAND $<TARGET_FILE:GeometryCollectionTests>)
    set_tests_properties(GeometryCollectionTests PROPERTIES WORKING_DIRECTORY ${CMAKE_BINARY_DIR})

    add_executable(ClothVbdTests
        Tests/ClothVbdTests.cpp
    )
    target_link_libraries(ClothVbdTests PRIVATE
        Engine
        GTest::gtest
        GTest::gtest_main
    )
    ge_set_output_tests(ClothVbdTests)
    ge_stage_runtime_dependencies(ClothVbdTests)
    add_test(NAME ClothVbdTests COMMAND $<TARGET_FILE:ClothVbdTests>)
    set_tests_properties(ClothVbdTests PROPERTIES WORKING_DIRECTORY ${CMAKE_BINARY_DIR})

    add_executable(NeuralClothSolverTests
        Tests/NeuralClothSolverTests.cpp
    )
    target_link_libraries(NeuralClothSolverTests PRIVATE
        Engine
        GTest::gtest
        GTest::gtest_main
    )
    ge_set_output_tests(NeuralClothSolverTests)
    ge_stage_runtime_dependencies(NeuralClothSolverTests)
    add_test(NAME NeuralClothSolverTests COMMAND $<TARGET_FILE:NeuralClothSolverTests>)
    set_tests_properties(NeuralClothSolverTests PROPERTIES WORKING_DIRECTORY ${CMAKE_BINARY_DIR})

    add_executable(PhysicsDepthTests
        Tests/PhysicsDepthTests.cpp
    )
    target_link_libraries(PhysicsDepthTests PRIVATE
        Engine
        GTest::gtest
        GTest::gtest_main
    )
    ge_set_output_tests(PhysicsDepthTests)
    ge_stage_runtime_dependencies(PhysicsDepthTests)
    add_test(NAME PhysicsDepthTests COMMAND $<TARGET_FILE:PhysicsDepthTests>)
    set_tests_properties(PhysicsDepthTests PROPERTIES WORKING_DIRECTORY ${CMAKE_BINARY_DIR})

    add_executable(PhysicsPlacementTests
        Tests/PhysicsPlacementTests.cpp
    )
    target_link_libraries(PhysicsPlacementTests PRIVATE
        Engine
        GTest::gtest
        GTest::gtest_main
    )
    ge_set_output_tests(PhysicsPlacementTests)
    ge_stage_runtime_dependencies(PhysicsPlacementTests)
    add_test(NAME PhysicsPlacementTests COMMAND $<TARGET_FILE:PhysicsPlacementTests>)
    set_tests_properties(PhysicsPlacementTests PROPERTIES WORKING_DIRECTORY ${CMAKE_BINARY_DIR})

    add_executable(PhysicsGameplayVolumesTests
        Tests/PhysicsGameplayVolumesTests.cpp
    )
    target_link_libraries(PhysicsGameplayVolumesTests PRIVATE
        Engine
        GTest::gtest
        GTest::gtest_main
    )
    ge_set_output_tests(PhysicsGameplayVolumesTests)
    ge_stage_runtime_dependencies(PhysicsGameplayVolumesTests)
    add_test(NAME PhysicsGameplayVolumesTests COMMAND $<TARGET_FILE:PhysicsGameplayVolumesTests>)
    set_tests_properties(PhysicsGameplayVolumesTests PROPERTIES WORKING_DIRECTORY ${CMAKE_BINARY_DIR})

    add_executable(DriftVehicleTests
        Tests/DriftVehicleTests.cpp
    )
    target_link_libraries(DriftVehicleTests PRIVATE
        Engine
        GTest::gtest
        GTest::gtest_main
    )
    ge_set_output_tests(DriftVehicleTests)
    ge_stage_runtime_dependencies(DriftVehicleTests)
    add_test(NAME DriftVehicleTests COMMAND $<TARGET_FILE:DriftVehicleTests>)
    set_tests_properties(DriftVehicleTests PROPERTIES WORKING_DIRECTORY ${CMAKE_BINARY_DIR})
endif()
