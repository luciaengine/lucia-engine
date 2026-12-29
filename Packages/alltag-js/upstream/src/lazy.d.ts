import type { Family, InFamily, Kind, Plan, planObject, describeObject } from './plan.js'
import type { BuildOptions, Builders, Model } from './render.js'
export type LoadedFamily<F extends Family> = Builders<InFamily<F>> & {
  planObject: typeof planObject
  describeObject: typeof describeObject
}
export function loadFamily<K extends Kind>(kind: K): Promise<LoadedFamily<Plan<K>['family']>>
export function loadObject<K extends Kind>(plan: Plan<K>, options?: BuildOptions): Promise<Model<K>>
