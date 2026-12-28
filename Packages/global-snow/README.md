# Global Snow & Ice

Select a **Post Process Volume** in the scene, make it global, and choose **Add Post FX → Snow & Ice**. Set the volume weight to 1. The highest priority enabled global snow volume sets the weather for the world. Local volumes have no effect.

Alternatively, drag one prefab from the Global Snow & Ice package into the scene.

| Prefab | Initial conditions |
| --- | --- |
| Snowfall | 4.5 cm of powder, steady flakes, −6 °C |
| DeepSnow | 20 cm of snow, light flurries, −10 °C |
| SpringThaw | 15 cm of snow melting at +6 °C |
| DriftingBlizzard | 18 cm of snow, multi-layer snowfall, −14 °C, 9.5 m/s gusty drifting wind |

## Try a winter cycle

1. Set **Starting depth** to 0, **Depth limit** to 0.2 m, **Fall rate** to 10 mm/s, **Snowfall** to 1 and **Temperature** to −5 °C. Watch the first 20 seconds of snowfall. Use low directional light and move the camera close to see crystal glints.
2. Use a Standard PBR window with transmission enabled and UVs spanning one pane. Set **Window frost** to 1. The frost grows from the UV edges. For a pond, use **Shallow Water**, set **Water ice** to 1 and **Freeze time** to 12 seconds. At −5 °C the window frosts in about five seconds and the pond freezes in twelve.
3. Set **Snowfall** to 0 to see tracks last. Character controllers require Jolt, the default 3D backend. If the project overrides it, check **Project Settings → Physics → Physics Backend**. Walk a grounded **Character Controller** across the snow in Play mode. Every 52 cm of travel leaves an alternating boot impression. Loose snow slows grounded movement. Heavier controllers and faster steps press deeper, pushing powder to the sides and ahead of the toe. Walking the same path packs it down, reducing drag and spray. Set **Tracks** to 0 to turn off this interaction. The latest 24 prints are shared across characters. New snow fills them in.
4. To thaw the same scene, raise **Temperature** to +5 °C on that volume. **Thaw rate** controls snow loss in mm/s at that temperature. A warmer setting speeds it up. Leave the effect enabled during thaw.

## Coverage

Planar CBT terrain gains geometric height. Fine tread detail depends on terrain vertex density. Nearby generated trees and opaque imported meshes gain temporary snow geometry above 1.2 cm of accumulation. Snow follows the mesh in world space. Upper foliage intercepts more snow and steep rock faces shed it. The geometry is visual only, uses the resting mesh, and does not change collision or save into the scene.

The system considers up to 32 receivers within 48 m of a camera and builds up to two covers per frame. Skinned models, flat planes, and meshes spanning 32 m or more use only their material response. Other opaque Standard PBR surfaces receive a shaded snow layer on upward-facing areas. Use rain shelters to keep covered areas dry. A pane needs transmission for frost. Custom and unlit shaders may need their own weather response.

Fully frozen shallow water stops waves and rejects splashes. Ocean waves flatten visually. The effect leaves physics collision shapes unchanged. Add gameplay colliders separately for walkable ice.

### Windblown powder

Add a **Wind Volume** and enable **Is Global** for scene-wide wind. Try a horizontal direction, speed of 7 m/s, turbulence of 0.8 and gust frequency of 0.5 Hz. Set **Starting depth** to 0.18 m and **Snowfall** to 0 to see loose snow drift across exposed surfaces and fall from the outer branches. Set turbulence to 0 for steady wind without branch releases.

The effect uses the surface height map for drifting powder and animates wind-driven spindrift veils across exposed snow. Up to four branch releases animate at once. They briefly thin the snow mesh and scatter clumps and grains. Snow shading combines wind-sculpted leaning drifts, sastrugi ledges, ragged forward-plowed track rims, triplanar crust grain, multi-bounce azure hollow occlusion, chromatic subsurface scatter, forward-scattering airborne flakes and puffs, and five-facet prismatic glints. This is a visual effect and does not transfer snow mass to the ground.

The simulation runs in memory. Changing **Starting depth** resets the snow depth and prints. Disabling the effect, reducing weight to zero, switching the controlling volume or reopening a scene starts a fresh simulation.
