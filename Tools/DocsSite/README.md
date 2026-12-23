# Lucia Engine Documentation Site (`luciaengine.com/docs/`)

This directory contains the 100% original, from-scratch documentation for **Lucia Engine** (`content/`) and a zero-dependency Node.js static site generator (`build.mjs`) styled to match `https://luciaengine.com`.

## Build and validate locally

```bash
# Validate front matter, internal links, and heading anchors only
node Tools/DocsSite/build.mjs --check

# Build the static site for https://luciaengine.com/docs/
node Tools/DocsSite/build.mjs --out build/docs-site/docs --base /docs/
```

## Preview locally

```bash
python3 -m http.server 8765 --directory build/docs-site
# Open http://127.0.0.1:8765/docs/
```

## Deployment to `luciaengine.com/docs/`

`.github/workflows/docs-site.yml` validates and builds the static site on every push to `main` touching `Tools/DocsSite/**` and uploads the `docs-site` workflow artifact. The `luciaengine.com` website repository downloads and deploys that artifact to `https://luciaengine.com/docs/`, following the same artifact handoff pattern used for `luciaengine.com/editor`.
