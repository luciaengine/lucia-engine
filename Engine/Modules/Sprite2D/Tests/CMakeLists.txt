find_package(GTest CONFIG REQUIRED)
include(GoogleTest)
add_executable(Sprite2DFramesTests
    SpriteFramesTests.cpp
    SpriteSheetAndAtlasTests.cpp
    Sprite2DRigAndIKTests.cpp
)
target_compile_features(Sprite2DFramesTests PUBLIC cxx_std_20)
target_link_libraries(Sprite2DFramesTests PRIVATE GTest::gtest GTest::gtest_main Sprite2D Image Mathematics AssetCore FileSystemObjects Logger GenerationalVector)
ge_set_output_tests(Sprite2DFramesTests)
ge_stage_runtime_dependencies(Sprite2DFramesTests)
gtest_add_tests(TARGET Sprite2DFramesTests)

add_executable(SpritePlaybackTests
    SpritePlaybackTests.cpp
)
target_compile_features(SpritePlaybackTests PUBLIC cxx_std_20)
target_link_libraries(SpritePlaybackTests PRIVATE GTest::gtest GTest::gtest_main Sprite2D Image AssetCore FileSystemObjects Logger GenerationalVector)
ge_set_output_tests(SpritePlaybackTests)
ge_stage_runtime_dependencies(SpritePlaybackTests)
gtest_add_tests(TARGET SpritePlaybackTests)

target_include_directories(Sprite2DFramesTests PRIVATE ${CMAKE_SOURCE_DIR}/Engine/Tests)

add_executable(PixelArtAndAsepriteTests
    PixelArtAndAsepriteTests.cpp
)
target_compile_features(PixelArtAndAsepriteTests PUBLIC cxx_std_20)
target_link_libraries(PixelArtAndAsepriteTests PRIVATE Engine GTest::gtest GTest::gtest_main nlohmann_json::nlohmann_json)
ge_set_output_tests(PixelArtAndAsepriteTests)
ge_stage_runtime_dependencies(PixelArtAndAsepriteTests)
add_test(NAME PixelArtAndAsepriteTests COMMAND PixelArtAndAsepriteTests)
