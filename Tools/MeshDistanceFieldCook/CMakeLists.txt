add_executable(MeshDistanceFieldCook MeshDistanceFieldCook.cpp)
target_compile_features(MeshDistanceFieldCook PRIVATE cxx_std_20)
find_package(Ktx CONFIG REQUIRED)
find_package(meshoptimizer CONFIG REQUIRED)
target_link_libraries(MeshDistanceFieldCook PRIVATE Engine KTX::ktx meshoptimizer::meshoptimizer)
find_path(GE_MESH_FIELD_VULKAN_HEADERS "vulkan/vulkan_core.h" REQUIRED)
target_include_directories(MeshDistanceFieldCook PRIVATE
    ${GE_MESH_FIELD_VULKAN_HEADERS}
    $<TARGET_PROPERTY:SceneBvh,INTERFACE_INCLUDE_DIRECTORIES>)
set_target_properties(MeshDistanceFieldCook PROPERTIES FOLDER "Tools")
ge_set_output_tools(MeshDistanceFieldCook)
ge_stage_runtime_dependencies(MeshDistanceFieldCook)

if(BUILD_TESTING)
    find_package(Python3 COMPONENTS Interpreter REQUIRED)
    add_test(NAME MeshDistanceFieldCookCliTests
        COMMAND "${Python3_EXECUTABLE}" "${CMAKE_CURRENT_SOURCE_DIR}/test_cli.py"
                --tool $<TARGET_FILE:MeshDistanceFieldCook>)
endif()
