# Planar reflections and rain

Open this project in the editor, open `Assets/Scenes/PlanarPuddles.scene`, and choose `RenderPipelines/RainyCourtyard.rendergraph` in Project Settings → Rendering. Switch to Game View to use the authored camera.

The pipeline uses the current ForwardPlus graph, a planar capture/composite after opaque rendering, and procedural rain after temporal AA. RainBackground copies the scene into the rain target every frame before additive rain draws; loading an uninitialized or previous-frame target accumulates invalid streaks and loses the scene.

The camera uses fixed exposure 0.002 for the scene's physical lighting. Camera lens rain stays off. The ground material controls the puddle mask and ripple normals; PlanarReflection controls capture resolution and roughness acceptance.

Select **Weather Manager** and change **Condition** to try the weather transitions. Rain drives velocity-aligned drops, procedural impact streaks, and puddles. Snow and hail use separate particle stacks over the courtyard. Switch to Clear to stop precipitation and watch the ground dry.

To check directional shadows on Metal 4, open a copy of the courtyard fixture in an isolated SDR editor with the Scene view active. Set `GE_EDITOR_DEBUG_PORT` to its port and run `node Tests/EditorHarness/planar-rain/check-shadow-rotation.mjs <editor-pid>`. The check rotates the camera, tests the sunlit brick in every presented frame, and restores the camera pose. It prints the raw capture directory for inspection.

## Station courtyard weather demo

Open `Assets/Scenes/StationCourtyard.scene`. Each rain streak lands on the courtyard or an exposed mesh and throws up a short-lived splash droplet. The puddles reflect the station windows. Both iron gates share a material. Watch the exposed gate on the left for about 20 seconds, then compare it with the gate under the canopy.

Select **Weather Manager** and change **Condition** to **Snow** or **Hail** to switch precipitation, or **Mist** for fog. Choose **Clear** and give the courtyard a few seconds to dry. The orange rust stays on the exposed gate. Save a copy and reopen it to see the same wear.
