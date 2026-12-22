#!/usr/bin/env bash
set -euo pipefail

if [[ $# -ne 1 ]]; then
    printf 'Usage: %s <new output directory>\n' "$0" >&2
    exit 2
fi

output="$1"
script_directory="$(cd "$(dirname "$0")" && pwd)"
if [[ -e "$output" ]]; then
    printf 'The output directory already exists: %s\n' "$output" >&2
    exit 2
fi

version=0.17.0
bun_version=1.3.14
platform="$(uname -s)-$(uname -m)"
scratch=$(mktemp -d)
trap 'rm -rf "$scratch"' EXIT

if [[ "$(bun --version 2>/dev/null || true)" != "$bun_version" ]] || ! command -v bunx >/dev/null; then
    if [[ "$platform" != Darwin-arm64 ]]; then
        printf 'Building OpenPencil %s requires Bun %s.\n' "$version" "$bun_version" >&2
        exit 2
    fi

    curl -fLsS --retry 2 "https://github.com/oven-sh/bun/releases/download/bun-v$bun_version/bun-darwin-aarch64.zip" \
        -o "$scratch/bun.zip"
    (
        cd "$scratch"
        shasum -a 256 -c <<'SUMS'
d8b96221828ad6f97ac7ac0ab7e95872341af763001e8803e8267652c2652620  bun.zip
SUMS
        /usr/bin/ditto -x -k bun.zip .
    )
    ln -s bun "$scratch/bun-darwin-aarch64/bunx"
    export PATH="$scratch/bun-darwin-aarch64:$PATH"
fi

if [[ "$platform" == Darwin-arm64 ]]; then
    installed_node="$(node --version 2>/dev/null || true)"
    node_major="${installed_node#v}"
    node_major="${node_major%%.*}"
    if ! [[ "$node_major" =~ ^[0-9]+$ && "$node_major" -ge 24 ]]; then
        node_version=24.22.3
        node_directory="node-v$node_version-darwin-arm64"
        curl -fLsS --retry 2 "https://nodejs.org/dist/v$node_version/$node_directory.tar.gz" \
            -o "$scratch/node.tar.gz"
        (
            cd "$scratch"
            shasum -a 256 -c <<'SUMS'
ff6e17d4874b76d272212b908cc020d6e815fba5a6c7eaaa06add725840307fd  node.tar.gz
SUMS
            tar -xf node.tar.gz "$node_directory/bin/node"
        )
        export PATH="$scratch/$node_directory/bin:$PATH"
    fi
fi

curl -fLsS --retry 2 "https://codeload.github.com/open-pencil/open-pencil/tar.gz/refs/tags/v$version" \
    -o "$scratch/source.tar.gz"
curl -fLsS --retry 2 "https://registry.npmjs.org/@open-pencil/html-engine/-/html-engine-$version.tgz" \
    -o "$scratch/html-engine.tgz"
(
    cd "$scratch"
    shasum -a 256 -c <<'SUMS'
cdd2f9cbfb277c7ec3bad076836461631b2a31966b56a6fe41cc37db4254ec43  source.tar.gz
34d72bdebf4af59ec3452f49b5a7fdcade48c471a023419413b38dce1fff0309  html-engine.tgz
SUMS
    mkdir source
    tar -xf source.tar.gz -C source --strip-components 1
    cd source
    patch -p1 < "$script_directory/openpencil-lucia-save.patch"
    patch -p1 < "$script_directory/openpencil-shape-preview.patch"
    patch -p1 < "$script_directory/openpencil-share-style.patch"
    patch -p1 < "$script_directory/openpencil-quit-prompt.patch"
    patch -p1 < "$script_directory/openpencil-desktop-bridge.patch"
    patch -p1 < "$script_directory/openpencil-selection-preview.patch"
    patch -p1 < "$script_directory/openpencil-marquee-performance.patch"
    patch -p1 < "$script_directory/openpencil-marquee-bounds.patch"
    patch -p1 < "$script_directory/openpencil-bulk-move.patch"
    patch -p1 < "$script_directory/openpencil-move-snapping.patch"
    patch -p1 < "$script_directory/openpencil-move-frame-preview.patch"
    patch -p1 < "$script_directory/openpencil-move-bounds-allocation.patch"
    patch -p1 < "$script_directory/openpencil-pan-frame.patch"
    patch -p1 < "$script_directory/openpencil-native-middle-pan.patch"
    patch -p1 < "$script_directory/openpencil-lucia-dialogs.patch"
    patch -p1 < "$script_directory/openpencil-layer-icon-zoom.patch"
    patch -p1 < "$script_directory/openpencil-lucia-sidebar.patch"
    patch -p1 < "$script_directory/openpencil-lucia-hierarchy-controls.patch"
    patch -p1 < "$script_directory/openpencil-lucia-visibility-drag.patch"
    patch -p1 < "$script_directory/openpencil-lucia-appearance.patch"
    patch -p1 < "$script_directory/openpencil-document-tools.patch"
    editor_assets="$script_directory/../../Apps/Editor/Assets"
    editor_icons="$editor_assets/Icons"
    # Export the native theme tokens used by the bundled sidebar.
    {
        printf '.lucia-embedded {\n'
        awk '/^[[:space:]]+--ui_(color_bg_(panel|hover_alt|selected)|color_text_(dim|bright)|icon_tint_(standard|hover)):/' \
            "$editor_assets/UI/theme/tokens.css"
        printf '}\n'
    } > src/lucia-editor-palette.css
    cp "$script_directory/openpencil-lucia-appearance.css" src/lucia-editor-appearance.css
    layer_tree=src/components/LayerTree
    cp "$editor_icons/arrow-right.svg" "$layer_tree/lucia-layer-arrow-right.svg"
    cp "$editor_icons/arrow-down.svg" "$layer_tree/lucia-layer-arrow-down.svg"
    cp "$editor_icons/column-horizontal.svg" "$layer_tree/lucia-row-size.svg"
    bun install --frozen-lockfile
    tar -xf ../html-engine.tgz -C packages/html-engine --strip-components 1 \
        package/wasm/html-engine.wasm package/wasm/html-engine.wasm.sha256 package/wasm/THIRD-PARTY-NOTICES.md
    (cd packages/html-engine && bun scripts/wasm.ts --check)
    NODE_OPTIONS="${NODE_OPTIONS:+$NODE_OPTIONS }--max-old-space-size=6144" bun run build:packages
    VITE_OPENPENCIL_CLOUD=off bun x vite build
    cp LICENSE dist/LICENSE
)
mkdir -p "$(dirname "$output")"
mv "$scratch/source/dist" "$output"
