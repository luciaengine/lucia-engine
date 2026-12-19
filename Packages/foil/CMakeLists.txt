# Foil UV unwrapper package: native module linking the Rust foil-ffi static library.
if(BUILD_EDITOR OR (BUILD_PLAYER AND NOT GE_MOBILE))
    if(NOT EMSCRIPTEN AND NOT GE_MOBILE)
        find_program(GE_CARGO_EXECUTABLE cargo
            HINTS "$ENV{HOME}/.cargo/bin" "$ENV{USERPROFILE}/.cargo/bin")
    endif()

    set(_foil_has_rust OFF)
    if(GE_CARGO_EXECUTABLE AND NOT EMSCRIPTEN AND NOT GE_MOBILE)
        set(_foil_cargo_target_dir "${CMAKE_CURRENT_BINARY_DIR}/cargo-target")
        set(_foil_static_lib
            "${_foil_cargo_target_dir}/release/${CMAKE_STATIC_LIBRARY_PREFIX}foil_ffi${CMAKE_STATIC_LIBRARY_SUFFIX}")
        file(GLOB_RECURSE _foil_rust_sources CONFIGURE_DEPENDS
            "${CMAKE_CURRENT_SOURCE_DIR}/Rust/*.rs")
        add_custom_command(
            OUTPUT "${_foil_static_lib}"
            COMMAND "${GE_CARGO_EXECUTABLE}" build --release --package foil-ffi
                    --manifest-path "${CMAKE_CURRENT_SOURCE_DIR}/Rust/Cargo.toml"
                    --target-dir "${_foil_cargo_target_dir}"
            DEPENDS "${CMAKE_CURRENT_SOURCE_DIR}/Rust/Cargo.toml"
                    "${CMAKE_CURRENT_SOURCE_DIR}/Rust/Cargo.lock"
                    ${_foil_rust_sources}
            WORKING_DIRECTORY "${CMAKE_CURRENT_SOURCE_DIR}/Rust"
            COMMENT "Building Rust foil-ffi static library"
            VERBATIM)
        add_custom_target(FoilFFIBuild DEPENDS "${_foil_static_lib}")

        add_library(FoilFFI STATIC IMPORTED GLOBAL)
        set_target_properties(FoilFFI PROPERTIES
            IMPORTED_LOCATION "${_foil_static_lib}")
        if(WIN32)
            set_target_properties(FoilFFI PROPERTIES
                INTERFACE_LINK_LIBRARIES "ws2_32;userenv;bcrypt;ntdll;advapi32;synchronization")
        elseif(UNIX AND NOT APPLE)
            set_target_properties(FoilFFI PROPERTIES
                INTERFACE_LINK_LIBRARIES "pthread;dl;m")
        endif()
        set(_foil_has_rust ON)
    else()
        message(STATUS "Packages/foil: cargo not found; building Foil module without Rust FFI backend.")
    endif()

    ge_add_engine_package_module(GePkgModule_Foil
        PACKAGE foil
        MODULE_NAME Foil
        SOURCE_ROOT "${CMAKE_CURRENT_SOURCE_DIR}/Native"
        KIND runtime
        PREBUILT_SUBDIR Binaries/Runtime)
    if(_foil_has_rust)
        add_dependencies(GePkgModule_Foil FoilFFIBuild)
        target_link_libraries(GePkgModule_Foil PRIVATE FoilFFI)
        target_compile_definitions(GePkgModule_Foil PRIVATE GE_FOIL_HAS_RUST=1)
    endif()

    if(BUILD_TESTING)
        find_package(GTest REQUIRED)
        add_executable(FoilTests
            Tests/FoilTests.cpp
            Native/FoilProvider.cpp
            Native/FoilPlugin.cpp)
        target_include_directories(FoilTests PRIVATE
            "${CMAKE_CURRENT_SOURCE_DIR}/Native"
            "${CMAKE_SOURCE_DIR}/Engine/Tests"
            "${CMAKE_SOURCE_DIR}/Tests")
        target_link_libraries(FoilTests PRIVATE Engine GTest::gtest GTest::gtest_main)
        if(_foil_has_rust)
            add_dependencies(FoilTests FoilFFIBuild)
            target_link_libraries(FoilTests PRIVATE FoilFFI)
            target_compile_definitions(FoilTests PRIVATE GE_FOIL_HAS_RUST=1)
        endif()
        target_compile_features(FoilTests PRIVATE cxx_std_20)
        ge_set_output_tests(FoilTests)
        ge_stage_runtime_dependencies(FoilTests)
        add_dependencies(FoilTests StageTestAssets)
        add_test(NAME FoilTests COMMAND $<TARGET_FILE:FoilTests>)
    endif()
endif()
