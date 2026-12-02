function(ge_add_openpencil_web_bundle output_root)
    set(scripts "${CMAKE_SOURCE_DIR}/Tools/Scripts")
    set(assets "${CMAKE_SOURCE_DIR}/Apps/Editor/Assets")
    set(root "${CMAKE_CURRENT_BINARY_DIR}/OpenPencilWeb")
    if(CMAKE_CONFIGURATION_TYPES)
        string(APPEND root "/$<CONFIG>")
    endif()
    file(GLOB patches CONFIGURE_DEPENDS "${scripts}/openpencil-*.patch")

    add_custom_command(OUTPUT "${root}/index.html"
        COMMAND "${CMAKE_COMMAND}" -E rm -rf "${root}.next"
        COMMAND /bin/bash "${scripts}/build-openpencil-web.sh" "${root}.next"
        COMMAND "${CMAKE_COMMAND}" -E rm -rf "${root}"
        COMMAND "${CMAKE_COMMAND}" -E rename "${root}.next" "${root}"
        DEPENDS "${scripts}/build-openpencil-web.sh" ${patches}
            "${scripts}/openpencil-lucia-appearance.css"
            "${assets}/UI/theme/tokens.css"
            "${assets}/Icons/arrow-right.svg"
            "${assets}/Icons/arrow-down.svg"
            "${assets}/Icons/column-horizontal.svg"
        COMMENT "Building the bundled OpenPencil editor"
        VERBATIM)
    add_custom_target(OpenPencilWebBundle DEPENDS "${root}/index.html")
    set_target_properties(OpenPencilWebBundle PROPERTIES FOLDER "Apps/Editor")
    set(${output_root} "${root}" PARENT_SCOPE)
endfunction()
