#!/usr/bin/env bash
set -euo pipefail

output="${1:-}"
if [[ -z "$output" ]]; then
    printf 'Usage: %s <new output directory>\n' "$0" >&2
    exit 2
fi

script_directory="$(cd "$(dirname "$0")" && pwd)"
if [[ -e "$output" ]]; then
    printf 'The output directory already exists: %s\n' "$output" >&2
    exit 2
fi

if ! command -v npm >/dev/null 2>&1 && [[ -x "$HOME/.local/node/bin/npm" ]]; then
    export PATH="$HOME/.local/node/bin:$PATH"
fi

commit="e613113c48a6ec37e61fc369df2d0781acffe406"
expected_sha256="4ccfc0ab9e7d7083943dd8df0320d4d5d9f77e5709704feaa7bcc9b2c19379fe"
scratch="$(mktemp -d)"
trap 'rm -rf "$scratch"' EXIT

curl -fLsS --retry 2 "https://codeload.github.com/igorski/bitmappery/tar.gz/${commit}" \
    -o "$scratch/bitmappery.tar.gz"

(
    cd "$scratch"
    printf '%s  bitmappery.tar.gz\n' "$expected_sha256" | shasum -a 256 -c -
    mkdir source
    tar -xf bitmappery.tar.gz -C source --strip-components 1
    cd source
    npm ci --no-audit --no-fund
    npm run build
)

stage="$scratch/stage"
mkdir -p "$stage"
cp -R "$scratch/source/dist/." "$stage/"
find "$stage" -name '*.map' -delete
cp "$scratch/source/LICENSE" "$stage/LICENSE"
cp "$script_directory/bitmappery-lucia-theme.css" "$stage/lucia-theme.css"
cp "$script_directory/bitmappery-lucia-bridge.js" "$stage/lucia-bridge.js"

python3 - "$stage/index.html" <<'PY'
import re
import sys
from pathlib import Path

path = Path(sys.argv[1])
html = path.read_text(encoding="utf-8")

html = re.sub(r"<title>.*?</title>", "<title>Layer Studio</title>", html, flags=re.S | re.I)
# Remove external script/link tags (analytics, remote fonts, etc.) for offline COEP compliance.
html = re.sub(r'[ \t]*<script\b[^>]*src=["\']https?://[^"\']+["\'][^>]*>.*?</script>\r?\n?', "", html, flags=re.S | re.I)
html = re.sub(r'[ \t]*<link\b[^>]*href=["\']https?://[^"\']+["\'][^>]*>\r?\n?', "", html, flags=re.I)

inject = (
    '  <link rel="stylesheet" href="./lucia-theme.css" />\n'
    '  <script src="./lucia-bridge.js" defer></script>\n'
)
if "</head>" not in html:
    raise SystemExit("index.html is missing </head>")
html = html.replace("</head>", inject + "</head>", 1)

external_refs = re.findall(r'<(?:script|link)\b[^>]+(?:src|href)=["\']https?://[^"\']+["\'][^>]*>', html, flags=re.I)
if external_refs:
    raise SystemExit(f"External script/link references remain in index.html: {external_refs}")

path.write_text(html, encoding="utf-8")
PY

mkdir -p "$(dirname "$output")"
mv "$stage" "$output"
printf 'Built Layer Studio offline bundle at %s\n' "$output"
du -sh "$output"
