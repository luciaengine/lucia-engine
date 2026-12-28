cmake_minimum_required(VERSION 3.20)

project(HeightFog LANGUAGES CXX)

add_library(HeightFog OBJECT
    Include/Components/Rendering/PostProcessEffects/HeightFogEffect.h
    Include/Components/Rendering/PostProcessEffects/HeightFogEffectPresets.h
    Include/HeightFog/InteractiveGroundFog.h
    Include/HeightFog/InteractiveGroundFogSystem.h
    Source/HeightFogModule.cpp
    Source/HeightFogEffectPresets.cpp
    Source/InteractiveGroundFog.cpp
    Source/InteractiveGroundFogSystem.cpp
)

target_compile_features(HeightFog PUBLIC cxx_std_20)

target_include_directories(HeightFog
    PUBLIC
        ${CMAKE_CURRENT_SOURCE_DIR}/Include
    PRIVATE
        ${CMAKE_SOURCE_DIR}/Engine/Include
)

target_link_libraries(HeightFog
    PUBLIC
        Types
        Mathematics
        ECS
        ECSComponents
)

if(MSVC)
    target_compile_options(HeightFog PRIVATE /W4 /bigobj)
else()
    target_compile_options(HeightFog PRIVATE -Wall -Wextra -Wno-unused-parameter)
endif()

if(BUILD_TESTING)
    find_package(GTest CONFIG REQUIRED)
    add_executable(InteractiveGroundFogTests
        Tests/InteractiveGroundFogTests.cpp
        Source/InteractiveGroundFog.cpp
        Source/InteractiveGroundFogSystem.cpp
    )
    target_include_directories(InteractiveGroundFogTests PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/Include)
    target_link_libraries(InteractiveGroundFogTests PRIVATE
        ECS
        ECSComponents
        Logger
        JobSystem
        Memory
        Types
        Mathematics
        GTest::gtest_main
    )
    target_compile_features(InteractiveGroundFogTests PRIVATE cxx_std_20)
    if(MSVC)
        target_compile_options(InteractiveGroundFogTests PRIVATE /W4)
    else()
        target_compile_options(InteractiveGroundFogTests PRIVATE -Wall -Wextra -Wpedantic)
    endif()
    ge_set_output_tests(InteractiveGroundFogTests)
    add_test(NAME InteractiveGroundFogTests COMMAND InteractiveGroundFogTests)
    set_tests_properties(InteractiveGroundFogTests PROPERTIES LABELS "Headless;CPU" TIMEOUT 60)
endif()
