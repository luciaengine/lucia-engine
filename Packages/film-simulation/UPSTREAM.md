# Film Simulation Upstream Sync

This package adapts the FidelityFX Fast film grain path and PCG3D16 generator from [AMD FidelityFX SDK](https://github.com/GPUOpen-LibrariesAndSDKs/FidelityFX-SDK) under the MIT license, paired with Lucia Engine's own film artifacts shader (`film_simulation_artifacts.frag`).

- **Upstream repository:** `https://github.com/GPUOpen-LibrariesAndSDKs/FidelityFX-SDK`
- **Pinned tag:** `v1.1.4` (`c6efa6bf7f2027b3ec94f28578bb5965eabb9e55`)
- **License:** MIT (`LICENSE.txt`)

## Sync History

- **v1.1.3 → v1.1.4:** Upstream only bumped the backend version check in `sdk/src/components/lens/ffx_lens.cpp` and `samples/lens/lensrendermodule.cpp` (`1.1.2` → `1.1.4`). Zero changes occurred under `sdk/include/FidelityFX/gpu/lens/` or `LICENSE.txt`. The `ffxLinearFromSrgb` threshold fix in `ffx_core_gpu_common.h` / `ffx_core_gpu_common_half.h` does not apply because this package's shaders do not use that helper.
- **Held back from v2.x (`v2.4.0`):** FidelityFX SDK v2.x switched the SDK itself to a proprietary binary-only license (only samples remain MIT) and removed the Lens component entirely from `Kits/FidelityFX/`. `v1.1.4` is the final MIT-licensed release containing Lens.
