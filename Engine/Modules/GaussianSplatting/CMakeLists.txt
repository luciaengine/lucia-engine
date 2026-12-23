cmake_minimum_required(VERSION 3.20)

project(GaussianSplatting LANGUAGES CXX)

add_library(GaussianSplatting OBJECT
    Source/SplatCloud.cpp
    Source/SplatLodAndSort.cpp
    Source/SplatRegionEditor.cpp
)

target_compile_features(GaussianSplatting PUBLIC cxx_std_20)

target_include_directories(GaussianSplatting
    PUBLIC
        ${CMAKE_CURRENT_SOURCE_DIR}/Include
)

target_link_libraries(GaussianSplatting
    PUBLIC
        Types
        Mathematics
)
