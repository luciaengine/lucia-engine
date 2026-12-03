if(NOT CMAKE_SYSTEM_NAME STREQUAL "Linux" OR NOT CMAKE_SYSTEM_PROCESSOR MATCHES "^(AMD64|amd64|x86_64)$")
    message(FATAL_ERROR "GE_FSR_SDK_ROOT requires desktop Linux x86_64")
endif()

set(_fsr_sdk "${GE_FSR_SDK_ROOT}/sdk")
find_library(_fsr_backend NAMES ffx_backend_vk_x64 PATHS
    "${_fsr_sdk}/build_linux/src/backends/vk" NO_DEFAULT_PATH REQUIRED NO_CACHE)
find_library(_fsr_component NAMES ffx_fsr3upscaler_x64 PATHS
    "${_fsr_sdk}/bin/ffx_sdk" "${_fsr_sdk}/build_linux/src/components/fsr3upscaler" NO_DEFAULT_PATH REQUIRED NO_CACHE)
add_library(LuciaFsrBackend SHARED IMPORTED GLOBAL)
set_target_properties(LuciaFsrBackend PROPERTIES IMPORTED_LOCATION "${_fsr_backend}")
target_sources(GameEngineRendering PRIVATE Source/Vulkan/FSR/VulkanFsr.cpp)
target_include_directories(GameEngineRendering SYSTEM PRIVATE "${_fsr_sdk}/include")
target_link_libraries(GameEngineRendering PUBLIC "${_fsr_component}" LuciaFsrBackend)
target_compile_definitions(GameEngineRendering PRIVATE GE_HAS_FSR=1)
