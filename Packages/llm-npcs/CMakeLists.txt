# LLM NPCs package: clean-room memory stream, reflection synthesis, hierarchical planning,
# reactive re-planning, budgeted conversation agent, and deterministic offline LLM backend.
if(BUILD_EDITOR OR (BUILD_PLAYER AND NOT GE_MOBILE))
    ge_add_engine_package_module(GePkgModule_LlmNpcs
        PACKAGE llm-npcs
        MODULE_NAME LlmNpcs
        SOURCE_ROOT "${CMAKE_CURRENT_SOURCE_DIR}/Native"
        KIND runtime
        PREBUILT_SUBDIR Binaries/Runtime
        EXTRA_INCLUDE_DIRS "${CMAKE_SOURCE_DIR}/Engine/Modules/Platform/Include")
endif()

if(BUILD_EDITOR)
    ge_add_engine_package_module(GePkgModule_LlmNpcsEditor
        PACKAGE llm-npcs
        MODULE_NAME LlmNpcs.Editor
        SOURCE_ROOT "${CMAKE_CURRENT_SOURCE_DIR}/Editor"
        KIND editor
        PREBUILT_SUBDIR Binaries/Editor
        EXTRA_INCLUDE_DIRS "${CMAKE_CURRENT_SOURCE_DIR}/Native")
    target_sources(GePkgModule_LlmNpcsEditor PRIVATE
        "${CMAKE_CURRENT_SOURCE_DIR}/Native/LlmNpc.cpp")
endif()

if(BUILD_TESTING)
    find_package(GTest REQUIRED)
    add_executable(LlmNpcsTests
        Tests/LlmNpcsTests.cpp
        Native/LlmNpc.cpp
        Native/LlmNpcSceneSchema.cpp
        Native/LlmNpcSystem.cpp)
    set_target_properties(LlmNpcsTests PROPERTIES
        UNITY_BUILD OFF
        FOLDER "Tests/Packages")
    target_include_directories(LlmNpcsTests PRIVATE
        "${CMAKE_CURRENT_SOURCE_DIR}/Native"
        "${CMAKE_SOURCE_DIR}/Engine/Modules/Platform/Include"
        "${CMAKE_SOURCE_DIR}/Engine/Tests"
        "${CMAKE_SOURCE_DIR}/Tests")
    target_link_libraries(LlmNpcsTests PRIVATE Engine GTest::gtest GTest::gtest_main)
    target_compile_features(LlmNpcsTests PRIVATE cxx_std_20)
    ge_set_output_tests(LlmNpcsTests)
    ge_stage_runtime_dependencies(LlmNpcsTests)
    add_dependencies(LlmNpcsTests StageTestAssets)
    add_test(NAME LlmNpcsTests COMMAND $<TARGET_FILE:LlmNpcsTests>)
endif()
