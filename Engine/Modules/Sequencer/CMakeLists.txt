cmake_minimum_required(VERSION 3.20)

project(Sequencer LANGUAGES CXX)

# Sequencer module: cinematic shutter-blur accumulation (Hann-weighted RGBA32F,
# motion-masked TPDF dither, sRGB8 and 10-bit PQ packing) and native film export
# backends (uncompressed OpenEXR scanline sequences, raw float/half sequences,
# FFmpeg rawvideo pipe command/protocol builder, and macOS AVAssetWriter adapter).
add_library(Sequencer OBJECT
    Source/ShutterBlurAccumulator.cpp
    Source/FilmExporter.cpp
)

if(APPLE)
    enable_language(OBJCXX)
    target_sources(Sequencer PRIVATE Source/FilmExporter_mac.mm)
    set_source_files_properties(Source/FilmExporter_mac.mm PROPERTIES
        SKIP_PRECOMPILE_HEADERS ON
        SKIP_UNITY_BUILD_INCLUSION ON
        COMPILE_OPTIONS "-fobjc-arc"
    )
    set_target_properties(Sequencer PROPERTIES
        OBJCXX_STANDARD 20
        OBJCXX_STANDARD_REQUIRED ON
    )
    target_link_libraries(Sequencer
        PUBLIC
            "-framework AVFoundation"
            "-framework CoreMedia"
            "-framework CoreVideo"
            "-framework Foundation"
            "-framework VideoToolbox"
    )
endif()

target_compile_features(Sequencer PUBLIC cxx_std_20)

target_include_directories(Sequencer
    PUBLIC
        ${CMAKE_CURRENT_SOURCE_DIR}/Include
    PRIVATE
        ${CMAKE_CURRENT_SOURCE_DIR}/Source
)

target_link_libraries(Sequencer
    PUBLIC
        Types
        Mathematics
)

if(MSVC)
    target_compile_options(Sequencer PRIVATE /W4)
else()
    target_compile_options(Sequencer PRIVATE -Wall -Wextra -Wpedantic)
endif()

if(BUILD_TESTING AND NOT EMSCRIPTEN AND NOT GE_MOBILE)
    add_subdirectory(Tests)
endif()
