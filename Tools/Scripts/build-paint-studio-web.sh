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

commit="65db2d35bba208813fc9117522844c476f435c34"
expected_sha256="db0e1e8f15df1603b93d368794e2d73c83e90ada21efba00e74193fdb222e840"
scratch="$(mktemp -d)"
trap 'rm -rf "$scratch"' EXIT

curl -fLsS --retry 2 "https://codeload.github.com/bitbof/klecks/tar.gz/${commit}" \
    -o "$scratch/klecks.tar.gz"

(
    cd "$scratch"
    printf '%s  klecks.tar.gz\n' "$expected_sha256" | shasum -a 256 -c -
    mkdir source
    tar -xf klecks.tar.gz -C source --strip-components 1
    cd source
    npm ci --no-audit --no-fund
    npm run icon:build
    npm run lang:build
    npx parcel build src/index.html src/help.html --public-url . --no-source-maps
)

stage="$scratch/stage"
mkdir -p "$stage"
cp -R "$scratch/source/dist/." "$stage/"
find "$stage" -name '*.map' -delete
cp "$scratch/source/LICENSE" "$stage/LICENSE"
cp "$script_directory/paint-studio-lucia-theme.css" "$stage/lucia-theme.css"
cp "$script_directory/paint-studio-lucia-bridge.js" "$stage/lucia-bridge.js"

python3 - "$stage/index.html" <<'PY'
import re
import sys
from pathlib import Path

path = Path(sys.argv[1])
html = path.read_text(encoding="utf-8")

# Rebrand UI title/loading label generically (upstream trademark rule).
html = re.sub(r"<title>.*?</title>", "<title>Paint Studio</title>", html, flags=re.S | re.I)
html = html.replace("Loading Klecks", "Loading Paint Studio")

# Ensure dark class is set before first paint.
html = html.replace(
    "localStorage.getItem('klecks-theme')",
    "(localStorage.getItem('klecks-theme') || 'dark')",
)

# Remove external script/link tags for offline COEP compliance.
html = re.sub(r'[ \t]*<script\b[^>]*src=["\']https?://[^"\']+["\'][^>]*>.*?</script>\r?\n?', "", html, flags=re.S | re.I)
html = re.sub(r'[ \t]*<link\b[^>]*href=["\']https?://[^"\']+["\'][^>]*>\r?\n?', "", html, flags=re.I)

inject = (
    '  <link rel="stylesheet" href="./lucia-theme.css" />\n'
    '  <script src="./lucia-bridge.js"></script>\n'
)
if "</head>" in html:
    html = html.replace("</head>", inject + "</head>", 1)
elif "<head>" in html:
    html = html.replace("<head>", "<head>\n" + inject, 1)
elif "<body" in html:
    html = re.sub(r"(<body\b[^>]*>)", inject + r"\1", html, count=1, flags=re.I)
else:
    raise SystemExit("index.html is missing <head> and <body>")

external_refs = re.findall(r'<(?:script|link)\b[^>]+(?:src|href)=["\']https?://[^"\']+["\'][^>]*>', html, flags=re.I)
if external_refs:
    raise SystemExit(f"External script/link references remain in index.html: {external_refs}")

path.write_text(html, encoding="utf-8")
PY

mkdir -p "$(dirname "$output")"
mv "$stage" "$output"
printf 'Built Paint Studio offline bundle at %s\n' "$output"
du -sh "$output"
