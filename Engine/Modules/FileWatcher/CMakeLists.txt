cmake_minimum_required(VERSION 3.20)

project(FileWatcher VERSION 1.0.0 LANGUAGES CXX)

set(FILEWATCHER_SOURCES
    Source/FileWatcher.cpp
)
if(NOT WIN32)
    # The polling backend's tree walk. On Windows a rescan after lost events walks with std::filesystem.
    list(APPEND FILEWATCHER_SOURCES Source/DirectoryTreeWalk.cpp)
endif()

add_library(FileWatcher OBJECT ${FILEWATCHER_SOURCES})

target_compile_features(FileWatcher PUBLIC cxx_std_20)

# Public header: FileWatcher/FileWatcher.h, which includes FileSystem/FileIdentity.h.
# The watcher implementation uses the header-only Platform thread utilities.
target_include_directories(FileWatcher
    PUBLIC
        ${CMAKE_CURRENT_SOURCE_DIR}/Include
    PRIVATE
        Source
        ${CMAKE_SOURCE_DIR}/Engine/Modules/Platform/Include
)
if(MSVC)
    target_compile_options(FileWatcher PRIVATE /W4)
else()
    target_compile_options(FileWatcher PRIVATE -Wall -Wextra -Wpedantic)
endif()

target_link_libraries(FileWatcher
    PUBLIC Logger Types FileSystemCore
)

if(APPLE AND NOT GE_MOBILE)
    # FSEvents wakes the polling loop the moment the filesystem reports a change
    # instead of leaving detection latency to the poll interval alone.
    target_link_libraries(FileWatcher PUBLIC "-framework CoreServices")
endif()

message(STATUS "FileWatcher: Configured as OBJECT library (linked into Engine)")

