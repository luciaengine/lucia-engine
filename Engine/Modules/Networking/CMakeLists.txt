cmake_minimum_required(VERSION 3.20)

project(Networking LANGUAGES CXX)

file(GLOB_RECURSE NETWORKING_PUBLIC_HEADERS
    ${CMAKE_CURRENT_SOURCE_DIR}/Include/Networking/*.h
)

set(NETWORKING_SOURCES
    Source/NetTransport.cpp
    Source/LoopbackTransport.cpp
    Source/UdpTransport.cpp
    Source/NetConditioner.cpp
    Source/DeterministicMath.cpp
    Source/SimRecorder.cpp
    Source/PhysicsRollback.cpp
    Source/SteamClient.cpp
    Source/SteamLobby.cpp
    Source/SteamTransport.cpp
    Source/NetworkSession.cpp
)

add_library(Networking OBJECT ${NETWORKING_PUBLIC_HEADERS} ${NETWORKING_SOURCES})

target_compile_features(Networking PUBLIC cxx_std_20)

target_include_directories(Networking
    PUBLIC
        ${CMAKE_CURRENT_SOURCE_DIR}/Include
)

target_link_libraries(Networking
    PUBLIC
        Types
        Mathematics
        Logger
)

if(WIN32)
    target_link_libraries(Networking PRIVATE ws2_32)
elseif(UNIX AND NOT APPLE)
    target_link_libraries(Networking PRIVATE dl)
endif()

if(BUILD_TESTING)
    find_package(GTest REQUIRED)
    add_executable(NetworkingTests
        Tests/NetworkingTests.cpp
        ${CMAKE_SOURCE_DIR}/Engine/Modules/PlatformProviders/Steam/Source/SteamProvider.cpp
    )
    target_include_directories(NetworkingTests PRIVATE
        ${CMAKE_SOURCE_DIR}/Engine/Modules/PlatformProviders/Steam/Include
        ${CMAKE_SOURCE_DIR}/Engine/Modules/PlatformServices/Include
    )
    target_link_libraries(NetworkingTests PRIVATE
        Networking
        Types
        Mathematics
        Logger
        Memory
        GTest::gtest
        GTest::gtest_main
    )
    if(WIN32)
        target_link_libraries(NetworkingTests PRIVATE ws2_32)
    elseif(UNIX AND NOT APPLE)
        target_link_libraries(NetworkingTests PRIVATE dl)
    endif()
    ge_set_output_tests(NetworkingTests)
    ge_stage_runtime_dependencies(NetworkingTests)
    add_test(NAME NetworkingTests COMMAND NetworkingTests)
endif()
