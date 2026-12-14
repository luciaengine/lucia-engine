# The web library's page reflection (Apps/WebLibrary/Source/PageReflection.cpp) on the desktop.
# The file reads only the ECS field tables, so it compiles here without Emscripten; the suite
# links Engine because its generated reflection unit is what fills those tables.

if(BUILD_TESTING AND (GTest_FOUND OR TARGET GTest::gtest))
    find_package(nlohmann_json CONFIG REQUIRED)
    add_executable(WebPageReflectionTests
        PageReflectionTests.cpp
        ${CMAKE_SOURCE_DIR}/Apps/WebLibrary/Source/PageReflection.cpp)
    target_include_directories(WebPageReflectionTests PRIVATE ${CMAKE_SOURCE_DIR}/Apps/WebLibrary/Source)
    target_compile_features(WebPageReflectionTests PRIVATE cxx_std_20)
    target_link_libraries(WebPageReflectionTests PRIVATE
        Engine nlohmann_json::nlohmann_json GTest::gtest GTest::gtest_main)
    ge_set_output_tests(WebPageReflectionTests)
    ge_stage_runtime_dependencies(WebPageReflectionTests)
    add_test(NAME WebPageReflectionTests COMMAND $<TARGET_FILE:WebPageReflectionTests>)

    # The web library's page textures on the desktop: a render target's texture exists before a frame writes it,
    # and a resize the device refuses leaves no handle that names the freed texture. PageTextures.cpp reads the
    # engine's renderer, so it compiles here over the shared headless device.
    add_executable(WebPageTexturesTests
        PageTexturesTests.cpp
        ${CMAKE_SOURCE_DIR}/Apps/WebLibrary/Source/PageTextures.cpp
        ${CMAKE_SOURCE_DIR}/Apps/WebLibrary/Source/PageRenderResources.cpp
        ${CMAKE_SOURCE_DIR}/Apps/WebLibrary/Source/AbiErrors.cpp)
    target_include_directories(WebPageTexturesTests PRIVATE
        ${CMAKE_SOURCE_DIR}/Apps/WebLibrary/Source
        ${CMAKE_SOURCE_DIR}/Engine/Modules/Rendering/TestSupport)
    target_compile_features(WebPageTexturesTests PRIVATE cxx_std_20)
    target_link_libraries(WebPageTexturesTests PRIVATE
        Engine SharedHeadlessDeviceTestSupport GTest::gtest GTest::gtest_main)
    ge_set_output_tests(WebPageTexturesTests)
    ge_stage_runtime_dependencies(WebPageTexturesTests)
    add_test(NAME WebPageTexturesTests COMMAND $<TARGET_FILE:WebPageTexturesTests>)
endif()
