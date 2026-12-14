# Open-water technique -> engine web-path surface -> result

The reference film (open-water-webgpu, vanilla WebGPU, no three.js) and the surfaces the
three.js arc left on the engine's web path. "Carried" means the page reaches the surface today;
"partial" means a surface exists but not at the film's shape; "gap" means the page has no seam
and the test says so rather than forcing one.

| Reference technique | Engine web-path surface | Result |
|---|---|---|
| Directional ocean spectrum by inverse Fourier transform; camera and sailboat sample the same modes | Page-generated mode sum (nine wavelengths in three bands over a 660 m tile) baked once into a normal-map DataTexture that drifts under the ocean material; the camera ride and the sailboat bob sample the same `waveHeight()` | Partial — carried at page scale. The page path has no compute stage: the spectrum is one baked snapshot, not a per-frame field. The engine's Ocean module (ocean_*.glsl, water_shading.glsl) is not a page surface. |
| Cached cloud lighting map | `scene.background` / `scene.environment` equirect texture through the Skybox and IBL (slice 6c); the web graph carries VolumetricClouds and AtmosphericCloudLayer passes | Partial — background and environment carried; the cloud passes are graph-level and a three.js page cannot drive them (the engine's sky, not a page texture, feeds them). |
| Layered coastal terrain | Page-generated displaced ridge meshes (two silhouette ridges); the web graph carries TerrainUpload / CBTRender / TerrainGrass for engine terrain | Partial — silhouettes carried; the streaming terrain is not on the three.js page path. |
| Separate sailboat render pass for surface reflections | #1011: a WebGLRenderTarget plus a second view of the scene from a reflection camera, sampled by a water quad; `?view=split` shows that view in its own viewport | Carried. The facade draws one scene per engine frame and many views of it, and camera layers are not mapped, so the pass is a camera view of the film scene, not a boat-only scene. |
| GPU-generated relief texture (coral cups, sponge pores, shell chips, sand) | Page-generated fbm relief baked into normal-map DataTextures (coral, seabed, rope fibers) through the page-texture path | Partial — carried as CPU-generated textures; no compute stage on the page path. |
| Separate reef and animal shadow maps | CascadedShadowMap pass; `DirectionalLight.castShadow` and mesh `castShadow`/`receiveShadow` through scene-sync | Carried — one sun cascade covers reef and animals; there are no per-object maps. CascadeCache warns of an invalidation storm under a held pose (a performance note, recorded). |
| Refracted caustics | No caustics surface in Shaders/Surfaces; no caustics pass in the web graph | Gap — reported, not forced. |
| Underwater light shafts | ocean_lightshafts.frag exists in the Ocean module (native); the web graph has no shafts pass and the page cannot dispatch compute | Gap — reported. |
| Scattered light at 1/3 screen resolution with depth-edge preservation | The web graph's Scattering and FogGlow downsample octave chains | Partial — the graph carries a downsampled scattering chain; a page cannot address or parameterise it (no page seam). |
| Vertex-animated animals (flukes, tails, flippers) and height-map-guided travel | Page-side transform animation of the proxies' fluke/tail/flipper groups; the sailboat and the camera ride sample the same wave field; morph and skinning exist (slice 5) but the proxies are rigid parts | Carried at page scale. GPU vertex animation is not on the page path: #1023's page vertex program is engine-side tested, and the page ABI carries no shader source. |
| Timed camera curves; `?at=` jumps matching playback | The page timeline (keyframe tables, smoothstep between keys); `demo.seek` holds and draws a moment | Carried — every pose is a pure function of the film's time, so a direct jump matches playback. |
| The refracting drop of the finale | MeshPhysicalMaterial transmission/thickness/ior/attenuation -> Transmissive shading and the TransmissiveRender pass; the mini whale and coral behind it read through the drop | Carried. |
| Programs no cook has (#1013 worker compile + Cache Storage) | The transmissive ocean, the layered foam and the drop miss the cook: 14 programs compiled in a module Worker and cached in 'opengine-shader-programs'; 12 keys served after a reload | Carried end to end in a real browser. |
| TSL node materials (slice 8b) | `buildNodeMaterial` over a three/webgpu node material: 861-line EvaluateSurface, 408-line vertex modifier, five property lanes, no refusals | Partial — the conversion runs on the page; nothing draws it (N2 unwired, and the module has no package export, so the example deep-imports it). |
| The page's own vertex shader (#1023 three_space) | three_space.glsl, ThreeVertexMain via a material-document vertex modifier; ThreeSpaceAdapterGpuTests 10/10 on Vulkan and Metal | Gap at the page seam — the engine runs a page vertex program, but the page ABI carries no shader source, so a three.js ShaderMaterial's vertex shader still does not reach the engine. |

## Where the web path stops

Three seams stopped the film, each verified rather than assumed:

1. **The page ABI carries PBR parameter blocks, not shader sources** (PageMaterialParams,
   160 bytes, five texture slots). A three.js ShaderMaterial's vertex and fragment shaders, and
   the TSL builder's EvaluateSurface, have no ABI field: #1023 and slice 8b land engine-side and
   facade-side, and the seam between them and a page is the node-material step (N2).
2. **One scene per engine frame, and camera layers unmapped.** A boat-only pass needs either a
   second scene (the facade skips it) or layer-masked cameras (unmapped); the example uses a
   second view of the film scene instead.
3. **No compute stage a page can dispatch.** The spectrum, the relief texture and the caustics
   are compute ideas; on the page path they are baked textures.

Everything else the film needed — render targets and viewports, shadows, the transmissive pass,
fog, the worker compile and its cache, the timeline — the arc's web path carries.