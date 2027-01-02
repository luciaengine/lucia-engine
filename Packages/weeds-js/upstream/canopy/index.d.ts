import type {PerspectiveCamera, Color, DirectionalLight, Group, HemisphereLight, LightShadow, Scene, WebGPURenderer} from 'three/webgpu'
import type {PlantContacts} from '../field.js'
import type {LimbState} from '../limbs.js'

export type BroadleafSpecies = 'oak' | 'beech' | 'lime' | 'hornbeam'

export interface TreePlace {
  /** Foot of the stem in metres. */
  at: readonly [number, number, number]
  /** `plantOaks` and its siblings pick one of five trees with it, `plantTrees` grows exactly this seed. */
  seed?: number
  /** Above 0 up to 1, a grown tree. Every age is a tree of its own to grow. */
  age?: number
  /** Radians about the stem. */
  turn?: number
  /** 1 is a tree of the height given in the options. */
  scale?: number
  /** Height alone. */
  tall?: number
  /** Brightness of the leaves. */
  tone?: number
  /** 0 to 1, towards yellow. */
  warm?: number
}
export interface SpeciesPlace extends TreePlace {
  kind?: BroadleafSpecies
}
export interface CanopyOptions {
  /** Height of a grown tree in metres. Defaults to 18. */
  height?: number
  /** 0 spring, 1 summer, 2 autumn, 3 winter, and everything between. Defaults to 1. */
  season?: number
  /** Offset leaf colour by the warmth of each tree, from 0 (together) to 1 (staggered). */
  autumnSpread?: number
  /** Size on screen, in pixels, at which a crown starts to thin out. Defaults to 15. */
  shootPixels?: number
  /** Distance in metres at which leaves become pictures. 0, the default, follows the screen. */
  near?: number
  /** Draw pictures of whole trees in the distance for all, none or selected species. */
  far?: boolean | readonly BroadleafSpecies[]
  /** Factor on the distance at which these pictures take over. */
  farAt?: number
  /** Target shoot count before batch rounding. Nearby trees and minimum cover take priority. */
  budget?: number
  moss?: number
  /** Grass blades at the foot of the stem, 0 or 1. */
  grass?: number
  /** Bare soil around the roots, 0 to 1. */
  soil?: number
  /** Fallen leaves in autumn and winter, 0 to 1. */
  litter?: number
  /** Light the ground sends up, linear. Taken from the lights of the scene if left out. */
  ground?: Color | readonly [number, number, number] | null
  castShadow?: boolean
  /** Optional separate caster layer (1–31). Enable only on the light's shadow camera. */
  shadowLayer?: number
  /** Maximum worker count. Fully prepared stands need none with the default factory. */
  threads?: number
  /** Bodies that push low boughs aside. Without them no limb data is made. */
  contacts?: PlantContacts | null
  /** Leaves and twigs closer to the camera than this, in metres, draw back. Default 0 */
  lens?: number
  limbs?: {
    /** Trees that can move at once. Defaults to 4. */
    trees?: number
    /** Height in metres up to which limbs bend. Defaults to 2.6. */
    reach?: number
    /** Thicker wood stays rigid. Radius in metres, defaults to 0.05. */
    solid?: number
    /** Seconds of its own way that a body pushes ahead. Defaults to 0.14. */
    recovery?: number
  }
  /** Makes a worker, for bundlers that need their own way. */
  worker?: () => Worker
  /** Builds the shaders while the trees grow, then adds the group to the scene, ready to draw. */
  stage?: {renderer: WebGPURenderer, scene: Scene, camera: PerspectiveCamera,
    /** Run the supplied draw in place of one regular scene render and resolve after drawing. */
    drawFrame?: (draw: () => void) => Promise<void>
    /** One model only. Update this temporary canopy until plantTrees resolves. */
    onPreview?: (preview: Omit<Canopy,'complete'>) => void}
  /** Return a named bakeTrees result or its promise. Missing entries grow normally. */
  prepared?: (name: string) => PreparedTreeData | undefined | null | PromiseLike<PreparedTreeData | undefined | null>
}
/** A build result for the prepared loader. Keep its typed arrays intact. */
export type PreparedTreeData = object

export interface CanopyInfo {
  draws: number
  triangles: number
  /** Additional triangles when the directional shadow map redraws. */
  shadowTriangles: number
  shadowDraws: number
  /** Crowns assigned a reduction of at least a quarter due to overlap. */
  covered: number
  /** Shoots drawn as arched and as flat leaves. */
  close: readonly [number, number]
  /** Local support wood, shoots, stalks and buds, already included in triangles. */
  twigTriangles: number
  shoots: number
  /** Trees drawn as one picture. */
  far: number
}
export interface Canopy {
  group: Group
  season: number
  readonly info: CanopyInfo
  /** Only with `contacts`: what moves in this frame. */
  readonly limbs?: Readonly<LimbState>
  /** Distance in metres at which leaves of a tree of scale 1 become pictures in this frame. */
  readonly near: number
  /** Resolves once the finest wood and the far pictures are in. */
  readonly complete: Promise<void>
  /** Call once a frame before rendering. */
  update(camera: PerspectiveCamera, seconds?: number, wind?: {x?: number, z?: number}, pixelsHigh?: number, shadow?: LightShadow): CanopyInfo
  /** Optional: builds all shaders over several frames before the trees show. */
  warm(renderer: WebGPURenderer, scene: Scene, camera: PerspectiveCamera): Promise<void>
  dispose(): void
}
export function plantOaks(places: readonly TreePlace[], options?: CanopyOptions): Promise<Canopy>
export function plantBeeches(places: readonly TreePlace[], options?: CanopyOptions): Promise<Canopy>
export function plantLimes(places: readonly TreePlace[], options?: CanopyOptions): Promise<Canopy>
export function plantHornbeams(places: readonly TreePlace[], options?: CanopyOptions): Promise<Canopy>
export function plantTrees(places: readonly SpeciesPlace[], options?: CanopyOptions): Promise<Canopy>

/** Five seeds per species that look different from each other. */
export const seedsOf: Readonly<Record<BroadleafSpecies, readonly number[]>>
export const oakSeeds: readonly number[]
export const beechSeeds: readonly number[]
export const limeSeeds: readonly number[]
export const hornbeamSeeds: readonly number[]

export interface TreeLightSettings {
  readonly turn: number
  readonly rise: number
  readonly sun: readonly [number, number, number]
  readonly sky: readonly [number, number, number]
  readonly ground: readonly [number, number, number]
  readonly back: readonly [number, number, number]
  readonly power: number
  readonly fill: number
  readonly exposure: number
}
export const lights: Readonly<Record<'day' | 'evening', TreeLightSettings>>
export function treeLight(name?: 'day' | 'evening', options?: {
  reach?: number
  shadow?: number
  /** Direction to the sun, instead of the one that comes with the name. */
  towards?: readonly [number, number, number] | null
  /** Takes 25 shadow samples instead of 9, for leaf shadows seen from close by. */
  fine?: boolean
}): {
  group: Group
  sun: DirectionalLight
  sky: HemisphereLight
  background: Color
  exposure: number
  follow(x: number, y: number, z: number): void
}

/** Yield [name, result] pairs at build time for the prepared loader. */
export function bakeTrees(kind: BroadleafSpecies, seeds: Iterable<number>, options?: {
  height?: number
  age?: number
  far?: boolean
}): Generator<[string, PreparedTreeData], void, unknown>
