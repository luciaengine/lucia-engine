# Upstream Provenance: Raster Studio

- **Upstream project:** [viliusle/miniPaint](https://github.com/viliusle/miniPaint)
- **Pinned tag:** `v5.0.1`
- **Pinned commit:** `fd51ccd31060dc7a3e6f6bf6682b217d4079d4f0`
- **Archive SHA-256:** `8910b9f4de08272d32e36aa094bc6c1002b3a641a08e16dca66fbf815f2815ce`
- **License:** MIT License (`Licenses/miniPaint-MIT.txt` and `Assets/WebApp/MIT-LICENSE.txt`)

## Lucia Adaptations

- Bundled as a fully offline static web app under `Assets/WebApp/` hosted inside
  Lucia's cross-platform `WebPanel` (`WKWebView` on macOS, `WebView2` on Windows,
  `WebKitGTK` on Linux) with zero external CDN requests.
- `Tools/Scripts/minipaint-lucia-theme.css` applies Lucia's dark editor palette
  and chrome styling.
- `Tools/Scripts/minipaint-lucia-bridge.js` routes `Save` (`window.miniPaint.on_save`),
  `Save As` / `Export` (blob downloads), and unsaved-changes quit confirmation
  (`window.luciaPrepareForQuit`) through Lucia's native `SaveSceneAsModal` and
  `SaveSceneChangesModal`.
- Source maps (`*.map`), marketing preview photos, and the large optional
  `onnxruntime-web` AI runtime/model chunks are omitted by default to keep the
  package compact. Pass `--with-ai` to the build script to include them.
- Bundled JavaScript and WebAssembly dependency license notices are preserved
  alongside the chunks in `Assets/WebApp/dist/*.LICENSE.txt`.

## Rebuild

```bash
rm -rf Packages/raster-studio/Assets/WebApp
bash Tools/Scripts/build-minipaint-web.sh Packages/raster-studio/Assets/WebApp
```
