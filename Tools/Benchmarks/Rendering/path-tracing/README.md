# Path tracing experiments

Use a DebugFast editor built from the same commit for each arm. These process
settings apply only when the active global volume has Path Tracing enabled.

* `GE_PT_SEGMENT_LIGHTING=1` integrates water and first-reflection height fog,
  including point and spot lights. It also gives smooth coats more samples,
  reprojects mirror sky hits without translation and rejects incompatible hit
  distances. Water uses the path tracer's plane and a homogeneous approximation.
* `GE_PT_NEURAL_DENOISE=1` runs the 16-layer net8cq model on the GPU.
  On GPUs with `VK_KHR_cooperative_matrix`, Lucia automatically selects the
  QAT INT8 WMMA path (`16x16x32` or `16x16x16` `SINT8->SINT32` with 8-bit
  intermediate tensors), falling back to FP16 WMMA and then scalar FP32.
  Set `GE_PT_NEURAL_INT8=0` to force FP16 WMMA or `GE_PT_NEURAL_WMMA=0` to force
  the scalar FP32 shader for A/B comparisons.
  ReSTIR GI is automatically disabled when `GE_PT_NEURAL_DENOISE=1` (override
  with `GE_PT_NEURAL_RESTIR_GI=1`).
  Enable denoising on the volume. Lucia supplies temporally accumulated lighting,
  surface colors and normals. The network predicts spatial lighting. Two GPU
  reductions match per-channel totals over traced surfaces before exposure.
  Check for all 23 `PathTracing.RayDenoiser` passes in the render graph (including
  spatial light coupling: `CoupleShrink`, `CoupleWideX`, `CoupleWideY`).
  While the pipeline warms or if the padded trace exceeds 2,097,120 pixels
  or device buffer limits, the first wide pass uses a small learned neighbor
  classifier instead. Regenerate that fallback with `python3 train_filter.py`
  redirected to `Engine/Modules/Rendering/Shaders/Includes/path_trace_neural.glsl`.

Lucia's native denoiser and segment lighting are the defaults. Set
`GE_PT_SEGMENT_LIGHTING=0` for a control run. Underwater attenuation stays active.
RayDenoiser requires explicit opt-in. Restart the isolated editor for each configuration.
Run the tools from this folder with Python 3 and NumPy. Run the tests with
`python3 -m unittest discover`.

## Capture and compare

Put a Transform on the global volume so extraction includes it. Use a static scene, fixed light, fixed exposure, fixed internal scale, no camera
animation and no animated materials. Check that the render graph actually runs
the trace pass and identify its linear HDR output with `get_render_graph_resources`.
Use a list of camera settings in `poses.json`, for example
`[{"position":[0,3,-12],"yawDeg":90,"pitchDeg":-3}]`.
Use the recorded process ID and port of your own isolated macOS editor. The
capture tool checks the listener before each request. Keep the crop within
the texture and below the server's 4 MiB limit.

```sh
python3 capture.py --pid "$PID" --port "$PORT" --sha "$SHA" --resource "$HDR" \
    --poses poses.json --region 0 0 256 256 --settle 3 candidate
```

For the reference, use the same poses, lighting settings, crop and dimensions.
Disable denoising and adaptive resolution, enable accumulation, raise samples
per pixel and allow enough time for convergence. Repeat the command with a
fresh output folder named `reference`. Check convergence against a longer
accumulation. The delay is wall time, so samples need not be consecutive frames.
The scorer checks recorded poses and crops and removes pre-exposure.

```sh
python3 score.py candidate reference > comparison.csv
```

Relative MSE measures per-channel error. Brightness ratio should approach one
for a nonblack reference. Flicker compares the change in error between successive
samples relative to reference brightness. Use a matched camera sequence for this
metric. A single image has no flicker score.

## Offline RayDenoiser experiment

Lucia bundles the unmodified [net8cq weights](https://github.com/juggrnaute/rayengine/blob/c80ff154/assets/raydenoiser/raydenoiser.rdnn).
The runner checks their SHA-256 before parsing. The network derives from Intel
Open Image Denoise weights. See [the notices](../../../../THIRD_PARTY_NOTICES.md#rayengine).


```sh
python3 rdnn.py ../../../../Engine/Modules/Rendering/Models/net8cq.rdnn noisy offline
python3 score.py offline reference > offline.csv
```

Use undenoised HDR frames for `noisy`. This CPU reference runs the 16 convolution
layers in float32. It assumes white diffuse reflectance and a fixed normal, omits
motion and temporal history, and uses mean-gray exposure. It can shift brightness.
The CPU reference omits the runtime brightness correction.
