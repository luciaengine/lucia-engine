# Shallow Water native APIC splash crown, wet-film, and rivulet coupling (clean-room C++20).
if(NOT EMSCRIPTEN AND (BUILD_EDITOR OR (BUILD_PLAYER AND NOT GE_MOBILE)))
    add_library(ShallowWaterCore STATIC
        Native/ApicSplashSystem.cpp
        Native/ApicSplashSystem.h
        Native/ApicSplashCouplingSystem.cpp
        Native/ApicSplashCouplingSystem.h)
    set_target_properties(ShallowWaterCore PROPERTIES
        POSITION_INDEPENDENT_CODE ON
        UNITY_BUILD OFF
        FOLDER "Packages/shallow-water")
    target_compile_features(ShallowWaterCore PUBLIC cxx_std_20)
    target_include_directories(ShallowWaterCore PUBLIC
        "${CMAKE_CURRENT_SOURCE_DIR}/Native")
    target_link_libraries(ShallowWaterCore PUBLIC Engine)
    if(MSVC)
        target_compile_options(ShallowWaterCore PRIVATE /W4)
    else()
        target_compile_options(ShallowWaterCore PRIVATE -Wall -Wextra -Wpedantic)
    endif()

    if(BUILD_TESTING AND (GTest_FOUND OR TARGET GTest::gtest))
        add_executable(ShallowWaterTests
            Tests/ApicSplashSystemTests.cpp)
        set_target_properties(ShallowWaterTests PROPERTIES
            UNITY_BUILD OFF
            FOLDER "Tests/Packages")
        target_compile_features(ShallowWaterTests PRIVATE cxx_std_20)
        target_include_directories(ShallowWaterTests PRIVATE
            "${CMAKE_CURRENT_SOURCE_DIR}/Native"
            "${CMAKE_SOURCE_DIR}/Engine/Tests"
            "${CMAKE_SOURCE_DIR}/Tests")
        target_link_libraries(ShallowWaterTests PRIVATE
            Engine
            ShallowWaterCore
            GTest::gtest
            GTest::gtest_main)
        if(MSVC)
            target_compile_options(ShallowWaterTests PRIVATE /W4)
        else()
            target_compile_options(ShallowWaterTests PRIVATE -Wall -Wextra -Wpedantic)
        endif()
        ge_set_output_tests(ShallowWaterTests)
        ge_stage_runtime_dependencies(ShallowWaterTests)
        add_dependencies(ShallowWaterTests StageTestAssets)
        add_test(NAME ShallowWaterTests COMMAND $<TARGET_FILE:ShallowWaterTests>)
    endif()
endif()
