# Xcode supplies the bundle's loader paths and signs its nested code.
set(VCPKG_FIXUP_MACHO_RPATH OFF)
set(VCPKG_POLICY_EMPTY_INCLUDE_FOLDER enabled)

vcpkg_from_github(
    OUT_SOURCE_PATH SOURCE_PATH
    REPO robbietilton/Compositor
    REF 0a00c3b8a9d3b63da80c869d5077548d2ad31bc2
    SHA512 bb40a0bbe787d2f9a65de007724e11cf332c25e11c5ea0c8d2fbaf07910595379537431ce0ddd8d997c4dadcdd0997677fb7c3abd9824f4f4b1f447be97bd1e7
    PATCHES lucia-workspace.patch lucia-editor-interaction.patch lucia-live-texture.patch lucia-hosted-controls.patch lucia-quit-prompt.patch lucia-document-tools.patch lucia-save-confirmation.patch lucia-swift-type-checking.patch lucia-macos15.patch lucia-foreground-overlays.patch
)

file(COPY_FILE "${CURRENT_INSTALLED_DIR}/share/lucia-media-controls/LuciaMediaControls.swift"
    "${SOURCE_PATH}/Compositor/LuciaMediaControls.swift")

find_program(XCODEBUILD xcodebuild REQUIRED)
set(build_path "${CURRENT_BUILDTREES_DIR}/${TARGET_TRIPLET}-workspace")
vcpkg_execute_required_process(
    COMMAND "${XCODEBUILD}" -project Compositor.xcodeproj -scheme Compositor -configuration Release
        -derivedDataPath "${build_path}" -clonedSourcePackagesDirPath "${build_path}/packages"
        -onlyUsePackageVersionsFromResolvedFile -jobs 4 ARCHS=arm64 ONLY_ACTIVE_ARCH=NO
        MACOSX_DEPLOYMENT_TARGET=15.0 CODE_SIGNING_ALLOWED=NO MACH_O_TYPE=mh_bundle SWIFT_ACTIVE_COMPILATION_CONDITIONS=LUCIA_HOSTED
        "LD_RUNPATH_SEARCH_PATHS=@loader_path/../Frameworks" build
    WORKING_DIRECTORY "${SOURCE_PATH}"
    LOGNAME xcodebuild-${TARGET_TRIPLET}
)

set(workspace "${CURRENT_PACKAGES_DIR}/tools/${PORT}/Compositor.app")
file(MAKE_DIRECTORY "${CURRENT_PACKAGES_DIR}/tools/${PORT}")
vcpkg_execute_required_process(
    COMMAND /usr/bin/ditto "${build_path}/Build/Products/Release/Compositor.app" "${workspace}"
    WORKING_DIRECTORY "${SOURCE_PATH}"
    LOGNAME stage-${TARGET_TRIPLET}
)
file(COPY_FILE "${SOURCE_PATH}/LICENSE" "${workspace}/Contents/Resources/Upstream-LICENSE.txt")
vcpkg_execute_required_process(
    COMMAND /usr/bin/codesign --force --deep --sign - "${workspace}"
    WORKING_DIRECTORY "${SOURCE_PATH}"
    LOGNAME codesign-${TARGET_TRIPLET}
)
vcpkg_install_copyright(FILE_LIST "${SOURCE_PATH}/LICENSE")
