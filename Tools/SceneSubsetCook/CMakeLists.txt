add_executable(SceneSubsetCook
    SceneSubsetCook.cpp
    FramingPreview.cpp
    SceneRenderPreview.cpp
    PreviewGltfAsset.cpp
    ScenePreviewRasterizer.cpp
    WorldCells.cpp
)
target_compile_features(SceneSubsetCook PRIVATE cxx_std_20)
target_link_libraries(SceneSubsetCook PRIVATE Engine)
target_include_directories(SceneSubsetCook PRIVATE
    ${CMAKE_SOURCE_DIR}/Engine/Modules/Image/Include
    ${CMAKE_SOURCE_DIR}/Engine/Modules/LevelDesign/Include
)
set_target_properties(SceneSubsetCook PROPERTIES FOLDER "Tools")
ge_set_output_tools(SceneSubsetCook)
ge_stage_runtime_dependencies(SceneSubsetCook)
if(APPLE)
    set_property(TARGET SceneSubsetCook APPEND PROPERTY BUILD_RPATH "@loader_path/../Frameworks")
endif()

if(BUILD_TESTING)
    find_package(Python3 COMPONENTS Interpreter QUIET)
    if(Python3_Interpreter_FOUND)
        add_test(NAME SceneSubsetCookCliTests
            COMMAND "${Python3_EXECUTABLE}" "${CMAKE_CURRENT_SOURCE_DIR}/test_cli.py"
                    --tool $<TARGET_FILE:SceneSubsetCook>)
    endif()
endif()
