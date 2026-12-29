import { builders } from './render.js'
import { emit as emitCore } from './garden/core.js'
import { collectionOf } from './plan.js'
import collections from './generated/garden.js'

// Core kinds live in src/garden/core.js. Collection kinds dispatch by slug to
// the generated static garden emitters.
export function emitGarden(builder,plan) {
  if (plan.family!=='garden') throw new RangeError('Expected a garden plan')
  const slug=collectionOf(plan.kind)
  if (!slug) return emitCore(builder,plan)
  const emit=Object.hasOwn(collections,slug)&&collections[slug].emit
  if (!emit) throw new RangeError('Unknown garden object '+plan.kind)
  emit(builder,plan)
}
export const {buildObject,prepareObject}=builders(emitGarden)
export { planObject, describeObject } from './plan.js'
