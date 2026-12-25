#!/usr/bin/env bash
set -euo pipefail

with_ai=0
output=""
for arg in "$@"; do
    case "$arg" in
        --with-ai)
            with_ai=1
            ;;
        -*)
            printf 'Unknown option: %s\n' "$arg" >&2
            exit 2
            ;;
        *)
            if [[ -n "$output" ]]; then
                printf 'Usage: %s [--with-ai] <new output directory>\n' "$0" >&2
                exit 2
            fi
            output="$arg"
            ;;
    esac
done

if [[ -z "$output" ]]; then
    printf 'Usage: %s [--with-ai] <new output directory>\n' "$0" >&2
    exit 2
fi

script_directory="$(cd "$(dirname "$0")" && pwd)"
if [[ -e "$output" ]]; then
    printf 'The output directory already exists: %s\n' "$output" >&2
    exit 2
fi

# Ensure Node/npm are discoverable when installed in ~/.local/node/bin.
if ! command -v npm >/dev/null 2>&1 && [[ -x "$HOME/.local/node/bin/npm" ]]; then
    export PATH="$HOME/.local/node/bin:$PATH"
fi

version=5.0.1
expected_sha256="8910b9f4de08272d32e36aa094bc6c1002b3a641a08e16dca66fbf815f2815ce"
scratch="$(mktemp -d)"
trap 'rm -rf "$scratch"' EXIT

curl -fLsS --retry 2 "https://codeload.github.com/viliusle/miniPaint/tar.gz/refs/tags/v${version}" \
    -o "$scratch/minipaint.tar.gz"

(
    cd "$scratch"
    printf '%s  minipaint.tar.gz\n' "$expected_sha256" | shasum -a 256 -c -
    mkdir source
    tar -xf minipaint.tar.gz -C source --strip-components 1
    cd source
    npm ci --no-audit --no-fund
    npm run build
)

stage="$scratch/stage"
mkdir -p "$stage/dist" "$stage/images"

cp "$scratch/source/MIT-LICENSE.txt" "$stage/MIT-LICENSE.txt"
cp "$scratch/source/index.html" "$stage/index.html"

# Copy built assets, skipping source maps and (unless --with-ai) the large ONNX WASM/model binaries.
# Keep the tiny MIT onnxruntime-web JS loader chunks so 1-click user downloads work offline later.
for file in "$scratch/source/dist/"*; do
    name="$(basename "$file")"
    case "$name" in
        *.map) continue ;;
    esac
    if [[ "$with_ai" -eq 0 ]]; then
        case "$name" in
            *.onnx|ae86c793c46ed060a6f3.wasm)
                continue
                ;;
        esac
    fi
    cp -R "$file" "$stage/dist/$name"
done

# Copy UI icons and runtime image assets, skipping marketing preview photos.
cp -R "$scratch/source/images/icons" "$stage/images/icons"
for img in favicon.svg favicon.png apple-touch-icon.png logo.svg logo.avif sample.json; do
    if [[ -f "$scratch/source/images/$img" ]]; then
        cp "$scratch/source/images/$img" "$stage/images/$img"
    fi
done

cp "$script_directory/minipaint-lucia-theme.css" "$stage/lucia-theme.css"
cp "$script_directory/minipaint-lucia-bridge.js" "$stage/lucia-bridge.js"

# Strip remote metadata/canonical/structured-data tags, brand header for embedded use,
# and inject Lucia theme + bridge. Assert zero external script/link tags remain.
python3 - "$stage/index.html" <<'PY'
import re
import sys
from pathlib import Path

path = Path(sys.argv[1])
html = path.read_text(encoding="utf-8")

# Replace title
html = re.sub(r"<title>.*?</title>", "<title>Raster Studio</title>", html, flags=re.S | re.I)

# Remove canonical link, SEO metadata, and external social metadata / ld+json
html = re.sub(r'[ \t]*<link[^>]+rel=["\']canonical["\'][^>]*>\r?\n?', "", html, flags=re.I)
html = re.sub(r'[ \t]*<meta[^>]+name=["\'](?:description|keywords)["\'][^>]*>\r?\n?', "", html, flags=re.I)
html = re.sub(r'[ \t]*<meta[^>]+(?:property=["\'](?:og|fb):|name=["\']twitter:|itemprop=)[^>]*>\r?\n?', "", html, flags=re.I)
html = re.sub(r'[ \t]*<!--\s*(?:Google|Twitter|Facebook, Pinterest|Structured data)\s*-->\r?\n?', "", html, flags=re.I)
html = re.sub(r'[ \t]*<script[^>]+type=["\']application/ld\+json["\'][^>]*>.*?</script>\r?\n?', "", html, flags=re.S | re.I)

# Update top bar logo label for native workspace chrome
html = html.replace('<a class="logo" href="#">miniPaint</a>', '<a class="logo" href="#">Raster Studio</a>')

# Inject Lucia theme stylesheet and bridge script before </head>
inject = (
    '\t<link rel="stylesheet" href="lucia-theme.css" />\n'
    '\t<script src="lucia-bridge.js" defer></script>\n'
)
if "</head>" not in html:
    raise SystemExit("index.html is missing </head>")
html = html.replace("</head>", inject + "</head>", 1)

# Verify zero external http/https script or link tags remain (required for offline COEP).
external_refs = re.findall(r'<(?:script|link)\b[^>]+(?:src|href)=["\']https?://[^"\']+["\'][^>]*>', html, flags=re.I)
if external_refs:
    raise SystemExit(f"External script/link references remain in index.html: {external_refs}")

path.write_text(html, encoding="utf-8")
PY

mkdir -p "$(dirname "$output")"
mv "$stage" "$output"
printf 'Built Raster Studio offline bundle at %s\n' "$output"
du -sh "$output"
