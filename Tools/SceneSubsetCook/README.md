# Derived runtime scene subsets

This headless tool uses SceneIO's canonical parser and immutable prepared scene.
It runs without an ECS world or graphics device and leaves authored scene files
untouched. Catalog and subset modes use authored references directly. The optional
render mode reads model, material, and texture files within the asset root.

Build `SceneSubsetCook`. Inspect a scene into a **new** output directory:

```sh
SceneSubsetCook --scene /project/Assets/Scenes/Main.scene --output /build/catalog
```

`catalog.json` lists authored IDs, names, component names, parents and conservative
dependency IDs in document order. Pass a JSON array of exact IDs to derive a
closed subset and its catalog:

```sh
SceneSubsetCook --scene /project/Assets/Scenes/Main.scene \
  --selection /build/selected-ids.json --output /build/subset
```

For a whole project, use `--groups /build/groups.json` instead of `--selection`.
The JSON object maps lowercase portable group names to arrays of exact entity IDs.
The engine builds its full reference catalog once, closes each group independently,
then emits `<group>.scene` files into a new directory. Every emitted document is
reparsed and canonically reserialized byte-for-byte before `complete.json` is
written. Its group records include IDs and byte counts; downstream build receipts
must still bind cryptographic hashes and source/tool revisions. Group overlap is
allowed by this generic tool and must be resolved by the project's ownership plan.
Invalid roots/names reject the batch before creating output. A later write failure
leaves a partial generation without the completion marker.

The tool includes parents and transitive references, including quoted strings
matching entity IDs. This may conservatively include an ordinary string's matching
entity. Explicit `$id` and nested array/tuple references are included too. File,
resource and asset references are not mistaken for entity IDs. The full resource
table and exact component property strings are retained; no schema save function
can replace unknown fields or change their numeric precision. Captured includes
are expanded, and editor-only hierarchy/camera snapshots are omitted.

Limits and integration obligations:

- Flat scenes only. Blueprints, subscenes, embeds and unparseable values fail
  before output, with no synchronous expansion fallback.
- Script/name-based gameplay relationships are not inferred. The project must
  explicitly supply all semantic roots, including shared and interior dependencies.
- Independently selected groups can overlap. The caller must assign shared
  ownership or provide cross-group binding before activating multiple groups.
- `scene.scene` keeps relative paths unchanged. Preserve the original asset root
  and scene-directory resolution semantics when packaging/loading it.
- `complete.json` means this tool finished writing, not a certified build receipt.
  Build integration must verify hashes, game/engine versions and source freshness.
- Existing outputs and symlinked output ancestry are rejected. Keep the output
  parent exclusively owned; this is not an adversarial filesystem sandbox.
- The output is derived build data, not a replacement authored scene. Loading it
  does not by itself implement async presentation, resource readiness or transitions.

Run `test_cli.py --tool /absolute/path/to/SceneSubsetCook` for the headless
CLI suite. SceneIO's `PreparedProjection_*` tests cover closure, references,
captured inputs, raw values, worker lifetime and staged publication.

Pass `--properties` with catalog output to include parsed authored values on every
entity. Empty components are included. Tuple and array values are JSON arrays,
and references retain a named kind such as `{ "entity": "id" }`. Light and camera
defaults remain owned by the consumer's projection. Unread entity lines and
nonfinite structured values are refused when exporting this catalog.


## Binary startup scene snapshots

Generate a snapshot beside the final scene file, after any cooking that edits the
scene text.

```sh
SceneSubsetCook --scene /build/Assets/Scenes/Main.scene --binary-snapshot
```

This writes or replaces `Main.scene.snapshot`. Ship it beside `Main.scene` and set
`"useStartupSceneBinarySnapshot": true` in the staged `game.config`. Native game
code can set `SceneLoadRequest::UseBinarySnapshot` on a specific scene load.
The Player logs when it uses a snapshot.

Snapshots cover scenes without includes, prefab instances, subscenes or embeds.
The Player still reads the source to verify its content, validates the decoded
document, and resolves asset references. A missing, stale or invalid snapshot
falls back to normal scene parsing.

## Headless framing preview

Pass a camera JSON file with catalog output to inspect framing from a proposed
camera pose. This also works with `--selection` to frame a derived subset.

```sh
SceneSubsetCook --scene /project/Assets/Scenes/Main.scene \
  --output /build/framing --framing /build/camera.json
```

The camera file gives world-space points in meters, a vertical field of view in
degrees, and optional near and far clip distances in meters.

```json
{
  "eye": [0, 2, -8],
  "target": [0, 2, 0],
  "verticalFovDegrees": 60,
  "near": 0.1,
  "far": 10000,
  "bounds": {
    "bridge": { "min": [-2, 0, -1], "max": [2, 3, 1] }
  }
}
```

The tool projects enabled root primitive cubes with position, quaternion rotation
and scale. An optional `bounds` entry supplies a positive-size world-space box
for an exact catalog entity ID and overrides automatic proxy selection.
`framing.json` reports projected and visible sample counts, the image color for
each proxy, and the reason each other entity was skipped. `framing.ppm` is a
64 × 36 image of the closest proxy per pixel. It represents box coverage and
occlusion. Mesh detail, materials, lights, and cameras' render layers are outside
this preview. Framing supports up to 8192 proxies per catalog.

## Headless triangle render

Use `--render` to draw actual scene triangles at a camera pose. It can run with
`--framing` or `--selection` and uses the same `eye`, `target`,
`verticalFovDegrees`, `near`, and `far` camera properties as the framing preview.
The render camera also accepts integer `width` and `height`, which default to
640 × 360. Use dimensions from 16 through 2048 and no more than 2,097,152 pixels.

```sh
SceneSubsetCook --scene /project/Assets/Scenes/Main.scene \
  --output /build/render --render /build/camera.json
```

The renderer reads standard primitives and file-backed glTF or GLB submeshes
through the engine's model importer. It composes authored parent transforms,
clips triangles to the camera frustum, and resolves depth in a CPU framebuffer.
Fixed preview lighting uses authored base color, vertex colors, and emission
factors. Unlit materials preserve their base color. The renderer filters albedo
maps in linear light with perspective-correct UVs and glTF UV transforms and
wrap modes. For alpha-masked materials, sampled coverage can reject a pixel
before it writes depth. A self-contained `.material` file can override an
embedded model material.

The default asset root is the closest `Assets` ancestor, or the scene directory
when the scene has no such ancestor. Use `--asset-root DIRECTORY` to select
another root. Mesh and material references need a relative file path or a
`project:` path. The preview reports unresolved GUID-only references and missing
files. It captures glTF external buffers and images through the engine's model
load plan and resolves symlinks before reading those files.

`render.png` and `render.ppm` contain the same shaded sRGB image. `render.json` lists the mesh source,
submesh, material, triangles, final visible pixel counts, and skipped entities.
Geometry uses LOD0 and two-sided faces. To sample an embedded glTF
clip, add `"animation": {"clip": 0, "seconds": 0.5}` to the render camera JSON.
`clip` is a zero-based index in each model's animation list. `seconds` is a
finite nonnegative time, clamped to the clip duration. The report records the
sampled time when skinning, rigid node motion, or morph weights are applied.
Rigid motion includes animated ancestors and is relative to the primary
imported node's rest transform, so the authored scene transform supplies the
placement. Morph weights start from the imported mesh defaults for a sampled
clip and use up to 64 targets, matching the engine runtime. Without an animation
request, geometry uses its base vertices and skinned meshes use the bind pose.
An unavailable clip produces an animation warning. The report flags material
fallbacks. A missing albedo map falls back to the base color factor, which can
overstate coverage for masked materials. Additional texture channels,
blended transparency, and authored lighting are outside this preview. Very
large renders can exceed the triangle or raster work limit. Select fewer
entities or use a lower resolution.

## Stream a baked world

Use the group IDs from a flat scene and a second JSON object with the same keys. Each box gives minimum X, Y, Z followed by maximum X, Y, Z in world meters.

```json
{"village":[-50,-10,-50,50,40,50],"hill":[100,-10,-50,250,100,50]}
```

```sh
SceneSubsetCook --scene /project/Assets/Scenes/Main.scene --groups /build/groups.json \
  --world-bounds /build/boxes.json --output /build/world
```

Wait for a successful exit and `complete.json`. Ship `world.json` and every `*.scene.snapshot` together. The catalog binds each snapshot by SHA-256. The generated group text can stay in the build folder. Each group must own at least one entity, and two groups cannot own the same parent or dependency. Include every desired root in the group list. Preserve the authored asset root and relative resolution paths. Mesh, material, and texture assets still ship separately.

```cpp
#include "Scene/WorldStreamer.h"

std::string error;
auto stream = GameEngine::Scene::WorldStreamer::Open(
    world, jobs, catalogPath, {.LoadRadius = 150, .KeepRadius = 210}, error,
    {.assetResolver = &resolver, .assetRootOverride = assetRoot});
if (stream)
{
    // Keep stream alive and call once per frame on the world owner thread.
    auto progress = stream->Update(cameraPosition, velocityMetersPerSecond, 128,
                                   std::chrono::microseconds(1500));
    // Check progress.Error and perform the normal world synchronization.
}
```

The current camera takes priority over predicted cells. Use zero velocity on teleports. The default horizon is 0.75 seconds, bounded to 256 meters. The streamer reads up to two cells at once and keeps up to 16 including pending loads. A stale read finishes in the background and is discarded before activation. A failed cell can retry after leaving the selected set. Activation work is budgeted between entity operations, so an individual schema callback can exceed the time budget. Destroy the streamer before the world, resolver, and job pool. Destruction removes its owned entities. Reopen after clearing the world.

For automatic streaming in the native Player, place the catalog and its snapshots together under the asset root and set `"startupWorldCatalog": "World/world.json"` in the staged `game.config`. Keep the camera and permanent entities in the startup scene. The Player starts streaming on reveal, follows the active camera, suppresses prediction for jumps over 64 meters, and stops on a world reset. The build does not automatically copy arbitrary catalog files. Include the catalog and snapshots in your shipped assets.
