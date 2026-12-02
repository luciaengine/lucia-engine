# Mobile Feature Test

Open this directory as a project in the Lucia Editor. The startup scene and build scene are set to `Assets/Scenes/MobileFeatureTest.scene`. In the Build panel, choose Android or iOS, enter the platform SDK or signing settings, and export a Release build. Use the same scene on both devices.

| Check | What to look for |
| --- | --- |
| Scene, camera, and sky | The landscape opens on a fixed camera with a gradient sky. |
| Terrain and vegetation | The procedural hills extend behind the platform. Nearby patches show grass. |
| Assets, textures, and LOD | The left cube shows a checker with colored corners. The teal marker behind it is an imported glTF with authored LODs. A fixed camera exercises model loading. Move the camera in the Editor to check LOD switching. |
| Skeletal animation | Watch the fox play its embedded Run clip. Its legs should move while its position on the platform stays fixed. |
| Lighting, shadows, and materials | The copper sphere and rough teal capsule should look distinct. Look for sun shadows on the concrete and blue point light on the right. |
| Post effects | Look for a halo around the orange beacon, darkened corners, fog in the distance, contact shading and reflections on the dark pad. Tap once or press the bottom gamepad face button to compare. GPU-dependent effects should be recorded individually. |
| Water | Look for moving waves outside the right edge of the platform. |
| Physics | Three cubes drop at startup and settle on the platform. Relaunch to repeat the drop. |
| Particles and audio | Smoke rises from the right rear. Three ascending notes play once at startup. |
| UI and input | The HUD gives the test control. Tap, press the bottom gamepad face button, or press Space on desktop. The native ECS system toggles the test volume and requests a stronger pulse when enabled, a weaker pulse when disabled. Record which motor responds. |
| Lifecycle and performance | Background the app and reopen it. Check that the scene resumes and the toggle still responds. Record the Release frame time after warmup at the device's native resolution and note any capability fallbacks. |

Keep a result for each row and each device. Navigation and AI, networking, managed gameplay, physical atmosphere, and hardware ray tracing need separate fixtures or platform support. Editor tooling needs its own checks.

The checker and chime were generated for this scene. The smoke stack comes from the repository's Web smoke project. The glTF marker comes from the engine's authored LOD test fixture. All four assets are covered by the repository's MIT license.

The fox is the repository’s existing Khronos sample. See its [asset credits and licenses](Assets/Models/Fox/ASSET_PROVENANCE.md).
