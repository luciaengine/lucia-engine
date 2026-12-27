# Standalone Intertidal Water package (MIT-licensed jeantimex/Intertidal WGSL shaders on wgpu-native).
if(EMSCRIPTEN OR GE_MOBILE)
    return()
endif()

find_path(GE_INTERTIDAL_WGPU_INCLUDE_DIR NAMES webgpu/webgpu.h)
find_library(GE_INTERTIDAL_WGPU_LIBRARY NAMES wgpu_native)

set(_intertidal_core_sources
    Native/IntertidalSettings.cpp
    Native/IntertidalSettings.h
    Native/IntertidalWaves.cpp
    Native/IntertidalWaves.h
    Native/IntertidalCamera.cpp
    Native/IntertidalCamera.h
    Native/IntertidalPace.cpp
    Native/IntertidalPace.h
    Native/IntertidalGpu.cpp
    Native/IntertidalGpu.h
    Native/IntertidalRockVolume.cpp
    Native/IntertidalRockVolume.h
    Native/IntertidalSim.cpp
    Native/IntertidalSim.h
    Native/IntertidalRenderer.cpp
    Native/IntertidalRenderer.h
    Native/IntertidalSession.cpp
    Native/IntertidalSession.h
    Native/IntertidalSystem.cpp
    Native/IntertidalSystem.h)

add_library(IntertidalCore STATIC ${_intertidal_core_sources})
set_target_properties(IntertidalCore PROPERTIES
    POSITION_INDEPENDENT_CODE ON
    UNITY_BUILD OFF
    CXX_STANDARD 20
    CXX_STANDARD_REQUIRED ON
    CXX_EXTENSIONS OFF
    FOLDER "Packages/intertidal")
target_compile_features(IntertidalCore PUBLIC cxx_std_20)
target_include_directories(IntertidalCore PUBLIC "${CMAKE_CURRENT_SOURCE_DIR}/Native")
target_link_libraries(IntertidalCore PUBLIC Engine)
target_compile_definitions(IntertidalCore PUBLIC
    GE_INTERTIDAL_SHADERS_DIR="${CMAKE_CURRENT_SOURCE_DIR}/Assets/Shaders")
if(GE_INTERTIDAL_WGPU_INCLUDE_DIR AND GE_INTERTIDAL_WGPU_LIBRARY)
    target_compile_definitions(IntertidalCore PUBLIC GE_INTERTIDAL_HAS_WGPU=1)
    target_include_directories(IntertidalCore PUBLIC "${GE_INTERTIDAL_WGPU_INCLUDE_DIR}")
    target_link_libraries(IntertidalCore PUBLIC "${GE_INTERTIDAL_WGPU_LIBRARY}")
    if(WIN32)
        target_link_libraries(IntertidalCore PUBLIC ntdll userenv ws2_32)
    endif()
else()
    message(STATUS "Packages/intertidal: wgpu-native not found; building CPU-only stub.")
endif()
if(MSVC)
    target_compile_options(IntertidalCore PRIVATE /W4)
else()
    target_compile_options(IntertidalCore PRIVATE -Wall -Wextra)
endif()

if(BUILD_EDITOR OR (BUILD_PLAYER AND NOT GE_MOBILE))
    ge_add_engine_package_module(GePkgModule_Intertidal
        PACKAGE intertidal
        MODULE_NAME Intertidal
        SOURCE_ROOT "${CMAKE_CURRENT_SOURCE_DIR}/Native"
        KIND runtime
        PREBUILT_SUBDIR Binaries/Runtime)
    target_compile_definitions(GePkgModule_Intertidal PRIVATE
        GE_INTERTIDAL_SHADERS_DIR="${CMAKE_CURRENT_SOURCE_DIR}/Assets/Shaders")
    if(GE_INTERTIDAL_WGPU_INCLUDE_DIR AND GE_INTERTIDAL_WGPU_LIBRARY)
        target_compile_definitions(GePkgModule_Intertidal PRIVATE GE_INTERTIDAL_HAS_WGPU=1)
        target_include_directories(GePkgModule_Intertidal PRIVATE "${GE_INTERTIDAL_WGPU_INCLUDE_DIR}")
        target_link_libraries(GePkgModule_Intertidal PRIVATE "${GE_INTERTIDAL_WGPU_LIBRARY}")
        if(WIN32)
            target_link_libraries(GePkgModule_Intertidal PRIVATE ntdll userenv ws2_32)
        endif()
    endif()
    if(MSVC)
        target_compile_options(GePkgModule_Intertidal PRIVATE /W4)
    else()
        target_compile_options(GePkgModule_Intertidal PRIVATE -Wall -Wextra)
    endif()
endif()

if(BUILD_EDITOR)
    ge_add_engine_package_module(GePkgModule_IntertidalEditor
        PACKAGE intertidal
        MODULE_NAME Intertidal.Editor
        SOURCE_ROOT "${CMAKE_CURRENT_SOURCE_DIR}/Editor"
        KIND editor
        PREBUILT_SUBDIR Binaries/Editor
        EXTRA_INCLUDE_DIRS "${CMAKE_CURRENT_SOURCE_DIR}/Native")
    target_link_libraries(GePkgModule_IntertidalEditor PRIVATE IntertidalCore)
    if(MSVC)
        target_compile_options(GePkgModule_IntertidalEditor PRIVATE /W4)
    else()
        target_compile_options(GePkgModule_IntertidalEditor PRIVATE -Wall -Wextra)
    endif()
endif()

if(BUILD_TESTING)
    find_package(GTest REQUIRED)
    add_executable(IntertidalTests
        Tests/IntertidalTests.cpp
        Native/IntertidalSceneSchema.cpp)
    set_target_properties(IntertidalTests PROPERTIES
        UNITY_BUILD OFF
        CXX_STANDARD 20
        CXX_STANDARD_REQUIRED ON
        CXX_EXTENSIONS OFF
        FOLDER "Tests/Packages")
    target_compile_features(IntertidalTests PRIVATE cxx_std_20)
    target_include_directories(IntertidalTests PRIVATE
        "${CMAKE_CURRENT_SOURCE_DIR}/Native"
        "${CMAKE_SOURCE_DIR}/Engine/Tests"
        "${CMAKE_SOURCE_DIR}/Tests")
    target_link_libraries(IntertidalTests PRIVATE
        Engine
        IntertidalCore
        GTest::gtest
        GTest::gtest_main)
    if(MSVC)
        target_compile_options(IntertidalTests PRIVATE /W4)
    else()
        target_compile_options(IntertidalTests PRIVATE -Wall -Wextra)
    endif()
    ge_set_output_tests(IntertidalTests)
    ge_stage_runtime_dependencies(IntertidalTests)
    add_dependencies(IntertidalTests StageTestAssets)
    add_test(NAME IntertidalTests COMMAND $<TARGET_FILE:IntertidalTests>)
endif()
