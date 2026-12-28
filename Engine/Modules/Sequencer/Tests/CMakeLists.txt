find_package(GTest REQUIRED)

add_executable(SequencerTests
    SequencerFilmExportTests.cpp
)

target_compile_features(SequencerTests PUBLIC cxx_std_20)

target_link_libraries(SequencerTests
    PRIVATE
        Sequencer
        Types
        Mathematics
        GTest::gtest
        GTest::gtest_main
)

set_target_properties(SequencerTests PROPERTIES
    CXX_STANDARD 20
    CXX_STANDARD_REQUIRED ON
    FOLDER "Engine/Tests/Sequencer"
)

ge_set_output_tests(SequencerTests)
ge_stage_runtime_dependencies(SequencerTests)
add_test(NAME SequencerTests COMMAND SequencerTests)
