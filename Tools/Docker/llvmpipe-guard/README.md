# llvmpipe-guard

`LD_PRELOAD` workaround for Mesa 23.2.1–26.0.0 `llvmpipe` / `lavapipe` (`swrast_dri.so`,
`libgallium*`, `libvulkan_lvp.so`), where `lp_fence_signalled` lets the main thread destroy a
fence mutex before the last worker thread releases it.

Build and verify inside a Linux CI image with Mesa software drivers:

```bash
./install.sh /usr/local/lib/llvmpipe-guard.so
LD_PRELOAD=/usr/local/lib/llvmpipe-guard.so <test-binary>
```

Never ship this library with the Engine or Player; it is strictly for Linux headless software
rendering test runs. Ported from `Arakuma-Studio/JasperEngine` (MIT License).
