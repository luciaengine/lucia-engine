# Automatic batching in the native Three.js runtime

The editor and standalone host enable automatic batching when you create a supported renderer. No project setting or extra import is required.

The WebGPU renderer groups compatible meshes starting at four objects. It supports independent skeletal animation, per-object material values and cached directional shadows. The native WebGL renderer groups opaque meshes that share geometry, material and render order. Existing instances, transparent surfaces and objects with custom draw callbacks keep their own draws. Unsupported passes use the renderer's ordinary path.

To compare the same scene with batching off and on, use the renderer's control.

```js
import { WebGPURenderer } from 'three/webgpu';

const renderer = new WebGPURenderer();
await renderer.init();
renderer.render(scene, camera);
console.log(renderer.batching.stats);

renderer.batching.enabled = false;
renderer.render(scene, camera);
renderer.batching.enabled = true;
```

The native `WebGLRenderer` from `three` has the same control. Set `mesh.userData.threeRTBatch = false` for individual exceptions, such as coplanar surfaces that rely on draw order.

Existing calls to `enableBatching(renderer)` from `@threert/three/batching` reuse and enable the current controller. Passing different WebGPU options replaces the previous batching pipeline. Use the returned controller for later changes.

```js
import { enableBatching } from '@threert/three/batching';

const batching = enableBatching(renderer, { min: 8, skinned: true, stillShadows: false });
batching.dispose();
```

Disposal turns batching off and restores the previous WebGPU pipeline. Call `enableBatching(renderer)` to install it again. The native WebGL renderer supports the minimum group size option only.
