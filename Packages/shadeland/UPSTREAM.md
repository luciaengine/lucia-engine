# Shadeland

The procedural island, shaders and brushes come from [Shadeland](https://github.com/xikhar/shadeland/tree/45ccfc130b6f379af496dc5bc85c6c103111ce75)
at revision `45ccfc130b6f379af496dc5bc85c6c103111ce75`, copyright 2026 Shikhar.
The [MIT license](Licenses/LICENSE.txt) ships with the package. The preview is a render of the package.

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
