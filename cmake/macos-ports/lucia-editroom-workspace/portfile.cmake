# Xcode supplies the bundle's loader paths and signs its nested code.
set(VCPKG_FIXUP_MACHO_RPATH OFF)
set(VCPKG_POLICY_EMPTY_INCLUDE_FOLDER enabled)

vcpkg_from_github(
    OUT_SOURCE_PATH SOURCE_PATH
    REPO robbietilton/Editroom
    REF 1ff993be6f063601c35507d25e897d3fec9a9648
    SHA512 ff7142cc297d15467e4580e7654e7761694cf6b2c90a63a3d41a77ecf3b63547a1ff989192beed021f5f8ac2885ae5a4336597020328d7c981cdf70bbd8e3a5f
    PATCHES lucia-workspace.patch lucia-workspace-controls.patch lucia-project-file-drop.patch lucia-project-file-preview.patch lucia-foreground-overlays.patch
)

file(COPY_FILE "${CURRENT_INSTALLED_DIR}/share/lucia-media-controls/LuciaMediaControls.swift"
    "${SOURCE_PATH}/Editroom/LuciaMediaControls.swift")

find_program(XCODEBUILD xcodebuild REQUIRED)
set(build_path "${CURRENT_BUILDTREES_DIR}/${TARGET_TRIPLET}-workspace")
vcpkg_execute_required_process(
    COMMAND "${XCODEBUILD}" -project Editroom.xcodeproj -scheme Editroom -configuration Release
        -derivedDataPath "${build_path}" -clonedSourcePackagesDirPath "${build_path}/packages"
        -onlyUsePackageVersionsFromResolvedFile -jobs 4 ARCHS=arm64 ONLY_ACTIVE_ARCH=NO
        CODE_SIGNING_ALLOWED=NO MACH_O_TYPE=mh_bundle SWIFT_ACTIVE_COMPILATION_CONDITIONS=LUCIA_HOSTED
        "LD_RUNPATH_SEARCH_PATHS=@loader_path/../Frameworks" build
    WORKING_DIRECTORY "${SOURCE_PATH}"
    LOGNAME xcodebuild-${TARGET_TRIPLET}
)

set(workspace "${CURRENT_PACKAGES_DIR}/tools/${PORT}/Editroom.app")
file(MAKE_DIRECTORY "${CURRENT_PACKAGES_DIR}/tools/${PORT}")
vcpkg_execute_required_process(
    COMMAND /usr/bin/ditto "${build_path}/Build/Products/Release/Editroom.app" "${workspace}"
    WORKING_DIRECTORY "${SOURCE_PATH}"
    LOGNAME stage-${TARGET_TRIPLET}
)
find_program(XCRUN xcrun REQUIRED)
vcpkg_execute_required_process(
    COMMAND "${XCRUN}" swiftc -D LUCIA_AGENT_HELPER -O -target arm64-apple-macos14.0
        -module-cache-path "${build_path}/ModuleCache.noindex"
        Editroom/MCP/MCPBridge.swift Editroom/MCP/MCPHandshake.swift Editroom/MCP/MCPToolCatalog.swift
        Editroom/MCP/LuciaAgentMain.swift Editroom/MCP/LuciaAgentPort.swift Editroom/Model/Marker.swift
        -o "${workspace}/Contents/MacOS/EditroomAgent"
    WORKING_DIRECTORY "${SOURCE_PATH}"
    LOGNAME agent-${TARGET_TRIPLET}
)
# Replace the upstream auxiliary executable with the manifest's FFmpeg build.
file(COPY_FILE "${CURRENT_INSTALLED_DIR}/tools/ffmpeg/ffmpeg" "${workspace}/Contents/MacOS/ffmpeg")
file(CHMOD "${workspace}/Contents/MacOS/ffmpeg"
    PERMISSIONS OWNER_READ OWNER_WRITE OWNER_EXECUTE GROUP_READ GROUP_EXECUTE WORLD_READ WORLD_EXECUTE)
file(COPY_FILE "${CURRENT_INSTALLED_DIR}/share/ffmpeg/copyright"
    "${workspace}/Contents/Resources/FFmpeg-LICENSE.txt")
file(INSTALL "${CURRENT_INSTALLED_DIR}/share/ffmpeg/copyright"
    DESTINATION "${CURRENT_PACKAGES_DIR}/share/${PORT}" RENAME ffmpeg-copyright)
file(COPY_FILE "${SOURCE_PATH}/LICENSE" "${workspace}/Contents/Resources/Upstream-LICENSE.txt")
vcpkg_execute_required_process(
    COMMAND /usr/bin/codesign --force --deep --sign - "${workspace}"
    WORKING_DIRECTORY "${SOURCE_PATH}"
    LOGNAME codesign-${TARGET_TRIPLET}
)
vcpkg_install_copyright(FILE_LIST "${SOURCE_PATH}/LICENSE")
