// three's webgpu build ships no type declarations; the example's TSL probe and three's own
// loaders use it as any.

declare module 'three/webgpu' {
    type Renderer = any;
    type WebGPURenderer = any;
    const Renderer: any;
    const WebGPURenderer: any;
}
