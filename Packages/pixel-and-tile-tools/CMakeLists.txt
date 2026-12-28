# Pixel & Tile Tools package: clean-room hex & diamond tile coordinate mapping,
# multi-frame pixel-art drawing tools, sprite auto-meshing with bone skin weights,
# and sparse rule-based tile automapping.
if(BUILD_EDITOR OR (BUILD_PLAYER AND NOT GE_MOBILE))
    ge_add_engine_package_module(GePkgModule_PixelAndTileTools
        PACKAGE pixel-and-tile-tools
        MODULE_NAME PixelAndTileTools
        SOURCE_ROOT "${CMAKE_CURRENT_SOURCE_DIR}/Native"
        KIND runtime
        PREBUILT_SUBDIR Binaries/Runtime)
endif()

if(BUILD_EDITOR)
    ge_add_engine_package_module(GePkgModule_PixelAndTileToolsEditor
        PACKAGE pixel-and-tile-tools
        MODULE_NAME PixelAndTileTools.Editor
        SOURCE_ROOT "${CMAKE_CURRENT_SOURCE_DIR}/Editor"
        KIND editor
        PREBUILT_SUBDIR Binaries/Editor
        EXTRA_INCLUDE_DIRS "${CMAKE_CURRENT_SOURCE_DIR}/Native")
    target_sources(GePkgModule_PixelAndTileToolsEditor PRIVATE
        "${CMAKE_CURRENT_SOURCE_DIR}/Native/HexAndDiamondTiles.cpp"
        "${CMAKE_CURRENT_SOURCE_DIR}/Native/PixelArtTools.cpp"
        "${CMAKE_CURRENT_SOURCE_DIR}/Native/SpriteAutoMesh.cpp"
        "${CMAKE_CURRENT_SOURCE_DIR}/Native/TileAutomapping.cpp"
        "${CMAKE_CURRENT_SOURCE_DIR}/Native/PixelToolsExporter.cpp"
        "${CMAKE_CURRENT_SOURCE_DIR}/Native/PixelAndTileSceneBuilder.cpp")
endif()

if(BUILD_TESTING)
    find_package(GTest REQUIRED)
    add_executable(PixelAndTileToolsTests
        Tests/PixelAndTileToolsTests.cpp
        Native/HexAndDiamondTiles.cpp
        Native/PixelArtTools.cpp
        Native/SpriteAutoMesh.cpp
        Native/TileAutomapping.cpp
        Native/PixelToolsExporter.cpp
        Native/PixelAndTileSceneBuilder.cpp)
    set_target_properties(PixelAndTileToolsTests PROPERTIES
        UNITY_BUILD OFF
        FOLDER "Tests/Packages")
    target_include_directories(PixelAndTileToolsTests PRIVATE
        "${CMAKE_CURRENT_SOURCE_DIR}/Native"
        "${CMAKE_SOURCE_DIR}/Engine/Tests"
        "${CMAKE_SOURCE_DIR}/Tests")
    target_link_libraries(PixelAndTileToolsTests PRIVATE Engine GTest::gtest GTest::gtest_main)
    target_compile_features(PixelAndTileToolsTests PRIVATE cxx_std_20)
    ge_set_output_tests(PixelAndTileToolsTests)
    ge_stage_runtime_dependencies(PixelAndTileToolsTests)
    add_dependencies(PixelAndTileToolsTests StageTestAssets)
    add_test(NAME PixelAndTileToolsTests COMMAND $<TARGET_FILE:PixelAndTileToolsTests>)
endif()
