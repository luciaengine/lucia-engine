# Drift Vehicles

Opt-in package providing ready-to-drop 120 Hz deterministic drift vehicle prefabs backed by `DriftVehicleModel`, `DriftVehicleSystem`, and `VehicleAudioSynth`.

## One-Click Prefabs

Drag any prefab from `Assets/` into a scene and attach your own body and wheel meshes as children:

| Prefab | Drivetrain | Mass | Power Scale | Grip Scale | AWD Bias (Grip -> Slide) | Notes |
| --- | --- | --- | --- | --- | --- | --- |
| `SportCoupe.prefab` | AWD | 1,420 kg | 1.00 | 1.00 | 62.5% -> 70.5% | Balanced tarmac and drift tune |
| `RallySedan.prefab` | AWD | 1,340 kg | 0.96 | 0.98 | 58.0% -> 68.0% | Softer springs for gravel, snow, and mud |
| `OffroadTruck.prefab` | AWD | 2,180 kg | 1.12 | 0.92 | 55.0% -> 66.0% | Wider track and longer wheelbase for rough surfaces |

Each prefab pre-wires `Name`, `Transform`, `PhysicsBody` (kinematic placeholder so the deterministic solver owns pose updates without double integration), `WheeledVehicle` (`enabled = false`, receiving mirrored telemetry), and `DriftVehicleController`.

## Controls

Drive fields on `DriftVehicleController` map cleanly to Enhanced Input actions:

- `throttle` (`[0, 1]`): forward pedal travel
- `brake` (`[0, 1]`): foot brake and hold-to-reverse
- `steer` (`[-1, 1]`): `-1` left, `+1` right
- `handbrake` (`bool`): locks rear axle for drift initiation
- `nitro` (`bool`): 2 s boost burst with 5 s cooldown
- `resetRequested` (`bool`): resets the vehicle back to its current `Transform` pose

## Multi-Surface Telemetry

Every 120 Hz step queries an optional `ISurfaceHeightAndMaterialSampler` for height, normal, surface state (`DryAsphalt`, `DryDirtGravel`, `WetPuddle`, `Mud`, `Snow`, `Slush`, `Ice`, `DrySand`, `WetSand`, `GrassFoliage`, `ShallowWater`), puddle depth, rut slope, and compaction `[0, 1]`. Each wheel emits a `WheelSurfaceContact` record including `CarryOverSurface`, `SlipRatio`, `SlipAngle`, `NormalLoad`, and `SpeedMps` for downstream surface deformation, particles, and haptics.

## Flat C-ABI Integration (C#, Native Plugins, and WASM Runtimes)

Both the vehicle dynamics and procedural synthesizer expose dependency-free `extern "C"` headers for cross-runtime parity:

- `Engine/Modules/Physics/Include/Physics/DriftVehicleAbi.h` (`ge_drift_vehicle_*`, version `1`)
- `Engine/Modules/Audio/Include/Audio/VehicleAudioAbi.h` (`ge_vehicle_audio_*`, version `1`)

Use `ge_drift_vehicle_step_fixed` with a matching `GeDriftSurfaceSamplerFn` callback and verify deterministic parity with `ge_drift_vehicle_state_digest` and `ge_drift_vehicle_verify_replay`. Feed RPM, load, gear, boost, afterfire strength, speed, skid, puddle depth, and `surfaceKind` into `ge_vehicle_audio_set_frame`, then pull stereo PCM with `ge_vehicle_audio_render_interleaved` or `ge_vehicle_audio_render_planar`.
