cmake_minimum_required(VERSION 3.20)

project(PageStreaming LANGUAGES CXX)

# Page streaming: the .gepage store of a terrain field (a pyramid of fixed-size pages), its
# codecs, cooker, reader and asynchronous page loader, the generated provider of noise and flat bases,
# and the shipped terrain container. Device-free: the GPU half (physical caches, page tables, the
# resolve) lives with the terrain renderer in TerrainECS and CBTTerrain. Also reads the
# .geforest directory of packed vegetation placements.
add_library(PageStreaming OBJECT
    Source/PageAddress.cpp
    Source/PageArrivalTimes.cpp
    Source/PageStore/PageStoreFormat.cpp
    Source/PageStore/PageStoreSerialization.cpp
    Source/Height/HeightPageCodec.cpp
    Source/PageCodec.cpp
    Source/BytePageCodec.cpp
    Source/Bc5PageCodec.cpp
    Source/PageStore/PageStoreAccess.cpp
    Source/PageStore/PageStoreWriter.cpp
    Source/PageStore/PageStoreReader.cpp
    Source/Placement/PackedPlacementStore.cpp
    Source/PageLoader.cpp
    Source/PageCache.cpp
    Source/CpuPage/CpuPageEntries.cpp
    Source/PageResidency.cpp
    Source/GeneratedHeightPageProvider.cpp
    Source/Height/HeightPageLayer.cpp
    Source/Height/HeightLayerStore.cpp
    Source/Height/HeightStoreKey.cpp
    Source/Height/HeightStoreCache.cpp
    Source/Height/HeightmapMipChain.cpp
    Source/Height/HeightSourceRows.cpp
    Source/SourceRangeReader.cpp
    Source/PageFieldFilter.cpp
    Source/PagePyramidBuilder.cpp
    Source/PageStore/PageStorePatcher.cpp
    Source/Height/HeightStepPlanner.cpp
    Source/Height/HeightCookBands.cpp
    Source/Height/HeightPageCooker.cpp
    Source/PlanetPageCooker.cpp
    Source/PageFaceSeams.cpp
    Source/TerrainPageContainer.cpp
    Source/NonInheritedFile.cpp
    Source/VirtualMaterial/VirtualMaterialCooker.cpp
    Source/VirtualMaterial/VirtualMaterialResidency.cpp
)

target_compile_features(PageStreaming PUBLIC cxx_std_20)
set_target_properties(PageStreaming PROPERTIES FOLDER "Engine/Modules")

target_include_directories(PageStreaming
    PUBLIC
        ${CMAKE_CURRENT_SOURCE_DIR}/Include
    PRIVATE
        ${CMAKE_CURRENT_SOURCE_DIR}/Source
)

target_link_libraries(PageStreaming
    PUBLIC
        Types
        AssetCore
        # Mathematics::Vector3 in the public headers (PageStoreFormat.h, HeightPageCooker.h).
        Mathematics
        # Terrain::TerrainNoiseStack in GeneratedHeightPageProvider.h.
        Terrain
    PRIVATE
        JobSystem
        # The page fetcher's pool of fetch states (Memory/ObjectPool.h).
        Memory
        FileSystem
        FileWatcher
        Logger
        # The 16-bit PNG heightmap decode.
        Image
        # The exact-endpoint BC4 encode and decode of Bc5 pages.
        BlockCompression
)

if(BUILD_TESTING AND NOT TARGET GTest::gtest)
    find_package(GTest CONFIG QUIET)
endif()

if(BUILD_TESTING AND NOT EMSCRIPTEN AND NOT GE_MOBILE AND (GTest_FOUND OR TARGET GTest::gtest))
    add_executable(VirtualMaterialTextureTests
        Tests/VirtualMaterialTextureTests.cpp
        Source/VirtualMaterial/VirtualMaterialCooker.cpp
        Source/VirtualMaterial/VirtualMaterialResidency.cpp
        Source/PageAddress.cpp
    )
    target_include_directories(VirtualMaterialTextureTests PRIVATE
        ${CMAKE_CURRENT_SOURCE_DIR}/Include
    )
    target_link_libraries(VirtualMaterialTextureTests PRIVATE
        BlockCompression
        JobSystem
        Types
        Mathematics
        Memory
        Logger
        GTest::gtest
        GTest::gtest_main
    )
    ge_set_output_tests(VirtualMaterialTextureTests)
    ge_stage_runtime_dependencies(VirtualMaterialTextureTests)
    add_test(NAME VirtualMaterialTextureTests COMMAND VirtualMaterialTextureTests)
endif()
