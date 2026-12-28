# Specialty Showcase package: 100% clean-room C++20 implementations of 38 specialty
# optical/spectral, media/sprite, physics/camera/geometry, and gameplay/tools evaluators.
if(BUILD_EDITOR OR (BUILD_PLAYER AND NOT GE_MOBILE))
    ge_add_engine_package_module(GePkgModule_SpecialtyShowcase
        PACKAGE specialty-showcase
        MODULE_NAME SpecialtyShowcase
        SOURCE_ROOT "${CMAKE_CURRENT_SOURCE_DIR}/Native"
        KIND runtime
        PREBUILT_SUBDIR Binaries/Runtime)
endif()

if(BUILD_EDITOR)
    ge_add_engine_package_module(GePkgModule_SpecialtyShowcaseEditor
        PACKAGE specialty-showcase
        MODULE_NAME SpecialtyShowcase.Editor
        SOURCE_ROOT "${CMAKE_CURRENT_SOURCE_DIR}/Editor"
        KIND editor
        PREBUILT_SUBDIR Binaries/Editor
        EXTRA_INCLUDE_DIRS "${CMAKE_CURRENT_SOURCE_DIR}/Native")
    target_sources(GePkgModule_SpecialtyShowcaseEditor PRIVATE
        "${CMAKE_CURRENT_SOURCE_DIR}/Native/OpticalAndSpectral.cpp"
        "${CMAKE_CURRENT_SOURCE_DIR}/Native/MediaAndSprites.cpp"
        "${CMAKE_CURRENT_SOURCE_DIR}/Native/PhysicsCameraAndGeometry.cpp"
        "${CMAKE_CURRENT_SOURCE_DIR}/Native/GameplaySystemsAndTools.cpp"
        "${CMAKE_CURRENT_SOURCE_DIR}/Native/SpecialtyShowcaseCatalog.cpp"
        "${CMAKE_CURRENT_SOURCE_DIR}/Native/SpecialtyShowcaseSceneBuilder.cpp"
        "${CMAKE_CURRENT_SOURCE_DIR}/Native/ShowcaseSceneSpawner.cpp")
endif()

if(BUILD_TESTING)
    find_package(GTest REQUIRED)
    add_executable(SpecialtyShowcaseTests
        Tests/SpecialtyShowcaseTests.cpp
        Native/OpticalAndSpectral.cpp
        Native/MediaAndSprites.cpp
        Native/PhysicsCameraAndGeometry.cpp
        Native/GameplaySystemsAndTools.cpp
        Native/SpecialtyShowcaseCatalog.cpp
        Native/SpecialtyShowcaseSceneBuilder.cpp
        Native/ShowcaseSceneSpawner.cpp)
    set_target_properties(SpecialtyShowcaseTests PROPERTIES
        UNITY_BUILD OFF
        FOLDER "Tests/Packages")
    target_include_directories(SpecialtyShowcaseTests PRIVATE
        "${CMAKE_CURRENT_SOURCE_DIR}/Native"
        "${CMAKE_SOURCE_DIR}/Engine/Tests"
        "${CMAKE_SOURCE_DIR}/Tests")
    target_link_libraries(SpecialtyShowcaseTests PRIVATE Engine GTest::gtest GTest::gtest_main)
    target_compile_features(SpecialtyShowcaseTests PRIVATE cxx_std_20)
    ge_set_output_tests(SpecialtyShowcaseTests)
    ge_stage_runtime_dependencies(SpecialtyShowcaseTests)
    add_dependencies(SpecialtyShowcaseTests StageTestAssets)
    add_test(NAME SpecialtyShowcaseTests COMMAND $<TARGET_FILE:SpecialtyShowcaseTests>)
endif()
