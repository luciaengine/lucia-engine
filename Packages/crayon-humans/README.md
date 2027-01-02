# Crayon Humans

Clean-room C++20 runtime package scaffold for stylized humanoid character metadata and proportion import presets.

## License and Exclusions

- **Package license:** MIT (matching Lucia Engine).
- **Third-party code:** None. All code and tests in this package are original clean-room implementations.
- **Explicit GPL exclusions:** Upstream `addons/blender/` and `site/addons.json` (licensed GPL-3.0-or-later) are explicitly excluded and must never be imported into this repository or package.
- **Character asset attribution:** Separately obtained CC BY 4.0 stylized humanoid character assets are not bundled here. Any project that imports those assets must preserve the required CC BY 4.0 attribution notice in its project credits.

## Current Scope

- `CrayonRestPose`, `CrayonCharacterPreset`, and built-in archetype lookup (`stylized_adult`, `stylized_compact`, `stylized_tall`) for import scaling, height validation, and proportion hints.
- `CrayonHumansModuleInit.cpp`: `IEnginePlugin` registration under id `crayon-humans`.

## Remaining Integration Gaps

- Optional asset-pack importer and CC BY 4.0 credit metadata persistence on imported character sidecars.
- Material/shader preset binding for stylized character shading workflows.
