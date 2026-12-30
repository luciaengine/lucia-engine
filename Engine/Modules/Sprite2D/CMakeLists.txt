cmake_minimum_required(VERSION 3.20)
project(Sprite2D LANGUAGES CXX)

add_library(Sprite2D OBJECT
    Include/Sprite2D/IK2D.h
    Include/Sprite2D/Skeleton2D.h
    Include/Sprite2D/SpriteAtlasPacker.h
    Include/Sprite2D/SpriteFrames.h
    Include/Sprite2D/SpriteMesh2D.h
    Include/Sprite2D/SpritePlayback.h
    Include/Sprite2D/SpriteSheetSlicer.h
    Include/Sprite2D/PixelArt/AsepriteImporter.h
    Include/Sprite2D/PixelArt/PaletteAsset.h
    Include/Sprite2D/PixelArt/PixelArtLint.h
    Include/Sprite2D/PixelArt/PixelSnap.h
    Source/IK2D.cpp
    Source/Skeleton2D.cpp
    Source/SpriteAtlasPacker.cpp
    Source/SpriteFrames.cpp
    Source/SpriteMesh2D.cpp
    Source/SpritePlayback.cpp
    Source/SpriteSheetSlicer.cpp
    Source/PixelArt/AsepriteImporter.cpp
    Source/PixelArt/PaletteAsset.cpp
    Source/PixelArt/PixelArtLint.cpp
    Source/PixelArt/PixelSnap.cpp
)
set_target_properties(Sprite2D PROPERTIES CXX_STANDARD 20 CXX_STANDARD_REQUIRED ON FOLDER "2D")
target_include_directories(Sprite2D PUBLIC ${CMAKE_CURRENT_SOURCE_DIR}/Include)
find_package(nlohmann_json CONFIG REQUIRED)
find_package(ZLIB REQUIRED)
target_link_libraries(Sprite2D PUBLIC Types AssetCore Image Mathematics nlohmann_json::nlohmann_json PRIVATE Logger Serialization ZLIB::ZLIB)
if(BUILD_TESTING)
    add_subdirectory(Tests)
endif()
