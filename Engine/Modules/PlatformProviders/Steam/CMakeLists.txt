cmake_minimum_required(VERSION 3.20)
project(PlatformProviderSteam LANGUAGES CXX)

add_library(PlatformProviderSteam OBJECT
    ${CMAKE_CURRENT_SOURCE_DIR}/Include/PlatformProviders/SteamProvider.h
    ${CMAKE_CURRENT_SOURCE_DIR}/Source/SteamProvider.cpp
)

target_include_directories(PlatformProviderSteam PUBLIC
    ${CMAKE_CURRENT_SOURCE_DIR}/Include
)

target_link_libraries(PlatformProviderSteam
    PUBLIC
        PlatformServices
        Networking
    PRIVATE
        Types
        Logger
)

target_compile_definitions(PlatformProviderSteam PRIVATE
    GE_STEAM_PROVIDER_IS_PRIMARY=1
)

set_target_properties(PlatformProviderSteam PROPERTIES
    CXX_STANDARD 20
    CXX_STANDARD_REQUIRED ON
    FOLDER "PlatformServices"
)
