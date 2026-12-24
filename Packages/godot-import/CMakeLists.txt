# Tests for the optional godot-import package. The importer itself stays
# outside Engine and Player and builds as an editor package module.
if(BUILD_TESTING)
    find_package(GTest REQUIRED)
    add_executable(GodotImportTests
        Tests/GodotImportTests.cpp
        Editor/GodotValueParser.cpp
        Editor/GodotProjectParser.cpp
        Editor/GodotSceneParser.cpp
        Editor/GodotCoordinateConvert.cpp
        Editor/GodotMaterialConverter.cpp
        Editor/GodotSceneConverter.cpp)
    target_include_directories(GodotImportTests PRIVATE
        Editor
        "${CMAKE_SOURCE_DIR}/Engine/Tests"
        "${CMAKE_SOURCE_DIR}/Tests")
    target_link_libraries(GodotImportTests PRIVATE
        Engine
        nlohmann_json::nlohmann_json
        GTest::gtest_main)
    target_compile_features(GodotImportTests PRIVATE cxx_std_20)
    ge_set_output_tests(GodotImportTests)
    ge_stage_runtime_dependencies(GodotImportTests)
    add_dependencies(GodotImportTests StageTestAssets)
    add_test(NAME GodotImportTests COMMAND $<TARGET_FILE:GodotImportTests>)
endif()
