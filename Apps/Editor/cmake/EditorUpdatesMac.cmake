set(GE_SPARKLE_FRAMEWORK "" CACHE PATH "Path to Sparkle.framework from the official Sparkle distribution")
set(GE_EDITOR_UPDATE_FEED_URL "https://luciaengine.com/updates/macos/appcast.xml" CACHE STRING "HTTPS URL of the signed Editor appcast")
set(GE_EDITOR_UPDATE_PUBLIC_KEY "wIuma6Idtu8TAa7wIZ4cCwB6thJQIHTh2XHPRE5kV9w=" CACHE STRING "Base64 Ed25519 public key for Editor updates")

if(NOT EXISTS "${GE_SPARKLE_FRAMEWORK}/Sparkle" OR
   NOT EXISTS "${GE_SPARKLE_FRAMEWORK}/Headers/Sparkle.h")
    message(FATAL_ERROR "Editor updates require GE_SPARKLE_FRAMEWORK to point to a complete Sparkle.framework.")
endif()
execute_process(
    COMMAND /usr/bin/plutil -extract CFBundleShortVersionString raw -o -
            "${GE_SPARKLE_FRAMEWORK}/Resources/Info.plist"
    RESULT_VARIABLE sparkle_version_result
    OUTPUT_VARIABLE sparkle_version
    OUTPUT_STRIP_TRAILING_WHITESPACE
)
if(NOT sparkle_version_result EQUAL 0 OR sparkle_version VERSION_LESS "2.10.1")
    message(FATAL_ERROR "Editor updates require Sparkle 2.10.1 or newer.")
endif()
if(NOT GE_EDITOR_UPDATE_FEED_URL MATCHES "^https://[A-Za-z0-9.-]+(:[0-9]+)?/[^ \t\r\n<>]+$")
    message(FATAL_ERROR "Editor updates require an HTTPS GE_EDITOR_UPDATE_FEED_URL.")
endif()
string(LENGTH "${GE_EDITOR_UPDATE_PUBLIC_KEY}" update_key_length)
if(NOT update_key_length EQUAL 44 OR NOT GE_EDITOR_UPDATE_PUBLIC_KEY MATCHES "^[A-Za-z0-9+/]+=$")
    message(FATAL_ERROR "Editor updates require a base64 Ed25519 GE_EDITOR_UPDATE_PUBLIC_KEY.")
endif()

string(REPLACE "&" "&amp;" update_feed_xml "${GE_EDITOR_UPDATE_FEED_URL}")
set(GE_EDITOR_UPDATE_PLIST "
    <key>SUFeedURL</key>
    <string>${update_feed_xml}</string>
    <key>SUPublicEDKey</key>
    <string>${GE_EDITOR_UPDATE_PUBLIC_KEY}</string>
    <key>SUEnableAutomaticChecks</key>
    <true/>
    <key>SUAllowsAutomaticUpdates</key>
    <false/>
    <key>SUVerifyUpdateBeforeExtraction</key>
    <true/>
    <key>SURequireSignedFeed</key>
    <true/>
    <key>SUSignedFeedFailureExpirationInterval</key>
    <integer>0</integer>
")

# Feed or key changes must relink so the post-build signer seals the new plist.
set(update_metadata "${CMAKE_CURRENT_BINARY_DIR}/EditorUpdateInfo.plist")
file(CONFIGURE OUTPUT "${update_metadata}" CONTENT "${GE_EDITOR_UPDATE_PLIST}" @ONLY)
set_property(TARGET Editor APPEND PROPERTY LINK_DEPENDS "${update_metadata}")

target_sources(Editor PRIVATE Modules/EditorUpdates/EditorUpdatesMac.mm)
target_compile_definitions(Editor PRIVATE GE_ENABLE_EDITOR_UPDATES=1)
target_link_libraries(Editor PRIVATE "${GE_SPARKLE_FRAMEWORK}")

# Preserve framework symlinks and embed before the bundle's runtime staging and final signing.
add_custom_command(TARGET Editor POST_BUILD
    COMMAND "${CMAKE_COMMAND}" -E rm -rf "$<TARGET_BUNDLE_DIR:Editor>/Contents/Frameworks/Sparkle.framework"
    COMMAND /usr/bin/ditto "${GE_SPARKLE_FRAMEWORK}"
            "$<TARGET_BUNDLE_DIR:Editor>/Contents/Frameworks/Sparkle.framework"
    COMMENT "Embedding Sparkle.framework"
    VERBATIM
)
