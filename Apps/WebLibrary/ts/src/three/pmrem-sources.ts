// The source image of each PMREMGenerator result. PMREMGenerator draws its source into its
// render target with a material named EquirectangularToCubeUV or CubemapToCubeUV that holds the
// source in its `envMap` uniform. LuciaRenderer.render reports each draw into a render target here,
// so the bridge can upload the source when the result becomes the scene's environment or background.

import { kThreeCubeUVMapping, type ThreeMaterial, type ThreeObject3D, type ThreeTexture } from './three-types.js';

/** The PMREMGenerator materials whose `envMap` uniform is the source image. */
const kSourceMaterials: ReadonlySet<string> = new Set(['EquirectangularToCubeUV', 'CubemapToCubeUV']);

export class PmremSources {
    /** The source of each result; null for a result drawn from a scene (fromScene). */
    private readonly m_Sources = new WeakMap<ThreeTexture, ThreeTexture | null>();

    /** Records `drawn`, drawn into a target whose texture is `target`, when it is a PMREMGenerator source draw. */
    record(target: ThreeTexture, drawn: ThreeObject3D): void {
        if (target.mapping !== kThreeCubeUVMapping) return;
        if ((drawn as { isScene?: boolean }).isScene) {
            this.m_Sources.set(target, null);
            return;
        }
        const material = drawn.material as ThreeMaterial | undefined;
        const source = material?.uniforms?.envMap?.value as ThreeTexture | null | undefined;
        if (material && kSourceMaterials.has(material.name) && source) this.m_Sources.set(target, source);
    }

    /** The source of a PMREMGenerator result: a texture, null for a scene, undefined when the bridge saw none. */
    sourceOf(result: ThreeTexture): ThreeTexture | null | undefined {
        return this.m_Sources.get(result);
    }
}
