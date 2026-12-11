find_package(GTest QUIET)
if(NOT GTest_FOUND)
    message(STATUS "GTest not found, skipping Noise tests")
    return()
endif()

add_executable(NoiseTests
    FractalNoise2DTests.cpp
    FractalNoise3DTests.cpp
    GradientCurl3DTests.cpp
    InterleavedGradientNoiseTests.cpp
    NoiseGoldenTests.cpp
    SimplexNoise2DTests.cpp
)

target_link_libraries(NoiseTests
    PRIVATE
        Noise
        GTest::gtest
        GTest::gtest_main
)

# The byte-exact goldens were captured with separate multiply/add rounding.
# Keep that instrument stable without changing production noise consumers.
if(CMAKE_CXX_COMPILER_ID MATCHES "^(AppleClang|Clang|GNU)$")
    target_compile_options(NoiseTests PRIVATE -ffp-contract=off)
endif()

set_target_properties(NoiseTests PROPERTIES
    CXX_STANDARD 20
    CXX_STANDARD_REQUIRED ON
    FOLDER "Noise/Tests"
)

ge_set_output_tests(NoiseTests)
ge_stage_runtime_dependencies(NoiseTests)

add_test(NAME NoiseTests COMMAND NoiseTests)
set_tests_properties(NoiseTests PROPERTIES
    TIMEOUT 30
    LABELS "Noise;Unit"
)
