import type {Curve,Mesh,Vector3} from 'three'

export interface ClimbingPlantOptions {
  translucency?: number
  castShadow?: boolean
  receiveShadow?: boolean
  curves: Curve<Vector3>[]
  species?: 'houseVine' | 'climbingRose' | 'ivy'
  lod?: 'near' | 'mid' | 'far'
  season?: 'spring' | 'summer' | 'autumn' | 'winter'
  seed?: number
  density?: number
  radius?: number
  fruit?: boolean
}

export function createClimbingPlant(options: ClimbingPlantOptions): {
  mesh: Mesh
  update(seconds: number, strength?: number): void
  dispose(): void
}
