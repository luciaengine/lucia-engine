set(expected_files
    "Packages/editroom/Host/Editroom.app/Contents/MacOS/Editroom"
    "Packages/editroom/Host/Editroom.app/Contents/MacOS/EditroomAgent"
    "Packages/compositor/Host/Compositor.app/Contents/MacOS/Compositor")

set(missing_files)
foreach(relative_path IN LISTS expected_files)
    if(NOT EXISTS "${EDITOR_EXECUTABLE_DIR}/${relative_path}")
        list(APPEND missing_files "${relative_path}")
    endif()
endforeach()
if(missing_files)
    list(JOIN missing_files "\n  " missing_list)
    message(FATAL_ERROR "The Editor bundle is missing creative workspace files:\n  ${missing_list}")
endif()

if(EXISTS "${EDITOR_EXECUTABLE_DIR}/Packages/rapidraw")
    message(FATAL_ERROR "The Editor bundle contains the removed RapidRAW workspace")
endif()
if(EXISTS "${EDITOR_EXECUTABLE_DIR}/Packages/open-pencil" OR EXISTS "${EDITOR_EXECUTABLE_DIR}/../Resources/Packages/open-pencil")
    message(FATAL_ERROR "The Editor bundle contains the removed OpenPencil workspace")
endif()

# Both Cocoa workspace hosts must support the same foreground clipping ABI.
foreach(workspace IN ITEMS Editroom Compositor)
    string(TOLOWER "${workspace}" directory)
    set(binary "${EDITOR_EXECUTABLE_DIR}/Packages/${directory}/Host/${workspace}.app/Contents/MacOS/${workspace}")
    execute_process(COMMAND /usr/bin/nm -gU "${binary}" RESULT_VARIABLE status OUTPUT_VARIABLE symbols)
    if(NOT status EQUAL 0 OR NOT symbols MATCHES "_LuciaSetMediaWorkspaceOcclusion"
       OR NOT symbols MATCHES "_LuciaSetMediaWorkspaceInputOcclusion")
        message(FATAL_ERROR "${workspace} host does not export foreground clipping.")
    endif()
    if(workspace STREQUAL "Editroom" AND NOT symbols MATCHES "_LuciaPreviewProjectMediaFiles")
        message(FATAL_ERROR "Editroom host does not export the project media preview.")
    endif()
endforeach()
