set(_network_suite "${CMAKE_CURRENT_SOURCE_DIR}/GameplayNetworkingTests.csproj")
add_custom_target(BuildGameplayNetworkingTests
    COMMAND ${CMAKE_COMMAND} -E env --unset=TargetName --unset=Platform
        "${DOTNET_EXECUTABLE}" build "${_network_suite}" -c "${GE_MANAGED_TEST_CFG}"
        "${GE_DOTNET_ENTITY_HANDLE_ARG}"
    VERBATIM)
add_dependencies(BuildGameplayNetworkingTests ScriptingAbiAssembly)
add_test(NAME GameplayNetworkingTests COMMAND "${DOTNET_EXECUTABLE}" test "${_network_suite}"
    -c "${GE_MANAGED_TEST_CFG}" --no-build --no-restore)
