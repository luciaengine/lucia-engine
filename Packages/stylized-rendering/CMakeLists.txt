# Stylized Rendering package: clean-room contour pixel-art scaling, perceptual downsampling,
# gradient-steered spatial upscaling, cel shading ramp, and retro palette quantization.
if(BUILD_EDITOR OR (BUILD_PLAYER AND NOT GE_MOBILE))
    ge_add_engine_package_module(GePkgModule_StylizedRendering
        PACKAGE stylized-rendering
        MODULE_NAME StylizedRendering
        SOURCE_ROOT "${CMAKE_CURRENT_SOURCE_DIR}/Native"
        KIND runtime
        PREBUILT_SUBDIR Binaries/Runtime)
endif()

if(BUILD_EDITOR)
    ge_add_engine_package_module(GePkgModule_StylizedRenderingEditor
        PACKAGE stylized-rendering
        MODULE_NAME StylizedRendering.Editor
        SOURCE_ROOT "${CMAKE_CURRENT_SOURCE_DIR}/Editor"
        KIND editor
        PREBUILT_SUBDIR Binaries/Editor
        EXTRA_INCLUDE_DIRS "${CMAKE_CURRENT_SOURCE_DIR}/Native")
    target_sources(GePkgModule_StylizedRenderingEditor PRIVATE
        "${CMAKE_CURRENT_SOURCE_DIR}/Native/StylizedRendering.cpp")
endif()

if(BUILD_TESTING)
    find_package(GTest REQUIRED)
    add_executable(StylizedRenderingTests
        Tests/StylizedRenderingTests.cpp
        Native/StylizedRendering.cpp
        Native/StylizedRenderingRuntime.cpp
        Native/StylizedRenderingSceneSchema.cpp)
    set_target_properties(StylizedRenderingTests PROPERTIES
        UNITY_BUILD OFF
        FOLDER "Tests/Packages")
    target_include_directories(StylizedRenderingTests PRIVATE
        "${CMAKE_CURRENT_SOURCE_DIR}/Native"
        "${CMAKE_SOURCE_DIR}/Engine/Tests"
        "${CMAKE_SOURCE_DIR}/Tests")
    target_link_libraries(StylizedRenderingTests PRIVATE Engine GTest::gtest GTest::gtest_main)
    target_compile_features(StylizedRenderingTests PRIVATE cxx_std_20)
    ge_set_output_tests(StylizedRenderingTests)
    ge_stage_runtime_dependencies(StylizedRenderingTests)
    add_dependencies(StylizedRenderingTests StageTestAssets)
    add_test(NAME StylizedRenderingTests COMMAND $<TARGET_FILE:StylizedRenderingTests>)
endif()
