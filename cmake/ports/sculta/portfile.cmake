# Sculta is a Rust workspace whose default members build the modeling CLI and
# its MCP server. Cargo resolves the crate graph from the repository's
# Cargo.lock; CARGO_HOME under DOWNLOADS lets one machine build the graph once.
# The pin is a main-branch commit: the binary rename to sculta postdates the
# v0.4.6 tag, so no release carries the current tool names.
vcpkg_from_github(
    OUT_SOURCE_PATH SOURCE_PATH
    REPO wrong-nebula/sculta
    REF ad920b892b0e4db71b7876c4367418a1d02ffeca
    SHA512 a149101f6e654c302a620b259f5bd17023df58c55f743083bad7b67e17f9b5584faa17e42e347fdc007316ddee966c6cacaa2ccc9f9cacdb88885122747e1008
    HEAD_REF main
)

set(ENV{CARGO_HOME} "${DOWNLOADS}/cargo")
# The port's cmake process inherits neither the runner's PATH nor its exported
# env, so CARGO_BIN_DIR arrives empty here; the workflow writes the cargo
# directory into the vcpkg downloads root, which the portfile already knows.
# NO_CMAKE_FIND_ROOT_PATH keeps the vcpkg toolchain's find root from hiding
# the host cargo.
message(STATUS "sculta: cargo hint dir [$ENV{CARGO_BIN_DIR}]")
find_program(CARGO_EXECUTABLE NAMES cargo HINTS "$ENV{CARGO_BIN_DIR}" NO_CMAKE_FIND_ROOT_PATH)
if(NOT CARGO_EXECUTABLE AND EXISTS "${DOWNLOADS}/cargo-bin-dir.txt")
    file(READ "${DOWNLOADS}/cargo-bin-dir.txt" _cargo_dir)
    string(STRIP "${_cargo_dir}" _cargo_dir)
    find_program(CARGO_EXECUTABLE NAMES cargo HINTS "${_cargo_dir}" NO_CMAKE_FIND_ROOT_PATH)
endif()
if(NOT CARGO_EXECUTABLE)
    message(FATAL_ERROR "sculta: cargo is on neither PATH nor CARGO_BIN_DIR during configure")
endif()
vcpkg_execute_required_process(
    COMMAND "${CARGO_EXECUTABLE}" build --release --locked
    WORKING_DIRECTORY "${SOURCE_PATH}"
    LOGNAME cargo-build
)

vcpkg_copy_tools(
    TOOL_NAMES sculta sculta-mcp
    SEARCH_DIR "${SOURCE_PATH}/target/release"
    AUTO_CLEAN
)
vcpkg_install_copyright(FILE_LIST "${SOURCE_PATH}/LICENSE")
