# Third-party notices

The in-tree Unreal asset converter (`Tools/UnrealConverter/`, staged into
`Packages/unreal-import/Tools/UnrealConverter.dll`) is a clean-room .NET 10
Lucia converter that links strictly MIT, Apache-2.0, and BSD-2-Clause libraries
(zero GPL, LGPL, or split-license dependencies). Proprietary Oodle binaries are
never bundled.

## UAssetAPI (`atenfyr/UAssetAPI`, 1.1.0)

Used for reading uncooked `.uasset` and `.umap` packages.
Source: [atenfyr/UAssetAPI](https://github.com/atenfyr/UAssetAPI/tree/73530811a9d91ffa8959a1a4cb74cc3b9c5c6bed)
License: MIT (`Copyright (c) 2020 - 2026 atenfyr`).
Verbatim license text: [`Tools/Licenses/UAssetAPI-MIT.txt`](Tools/Licenses/UAssetAPI-MIT.txt).

## CUE4Parse (`FabianFG/CUE4Parse`, 1.2.2.202612, core library only)

Used for reading cooked `.pak`, IoStore `.utoc`/`.ucas`, and cooked `.uasset`/`.uexp` packages.
Source: [FabianFG/CUE4Parse](https://github.com/FabianFG/CUE4Parse/tree/f2add6564b4b0b0a2e94bec24cdcee25d5281b9c)
License: Apache License 2.0 (`Copyright (c) 2026 FabianFG`).
Verbatim license and notice: [`Tools/Licenses/CUE4Parse-Apache-2.0.txt`](Tools/Licenses/CUE4Parse-Apache-2.0.txt) and [`Tools/Licenses/CUE4Parse-NOTICE.txt`](Tools/Licenses/CUE4Parse-NOTICE.txt).

## SharpGLTF (`vpenades/SharpGLTF`, 1.0.7)

Used for emitting standard glTF 2.0 `.glb` models.
Source: [vpenades/SharpGLTF](https://github.com/vpenades/SharpGLTF/tree/acbc151e70d65ceb8bec24fa95f0067d0e5ed933)
License: MIT (`Copyright (c) 2019 Vicente Penades`).
Verbatim license text: [`Tools/Licenses/SharpGLTF-MIT.txt`](Tools/Licenses/SharpGLTF-MIT.txt).

## BCnEncoder.NET (`Nominom/BCnEncoder.NET`, 2.3.0)

Used for pure-managed BC1–BC7 block-compressed texture decoding.
Source: [Nominom/BCnEncoder.NET](https://github.com/Nominom/BCnEncoder.NET/tree/74eda8a330759d81e6307f19aefc547e40687825)
License: MIT OR Unlicense.
Verbatim license text: [`Tools/Licenses/BCnEncoder-MIT.txt`](Tools/Licenses/BCnEncoder-MIT.txt).

## OodleSharp (`NotOfficer/OodleSharp`, 0.0.1)

Transitive dependency of `CUE4Parse` used for pure-managed Oodle decompression of Unreal Engine 5 `FPackageTrailer` / `FCompressedBuffer` payloads without native proprietary binaries.
Source: [NotOfficer/OodleSharp](https://github.com/NotOfficer/OodleSharp)
License: MIT (`Copyright (c) 2026 NotOfficer`).
Verbatim license text: [`Tools/Licenses/OodleSharp-MIT.txt`](Tools/Licenses/OodleSharp-MIT.txt).
