# Asset Bakers package: clean-room UV mesh texture baking, multiview projective baking,
# layered 2D art auto-rigging, and CAD-to-primitive analytic fitting.
set(GE_ASSET_BAKERS_CORE_SOURCES
    "${CMAKE_CURRENT_SOURCE_DIR}/Native/AssetBakersCommon.cpp"
    "${CMAKE_CURRENT_SOURCE_DIR}/Native/MeshTextureBaker.cpp"
    "${CMAKE_CURRENT_SOURCE_DIR}/Native/MultiviewTextureBaker.cpp"
    "${CMAKE_CURRENT_SOURCE_DIR}/Native/LayeredArtAutoRig.cpp"
    "${CMAKE_CURRENT_SOURCE_DIR}/Native/CadPrimitiveFitter.cpp"
    "${CMAKE_CURRENT_SOURCE_DIR}/Native/AssetBakerExporter.cpp"
    "${CMAKE_CURRENT_SOURCE_DIR}/Native/AssetBakersExport.cpp")

if(BUILD_EDITOR OR (BUILD_PLAYER AND NOT GE_MOBILE))
    ge_add_engine_package_module(GePkgModule_AssetBakers
        PACKAGE asset-bakers
        MODULE_NAME AssetBakers
        SOURCE_ROOT "${CMAKE_CURRENT_SOURCE_DIR}/Native"
        KIND runtime
        PREBUILT_SUBDIR Binaries/Runtime)
endif()

if(BUILD_EDITOR)
    ge_add_engine_package_module(GePkgModule_AssetBakersEditor
        PACKAGE asset-bakers
        MODULE_NAME AssetBakers.Editor
        SOURCE_ROOT "${CMAKE_CURRENT_SOURCE_DIR}/Editor"
        KIND editor
        PREBUILT_SUBDIR Binaries/Editor
        EXTRA_INCLUDE_DIRS "${CMAKE_CURRENT_SOURCE_DIR}/Native")
    target_sources(GePkgModule_AssetBakersEditor PRIVATE ${GE_ASSET_BAKERS_CORE_SOURCES})
endif()

if(BUILD_TESTING)
    find_package(GTest REQUIRED)
    add_executable(AssetBakersTests
        Tests/AssetBakersTests.cpp
        ${GE_ASSET_BAKERS_CORE_SOURCES})
    set_target_properties(AssetBakersTests PROPERTIES
        UNITY_BUILD OFF
        FOLDER "Tests/Packages")
    target_include_directories(AssetBakersTests PRIVATE
        "${CMAKE_CURRENT_SOURCE_DIR}/Native"
        "${CMAKE_SOURCE_DIR}/Engine/Tests"
        "${CMAKE_SOURCE_DIR}/Tests")
    target_link_libraries(AssetBakersTests PRIVATE Engine GTest::gtest GTest::gtest_main)
    target_compile_features(AssetBakersTests PRIVATE cxx_std_20)
    ge_set_output_tests(AssetBakersTests)
    ge_stage_runtime_dependencies(AssetBakersTests)
    add_dependencies(AssetBakersTests StageTestAssets)
    add_test(NAME AssetBakersTests COMMAND $<TARGET_FILE:AssetBakersTests>)
endif()
