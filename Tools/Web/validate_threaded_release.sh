#!/usr/bin/env bash
# Build the threaded Release gate and stage its inputs for headed testing.
set -euo pipefail

if [[ $# != 1 ]]; then
    echo "Usage: $0 <output directory>" >&2
    exit 2
fi

if ! python3 -c 'import sys; sys.exit(sys.version_info < (3, 10))'; then
    echo "The pinned Emscripten SDK requires Python 3.10 or newer. Put a supported python3 on PATH." >&2
    exit 2
fi

repo="$(cd "$(dirname "${BASH_SOURCE[0]}")/../.." && pwd)"
mkdir -p "$1"
out="$(cd "$1" && pwd)"
artifacts="$out/artifacts"
mkdir -p "$artifacts"
cd "$repo"
if ! git diff --quiet || ! git diff --cached --quiet; then
    echo "Use a clean candidate checkout for the Release gate." >&2
    exit 2
fi
revision="$(git rev-parse HEAD)"
rm -f "$artifacts/revision.txt"
jobs="${CMAKE_BUILD_PARALLEL_LEVEL:-2}"

run() {
    local log="$1"
    shift
    "$@" 2>&1 | tee "$artifacts/$log.log"
}

run host-configure cmake --preset macos-arm64-ninja -B "$out/host" \
    -DCMAKE_BUILD_TYPE=Release -DBUILD_TOOLS=ON -DBUILD_EDITOR=OFF -DBUILD_PLAYER=OFF \
    -DENABLE_SCRIPTING=OFF -DVCPKG_MANIFEST_FEATURES=web-validation-tools \
    "-DVCPKG_INSTALL_OPTIONS=${VCPKG_INSTALL_OPTIONS:-}"
run host-build cmake --build "$out/host" --parallel "$jobs" \
    --target ComponentScanner CompileShaderPkgs MaterialVariantCook ContentArchiveTool

host_tools="$out/host/vcpkg_installed/arm64-osx/tools"
export PATH="$host_tools/shaderc:$host_tools/spirv-tools:$PATH"
command -v glslc
command -v spirv-opt
run shader-toolchain python3 Tools/ShaderCook/toolchain/setup.py
run engine-pack python3 Tools/Web/engine_pack.py --out "$artifacts/opengine-core.gepak" --build-tree "$out/host"
run validate-engine-pack python3 Tools/Web/test_engine_pack.py --pack "$artifacts/opengine-core.gepak" \
    --build-tree "$out/host"

# Activating the SDK exports the compiler and subprocess tools into this shell.
source Tools/emsdk/setup.sh
test "$_ge_emsdk_status" -eq 0
run wasm-configure cmake --preset wasm-release -B "$out/wasm" \
    -DGE_COMPONENT_SCANNER_EXECUTABLE="$out/host/bin/Release/Tools/ComponentScanner" \
    "-DVCPKG_INSTALL_OPTIONS=${VCPKG_INSTALL_OPTIONS:-}"
run wasm-build cmake --build "$out/wasm" --parallel "$jobs" --target WebLibrary WebLibraryAbiSmoke

run facade node Apps/WebLibrary/ts/test/run-tests.mjs --junit "$artifacts/facade.xml"
run declarations node Apps/WebLibrary/ts/test/check-declarations.mjs
run abi node --test-reporter=spec --test-reporter-destination=stdout \
    --test-reporter=junit "--test-reporter-destination=$artifacts/abi.xml" \
    Tests/Wasm/WebLibraryAbiSmoke.mjs --module "$out/wasm/bin/WebLibraryAbiSmoke.mjs" \
    --scanner-json "$out/wasm/generated/components.json" \
    --model Tests/EditorHarness/rg2-gate1-content/Assets/Models/Duck/Duck.glb \
    --report "$artifacts/abi-report.json"

for file in opengine-core-binding.js opengine-core.mt.js opengine-core.mt.wasm; do
    cp "$out/wasm/bin/$file" "$artifacts/$file"
done
rm -rf "$artifacts/facade"
cp -R Apps/WebLibrary/ts/dist/src "$artifacts/facade"
test "$(git rev-parse HEAD)" = "$revision"
git diff --quiet
git diff --cached --quiet
printf '%s\n' "$revision" > "$artifacts/revision.txt"
