if(NOT DEFINED EDITOR_EXECUTABLE_DIR)
    message(FATAL_ERROR "RasterStudioBundleTest.cmake: EDITOR_EXECUTABLE_DIR is required")
endif()

set(package_dir "${EDITOR_EXECUTABLE_DIR}/Packages/raster-studio")
set(expected_files
    "package.json"
    "Preview/icon.svg"
    "Preview/artwork.svg"
    "Assets/UI/raster-studio-icon.svg"
    "Assets/UI/RasterStudioChrome.css"
    "Assets/.assetignore"
    "Licenses/miniPaint-MIT.txt"
    "UPSTREAM.md"
    "Assets/WebApp/index.html"
    "Assets/WebApp/MIT-LICENSE.txt"
    "Assets/WebApp/lucia-theme.css"
    "Assets/WebApp/lucia-bridge.js"
    "Assets/WebApp/dist/bundle.js")

set(missing_files)
foreach(relative_path IN LISTS expected_files)
    if(NOT EXISTS "${package_dir}/${relative_path}")
        list(APPEND missing_files "${relative_path}")
    endif()
endforeach()
if(missing_files)
    list(JOIN missing_files "\n  " missing_list)
    message(FATAL_ERROR "Staged raster-studio package is missing files:\n  ${missing_list}")
endif()

file(READ "${package_dir}/Assets/WebApp/index.html" index_html)
if(index_html MATCHES "<(script|link)[^>]+(src|href)=[\"']https?://")
    message(FATAL_ERROR "Raster Studio index.html must not contain external http/https script or link URLs.")
endif()
if(NOT index_html MATCHES "lucia-theme\\.css" OR NOT index_html MATCHES "lucia-bridge\\.js")
    message(FATAL_ERROR "Raster Studio index.html must reference lucia-theme.css and lucia-bridge.js.")
endif()
if(EXISTS "${package_dir}/Assets/WebApp/node_modules")
    message(FATAL_ERROR "Raster Studio WebApp bundle must not contain node_modules.")
endif()
