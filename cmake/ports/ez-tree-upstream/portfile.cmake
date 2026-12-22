set(VCPKG_POLICY_EMPTY_INCLUDE_FOLDER enabled)

vcpkg_from_github(
    OUT_SOURCE_PATH SOURCE_PATH
    REPO dgreenheck/ez-tree
    REF dcf309bd86bd521083d9c70f01f2de45fdc7c457
    SHA512 51cf9e21b25efed0ad1b098710f4d2e3b96db5a904973f2a2a3854f2b97913bcadacf53bf1d62528fdb1bb27f66149a3fe4ac4ab1876d6ea1e487ab99a2c1d8e
    HEAD_REF main
)

file(INSTALL "${SOURCE_PATH}/LICENSE"
    DESTINATION "${CURRENT_PACKAGES_DIR}/share/${PORT}"
    RENAME copyright)

file(INSTALL "${SOURCE_PATH}/src/lib/presets/"
    DESTINATION "${CURRENT_PACKAGES_DIR}/share/${PORT}/src/lib/presets"
    FILES_MATCHING PATTERN "*.json")

file(INSTALL "${SOURCE_PATH}/src/lib/assets/bark/"
    DESTINATION "${CURRENT_PACKAGES_DIR}/share/${PORT}/src/lib/assets/bark"
    FILES_MATCHING
        PATTERN "*.jpg"
        PATTERN "README.md")

file(INSTALL "${SOURCE_PATH}/src/lib/assets/leaves/"
    DESTINATION "${CURRENT_PACKAGES_DIR}/share/${PORT}/src/lib/assets/leaves"
    FILES_MATCHING PATTERN "*.png")

file(WRITE "${CURRENT_PACKAGES_DIR}/share/${PORT}/EZTREE_UPSTREAM.json" [=[
{
  "name": "ez-tree",
  "package": "@dgreenheck/ez-tree",
  "packageVersion": "1.1.0",
  "repository": "https://github.com/dgreenheck/ez-tree.git",
  "upstreamCommit": "dcf309bd86bd521083d9c70f01f2de45fdc7c457",
  "importDate": "2026-06-19",
  "snapshotPolicy": "vcpkg overlay package: installs the MIT license, provenance metadata, JSON presets used by the native C++ port, and upstream texture assets used by GameEngine defaults.",
  "license": {
    "type": "MIT",
    "file": "copyright",
    "copyright": "Copyright (c) 2024 Daniel Greenheck"
  },
  "installedFiles": [
    "copyright",
    "EZTREE_UPSTREAM.json",
    "src/lib/presets/*.json",
    "src/lib/assets/bark/*.jpg",
    "src/lib/assets/bark/README.md",
    "src/lib/assets/leaves/*.png"
  ],
  "engineAssetCopies": [
    {
      "source": "src/lib/assets/bark",
      "destination": "Packages/eztree/Assets/Textures/EZTree/bark"
    },
    {
      "source": "src/lib/assets/leaves",
      "destination": "Packages/eztree/Assets/Textures/EZTree/leaves"
    }
  ],
  "nativePortTouchpoints": [
    "Packages/eztree/Native/EZTree",
    "Packages/eztree/Native/EZTreeECS",
    "Packages/eztree/Editor"
  ]
}
]=])
