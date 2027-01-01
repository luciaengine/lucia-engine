# Shadeland

The procedural island, shaders and brushes come from [Shadeland](https://github.com/xikhar/shadeland/tree/45ccfc130b6f379af496dc5bc85c6c103111ce75)
at revision `45ccfc130b6f379af496dc5bc85c6c103111ce75`, copyright 2026 Shikhar.
The [MIT license](Licenses/LICENSE.txt) ships with the package. The preview is a render of the package.

## Native additions

The native island incorporates the waterfall brush by lee101
([#1](https://github.com/xikhar/shadeland/pull/1), `8404b0e1285b077ef8e87e9cf4e05a665abc0b75`),
lighting looks and camera moves by Atakan Karsli
([#2](https://github.com/xikhar/shadeland/pull/2), `bb3ebfeda41a699bcf5efb0889879117dba80cbc`),
and Highlands by lee101
([#3](https://github.com/xikhar/shadeland/pull/3), `710349d107559b8ee2f796ac7c6f497b17a5cb1d`).
All three carry the same MIT notice.

- Choose **Landscape → Highlands** to regenerate the seed with peaks, a river valley, dunes and lakes. Undo restores the previous landscape and strokes. Adjust **Snow line** or **Lake fill**, or use **Erode** for one pass of runoff. Dunes keep the wind direction captured when generated or painted.
- Paint broad dry patches with **Sand** to raise wind-shaped dunes on release. Narrow beaches and older saved strokes stay flat.
- Cycle the paint group with **8** or select **Waterfall**. Dab the top of a slope to start a waterfall. The water immediately follows the terrain downhill to the sea or a closed hollow. Where the ground allows, a new stroke also shapes a short stream and two stepped ledges above the lip. The spring grows vegetation around its outlet. Foam and spray appear at each landing. Water texture spacing stays consistent across brush widths. Drag across the lip to paint more sources in one undo step. Sources are spaced by brush width, and painting over an existing current does not stack another one. Sculpting under a stream reroutes it from the same source. Water avoids natural beaches and painted sand. When no downhill outlet remains, it stops. Clear the obstruction to restore flow. Undo restores the terrain and water together. **+** and **−** change width. Shift-drag across a stream to erase it and restore its bed, preserving later sculpt edits. Previously saved waterfalls retain their original terrain. Repaint one to create a stepped inlet. Each island supports 24 streams with up to 256 points each. The ocean toggle controls all water surfaces.
- Select a **Lighting look** on the parent. **Scene** follows the weather clock. Presets adjust the painted palette and sea, while scene lighting, weather and wind remain authoritative.
- In **Movie Recorder**, choose a **Play Mode Shot** and set **Shot Seconds** from 3 to 30. Choose **Preview** to try it in Game View without writing a movie. The shot moves around the active camera's focus distance. Orbit loops without duplicating the first frame. The last three shots animate the island palette in the recording view. Choose **Scene camera** to return to unrestricted recording.

## Lucia

Choose **Create → Procedural Island** in the Hierarchy. The new parent holds the terrain and starts selected for painting.
Expand it to edit **Stylised Ocean** (including tide and waves), **Sky** (clouds), or **Post Process Volume**.
Switch the ocean and sky independently from their Inspector headers. Hiding a child in the hierarchy affects Scene View only.
The volume uses **Comic Outline → Shadeland** with Ink Lines, Brush Wash and Paper Grain, each from 0 to 2.
The scene directional light or sky controls the sun. Without either, the island uses its saved angles.
Wind follows Scene Wind and local volumes at the island origin. Without a Scene Wind, the default is 8 m/s toward 30 degrees.
Older islands retain their saved water, cloud and paint values. A Shadeland volume overrides their paint where it applies.
The environment fills a perspective view. Use one island per scene and a uniform Transform scale.
Selecting the island opens the brush toolbar at the bottom of Scene View. The island icon at the top
toggles editing. Its context menu offers brush presets. Use the Inspector for exact values.

- **1–7** select Raise, Lower, Push, Smooth, Flatten, Cliff and Roughen.
- **8** cycles Sand, Grass, Bare rock and Natural. **9** cycles Rock, Sea stack, Palm, Tree, Bush, Plant and Shell.
- **B** restores the last paint or placement brush (Sand at first). **V** or **0** erases rocks, plants and grass.
- **+** or **=** grows the brush and **-** shrinks it. Keypad plus and minus work too. **[** and **]** step through camera history.
- Shift reverses Raise and Lower or smooths during other sculpting strokes.
- Drag to sculpt or paint. Click to place one item or drag to scatter. Each completed stroke is one undo step.
- Water, cloud and paint controls update the scene immediately. Resolution changes shading density.
- **Seed** accepts integers from 1 to 1,000,000,000. Seed 1 restores the authored island. Changing the seed
  starts a fresh landscape and clears its strokes. Undo restores the previous seed and edits together.
- **Wild growth** controls how densely plants and beach objects colonize land raised from the sea.
  Set it to zero for bare new ground. Each stroke remembers the tide and growth setting it used.
- Grass, flowers and herbs follow the soil as the camera moves. Erase clears the cover, and painting
  Grass restores it. Shift with a placement tool removes only that kind of object.

Install Node.js 20 or newer before configuring a desktop build to include the native island module.
The build uses Node.js, Python, glslc and SPIRV-Cross to generate mesh and instance data, textures,
and native shader programs from the package sources.
The runtime module includes this data so the game can load it without the build tools or web package.
The editor and game use Lucia's render graph and keep the island color and depth on the GPU. The simulation
clock drives the water, sky, vegetation and fish. The procedural surface does not create physics colliders.

## Standalone Three.js

The standalone exporter bundles the package and license on import. Use a WebGL 2 renderer with floating-point
render targets. Render to the canvas before rendering the rest of the scene. The island writes perspective depth.

```js
import { createShadeland } from 'lucia:shadeland';

export function startGame({ renderer, scene, camera }) {
    const island = createShadeland(renderer, { seed: 1 });
    scene.background = null;
    renderer.autoClear = false;
    let last;
    renderer.setAnimationLoop(time => {
        island.render(last === undefined ? 0 : (time - last) / 1000, camera);
        last = time;
        renderer.render(scene, camera);
    });
}
```

Omit the perspective camera for the built-in orbit views. Call `island.camera.set('island', true)`
to frame the island, and `island.set({ tide: 0.3, wind: 1.2 })` to change settings.
The module exports `SCHEMA` and `TOOLS`. Call `island.pointer({ id: 'raise', phase: 'down', x: 0.5, y: 0.5 })`
with normalized coordinates from the top left. Send move, up and leave phases as appropriate.
Use `island.world.undo()` and `island.world.redo()` for history and `island.dispose()` at teardown.
