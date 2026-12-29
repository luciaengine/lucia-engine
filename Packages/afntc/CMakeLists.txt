# AF-NTC package: Anisotropic Footprint-Conditioned Neural Texture Compression codec,
# deterministic box mip builder, CPU reference evaluator, GPU weight packer,
# surface shader, and runtime ECS plugin integration.
set(AFNTC_CORE_SOURCES
    "${CMAKE_CURRENT_SOURCE_DIR}/Native/AfntcCodec.cpp"
    "${CMAKE_CURRENT_SOURCE_DIR}/Native/AfntcGpuPack.cpp"
    "${CMAKE_CURRENT_SOURCE_DIR}/Native/AfntcSceneSchema.cpp"
    "${CMAKE_CURRENT_SOURCE_DIR}/Native/AfntcRuntimeSystem.cpp")

if(BUILD_EDITOR OR (BUILD_PLAYER AND NOT GE_MOBILE))
    ge_add_engine_package_module(GePkgModule_Afntc
        PACKAGE afntc
        MODULE_NAME Afntc
        SOURCE_ROOT "${CMAKE_CURRENT_SOURCE_DIR}/Native"
        KIND runtime
        PREBUILT_SUBDIR Binaries/Runtime)
endif()

if(BUILD_TESTING)
    find_package(GTest REQUIRED)
    add_executable(AfntcTests
        Tests/AfntcTests.cpp
        ${AFNTC_CORE_SOURCES})
    set_target_properties(AfntcTests PROPERTIES
        UNITY_BUILD OFF
        FOLDER "Tests/Packages")
    target_include_directories(AfntcTests PRIVATE
        "${CMAKE_CURRENT_SOURCE_DIR}/Native"
        "${CMAKE_SOURCE_DIR}/Engine/Tests"
        "${CMAKE_SOURCE_DIR}/Tests")
    target_compile_definitions(AfntcTests PRIVATE
        AFNTC_PACKAGE_ROOT_DIR="${CMAKE_CURRENT_SOURCE_DIR}")
    target_link_libraries(AfntcTests PRIVATE Engine GTest::gtest GTest::gtest_main)
    target_compile_features(AfntcTests PRIVATE cxx_std_20)
    ge_set_output_tests(AfntcTests)
    ge_stage_runtime_dependencies(AfntcTests)
    add_dependencies(AfntcTests StageTestAssets)
    add_test(NAME AfntcTests COMMAND $<TARGET_FILE:AfntcTests>)
endif()

if(BUILD_EDITOR OR (BUILD_PLAYER AND NOT GE_MOBILE) OR BUILD_TESTING)
    find_package(nlohmann_json CONFIG REQUIRED)
    find_package(ZLIB REQUIRED)
    foreach(target IN ITEMS GePkgModule_Afntc AfntcTests)
        if(TARGET ${target})
            target_link_libraries(${target} PRIVATE nlohmann_json::nlohmann_json ZLIB::ZLIB)
        endif()
    endforeach()
endif()
