# Gameplay Abilities package: clean-room hierarchical gameplay tags, stacked attribute sets,
# instant/duration/periodic/infinite effects, ability activation system, and compiled visual ability graphs.
if(BUILD_EDITOR OR (BUILD_PLAYER AND NOT GE_MOBILE))
    ge_add_engine_package_module(GePkgModule_GameplayAbilities
        PACKAGE gameplay-abilities
        MODULE_NAME GameplayAbilities
        SOURCE_ROOT "${CMAKE_CURRENT_SOURCE_DIR}/Native"
        KIND runtime
        PREBUILT_SUBDIR Binaries/Runtime)
endif()

if(BUILD_EDITOR)
    ge_add_engine_package_module(GePkgModule_GameplayAbilitiesEditor
        PACKAGE gameplay-abilities
        MODULE_NAME GameplayAbilities.Editor
        SOURCE_ROOT "${CMAKE_CURRENT_SOURCE_DIR}/Editor"
        KIND editor
        PREBUILT_SUBDIR Binaries/Editor
        EXTRA_INCLUDE_DIRS "${CMAKE_CURRENT_SOURCE_DIR}/Native")
    target_sources(GePkgModule_GameplayAbilitiesEditor PRIVATE
        "${CMAKE_CURRENT_SOURCE_DIR}/Native/GameplayAbilities.cpp"
        "${CMAKE_CURRENT_SOURCE_DIR}/Native/AbilityGraph.cpp")
endif()

if(BUILD_TESTING)
    find_package(GTest REQUIRED)
    add_executable(GameplayAbilitiesTests
        Tests/GameplayAbilitiesTests.cpp
        Native/GameplayAbilities.cpp
        Native/AbilityGraph.cpp
        Native/GameplayAbilitiesSceneSchema.cpp
        Native/GameplayAbilitiesSystem.cpp)
    set_target_properties(GameplayAbilitiesTests PROPERTIES
        UNITY_BUILD OFF
        FOLDER "Tests/Packages")
    target_include_directories(GameplayAbilitiesTests PRIVATE
        "${CMAKE_CURRENT_SOURCE_DIR}/Native"
        "${CMAKE_SOURCE_DIR}/Engine/Tests"
        "${CMAKE_SOURCE_DIR}/Tests")
    target_link_libraries(GameplayAbilitiesTests PRIVATE Engine GTest::gtest GTest::gtest_main)
    target_compile_features(GameplayAbilitiesTests PRIVATE cxx_std_20)
    ge_set_output_tests(GameplayAbilitiesTests)
    ge_stage_runtime_dependencies(GameplayAbilitiesTests)
    add_dependencies(GameplayAbilitiesTests StageTestAssets)
    add_test(NAME GameplayAbilitiesTests COMMAND $<TARGET_FILE:GameplayAbilitiesTests>)
endif()
