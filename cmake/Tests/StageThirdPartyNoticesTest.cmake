# Standalone notice-staging contract, without compiling or starting an application.
if(NOT DEFINED SCRIPT OR NOT DEFINED SOURCE OR NOT DEFINED WORK)
    message(FATAL_ERROR "StageThirdPartyNoticesTest: SCRIPT, SOURCE and WORK are required")
endif()
set(_share "${WORK}/installed/test-triplet/share")
set(_out "${WORK}/out")
# The fixture text carries ";;" and an escaped semicolon: CMake 4.3 returns a REGEX MATCH
# result as a list without its empty elements and escapes, and the aggregate must not.
foreach(_port IN ITEMS diharaw-volumetric-fog-upstream
        sanielx-height-fog-upstream mirzabeig-gpu-fog-particles-upstream
        crest-ocean-upstream godot-visual-shader-upstream renderdoc-app-api-upstream
        transitive-only-port)
    file(WRITE "${_share}/${_port}/copyright" "Copyright ${_port}\nPermission text; keep this complete.\nfor (;;) keeps both semicolons, and \\; keeps its backslash;\n```nested fence```\n")
endforeach()
file(WRITE "${_share}/transitive-only-port/LICENSES/nested/part.txt" "Sidecar permission text; retained verbatim.\n")
file(WRITE "${_share}/renderdoc-app-api-upstream/RENDERDOC_APP_API_UPSTREAM.json" "{}\n")
# Remove only the outputs asserted below so a previous successful run cannot mask an omission.
file(REMOVE "${_out}/vcpkg/transitive-only-port/copyright"
            "${_out}/vcpkg/transitive-only-port/LICENSES/nested/part.txt"
            "${_out}/TinyNeDO/NOTICE"
            "${_out}/LuciaEngine/THIRD_PARTY_NOTICES.md"
            "${_out}/THIRD_PARTY_NOTICES.md")
execute_process(COMMAND "${CMAKE_COMMAND}"
    "-DGE_SOURCE_DIR=${SOURCE}" "-DGE_NOTICES_DEST=${_out}"
    "-DGE_VCPKG_INSTALLED_DIR=${WORK}/installed" "-DGE_VCPKG_TARGET_TRIPLET=test-triplet"
    -P "${SCRIPT}" COMMAND_ERROR_IS_FATAL ANY)

function(expect_copy source destination)
    if(NOT EXISTS "${destination}")
        message(FATAL_ERROR "notice missing from output: ${destination}")
    endif()
    file(SHA256 "${source}" _source_hash)
    file(SHA256 "${destination}" _destination_hash)
    if(NOT _source_hash STREQUAL _destination_hash)
        message(FATAL_ERROR "notice text changed: ${destination}")
    endif()
    file(READ "${source}" _text)
    file(READ "${_out}/THIRD_PARTY_NOTICES.md" _book)
    string(FIND "${_book}" "${_text}" _position)
    if(_position EQUAL -1)
        message(FATAL_ERROR "aggregate notice omits full text: ${source}")
    endif()
endfunction()

expect_copy("${_share}/transitive-only-port/copyright"
            "${_out}/vcpkg/transitive-only-port/copyright")
expect_copy("${_share}/transitive-only-port/LICENSES/nested/part.txt"
            "${_out}/vcpkg/transitive-only-port/LICENSES/nested/part.txt")
expect_copy("${SOURCE}/ThirdParty/KhronosPbrNeutral/LICENSE.txt" "${_out}/Khronos-PBR-Neutral/LICENSE.txt")
expect_copy("${SOURCE}/ThirdParty/MinimalAgX/LICENSE.txt" "${_out}/Minimal-AgX/LICENSE.txt")
expect_copy("${SOURCE}/ThirdParty/OpenColorIO/LICENSE.txt" "${_out}/OpenColorIO/LICENSE.txt")
expect_copy("${SOURCE}/Engine/Modules/TerrainECS/Include/TerrainECS/Erosion/ErosionFilter.h"
            "${_out}/Runevision-Erosion-Filter/ErosionFilter.h")
expect_copy("${SOURCE}/Engine/Modules/TerrainECS/Source/Erosion/ErosionFilter.cpp"
            "${_out}/Runevision-Erosion-Filter/ErosionFilter.cpp")
expect_copy("${SOURCE}/Engine/Modules/CBTTerrain/Shaders/CBT/erosion_filter.glsl"
            "${_out}/Runevision-Erosion-Filter/erosion_filter.glsl")
expect_copy("${SOURCE}/Engine/Modules/CBTTerrain/Shaders/CBT/cbt_erosion_detail.glsl"
            "${_out}/Runevision-Erosion-Filter/cbt_erosion_detail.glsl")
expect_copy("${SOURCE}/ThirdParty/SpeedballGi/LICENSE.md" "${_out}/Speedball-GI/LICENSE.md")
expect_copy("${SOURCE}/Engine/Source/ThirdParty/miniz/LICENSE" "${_out}/miniz/LICENSE")
expect_copy("${SOURCE}/Engine/Modules/VolumetricClouds/ThirdParty/Tailfin-Clouds/LICENSE"
            "${_out}/Tailfin-Clouds/LICENSE")
expect_copy("${SOURCE}/ThirdParty/GTAO/LICENSE.txt" "${_out}/GTAO/LICENSE.txt")
expect_copy("${SOURCE}/ThirdParty/fdlibm/LICENSE.txt" "${_out}/fdlibm/LICENSE.txt")
expect_copy("${SOURCE}/Packages/film-simulation/LICENSE.txt"
            "${_out}/AMD-FidelityFX-Lens-Film-Grain/LICENSE.txt")
expect_copy("${SOURCE}/ThirdParty/Slug/LICENSE-MIT" "${_out}/Slug/LICENSE-MIT")
expect_copy("${SOURCE}/ThirdParty/Slug/NOTICE" "${_out}/Slug/NOTICE")
expect_copy("${SOURCE}/Packages/tinynedo/LICENSE" "${_out}/TinyNeDO/LICENSE")
expect_copy("${SOURCE}/Packages/tinynedo/NOTICE" "${_out}/TinyNeDO/NOTICE")
expect_copy("${SOURCE}/ThirdParty/BakingLabAces/LICENSE.txt" "${_out}/BakingLab-ACES/LICENSE.txt")
expect_copy("${SOURCE}/ThirdParty/GT7ToneMapper/LICENSE.txt" "${_out}/GT7-ToneMapper/LICENSE.txt")
expect_copy("${SOURCE}/Licenses/Solstice-MIT.txt" "${_out}/Solstice/LICENSE.txt")
expect_copy("${SOURCE}/Packages/foil/Licenses/Foil-MIT.txt" "${_out}/Foil/LICENSE.txt")
expect_copy("${SOURCE}/Packages/foil/Licenses/NOTICE.txt" "${_out}/Foil/NOTICE.txt")
expect_copy("${SOURCE}/Packages/procthreetree/Licenses/Matsynth-MPL-2.0.txt"
            "${_out}/ProcThreeTree/Matsynth-MPL-2.0.txt")
expect_copy("${SOURCE}/Packages/procthreetree/Licenses/Matsynth-NOTICE.txt"
            "${_out}/ProcThreeTree/Matsynth-NOTICE.txt")
expect_copy("${SOURCE}/Licenses/AllWeatherJS.txt" "${_out}/AllWeatherJS/LICENSE.txt")
expect_copy("${SOURCE}/Licenses/WaterShaderLab-MIT.txt" "${_out}/WaterShaderLab/LICENSE.txt")
expect_copy("${SOURCE}/Packages/shadeland/Licenses/LICENSE.txt" "${_out}/Shadeland/LICENSE.txt")
expect_copy("${SOURCE}/Packages/intertidal/Licenses/Intertidal-MIT.txt" "${_out}/Intertidal/LICENSE.txt")
expect_copy("${SOURCE}/Packages/ravine/Licenses/Ravine-MIT.txt" "${_out}/Ravine/LICENSE.txt")
expect_copy("${SOURCE}/Packages/glowing-plankton/Licenses/LICENSE.txt" "${_out}/GlowingPlankton/LICENSE.txt")
expect_copy("${SOURCE}/Packages/film-stocks/Licenses/SPEKTRAFILM_LICENSE.txt"
            "${_out}/FilmStocks/SPEKTRAFILM_LICENSE.txt")
expect_copy("${SOURCE}/Packages/film-stocks/Licenses/CHANGELOG.txt" "${_out}/FilmStocks/CHANGELOG.txt")
expect_copy("${SOURCE}/Packages/grounds-js/Licenses/LICENSE.txt" "${_out}/GroundsJS/LICENSE.txt")
expect_copy("${SOURCE}/Packages/grounds-js/Licenses/NOTICE.txt" "${_out}/GroundsJS/NOTICE.txt")
expect_copy("${SOURCE}/Packages/alltag-js/Licenses/LICENSE.txt" "${_out}/AlltagJS/LICENSE.txt")
expect_copy("${SOURCE}/Packages/anima-js/Licenses/LICENSE.txt" "${_out}/AnimaJS/LICENSE.txt")
expect_copy("${SOURCE}/Packages/anima-js/Licenses/THIRD_PARTY.md" "${_out}/AnimaJS/THIRD_PARTY.md")
expect_copy("${SOURCE}/Packages/firey-js/Licenses/LICENSE.txt" "${_out}/FireyJS/LICENSE.txt")
expect_copy("${SOURCE}/Packages/geolo-js/Licenses/LICENSE.txt" "${_out}/GeoloJS-Package/LICENSE.txt")
expect_copy("${SOURCE}/Packages/konstrukt-js/Licenses/LICENSE.txt" "${_out}/KonstruktJS/LICENSE.txt")
expect_copy("${SOURCE}/Packages/konstrukt-js/Licenses/SPLIT-RAIL-LICENSE.txt"
            "${_out}/KonstruktJS/SPLIT-RAIL-LICENSE.txt")
expect_copy("${SOURCE}/Packages/optimize-three/Licenses/LICENSE.txt" "${_out}/OptimizeThree/LICENSE.txt")
expect_copy("${SOURCE}/Packages/watery-js/Licenses/LICENSE.txt" "${_out}/WateryJS/LICENSE.txt")
expect_copy("${SOURCE}/Packages/weeds-js/Licenses/LICENSE.txt" "${_out}/WeedsJS/LICENSE.txt")
expect_copy("${SOURCE}/Packages/afntc/Licenses/LICENSE.txt" "${_out}/AF-NTC/LICENSE.txt")
expect_copy("${SOURCE}/Licenses/SierraWater-MIT.txt" "${_out}/SierraWater/LICENSE.txt")
expect_copy("${SOURCE}/Licenses/Editroom.txt" "${_out}/Editroom/LICENSE.txt")
expect_copy("${SOURCE}/Packages/editroom/Preview/Screenshot-LICENSE.txt" "${_out}/Editroom/Screenshot-LICENSE.txt")
expect_copy("${SOURCE}/Licenses/RaindropFx.txt" "${_out}/RaindropFx/LICENSE.txt")
expect_copy("${SOURCE}/Licenses/RaySynapse.txt" "${_out}/RaySynapse/LICENSE.txt")
expect_copy("${SOURCE}/Packages/humanoid/Licenses/Humanoit.txt" "${_out}/Humanoit/LICENSE.txt")
expect_copy("${SOURCE}/Packages/chromatic-aberration/LICENSE.txt" "${_out}/ChromaticAberration/LICENSE.txt")
expect_copy("${SOURCE}/ThirdParty/MotionMatching/LICENSE.md" "${_out}/MotionMatching/LICENSE.md")
expect_copy("${SOURCE}/Apps/Editor/Assets/Models/Moss/LICENSE.txt" "${_out}/Moss/LICENSE.txt")
expect_copy("${SOURCE}/Apps/Editor/Assets/Tools/ThreeJs/GeoloJS/LICENSE.txt" "${_out}/GeoloJS/LICENSE.txt")
expect_copy("${SOURCE}/Tools/Web/StandaloneThree/JOLT-LICENSE.txt" "${_out}/StandaloneThree/JOLT-LICENSE.txt")
expect_copy("${SOURCE}/Tools/Web/StandaloneThree/RECAST-LICENSE.txt" "${_out}/StandaloneThree/RECAST-LICENSE.txt")
expect_copy("${SOURCE}/Tools/Web/StandaloneThree/moss/upstream/LICENSE.txt" "${_out}/StandaloneThree/Moss-LICENSE.txt")
expect_copy("${SOURCE}/THIRD_PARTY_NOTICES.md" "${_out}/LuciaEngine/THIRD_PARTY_NOTICES.md")
file(READ "${_out}/THIRD_PARTY_NOTICES.md" _book)
string(FIND "${_book}" "````\nCopyright transitive-only-port" _fenced)
if(_fenced EQUAL -1)
    message(FATAL_ERROR "aggregate notice does not protect nested Markdown fences")
endif()
message(STATUS "StageThirdPartyNoticesTest: passed")
