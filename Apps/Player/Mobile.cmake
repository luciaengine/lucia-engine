include(${CMAKE_SOURCE_DIR}/cmake/DesktopPlayerSources.cmake)
ge_read_desktop_player_sources("${CMAKE_CURRENT_SOURCE_DIR}" sources)
list(TRANSFORM sources PREPEND "Source/")
find_package(SDL3 CONFIG REQUIRED)
list(APPEND sources Source/PlayerDemoControls.cpp Source/PlayerDemoControls.h)
if(ANDROID)
    add_library(Player SHARED ${sources})
    set_target_properties(Player PROPERTIES OUTPUT_NAME main)
    # Packaging checks the linked configuration because the cache can hold an older binary.
    target_link_options(Player PRIVATE
        "LINKER:--defsym=lucia_android_player_configuration_$<CONFIG>=1")
else()
    set(GE_MOBILE_APP_IDENTIFIER "com.luciaengine.player" CACHE STRING "Mobile application identifier")
    add_executable(Player MACOSX_BUNDLE ${sources})
    set_target_properties(Player PROPERTIES
        MACOSX_BUNDLE_GUI_IDENTIFIER "${GE_MOBILE_APP_IDENTIFIER}"
        MACOSX_BUNDLE_BUNDLE_NAME "Player"
        XCODE_ATTRIBUTE_TARGETED_DEVICE_FAMILY "1,2"
        XCODE_ATTRIBUTE_PRODUCT_BUNDLE_IDENTIFIER "${GE_MOBILE_APP_IDENTIFIER}")
endif()
target_include_directories(Player PRIVATE Source)
target_compile_features(Player PRIVATE cxx_std_20)
target_compile_definitions(Player PRIVATE GE_PLAYER_MOVIE_RECORDER=0)
if(ANDROID)
    target_link_libraries(Player PRIVATE "$<LINK_LIBRARY:WHOLE_ARCHIVE,Engine>" SDL3::SDL3 log android)
else()
    target_link_libraries(Player PRIVATE "$<LINK_LIBRARY:WHOLE_ARCHIVE,Engine>" SDL3::SDL3)
endif()
set_target_properties(Player PROPERTIES RUNTIME_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}/mobile" LIBRARY_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}/mobile")

# The mobile Player has one Engine copy; native game registration lives in the executable.
target_include_directories(Player PRIVATE
    ${CMAKE_SOURCE_DIR}/Engine/Modules/NativeScripting/GameSDK/Include)
if(GE_MOBILE_GAME_SOURCES)
    include("${GE_MOBILE_GAME_SOURCES}")
endif()

if(GE_MOBILE_MANAGED_LINK_INPUTS)
    include("${GE_MOBILE_MANAGED_LINK_INPUTS}")
    target_compile_definitions(Player PRIVATE GE_MOBILE_MANAGED_GAME=1)
    if(ANDROID)
        target_link_libraries(Player PRIVATE ${GE_MOBILE_MANAGED_LIBRARIES})
    else()
        foreach(library IN LISTS GE_MOBILE_MANAGED_LIBRARIES)
            get_filename_component(name "${library}" NAME)
            if(name MATCHES "^libRuntime[.].*[.]a$")
                # The .NET archive contains the unwinder for its runtime. On an
                # older iOS version, libSystem lacks some of the unwind symbols
                # advertised by the SDK used to link the Player.
                target_link_libraries(Player PRIVATE "$<LINK_LIBRARY:WHOLE_ARCHIVE,${library}>")
            else()
                target_link_libraries(Player PRIVATE "${library}")
            endif()
        endforeach()
        # The managed ABI resolves generated API tables by symbol name.
        target_link_options(Player PRIVATE "LINKER:-exported_symbol,_GE_*")
        foreach(framework IN LISTS GE_MOBILE_MANAGED_FRAMEWORKS)
            target_link_libraries(Player PRIVATE "-framework ${framework}")
        endforeach()
    endif()
endif()
