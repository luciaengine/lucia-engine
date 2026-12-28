# Inventory System package: clean-room constraint-based 2D grid inventory,
# prototype inheritance with overrides, weight enforcement, stack merge/split,
# typed equipment slots, atomic cross-container transfers, and snapshot serialization.
if(BUILD_EDITOR OR (BUILD_PLAYER AND NOT GE_MOBILE))
    ge_add_engine_package_module(GePkgModule_InventorySystem
        PACKAGE inventory-system
        MODULE_NAME InventorySystem
        SOURCE_ROOT "${CMAKE_CURRENT_SOURCE_DIR}/Native"
        KIND runtime
        PREBUILT_SUBDIR Binaries/Runtime)
endif()

if(BUILD_EDITOR)
    ge_add_engine_package_module(GePkgModule_InventorySystemEditor
        PACKAGE inventory-system
        MODULE_NAME InventorySystem.Editor
        SOURCE_ROOT "${CMAKE_CURRENT_SOURCE_DIR}/Editor"
        KIND editor
        PREBUILT_SUBDIR Binaries/Editor
        EXTRA_INCLUDE_DIRS "${CMAKE_CURRENT_SOURCE_DIR}/Native")
    target_sources(GePkgModule_InventorySystemEditor PRIVATE
        "${CMAKE_CURRENT_SOURCE_DIR}/Native/InventorySystem.cpp")
endif()

if(BUILD_TESTING)
    find_package(GTest REQUIRED)
    add_executable(InventorySystemTests
        Tests/InventorySystemTests.cpp
        Native/InventorySystem.cpp
        Native/InventorySystemSceneSchema.cpp
        Native/InventoryRuntimeSystem.cpp)
    set_target_properties(InventorySystemTests PROPERTIES
        UNITY_BUILD OFF
        FOLDER "Tests/Packages")
    target_include_directories(InventorySystemTests PRIVATE
        "${CMAKE_CURRENT_SOURCE_DIR}/Native"
        "${CMAKE_SOURCE_DIR}/Engine/Tests"
        "${CMAKE_SOURCE_DIR}/Tests")
    target_link_libraries(InventorySystemTests PRIVATE Engine GTest::gtest GTest::gtest_main)
    target_compile_features(InventorySystemTests PRIVATE cxx_std_20)
    ge_set_output_tests(InventorySystemTests)
    ge_stage_runtime_dependencies(InventorySystemTests)
    add_dependencies(InventorySystemTests StageTestAssets)
    add_test(NAME InventorySystemTests COMMAND $<TARGET_FILE:InventorySystemTests>)
endif()
