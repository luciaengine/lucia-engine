set(expected_files
    "Packages/editroom/Host/Editroom.app/Contents/MacOS/Editroom"
    "Packages/editroom/Host/Editroom.app/Contents/MacOS/EditroomAgent"
    "Packages/compositor/Host/Compositor.app/Contents/MacOS/Compositor"
    "../Resources/Packages/open-pencil/Host/index.html"
    "../Resources/Packages/open-pencil/Host/LICENSE")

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
